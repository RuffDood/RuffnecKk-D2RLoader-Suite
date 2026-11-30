// game-patterns matcher (header only, C++17, no other dependency; MSVC, clang-cl, clang/gcc mingw).
//
// Finds the game functions, code sites, globals, loader stubs and small functions a plugin uses
// by their own bytes, with the table make_patterns.py generates from the plugin's patterns.toml.
//
// Each pattern is first compared at its known place (no cost when nothing moved). The ones that
// don't match there are searched for in the game's code, all in one pass: a 4-byte key from each
// pattern (the rarest in the reference) in a small hash table, then the full compare where a key
// matches. A pattern found zero times, or more than once, is missing: the plugin leaves the
// feature that needs it off and logs its name. Nothing is written anywhere; nothing outside the
// image's .text is read, except a function-entry hook's jump slot (checked readable first).
//
// Masked bytes (mask 0) are left out of the compare: call/jump distances that leave the pattern,
// rip-relative data distances, the loader's own detour at a function entry in the reference.
// Everything else, struct offsets included, must be equal, so a changed layout makes the
// pattern missing instead of matching wrongly.
//
// Source: Claude Help/tools/game-patterns (README.md there). Plugins vendor this file unchanged.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace game_patterns {

inline constexpr int kMatcherVersion = 1;

enum class Kind : uint8_t {
	Function, // only called: a jump hook at the entry is accepted (another plugin's or the loader's)
	Hook,     // hooked by the plugin: the entry must be the original bytes
	Site,     // an instruction inside a function
	Data,     // a global, through an instruction that references it (rip-relative)
	Stub,     // a loader stub (jmp [slot]), through a game call to it
	Callee,   // a small or duplicated function, through a unique game call/jump to it (or
	          // through a call/jump inside another site of the table: `parent`)
};

// Whole-instruction byte counts from a function's entry that a jump hook of each form may
// replace (0: not accepted - the function is shorter, or the kind does not allow hooks).
struct EntrySpans {
	uint8_t jmpRel5;   // e9 rel32
	uint8_t jmpSlot6;  // ff 25 disp32 (disp32 != 0)
	uint8_t movJmp12;  // 48 b8 imm64, ff e0
	uint8_t jmpAbs14;  // ff 25 00000000, abs64
};

struct Pattern {
	const char*           name;
	Kind                  kind;
	uint32_t              knownRva; // where the pattern starts in the reference image
	uint32_t              target;   // the RVA the plugin wants, in the reference image
	uint16_t              size;
	int16_t               site;     // Function/Hook/Site: offset of the wanted address in the pattern
	int16_t               disp;     // Data/Stub/Callee: offset of the rel32/disp32 that points at it
	int16_t               end;      // Data/Stub/Callee: offset of the end of that instruction
	int16_t               anchor;   // offset of the 4 compared bytes the search keys on
	EntrySpans            entry;    // Function
	const uint8_t*        bytes;
	const uint8_t*        mask;     // 1 = compare
	const uint8_t* const* alts;     // other accepted byte strings (same size and mask), or nullptr
	uint8_t               altCount;
	const uint8_t*        body;     // Callee: the function's own bytes at the target (need not be unique)
	const uint8_t*        bodyMask;
	uint16_t              bodySize;
	EntrySpans            bodyEntry;
	uint64_t              features; // bit n = feature n of the plugin's table
	int16_t               parent;   // Callee found through another site: its index (earlier in the
	                                // table); disp/end are then offsets from that site's address
	                                // (size 0, no bytes of its own). -1 = none.
};

struct FeatureInfo {
	const char* key;
	const char* title;
};

enum class How : uint8_t { Missing, Known, Moved, Ambiguous };

struct Result {
	uintptr_t address = 0; // what the plugin uses (absolute); 0 unless Known or Moved
	How       how     = How::Missing;
	bool      hooked  = false; // a jump hook stands at the function's entry
};

inline bool Found(const Result& r) { return r.how == How::Known || r.how == How::Moved; }

inline const char* HowText(How how) {
	switch (how) {
	case How::Known: return "found at its known place";
	case How::Moved: return "found moved";
	case How::Ambiguous: return "found more than once";
	default: return "not found";
	}
}

// The game's image as the matcher sees it. `region` gives the memory region that holds `at`:
// its end and whether it can be read. `executable` says whether a jump hook's destination is
// executable code (nullptr: not checked). FromModule / FromBuffer fill this in.
struct Image {
	uintptr_t base      = 0;
	uintptr_t textBegin = 0, textEnd = 0;
	bool (*region)(uintptr_t at, uintptr_t* end, void* user) = nullptr; // true = readable
	bool (*executable)(uintptr_t at, void* user)             = nullptr;
	void* user = nullptr;
};

struct Summary {
	int known = 0, moved = 0, missing = 0, ambiguous = 0;
	bool searched = false; // a search of the game's code ran
};

namespace detail {

inline uint32_t Load32(const uint8_t* p) {
	uint32_t v;
	memcpy(&v, p, 4);
	return v;
}
inline uint64_t Load64(const uint8_t* p) {
	uint64_t v;
	memcpy(&v, p, 8);
	return v;
}

// Is [at, at + size) readable, possibly across regions?
inline bool Readable(const Image& img, uintptr_t at, size_t size) {
	if (img.region == nullptr) {
		return false;
	}
	const uintptr_t stop = at + size;
	if (stop < at) {
		return false;
	}
	while (at < stop) {
		uintptr_t end = 0;
		if (!img.region(at, &end, img.user) || end <= at) {
			return false;
		}
		at = end;
	}
	return true;
}

// Bytes at s that a jump hook replaced, as allowed by spans; 0 = no (accepted) hook there.
// s must be readable for `size` bytes; spans never exceed the pattern's size.
inline int HookedPrefix(const Image& img, const uint8_t* s, size_t size, const EntrySpans& spans) {
	uintptr_t dest = 0;
	int       skip = 0;
	if (spans.jmpRel5 != 0 && size >= 5 && s[0] == 0xe9) {
		dest = reinterpret_cast<uintptr_t>(s) + 5 + static_cast<intptr_t>(static_cast<int32_t>(Load32(s + 1)));
		skip = spans.jmpRel5;
	} else if (size >= 6 && s[0] == 0xff && s[1] == 0x25) {
		const int32_t disp = static_cast<int32_t>(Load32(s + 2));
		if (disp == 0 && spans.jmpAbs14 != 0 && size >= 14) {
			dest = static_cast<uintptr_t>(Load64(s + 6));
			skip = spans.jmpAbs14;
		} else if (disp != 0 && spans.jmpSlot6 != 0) {
			const uintptr_t slot = reinterpret_cast<uintptr_t>(s) + 6 + static_cast<intptr_t>(disp);
			if (!Readable(img, slot, 8)) {
				return 0;
			}
			dest = static_cast<uintptr_t>(Load64(reinterpret_cast<const uint8_t*>(slot)));
			skip = spans.jmpSlot6;
		}
	} else if (spans.movJmp12 != 0 && size >= 12 && s[0] == 0x48 && s[1] == 0xb8 && s[10] == 0xff && s[11] == 0xe0) {
		dest = static_cast<uintptr_t>(Load64(s + 2));
		skip = spans.movJmp12;
	}
	if (skip != 0 && img.executable != nullptr && !img.executable(dest, img.user)) {
		return 0;
	}
	return skip;
}

inline bool Compare(const uint8_t* s, const uint8_t* bytes, const uint8_t* mask, int from, int size) {
	for (int i = from; i < size; ++i) {
		if (mask[i] != 0 && s[i] != bytes[i]) {
			return false;
		}
	}
	return true;
}

// A callee's own bytes at t.
inline bool BodyAt(const Image& img, uintptr_t t, const Pattern& p) {
	if (p.body == nullptr || t < img.textBegin || t + p.bodySize > img.textEnd || !Readable(img, t, p.bodySize)) {
		return false;
	}
	const auto* s    = reinterpret_cast<const uint8_t*>(t);
	const int   skip = HookedPrefix(img, s, p.bodySize, p.bodyEntry);
	return Compare(s, p.body, p.bodyMask, skip, p.bodySize);
}

// The address the plugin wants, from where the pattern starts (start is readable for p.size).
inline bool AddressOf(const Image& img, uintptr_t start, const Pattern& p, uintptr_t* out) {
	if (p.kind == Kind::Function || p.kind == Kind::Hook || p.kind == Kind::Site) {
		*out = start + static_cast<uintptr_t>(p.site);
		return true;
	}
	if (p.disp < 0 || p.end < 0 || p.disp + 4 > p.size) {
		return false;
	}
	const int32_t   rel    = static_cast<int32_t>(Load32(reinterpret_cast<const uint8_t*>(start + static_cast<uintptr_t>(p.disp))));
	const uintptr_t target = start + static_cast<uintptr_t>(p.end) + static_cast<intptr_t>(rel);
	if (p.kind == Kind::Stub) {
		if (!Readable(img, target, 6)) {
			return false;
		}
		const auto* t = reinterpret_cast<const uint8_t*>(target);
		if (t[0] != 0xff || t[1] != 0x25) {
			return false;
		}
	} else if (p.kind == Kind::Callee && !BodyAt(img, target, p)) {
		return false;
	}
	*out = target;
	return true;
}

// The pattern (any of its byte strings) at start, which must be in .text and readable for p.size.
inline bool MatchAt(const Image& img, uintptr_t start, const Pattern& p, bool* hooked, uintptr_t* address) {
	const auto* s    = reinterpret_cast<const uint8_t*>(start);
	const int   skip = p.kind == Kind::Function ? HookedPrefix(img, s, p.size, p.entry) : 0;
	bool        any  = Compare(s, p.bytes, p.mask, skip, p.size);
	for (int a = 0; !any && a < p.altCount; ++a) {
		any = Compare(s, p.alts[a], p.mask, skip, p.size);
	}
	if (!any || !AddressOf(img, start, p, address)) {
		return false;
	}
	*hooked = skip != 0;
	return true;
}

} // namespace detail

// Finds every pattern in img; out[i] is the result for patterns[i]. Never throws or writes.
inline Summary Resolve(const Pattern* patterns, int count, const Image& img, Result* out) {
	Summary sum;
	if (count <= 0) {
		return sum;
	}
	constexpr int kMaxPending = 1024;
	int           pending[kMaxPending];
	int           pendingCount = 0;
	for (int id = 0; id < count; ++id) {
		const Pattern&  p       = patterns[id];
		const uintptr_t start   = img.base + p.knownRva;
		bool            hooked  = false;
		uintptr_t       address = 0;
		out[id]                 = Result {};
		if (p.parent >= 0) {
			continue; // after its parent, below
		}
		if (img.textBegin != 0 && start >= img.textBegin && start + p.size <= img.textEnd && detail::Readable(img, start, p.size)
			&& detail::MatchAt(img, start, p, &hooked, &address)) {
			out[id] = { address, How::Known, hooked };
			++sum.known;
		} else if (pendingCount < kMaxPending) {
			pending[pendingCount++] = id;
		}
	}
	if (pendingCount > 0 && img.textBegin != 0 && img.region != nullptr) {
		sum.searched = true;
		struct Want {
			int       id;
			uint32_t  key;
			int       found;
			uintptr_t address;
			bool      hooked;
		};
		Want                     want[kMaxPending]; // about 32 KiB of stack, once at start-up
		int                      next[kMaxPending];
		int                      wants  = 0;
		constexpr int            kSlots = 1024; // keys hashed into this many slots (-1 = empty), chained by index
		int                      slot[kSlots];
		for (int& s : slot) {
			s = -1;
		}
		for (int k = 0; k < pendingCount; ++k) {
			const Pattern& p = patterns[pending[k]];
			if (p.anchor < 0 || p.anchor + 4 > p.size) {
				continue; // not searchable: stays missing
			}
			Want& w = want[wants];
			w       = { pending[k], detail::Load32(p.bytes + p.anchor), 0, 0, false };
			const int h = static_cast<int>((w.key * 2654435761u) >> 22) & (kSlots - 1);
			next[wants] = slot[h];
			slot[h]     = wants;
			++wants;
		}
		uintptr_t at = img.textBegin;
		while (at < img.textEnd && wants > 0) {
			uintptr_t regionEnd = 0;
			const bool readable = img.region(at, &regionEnd, img.user);
			if (regionEnd <= at) {
				break;
			}
			// Merge the readable regions that follow (.text split by protection), so a key or a
			// pattern that crosses a region boundary is still found.
			while (readable && regionEnd < img.textEnd) {
				uintptr_t nextEnd = 0;
				if (!img.region(regionEnd, &nextEnd, img.user) || nextEnd <= regionEnd) {
					break;
				}
				regionEnd = nextEnd;
			}
			if (regionEnd > img.textEnd) {
				regionEnd = img.textEnd;
			}
			if (readable && regionEnd - at >= 4) {
				const auto*  region = reinterpret_cast<const uint8_t*>(at);
				const size_t n      = regionEnd - at - 3;
				for (size_t i = 0; i < n; ++i) {
					const uint32_t key = detail::Load32(region + i);
					for (int w = slot[static_cast<int>((key * 2654435761u) >> 22) & (kSlots - 1)]; w >= 0; w = next[w]) {
						if (want[w].key != key || want[w].found > 1) {
							continue;
						}
						const Pattern& p = patterns[want[w].id];
						if (at + i < static_cast<uintptr_t>(p.anchor)) {
							continue;
						}
						const uintptr_t start = at + i - static_cast<uintptr_t>(p.anchor);
						if (start < img.textBegin || start + p.size > img.textEnd) {
							continue;
						}
						const bool inRegion = start >= at && start + p.size <= regionEnd;
						bool       hooked   = false;
						uintptr_t  address  = 0;
						if ((!inRegion && !detail::Readable(img, start, p.size)) || !detail::MatchAt(img, start, p, &hooked, &address)) {
							continue;
						}
						if (++want[w].found == 1) {
							want[w].address = address;
							want[w].hooked  = hooked;
						}
					}
				}
			}
			at = regionEnd;
		}
		for (int w = 0; w < wants; ++w) {
			if (want[w].found == 1) {
				out[want[w].id] = { want[w].address, How::Moved, want[w].hooked };
				++sum.moved;
			} else if (want[w].found > 1) {
				out[want[w].id].how = How::Ambiguous;
				++sum.ambiguous;
			}
		}
	}
	// Callees found through another site (a parent always comes earlier in the table).
	for (int id = 0; id < count; ++id) {
		const Pattern& p = patterns[id];
		if (p.parent < 0 || p.parent >= id || !Found(out[p.parent]) || p.disp < 0) {
			continue;
		}
		const uintptr_t from = out[p.parent].address;
		if (!detail::Readable(img, from + static_cast<uintptr_t>(p.disp), 4)) {
			continue;
		}
		const int32_t   rel    = static_cast<int32_t>(detail::Load32(reinterpret_cast<const uint8_t*>(from + static_cast<uintptr_t>(p.disp))));
		const uintptr_t target = from + static_cast<uintptr_t>(p.end) + static_cast<intptr_t>(rel);
		if (!detail::BodyAt(img, target, p)) {
			continue;
		}
		const bool known = out[p.parent].how == How::Known && target == img.base + p.target;
		out[id]          = { target, known ? How::Known : How::Moved, false };
		++(known ? sum.known : sum.moved);
	}
	sum.missing = count - sum.known - sum.moved - sum.ambiguous;
	return sum;
}

// Bit n set = feature n has a site that was not found (or found more than once).
inline uint64_t MissingFeatures(const Pattern* patterns, int count, const Result* results) {
	uint64_t off = 0;
	for (int i = 0; i < count; ++i) {
		if (!Found(results[i])) {
			off |= patterns[i].features;
		}
	}
	return off;
}

// ---------------------------------------------------------------------------------------------
// Image sources

namespace detail {

inline bool TextOf(const uint8_t* base, size_t limit, uintptr_t* begin, uintptr_t* end) {
	if (limit < 0x40 || base[0] != 'M' || base[1] != 'Z') {
		return false;
	}
	const uint32_t pe = Load32(base + 0x3c);
	if (pe + 24 + 240 > limit || memcmp(base + pe, "PE\0\0", 4) != 0) {
		return false;
	}
	uint16_t sections, optSize;
	memcpy(&sections, base + pe + 6, 2);
	memcpy(&optSize, base + pe + 20, 2);
	const size_t first = pe + 24 + optSize;
	for (unsigned i = 0; i < sections; ++i) {
		const size_t o = first + 40u * i;
		if (o + 40 > limit) {
			return false;
		}
		if (memcmp(base + o, ".text\0\0\0", 8) == 0) {
			const uint32_t vsize = Load32(base + o + 8), va = Load32(base + o + 12);
			*begin = reinterpret_cast<uintptr_t>(base) + va;
			*end   = reinterpret_cast<uintptr_t>(base) + va + vsize;
			return true;
		}
	}
	return false;
}

struct BufferInfo {
	uintptr_t begin, end;
};

inline bool BufferRegion(uintptr_t at, uintptr_t* end, void* user) {
	const auto* b = static_cast<const BufferInfo*>(user);
	if (at < b->begin || at >= b->end) {
		*end = at + 1 > at ? at + 1 : at; // a one-byte unreadable step
		return false;
	}
	*end = b->end;
	return true;
}

} // namespace detail

// A memory-layout dump (file offset == RVA) loaded into memory: for tests and tools. `info` must
// outlive the Image. Hook destinations are not checked (a dump does not know what is executable).
inline Image FromBuffer(const void* data, size_t size, detail::BufferInfo* info) {
	Image img;
	const auto* b = static_cast<const uint8_t*>(data);
	img.base      = reinterpret_cast<uintptr_t>(b);
	info->begin   = img.base;
	info->end     = img.base + size;
	if (!detail::TextOf(b, size, &img.textBegin, &img.textEnd) || img.textEnd > info->end) {
		img.textBegin = img.textEnd = 0;
	}
	img.region = detail::BufferRegion;
	img.user   = info;
	return img;
}

#if defined(_WIN32)
namespace detail {

inline bool ModuleRegion(uintptr_t at, uintptr_t* end, void*) {
	MEMORY_BASIC_INFORMATION info {};
	if (VirtualQuery(reinterpret_cast<const void*>(at), &info, sizeof(info)) == 0) {
		*end = 0;
		return false;
	}
	*end = reinterpret_cast<uintptr_t>(info.BaseAddress) + info.RegionSize;
	return info.State == MEM_COMMIT && (info.Protect & (PAGE_NOACCESS | PAGE_GUARD)) == 0;
}

inline bool ModuleExecutable(uintptr_t at, void*) {
	MEMORY_BASIC_INFORMATION info {};
	if (at == 0 || VirtualQuery(reinterpret_cast<const void*>(at), &info, sizeof(info)) == 0 || info.State != MEM_COMMIT) {
		return false;
	}
	const DWORD p = info.Protect & 0xff;
	return p == PAGE_EXECUTE || p == PAGE_EXECUTE_READ || p == PAGE_EXECUTE_READWRITE || p == PAGE_EXECUTE_WRITECOPY;
}

} // namespace detail

// The loaded game module at base (the process's main image).
inline Image FromModule(uintptr_t base) {
	Image img;
	img.base       = base;
	img.region     = detail::ModuleRegion;
	img.executable = detail::ModuleExecutable;
	uintptr_t end  = 0;
	if (base == 0 || !detail::ModuleRegion(base, &end, nullptr) || end < base + 0x400) {
		return img;
	}
	const auto* b = reinterpret_cast<const uint8_t*>(base);
	if (!detail::TextOf(b, end - base, &img.textBegin, &img.textEnd)) {
		img.textBegin = img.textEnd = 0;
	}
	return img;
}
#endif

} // namespace game_patterns
