# game-patterns

A shared way for D2RLoader plugins to find the game code they use **by its own bytes**, so they
keep working on game and loader builds other than the one they were written against, and switch
off only the feature whose code really changed. It has no runtime dependency: each plugin vendors
these files, keeps its own table, and builds alone.

| File | What |
|---|---|
| `make_patterns.py` | The generator: a plugin's `patterns.toml` and game dumps in, a C++ header out. |
| `game_patterns_match.hpp` | The header-only matcher (C++17; MSVC, clang-cl, clang/gcc mingw, and native for tests). |
| `test_dumps.cpp` | Checks a generated table against dumps with the real matcher. |

First user: MapSense Fork (stage 5). Horror Night and Exalted can move to it at their next release;
the method is the one they use today.

## Method

- **One entry per thing the plugin uses.** That covers game functions, sites inside functions,
  globals, loader stubs, and small functions. Each entry has a name, a kind, a known RVA in the
  reference image, and the features it gates.
- **A pattern is the site's own instructions,** decoded with GNU objdump.
  - **Masked** (left out of the compare):
    - the distance of a call or jump that leaves the pattern;
    - every rip-relative data distance;
    - at a function entry, the loader's own detour, if the reference has one.
  - **Literal:** everything else, struct offsets and image-relative displacements included. A
    changed layout therefore makes the pattern fail instead of matching wrongly.
  - **Size:** the pattern starts at the site and covers at least `cover` bytes (the byte check it
    replaces). It grows, whole instructions inside the site's function, until it is found
    exactly once in every dump given.
- **At load, the matcher checks each pattern at its known place first.** That costs nothing when
  nothing moved.
  - The ones that don't match there are searched for in the game's `.text`, in one pass. Each
    pattern has a 4-byte key (the rarest in the reference); the full compare runs only where a key
    matches.
  - Found exactly once: used. Found zero times or more than once: missing. The plugin switches off
    the features that need it and logs one line naming the site.
  - There are no build-stamp gates, no writes, no exceptions and no asserts.
- **The generator fails when any pattern is not found exactly once** in the reference and in
  every check dump. It writes nothing in that case and lists every failure.

### Kinds

| kind | for | found by | accepts at the entry |
|---|---|---|---|
| `func` | a function the plugin only calls | its own bytes from the entry | a jump hook: `jmp rel32`, `jmp [rip+x]`, `jmp [rip+0]`+abs64, `mov rax,abs`+`jmp rax` (whole instructions it covers). On Windows the jump must lead to executable code. |
| `hook` | a function the plugin hooks | its own bytes, grown into the body | nothing: the original bytes only |
| `site` | an instruction inside a function | the instructions around it | - |
| `data` | a game global | a unique instruction that references it (rip-relative) | - |
| `stub` | a D2RLoader stub (`jmp [slot]`) | a unique game call to it | - |
| `callee` | a function too small or duplicated to be unique | a unique game call or tail jump (`e8`/`e9`) to it; its own bytes must then match at the target | as `func` |

A `callee` may also be reached **through another entry**: `through = "Thunk"`, `through_at = <rva
of a call/jmp inside Thunk>`. Use this when the game only reaches it via a small thunk that is
itself a callee.

## patterns.toml

```toml
[plugin]
namespace = "mapsense_patterns"           # C++ namespace of the generated header
reference = "D2R 3.4.95041, D2RLoader 1.3.1"

[features]                                # key = title (logged); at most 64
reveal = "Reveal Map engine"

[[site]]
name = "InitLevel"                        # C++ identifier, unique
kind = "hook"
rva = 0x3271c0                            # known RVA in the reference dump
features = ["reveal"]
cover = 32                                # optional: bytes from the site the pattern must include
own_patch = 5                             # optional: bytes the plugin writes here (N, or [offset, len])
```

Other optional fields:

| field | meaning |
|---|---|
| `alternatives = ["hex", ...]` | The bytes at the site may be any one of these, e.g. vanilla or another plugin's known fix. The reference must hold one of them. |
| `ignore = [offset, len]` | Bytes always left out (N, `[offset, len]` or a list of those), e.g. where another plugin may write a relay jump that the plugin's own code checks. |
| `window = N` | For leaf code without unwind data: decode N bytes from the site. |
| `via = 0x...` | `data`/`stub`/`callee`: use this referencing instruction instead of the first one that gives a unique pattern. |
| `through`, `through_at` | See `callee` above. |
| `note = "..."` | Free text, copied into the header as a comment. |

## Generated header

The header holds, in the table's namespace:

- `enum Id` (one per site) and `Count`;
- `kPatterns[Count]`;
- `enum Feature`, `FeatureCount` and `kFeatures[]` (key, title);
- `kOwnPatch[Count]`.

`Pattern::features` is a bit mask over `Feature`.

```cpp
#include "game_patterns.h"   // includes game_patterns_match.hpp
namespace gp = game_patterns;
gp::Result found[mapsense_patterns::Count];
const gp::Image img = gp::FromModule(exeBase);   // Windows; gp::FromBuffer for a dump
const gp::Summary sum = gp::Resolve(mapsense_patterns::kPatterns, mapsense_patterns::Count, img, found);
// found[i].how: Known / Moved / Missing / Ambiguous; found[i].address; found[i].hooked
const uint64_t off = gp::MissingFeatures(mapsense_patterns::kPatterns, mapsense_patterns::Count, found);
```

The plugin owns the logging and the decision per feature. For an example, see MapSense's
`src/game_sites.cpp`.

## Dumps

A dump is a memory-layout image of the running game: file offset == RVA. To make one, use
`Claude Help/tools/dump_image_linux.py` (see its header), with the game running under the
loader. The **first** dump given is the **reference**: the table's known RVAs are in it.

Dumps should be taken with **only the loader**, no plugins. Otherwise plugins' hooks are in the
bytes:

- Another plugin's hook at a `func` entry is tolerated.
- Elsewhere it is not.
- The plugin's own patches are not tolerated either, except when the dump is passed with
  `--dirty`. Then each entry's `own_patch` bytes are masked, in that dump only, and the
  generator says so per site.

## Use

```sh
# generate (checks every dump; writes nothing unless all pass)
python3 -I make_patterns.py --table patterns.toml --out game_patterns.h \
    D2RLoader_<ref>_dump.exe D2RLoader_<other>_dump.exe [--dirty <dump with the plugin running>]

# try a few entries only (nothing written)
python3 -I make_patterns.py --table patterns.toml --only Name1 --only Name2 <dumps...>

# test the generated table with the real matcher: known place, code moved (+0x40), each site
# changed alone (only its features off), foreign jump hooks at function entries
c++ -std=c++17 -O2 -I. -I<plugin patterns dir> -DPATTERNS_HEADER='"game_patterns.h"' \
    -DPATTERNS_NS=mapsense_patterns test_dumps.cpp -o test_dumps
./test_dumps D2RLoader_<ref>_dump.exe D2RLoader_<other>_dump.exe
```

This needs Python 3.11 or newer (tomllib), numpy, and GNU objdump (binutils).

### Adding a site

1. Find its RVA in the reference dump.
2. Add a `[[site]]` with the right kind and the features it gates.
3. Give it a `cover` if it replaces an existing byte check.
4. Run the generator.
   - **"too small or not unique"** on a function: make it a `callee`.
   - **"not found in <dump>"**: the code differs in that build. Either it really changed, or a
     plugin's patch is in that dump.
5. Use the new `Id` in the plugin, and gate the feature on it.

### Checking a new game or loader build

1. Make a loader-only dump of it.
2. Run the generator **without** `--out`, with the reference first and the new dump as a check
   dump. Every site prints `ok -> rva` (and `moved from` if it moved), or `FAIL`.
3. Run `test_dumps` on the new dump. Its "known place" line counts the sites found at the
   reference RVAs. Its other checks show the table still works when the code moves.

A site that fails needs a look: did the game change that code, or is the pattern too tight? If
the code is the same and only moved, nothing needs to change: the plugin finds it at load. To
start a new reference, generate with the new dump first.
