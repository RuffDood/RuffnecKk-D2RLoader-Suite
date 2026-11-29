#!/usr/bin/env python3
# game-patterns: makes a plugin's pattern table (a C++ header for game_patterns_match.hpp) from its
# patterns.toml and memory-layout dumps of the game.
#
#   python3 -I make_patterns.py --table patterns.toml --out game_patterns.h \
#       <reference dump> [<check dump> ...] [--dirty <check dump with the plugin's own patches>]
#
# The dumps are memory-layout images of the running game (file offset == RVA), made with
# Claude Help/tools/dump_image_linux.py. The first one is the reference: the known RVAs in the
# table are in it. Every other dump is a check: each pattern must be found exactly once in it,
# or nothing is written and every failure is listed. A --dirty dump is a check dump taken with
# the plugin itself running: the bytes each site declares with `own_patch` are left out of the
# compare in that dump only (the plugin's own hooks and NOPs are not a game change).
#
# A pattern is the site's own instructions, decoded with GNU objdump. Left out of the compare
# (mask 0): the distance of a call or jump that leaves the pattern and the distance of every
# rip-relative data reference. Everything else stays literal, struct offsets included, so a
# changed layout makes the pattern fail instead of matching wrongly. It starts at the site,
# covers at least `cover` bytes, and grows (whole instructions, inside the site's function) until
# it is found exactly once in every dump given.
#
# Kinds (patterns.toml `kind`):
#   func    a function the plugin only calls: the pattern starts at its entry. A jump hook at the
#           entry (another plugin's or the loader's: jmp rel32, jmp [rip+x], jmp [rip+0]+abs,
#           mov rax,abs + jmp rax) is accepted in place of the entry's first instructions. When
#           the reference itself has a jump out of the game's code there (the loader's detour),
#           that jump and its NOP/int3 padding are left out of the compare.
#   hook    a function the plugin hooks itself: its entry must be the original bytes; the pattern
#           is grown into the body (HOOK_LEN) while it stays unique in every dump.
#   site    an instruction inside a function: the pattern covers the instructions around it.
#   data    a game global: found through a unique instruction that references it (rip-relative).
#   stub    a D2RLoader stub (jmp [slot]): found through a unique game call to it.
#   callee  a function too small or duplicated to have a unique pattern of its own: found through
#           a unique game call or tail jump (e8 / e9 rel32) to it; the target must then match the
#           function's own bytes (its body, not required to be unique; an entry hook accepted as
#           for func). With `through` (another site's name) and `through_at` (the RVA of a call /
#           jmp inside that site's function), it is found through that instruction instead.
#
# Other fields: features (list of feature keys from [features]), cover (bytes from the site the
# pattern must include, e.g. the length of the byte check it replaces), own_patch (bytes the
# plugin writes at the site: masked in --dirty dumps), alternatives (list of hex strings: the
# bytes at the site may be any one of them, e.g. vanilla or another plugin's known fix; the
# reference must hold one), ignore (bytes always left out: N from the site, or [offset, length],
# or a list of those - e.g. where another plugin may patch), window (leaf code without unwind data:
# decode this many bytes from the site), via (callee/stub/data: the RVA of the instruction to use,
# instead of the first reference that gives a unique pattern), note (free text, copied into the
# header as a comment).
import argparse, bisect, os, re, struct, subprocess, sys

try:
    import tomllib
except ImportError:  # Python < 3.11
    sys.exit("make_patterns.py needs Python 3.11 or newer (tomllib)")

MIN_LEN, MIN_COMPARED, MAX_LEN, HOOK_LEN = 24, 16, 160, 64
KINDS = ('func', 'hook', 'site', 'data', 'stub', 'callee')
CPP_KIND = {'func': 'Function', 'hook': 'Hook', 'site': 'Site', 'data': 'Data', 'stub': 'Stub', 'callee': 'Callee'}
NAME_RE = re.compile(r'^[A-Za-z_][A-Za-z0-9_]*$')


class NoPattern(Exception):
    pass


# ---------------------------------------------------------------------------------------------
# images

class Image:
    def __init__(s, path, dirty=False):
        s.path = path
        s.name = os.path.basename(path)
        s.dirty = dirty
        s.b = open(path, 'rb').read()
        pe = struct.unpack_from('<I', s.b, 0x3c)[0]
        if s.b[pe:pe + 4] != b'PE\0\0':
            raise SystemExit("%s: not a PE image" % path)
        n = struct.unpack_from('<H', s.b, pe + 6)[0]
        osz = struct.unpack_from('<H', s.b, pe + 20)[0]
        opt = pe + 24
        s.stamp = struct.unpack_from('<I', s.b, pe + 8)[0]
        pdr, pds = struct.unpack_from('<II', s.b, opt + 112 + 3 * 8)
        s.text = None
        for i in range(n):
            o = opt + osz + 40 * i
            if s.b[o:o + 8].rstrip(b'\0') == b'.text':
                vs, va = struct.unpack_from('<II', s.b, o + 8)
                s.text = (va, va + vs)
        if s.text is None:
            raise SystemExit("%s: no .text section" % path)
        s.funcs = sorted(struct.unpack_from('<II', s.b, pdr + i) for i in range(0, pds - 11, 12)) if pds else []
        s.starts = [f[0] for f in s.funcs]
        s._decoded = {}
        s._calls = None
        s._keys = None

    def func_of(s, rva):
        i = bisect.bisect_right(s.starts, rva) - 1
        if i >= 0 and s.funcs[i][0] <= rva < s.funcs[i][1]:
            # chained unwind entries split one function: join neighbours that touch
            b, e = s.funcs[i]
            j = i
            while j + 1 < len(s.funcs) and s.funcs[j + 1][0] == e:
                j += 1
                e = s.funcs[j][1]
            while i > 0 and s.funcs[i - 1][1] == b:
                i -= 1
                b = s.funcs[i][0]
            return b, e
        return None

    def in_text(s, rva, n=1):
        return s.text[0] <= rva and rva + n <= s.text[1]

    def i32(s, rva):
        return struct.unpack_from('<i', s.b, rva)[0]

    def decode(s, start, end):
        """[(rva, bytes, text)] for start..end, via GNU objdump on the raw image (cached)."""
        key = (start, end)
        if key not in s._decoded:
            out = subprocess.run(['objdump', '-D', '-b', 'binary', '-m', 'i386:x86-64', '-M', 'intel', '--insn-width=16',
                                  '--start-address=%d' % start, '--stop-address=%d' % end, s.path],
                                 capture_output=True, text=True, check=True).stdout
            insns = []
            for line in out.splitlines():
                m = re.match(r'\s*([0-9a-f]+):\t((?:[0-9a-f]{2} )+)\s*\t?(.*)$', line)
                if m:
                    insns.append((int(m.group(1), 16), bytes.fromhex(m.group(2).replace(' ', '')), m.group(3).strip()))
            s._decoded[key] = insns
        return s._decoded[key]

    def calls_to(s, targets):
        """{target: [rva]} for every call / jmp rel32 (e8 / e9) in .text whose target is in targets."""
        import numpy as np
        if s._calls is None:
            lo, hi = s.text
            a = np.frombuffer(s.b, dtype=np.uint8, count=hi - lo, offset=lo)
            pos = np.nonzero((a[:-5] == 0xe8) | (a[:-5] == 0xe9))[0]
            rel = (a[pos + 1].astype(np.int64) | (a[pos + 2].astype(np.int64) << 8) | (a[pos + 3].astype(np.int64) << 16)
                   | (a[pos + 4].astype(np.int64) << 24))
            rel = np.where(rel >= 1 << 31, rel - (1 << 32), rel)
            s._calls = (pos + lo, pos + lo + 5 + rel)
        pos, tgt = s._calls
        out = {}
        for t in targets:
            out[t] = [int(p) for p in pos[tgt == t]]
        return out

    def key_count(s, key):
        """How often the 4 bytes `key` occur in .text (any alignment)."""
        import numpy as np
        if s._keys is None:
            lo, hi = s.text
            a = np.frombuffer(s.b, dtype=np.uint8, count=hi - lo, offset=lo).astype(np.uint32)
            k = a[:-3] | (a[1:-2] << 8) | (a[2:-1] << 16) | (a[3:] << 24)
            k.sort()
            s._keys = k
        v = struct.unpack('<I', key)[0]
        return int(bisect_count(s._keys, v))


def bisect_count(arr, v):
    import numpy as np
    return np.searchsorted(arr, v, side='right') - np.searchsorted(arr, v, side='left')


# ---------------------------------------------------------------------------------------------
# masks and entry hooks

def masks_for(insn, lo, hi):
    """Offsets (within the instruction) to leave out of the compare."""
    rva, raw, text = insn
    end = rva + len(raw)
    out = set()
    k = 0
    while k < len(raw) - 1 and (raw[k] in (0x66, 0xf2, 0xf3, 0x2e, 0x3e, 0x26, 0x64, 0x65, 0x36) or 0x40 <= raw[k] <= 0x4f):
        k += 1
    # relative branches
    if raw[k] in (0xe8, 0xe9) and len(raw) - k == 5:
        t = end + struct.unpack('<i', raw[k + 1:k + 5])[0]
        if not (lo <= t < hi):
            out.update(range(k + 1, k + 5))
    elif raw[k] == 0x0f and len(raw) - k == 6 and 0x80 <= raw[k + 1] <= 0x8f:
        t = end + struct.unpack('<i', raw[k + 2:k + 6])[0]
        if not (lo <= t < hi):
            out.update(range(k + 2, k + 6))
    elif (raw[k] in (0xeb, 0xe3) or 0x70 <= raw[k] <= 0x7f) and len(raw) - k == 2:
        t = end + struct.unpack('<b', raw[k + 1:k + 2])[0]
        if not (lo <= t < hi):
            out.add(k + 1)
    # rip-relative operands
    m = re.search(r'#\s*0x([0-9a-f]+)', text)
    if 'rip' in text and m:
        disp = (int(m.group(1), 16) - end) & 0xffffffff
        d = struct.pack('<I', disp)
        p = raw.rfind(d)
        if p < 0:
            raise NoPattern("rip displacement not found in %x %s %s" % (rva, raw.hex(), text))
        out.update(range(p, p + 4))
    return out


def build(insns, lo, hi):
    """(bytes, mask) for a run of instructions; mask byte 1 = compare."""
    data, mask = bytearray(), bytearray()
    for ins in insns:
        ms = masks_for(ins, lo, hi)
        for i, c in enumerate(ins[1]):
            data.append(c)
            mask.append(0 if i in ms else 1)
    return bytes(data), bytes(mask)


def entry_spans(insns, i0):
    """Whole-instruction byte counts from insns[i0] covering 5, 6, 12 and 14 bytes (0: the function
    ends first). A jump hook of that size may stand there instead of the original bytes."""
    base = insns[i0][0]
    ends = [x[0] + len(x[1]) - base for x in insns[i0:]]
    return tuple(next((e for e in ends if e >= n), 0) for n in (5, 6, 12, 14))


def hook_form(b, s):
    """Length of the jump hook at b[s:] (5 jmp rel32, 6 jmp [rip+x], 12 mov rax + jmp rax,
    14 jmp [rip+0] + abs64), or 0."""
    if b[s] == 0xe9:
        return 5
    if b[s] == 0xff and b[s + 1] == 0x25:
        return 14 if b[s + 2:s + 6] == b'\0\0\0\0' else 6
    if b[s] == 0x48 and b[s + 1] == 0xb8 and b[s + 10] == 0xff and b[s + 11] == 0xe0:
        return 12
    return 0


def tolerated_prefix(b, s, spans):
    """Bytes at s replaced by a jump hook, as allowed by spans (entry5, 6, 12, 14), or 0."""
    if not spans or not any(spans):
        return 0
    f = hook_form(b, s)
    return {5: spans[0], 6: spans[1], 12: spans[2], 14: spans[3]}.get(f, 0)


def reference_detour(img, insns, i0):
    """The loader's own detour at a function entry in the reference: (bytes to leave out of the
    compare, where it jumps), or None. A jmp rel32 / jmp [rip+x] whose target or slot is outside
    the game's .text, with the NOP/int3 padding after it."""
    rva, raw, _ = insns[i0]
    if raw[0] == 0xe9 and len(raw) == 5:
        t = rva + 5 + struct.unpack('<i', raw[1:5])[0]
    elif raw[:2] == b'\xff\x25' and len(raw) == 6:
        t = rva + 6 + struct.unpack('<i', raw[2:6])[0]
    else:
        return None
    if img.in_text(t):
        return None
    n = len(raw)
    while img.b[rva + n] in (0x90, 0xcc) and n < 16:
        n += 1
    return n, t


# ---------------------------------------------------------------------------------------------
# matching (the same rules as game_patterns_match.hpp)

def variants(p):
    """[(data, mask)] the pattern accepts: its bytes and each alternative."""
    out = [(p['data'], p['mask'])]
    for alt in p.get('alts', []):
        out.append((alt, p['mask']))
    return out


def find_all(img, p, limit=3):
    """Every RVA in img's .text where the pattern p starts (up to limit)."""
    spans = p.get('entry')
    extra = set()
    if img.dirty:
        extra = {p['site'] + o + k for o, n in p.get('own_patch') or [] for k in range(n)}
    hits = set()
    for data, mask in variants(p):
        m2 = bytearray(mask)
        for i in extra:
            if i < len(m2):
                m2[i] = 0
        tol = max(spans) if spans and any(spans) else 0
        search_mask = bytes(0 if i < tol else c for i, c in enumerate(m2))
        # anchor on the longest run of compared bytes (outside a tolerated entry)
        best, cur, start = (0, 0), 0, 0
        for i, c in enumerate(search_mask + b'\0'):
            if c:
                if cur == 0:
                    start = i
                cur += 1
            else:
                if cur > best[1]:
                    best = (start, cur)
                cur = 0
        a, n = best
        if n == 0:
            continue
        anchor = data[a:a + n]
        lo, hi = img.text
        q = img.b.find(anchor, lo, hi)
        while q >= 0 and len(hits) < limit:
            s = q - a
            if s >= lo and s + len(data) <= hi and all(search_mask[i] == 0 or img.b[s + i] == data[i] for i in range(len(data))):
                skip = tolerated_prefix(img.b, s, spans)
                if all(m2[i] == 0 or img.b[s + i] == data[i] for i in range(skip, tol)):
                    if p['kind'] != 'callee' or callee_ok(img, p, s):
                        hits.add(s)
            q = img.b.find(anchor, q + 1, hi)
    return sorted(hits)[:limit]


def target_of(img, p, s):
    """The address the plugin wants (RVA in img), from where p starts."""
    if p['kind'] in ('func', 'hook', 'site'):
        return s + p['site']
    return s + p['end'] + img.i32(s + p['disp'])


def body_match(img, body, t):
    if not img.in_text(t, len(body['data'])):
        return False
    skip = tolerated_prefix(img.b, t, body.get('entry'))
    return all(body['mask'][i] == 0 or img.b[t + i] == body['data'][i] for i in range(skip, len(body['data'])))


def callee_ok(img, p, s):
    return body_match(img, p['body'], target_of(img, p, s))


# ---------------------------------------------------------------------------------------------
# pattern construction

def function_insns(img, rva, window):
    f = img.func_of(rva)
    if f is not None and not window:
        return f[0], f[1], img.decode(f[0], f[1])
    # leaf code (no unwind entry) or an explicit window: from rva up to a ret/jmp followed by
    # int3 padding, at most window bytes
    w = window or MAX_LEN
    insns = img.decode(rva, rva + w)
    for i, x in enumerate(insns):
        end = x[0] + len(x[1])
        if (x[2].startswith('ret') or x[2].startswith('jmp')) and img.b[end] == 0xcc:
            insns = insns[:i + 1]
            break
    return rva, insns[-1][0] + len(insns[-1][1]), insns


def make_pattern(img, checks, rva, kind, spec, unique_in_checks=True):
    """Smallest pattern for a func / hook / site / callee body at rva that covers spec['cover']
    bytes and is found exactly once in img (and, with unique_in_checks, in every check dump).
    Returns the pattern dict."""
    fb, fe, insns = function_insns(img, rva, spec.get('window'))
    # the instruction that holds rva (an old byte check may have started inside one)
    idx = [i for i, x in enumerate(insns) if x[0] <= rva < x[0] + len(x[1])]
    if not idx:
        raise NoPattern("%x: not inside the decoded code at %x-%x" % (rva, fb, fe))
    i0 = idx[0]
    if insns[i0][0] != rva and kind != 'site':
        raise NoPattern("%x: not on an instruction boundary of the code at %x" % (rva, fb))
    entry = None
    detour = None
    if kind in ('func', 'body'):
        entry = entry_spans(insns, i0)
        detour = reference_detour(img, insns, i0)
    elif kind == 'hook':
        if hook_form(img.b, rva) and reference_detour(img, insns, i0):
            raise NoPattern("%x: the reference has a jump hook at the entry of a function the plugin hooks" % rva)
    # a check that ran past the function's end (into padding or the next function) is cut there
    cover = min(spec.get('cover', 0), fe - rva)
    own = ranges(spec.get('own_patch'))
    ignore = ranges(spec.get('ignore'))
    alts = [bytes.fromhex(a) for a in spec.get('alternatives', [])]
    if alts:
        cover = max(cover, len(alts[0]))
    first, last = i0, i0
    if kind == 'site':
        first = max(0, i0 - 3)
    tol = max(entry) if entry else 0
    limit = max(MAX_LEN, cover + 64)
    while True:
        run = insns[first:last + 1]
        lo, hi = run[0][0], run[-1][0] + len(run[-1][1])
        data, mask = build(run, lo, hi)
        if detour:
            mask = bytes(0 if i < detour[0] else c for i, c in enumerate(mask))
        if ignore:
            gone = {rva - lo + o + k for o, n in ignore for k in range(n)}
            mask = bytes(0 if i in gone else c for i, c in enumerate(mask))
        p = dict(kind='callee-body' if kind == 'body' else kind, data=data, mask=mask, start=lo, site=rva - lo, entry=entry, own_patch=own)
        if alts:
            p['alts'] = make_alts(img, p, alts)
        enough = (len(data) >= MIN_LEN and sum(mask[tol:]) >= MIN_COMPARED and hi >= rva + cover)
        if kind == 'body':
            # a callee's own bytes: the whole function (it is checked where the call points, not searched)
            if last + 1 >= len(insns) or hi - lo >= MAX_LEN:
                return p
        elif enough:
            hits = find_all(img, p)
            if hits == [lo]:
                if not unique_in_checks:
                    return p
                counts = [len(find_all(c, p)) for c in checks]
                if all(n == 1 for n in counts):
                    return p
                if any(n == 0 for n in counts):
                    bad = [c.name for c, n in zip(checks, counts) if n == 0]
                    raise NoPattern("%x: not found in %s" % (rva, ", ".join(bad)))
        if hi - lo >= limit:
            raise NoPattern("%x: no unique pattern within %d bytes (hits %s)" % (rva, limit, [hex(h) for h in find_all(img, p)]))
        if last + 1 < len(insns):
            last += 1
        elif first > 0 and kind == 'site':
            first -= 1
        else:
            raise NoPattern("%x: the code at %x-%x is too small or not unique (hits %s)" % (rva, fb, fe, [hex(h) for h in find_all(img, p)]))


def make_alts(img, p, alts):
    """The pattern's bytes with each alternative at the site, other than the reference's own."""
    s = p['site']
    here = img.b[p['start'] + s:p['start'] + s + len(alts[0])]
    if here not in alts:
        raise NoPattern("the reference holds none of the alternatives at the site (%s)" % here.hex())
    if any(len(a) != len(alts[0]) for a in alts):
        raise NoPattern("alternatives must all have the same length")
    if s + len(alts[0]) > len(p['data']):
        return []  # the pattern must first grow over the alternatives
    if any(p['mask'][s + i] == 0 for i in range(len(alts[0]))):
        raise NoPattern("alternatives overlap a masked byte")
    out = []
    for a in alts:
        if a == here:
            continue
        d = bytearray(p['data'])
        d[s:s + len(a)] = a
        out.append(bytes(d))
    return out


def grow_hook(ref, checks, rva, p):
    """A hooked function's pattern, grown instruction by instruction from its entry toward
    HOOK_LEN while it stays found exactly once in the reference and in every check dump."""
    f = ref.func_of(rva)
    if f is None:
        return p
    insns = ref.decode(rva, min(f[1], rva + MAX_LEN))
    best = p
    for n in range(1, len(insns) + 1):
        run = insns[:n]
        lo, hi = run[0][0], run[-1][0] + len(run[-1][1])
        d, m = build(run, lo, hi)
        if len(d) <= len(best['data']):
            continue
        q = dict(p, data=d, mask=m)
        if find_all(ref, q) != [lo] or any(len(find_all(c, q)) != 1 for c in checks):
            break
        best = q
        if len(d) >= HOOK_LEN:
            break
    return best


def through_reference(ref, checks, name, target, cands, kind, spec):
    """data / stub / callee: the first referencing instruction (call or rip-relative operand)
    whose surrounding code gives a unique pattern in every dump. cands: [(insn rva, offset of
    the rel32/disp32 in the insn, insn length)]."""
    tried = []
    for at, dpo, ilen in cands:
        try:
            p = make_pattern(ref, checks, at, 'site', {'cover': ilen})
        except NoPattern as e:
            tried.append(str(e))
            continue
        p['kind'] = kind
        p['disp'] = p['site'] + dpo
        p['end'] = p['site'] + ilen
        if kind == 'callee':
            p['body'] = spec['_body']
        if target_of(ref, p, p['start']) != target:
            tried.append("%x: does not resolve to %x" % (at, target))
            continue
        # the pattern must be found exactly once in every dump and resolve to a valid target
        ok = True
        for c in [ref] + checks:
            hits = find_all(c, p)
            if len(hits) != 1:
                ok = False
                tried.append("%x: %d matches in %s" % (at, len(hits), c.name))
                break
            if kind == 'stub' and c.b[target_of(c, p, hits[0]):target_of(c, p, hits[0]) + 2] != b'\xff\x25':
                ok = False
                tried.append("%x: call target is not a jmp [slot] in %s" % (at, c.name))
                break
        if ok:
            p['via'] = at
            return p
    raise NoPattern("%s: none of %d references gives a unique pattern (%s)" % (name, len(cands), "; ".join(tried[:4])))


def through_parent(ref, s, done):
    """A callee reached through a call/jmp rel32 inside another table site's target (e.g. a thunk
    that is itself a callee): `through` names that site, `through_at` is the RVA of the
    instruction in the reference."""
    par = done.get(s['through'])
    if par is None:
        raise NoPattern("through = %r: that site must come earlier in the table (and have a pattern)" % s['through'])
    base = target_of(ref, par['p'], par['p']['start'])
    at = s.get('through_at')
    if at is None or not (base <= at < base + 64) or ref.b[at] not in (0xe8, 0xe9):
        raise NoPattern("through_at must be the RVA of a call/jmp rel32 at most 64 bytes into %s" % s['through'])
    body = make_pattern(ref, [], s['rva'], 'body', {'window': s.get('window'), 'ignore': s.get('ignore')})
    p = dict(kind='callee', data=b'', mask=b'', start=0, site=0, disp=at - base + 1, end=at - base + 5, body=body,
             parent=s['through'], entry=None, own_patch=[])
    if base + p['end'] + ref.i32(base + p['disp']) != s['rva'] or not body_match(ref, body, s['rva']):
        raise NoPattern("the instruction at %x does not lead to %x" % (at, s['rva']))
    p['via'] = at
    return p


def child_target(img, p, parent_target):
    """Where a through-parent callee is in img, given its parent's target there (or None)."""
    if parent_target is None:
        return None
    t = parent_target + p['end'] + img.i32(parent_target + p['disp'])
    return t if body_match(img, p['body'], t) else None


def data_refs(img, targets):
    """{target: [(insn_end_rva, disp_rva)]} - rip-relative references in .text (any imm size)."""
    import numpy as np
    lo, hi = img.text
    out = {t: [] for t in targets}
    for align in range(4):
        start = lo + align
        n = (hi - start) // 4
        v = np.frombuffer(img.b, dtype='<i4', count=n, offset=start).astype(np.int64)
        pos = start + 4 * np.arange(n, dtype=np.int64)
        base = pos + 4 + v
        for t in targets:
            for diff in (0, 1, 2, 4):
                for k in np.nonzero(base == t - diff)[0]:
                    p = int(pos[k])
                    out[t].append((p + 4 + diff, p))
    for t in out:
        out[t].sort(key=lambda x: x[1])
    return out


def instruction_at(img, dp):
    """The instruction that holds byte dp (from its function's decode), or None."""
    f = img.func_of(dp)
    if f is None:
        return None
    for x in img.decode(f[0], f[1]):
        if x[0] <= dp < x[0] + len(x[1]):
            return x
    return None


# ---------------------------------------------------------------------------------------------
# table input / header output

def load_table(path):
    with open(path, 'rb') as f:
        t = tomllib.load(f)
    plugin = t.get('plugin', {})
    ns = plugin.get('namespace')
    if not ns or not NAME_RE.match(ns):
        raise SystemExit("%s: [plugin] namespace = \"...\" (a C++ identifier) is required" % path)
    features = t.get('features', {})
    if len(features) > 64:
        raise SystemExit("%s: at most 64 features" % path)
    sites = t.get('site', [])
    names = set()
    for s in sites:
        for k in ('name', 'kind', 'rva'):
            if k not in s:
                raise SystemExit("%s: site %r has no %s" % (path, s.get('name', '?'), k))
        if not NAME_RE.match(s['name']) or s['name'] in names:
            raise SystemExit("%s: site name %r is not a unique C++ identifier" % (path, s['name']))
        names.add(s['name'])
        if s['kind'] not in KINDS:
            raise SystemExit("%s: site %s: kind must be one of %s" % (path, s['name'], ", ".join(KINDS)))
        for f in s.get('features', []):
            if f not in features:
                raise SystemExit("%s: site %s: feature %r is not in [features]" % (path, s['name'], f))
    return plugin, features, sites


def rarest_anchor(img, p):
    """Offset of the 4 compared bytes (outside a tolerated entry, the own patch and the
    alternatives) that occur least often in the reference's .text."""
    lo = max(p['entry']) if p.get('entry') else 0
    avoid = set()
    if p.get('alts'):
        for alt in p['alts']:
            avoid.update(i for i in range(len(alt)) if alt[i] != p['data'][i])
    for o, n in p.get('own_patch') or []:
        avoid.update(range(p['site'] + o, p['site'] + o + n))
    best = None
    for i in range(lo, len(p['data']) - 3):
        if all(p['mask'][i:i + 4]) and not any(j in avoid for j in range(i, i + 4)):
            n = img.key_count(p['data'][i:i + 4])
            if best is None or n < best[1]:
                best = (i, n)
                if n == 1:
                    break
    if best is None:
        raise NoPattern("no 4 compared bytes in a row to search by")
    return best


def ranges(v):
    """own_patch / ignore: N (bytes from the site), [offset, length] or a list of those."""
    if not v:
        return []
    if isinstance(v, int):
        return [(0, v)]
    if all(isinstance(x, int) for x in v):
        return [tuple(v)]
    return [tuple(x) for x in v]


def c_bytes(b):
    return ", ".join("0x%02x" % c for c in b)


def c_mask(m):
    return ", ".join(str(c) for c in m)


def write_header(out, plugin, features, results, ref, table_path, tool_rel):
    ns = plugin['namespace']
    fkeys = list(features)
    L = ["// Generated by game-patterns/make_patterns.py from %s - do not edit." % os.path.basename(table_path),
         "// Reference: game image %08x (%s). Each site is found by its own bytes: first at its known" % (ref.stamp, plugin.get('reference', ref.name)),
         "// place, else by one search of the game's code; exactly once, or the site is missing.",
         "// mask 0 = byte left out of the compare (call/jump distances leaving the pattern, rip-relative",
         "// data distances, the loader's own detour at a function entry).",
         "#pragma once", "", "#include \"%s\"" % tool_rel, "", "namespace %s {" % ns, "",
         "namespace gp = ::game_patterns;", ""]
    L.append("enum Feature : int {")
    for k in fkeys:
        L.append("\tFeature_%s," % k)
    L += ["\tFeatureCount", "};", "",
          "inline constexpr gp::FeatureInfo kFeatures[FeatureCount] = {"]
    for k in fkeys:
        L.append("\t{\"%s\", \"%s\"}," % (k, features[k].replace('"', '\\"')))
    L += ["};", ""]
    for r in results:
        n = r['name']
        p = r['p']
        if r.get('note'):
            L.append("// %s: %s" % (n, r['note']))
        if p['data']:
            L.append("inline constexpr uint8_t k%sBytes[] = {%s};" % (n, c_bytes(p['data'])))
            L.append("inline constexpr uint8_t k%sMask[]  = {%s};" % (n, c_mask(p['mask'])))
        for i, a in enumerate(p.get('alts', [])):
            L.append("inline constexpr uint8_t k%sAlt%d[]  = {%s};" % (n, i, c_bytes(a)))
        if p.get('alts'):
            L.append("inline constexpr const uint8_t* k%sAlts[] = {%s};" % (n, ", ".join("k%sAlt%d" % (n, i) for i in range(len(p['alts'])))))
        if p['kind'] == 'callee':
            L.append("inline constexpr uint8_t k%sBody[] = {%s};" % (n, c_bytes(p['body']['data'])))
            L.append("inline constexpr uint8_t k%sBodyMask[] = {%s};" % (n, c_mask(p['body']['mask'])))
    L += ["", "enum Id : int {"] + ["\t%s," % r['name'] for r in results] + ["\tCount", "};", "",
          "inline constexpr gp::Pattern kPatterns[Count] = {"]
    index = {r['name']: i for i, r in enumerate(results)}
    for r in results:
        n, p = r['name'], r['p']
        e = p.get('entry') or (0, 0, 0, 0)
        own = "k%sBytes, k%sMask" % (n, n) if p['data'] else "nullptr, nullptr"
        parent = index[p['parent']] if p.get('parent') else -1
        feats = 0
        for f in r['features']:
            feats |= 1 << fkeys.index(f)
        alts = ("k%sAlts" % n, len(p['alts'])) if p.get('alts') else ("nullptr", 0)
        if p['kind'] == 'callee':
            b = p['body']
            be = b.get('entry') or (0, 0, 0, 0)
            body = "k%sBody, k%sBodyMask, %d, {%d, %d, %d, %d}" % (n, n, len(b['data']), *be)
        else:
            body = "nullptr, nullptr, 0, {0, 0, 0, 0}"
        L.append("\t{\"%s\", gp::Kind::%s, 0x%x, 0x%x, %d, %d, %d, %d, %d, {%d, %d, %d, %d}, %s, %s, %d, %s, 0x%xull, %d}," % (
            n, CPP_KIND[p['kind']], p['start'], r['rva'], len(p['data']), p['site'], p.get('disp', -1), p.get('end', -1),
            r['anchor'], *e, own, alts[0], alts[1], body, feats, parent))
    L += ["};", "",
          "// Sites the plugin patches itself (own_patch in the table): for tests and tools.",
          "inline constexpr bool kOwnPatch[Count] = {%s};" % ", ".join("true" if r['p'].get('own_patch') else "false" for r in results),
          "", "} // namespace %s" % ns, ""]
    with open(out, 'w', newline='\n') as f:
        f.write("\n".join(L))


# ---------------------------------------------------------------------------------------------

def main():
    ap = argparse.ArgumentParser(description="Make a plugin's game pattern table from its patterns.toml and game dumps.")
    ap.add_argument('--table', required=True, help="the plugin's patterns.toml")
    ap.add_argument('--out', help="the C++ header to write; without it the dumps are only checked")
    ap.add_argument('--include', default='game_patterns_match.hpp', help="how the header includes the matcher")
    ap.add_argument('--dirty', action='append', default=[], help="a check dump taken with the plugin running (own_patch bytes masked)")
    ap.add_argument('--only', action='append', default=[], help="only these sites (for trying one out; nothing is written)")
    ap.add_argument('dumps', nargs='+', help="reference dump, then check dumps")
    a = ap.parse_args()

    plugin, features, sites = load_table(a.table)
    if a.only:
        sites = [s for s in sites if s['name'] in a.only]
    ref = Image(a.dumps[0])
    checks = [Image(p) for p in a.dumps[1:]] + [Image(p, dirty=True) for p in a.dirty]
    print("reference %s stamp %08x .text %x-%x, %d functions" % (ref.name, ref.stamp, ref.text[0], ref.text[1], len(ref.funcs)))
    for c in checks:
        print("check     %s stamp %08x%s" % (c.name, c.stamp, " (dirty: own patches masked)" if c.dirty else ""))
    datas = [s['rva'] for s in sites if s['kind'] == 'data' and 'via' not in s]
    refs = data_refs(ref, datas) if datas else {}
    calls = ref.calls_to([s['rva'] for s in sites if s['kind'] in ('stub', 'callee') and 'via' not in s])
    results, failed = [], []
    for s in sites:
        name, rva, kind = s['name'], s['rva'], s['kind']
        try:
            if kind in ('func', 'hook', 'site'):
                p = make_pattern(ref, checks, rva, kind, s)
                if kind == 'hook':
                    p = grow_hook(ref, checks, rva, p)
            elif kind == 'callee' and 'through' in s:
                p = through_parent(ref, s, {r['name']: r for r in results})
            elif kind in ('stub', 'callee'):
                if kind == 'callee':
                    s['_body'] = make_pattern(ref, checks, rva, 'body', {'window': s.get('window'), 'ignore': s.get('ignore')})
                    if not body_match(ref, s['_body'], rva):
                        raise NoPattern("%x: the function's own bytes do not match at the known place" % rva)
                cands = [(s['via'], 1, 5)] if 'via' in s else [(c, 1, 5) for c in calls[rva]]
                if not cands:
                    raise NoPattern("no game call or jump (e8 / e9 rel32) to %x" % rva)
                p = through_reference(ref, checks, name, rva, cands, kind, s)
            else:  # data
                cands = []
                if 'via' in s:
                    ins = [x for x in function_insns(ref, s['via'], 32)[2] if x[0] == s['via']]
                    if ins:
                        iend = ins[0][0] + len(ins[0][1])
                        for q in range(ins[0][0], iend - 3):
                            if iend + ref.i32(q) == rva:
                                cands.append((ins[0][0], q - ins[0][0], len(ins[0][1])))
                else:
                    for end, dp in refs[rva]:
                        ins = instruction_at(ref, dp)
                        if ins is not None and ins[0] + len(ins[1]) == end:
                            cands.append((ins[0], dp - ins[0], len(ins[1])))
                if not cands:
                    raise NoPattern("no rip-relative reference to %x inside a function" % rva)
                p = through_reference(ref, checks, name, rva, cands, kind, s)
            anc, n = rarest_anchor(ref, p) if not p.get('parent') else (-1, 0)
            results.append(dict(name=name, rva=rva, features=s.get('features', []), note=s.get('note'), p=p, anchor=anc))
            print("  %-34s %-6s %8x  %3d bytes (%3d compared) at %x, key +%d (%dx)%s" % (
                name, kind, rva, len(p['data']), sum(p['mask']), p['start'], anc, n,
                " via %x" % p['via'] if p.get('via') else ""))
        except NoPattern as e:
            failed.append((name, kind, rva, str(e)))
            print("  NOPAT %-28s %-6s %8x  %s" % (name, kind, rva, e))
    print("reference: %d patterns, %d without one" % (len(results), len(failed)))

    bad = 0
    for img in checks:
        print("check %s stamp %08x%s" % (img.name, img.stamp, " (dirty)" if img.dirty else ""))
        got_at = {}
        for r in results:
            p = r['p']
            if p.get('parent'):
                t = child_target(img, p, got_at.get(p['parent']))
                if t is None:
                    print("  FAIL %-34s not found through %s" % (r['name'], p['parent']))
                    bad += 1
                    continue
                got_at[r['name']] = t
                print("  ok   %-34s -> %x (through %s)" % (r['name'], t, p['parent']))
                continue
            hits = find_all(img, p)
            if len(hits) != 1:
                print("  FAIL %-34s %d matches %s" % (r['name'], len(hits), [hex(h) for h in hits]))
                bad += 1
                continue
            s0 = hits[0]
            got = target_of(img, p, s0)
            got_at[r['name']] = got
            note = "" if s0 == p['start'] else " (moved from %x)" % p['start']
            if p.get('entry') and tolerated_prefix(img.b, s0, p['entry']):
                note += " (jump hook at the entry)"
            if img.dirty and any(img.b[s0 + p['site'] + o:s0 + p['site'] + o + n] != p['data'][p['site'] + o:p['site'] + o + n] for o, n in p.get('own_patch') or []):
                note += " (own patch present, masked)"
            print("  ok   %-34s -> %x%s" % (r['name'], got, note))
    if failed or bad:
        sys.exit("%d sites without a pattern, %d check failures - nothing written" % (len(failed), bad))
    if a.only or not a.out:
        print("all %d patterns found exactly once in every dump (nothing written)" % len(results))
        return
    write_header(a.out, plugin, features, results, ref, a.table, a.include)
    print("wrote %s (%d patterns, %d features)" % (a.out, len(results), len(features)))


if __name__ == '__main__':
    main()
