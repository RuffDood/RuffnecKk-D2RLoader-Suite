// game-patterns: checks a plugin's generated table against memory-layout dumps of the game with
// the real matcher (game_patterns_match.hpp). Builds natively (Linux/macOS/Windows):
//
//   c++ -std=c++17 -O2 -I<dir of game_patterns_match.hpp> -I<dir of the plugin's header>
//       -DPATTERNS_HEADER='"game_patterns.h"' -DPATTERNS_NS=mapsense_patterns
//       test_dumps.cpp -o test_dumps
//   ./test_dumps <dump> [<dump> ...] [--dirty <dump>]
//
// For every dump:
//   1. known place: every site is found at its known place (a --dirty dump, taken with the plugin
//      running: the sites the plugin patches itself may be missing, nothing else);
//   2. code moved: a copy with the game's code shifted by 0x40 bytes - every site is found by the
//      search, 0x40 bytes further on;
//   3. one site changed: for each site, one of its compared bytes flipped - that site is missing,
//      every site whose bytes do not cover the flipped byte is still found, and exactly the
//      features of the missing sites are off;
//   4. jump hooks: another plugin's jmp rel32 / jmp [rip+0] abs64 at each function entry is
//      accepted (found, marked hooked); at the entry of a function the plugin hooks itself it is
//      not (missing).
// Before the dumps, a synthetic image whose .text is split into regions checks that a search key
// and a pattern crossing a region boundary are found, and that nothing is read past a region that
// is not readable.
// Exit code 0 only when every check passes.
#include "game_patterns_match.hpp"

#include PATTERNS_HEADER

#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace T = PATTERNS_NS;
namespace gp = game_patterns;

namespace {

int failures = 0;

#define EXPECT(cond, ...)                                                                                     \
	do {                                                                                                      \
		if (!(cond)) {                                                                                        \
			std::printf("  FAIL: ");                                                                          \
			std::printf(__VA_ARGS__);                                                                         \
			std::printf("\n");                                                                                \
			++failures;                                                                                       \
		}                                                                                                     \
	} while (0)

struct Run {
	gp::Result      r[T::Count];
	gp::Summary     sum;
	gp::detail::BufferInfo info;
	gp::Image       img;
};

void Resolve(std::vector<uint8_t>& buf, Run& run) {
	run.img = gp::FromBuffer(buf.data(), buf.size(), &run.info);
	run.sum = gp::Resolve(T::kPatterns, T::Count, run.img, run.r);
}

uintptr_t Want(const std::vector<uint8_t>& buf, int id, uintptr_t shift = 0) {
	return reinterpret_cast<uintptr_t>(buf.data()) + T::kPatterns[id].target + shift;
}

// The byte range [begin, end) (RVAs) a site's own compare covers at its known place, and one
// compared byte to flip. Callees through a call compare the call site and the body.
struct Span {
	uint32_t begin, end, flip;
	uint32_t bodyBegin, bodyEnd;
};

Span SpanOf(int id) {
	const gp::Pattern& p = T::kPatterns[id];
	Span s {};
	if (p.size > 0) {
		s.begin = p.knownRva;
		s.end   = p.knownRva + p.size;
		int at  = p.anchor;
		if (at < 0 || p.mask[at] == 0) {
			for (at = p.size - 1; at > 0 && p.mask[at] == 0; --at) {
			}
		}
		s.flip = p.knownRva + static_cast<uint32_t>(at);
	}
	if (p.kind == gp::Kind::Callee && p.body != nullptr) {
		s.bodyBegin = p.target;
		s.bodyEnd   = p.target + p.bodySize;
		if (p.size == 0) { // through a parent: flip a compared body byte
			int at = p.bodySize - 1;
			for (; at > 0 && p.bodyMask[at] == 0; --at) {
			}
			s.flip = p.target + static_cast<uint32_t>(at);
		}
	}
	return s;
}

bool Covers(int id, uint32_t rva) {
	const Span s = SpanOf(id);
	const gp::Pattern& p = T::kPatterns[id];
	if (rva >= s.begin && rva < s.end) {
		return true;
	}
	if (rva >= s.bodyBegin && rva < s.bodyEnd) {
		return true;
	}
	// a hook tolerated at a function entry, a stub or a slot: not covered by the above, but a
	// callee/child through a parent depends on its parent
	if (p.parent >= 0) {
		return Covers(p.parent, rva);
	}
	return false;
}

void KnownPlace(std::vector<uint8_t>& buf, bool dirty) {
	Run run;
	Resolve(buf, run);
	std::printf("  known place: %d known, %d moved, %d missing, %d ambiguous\n", run.sum.known, run.sum.moved, run.sum.missing,
		run.sum.ambiguous);
	for (int id = 0; id < T::Count; ++id) {
		const bool ok = run.r[id].how == gp::How::Known && run.r[id].address == Want(buf, id);
		if (!ok && dirty && T::kOwnPatch[id]) {
			std::printf("  (dirty dump) %s %s: the plugin's own patch is in this dump\n", T::kPatterns[id].name,
				gp::HowText(run.r[id].how));
			continue;
		}
		EXPECT(ok, "%s: %s", T::kPatterns[id].name, gp::HowText(run.r[id].how));
	}
}

void Moved(const std::vector<uint8_t>& orig, bool dirty) {
	constexpr uintptr_t k = 0x40;
	std::vector<uint8_t> buf(orig);
	gp::detail::BufferInfo info;
	const gp::Image img = gp::FromBuffer(buf.data(), buf.size(), &info);
	const size_t lo = img.textBegin - img.base, hi = img.textEnd - img.base;
	std::memmove(buf.data() + lo + k, orig.data() + lo, hi - lo - k);
	std::memset(buf.data() + lo, 0xcc, k);
	Run run;
	Resolve(buf, run);
	std::printf("  code moved +0x%zx: %d known, %d moved, %d missing, %d ambiguous\n", static_cast<size_t>(k), run.sum.known,
		run.sum.moved, run.sum.missing, run.sum.ambiguous);
	for (int id = 0; id < T::Count; ++id) {
		if (dirty && T::kOwnPatch[id] && !gp::Found(run.r[id])) {
			continue;
		}
		EXPECT(gp::Found(run.r[id]) && run.r[id].address == Want(buf, id, k), "%s moved: %s at +0x%llx, want +0x%llx",
			T::kPatterns[id].name, gp::HowText(run.r[id].how),
			static_cast<unsigned long long>(run.r[id].address - reinterpret_cast<uintptr_t>(buf.data())),
			static_cast<unsigned long long>(T::kPatterns[id].target + k));
	}
}

void OneChanged(std::vector<uint8_t>& buf, bool dirty) {
	Run base;
	Resolve(buf, base);
	int done = 0, overlaps = 0;
	for (int id = 0; id < T::Count; ++id) {
		if (!gp::Found(base.r[id])) {
			continue; // a dirty dump's own patch
		}
		const Span s = SpanOf(id);
		const uint8_t was = buf[s.flip];
		buf[s.flip]       = static_cast<uint8_t>(was ^ 0x5a);
		Run run;
		Resolve(buf, run);
		buf[s.flip] = was;
		EXPECT(!gp::Found(run.r[id]), "%s: still found with byte +0x%x changed", T::kPatterns[id].name, s.flip);
		uint64_t expectOff = 0;
		for (int j = 0; j < T::Count; ++j) {
			if (!gp::Found(base.r[j])) {
				continue;
			}
			const bool covers = j == id || Covers(j, s.flip);
			if (covers && j != id && !gp::Found(run.r[j])) {
				++overlaps;
			}
			if (!covers) {
				EXPECT(gp::Found(run.r[j]) && run.r[j].address == base.r[j].address, "%s changed: %s is %s", T::kPatterns[id].name,
					T::kPatterns[j].name, gp::HowText(run.r[j].how));
			}
			if (!gp::Found(run.r[j])) {
				expectOff |= T::kPatterns[j].features;
			}
		}
		const uint64_t off = gp::MissingFeatures(T::kPatterns, T::Count, run.r) & ~gp::MissingFeatures(T::kPatterns, T::Count, base.r);
		const uint64_t baseOff = gp::MissingFeatures(T::kPatterns, T::Count, base.r);
		EXPECT(off == (expectOff & ~baseOff), "%s changed: features off %llx, expected %llx", T::kPatterns[id].name,
			static_cast<unsigned long long>(off), static_cast<unsigned long long>(expectOff & ~baseOff));
		EXPECT((off & T::kPatterns[id].features) == (T::kPatterns[id].features & ~baseOff), "%s changed: not all of its features are off",
			T::kPatterns[id].name);
		++done;
	}
	(void)dirty;
	std::printf("  one site changed: %d sites, each off alone with only its features (%d overlapping sites went with it)\n", done,
		overlaps);
}

void Hooks(std::vector<uint8_t>& buf) {
	int accepted = 0, refused = 0;
	for (int id = 0; id < T::Count; ++id) {
		const gp::Pattern& p = T::kPatterns[id];
		if (p.kind != gp::Kind::Function && p.kind != gp::Kind::Hook) {
			continue;
		}
		uint8_t* e = buf.data() + p.target;
		uint8_t  save[14];
		std::memcpy(save, e, sizeof(save));
		const bool rel5 = p.kind == gp::Kind::Hook || p.entry.jmpRel5 != 0;
		if (rel5) {
			e[0]            = 0xe9;
			const int32_t d = 0x01000000;
			std::memcpy(e + 1, &d, 4);
			Run run;
			Resolve(buf, run);
			if (p.kind == gp::Kind::Function) {
				EXPECT(gp::Found(run.r[id]) && run.r[id].hooked, "%s: not accepted with a jmp rel32 at its entry", p.name);
				++accepted;
			} else {
				EXPECT(!gp::Found(run.r[id]), "%s: hooked by the plugin, but accepted with another jmp at its entry", p.name);
				++refused;
			}
			std::memcpy(e, save, sizeof(save));
		}
		if (p.kind == gp::Kind::Function && p.entry.jmpAbs14 != 0) {
			const uint8_t  jmp[6] = { 0xff, 0x25, 0, 0, 0, 0 };
			const uint64_t to     = 0x7ff800001000ull;
			std::memcpy(e, jmp, 6);
			std::memcpy(e + 6, &to, 8);
			Run run;
			Resolve(buf, run);
			EXPECT(gp::Found(run.r[id]) && run.r[id].hooked, "%s: not accepted with a jmp [rip+0] abs64 at its entry", p.name);
			++accepted;
			std::memcpy(e, save, sizeof(save));
		}
	}
	std::printf("  jump hooks: %d accepted at function entries, %d refused at entries the plugin hooks\n", accepted, refused);
}

// A synthetic image: 0x1000 bytes of headers, then .text [0x1000, 0x4000) split into three
// regions at 0x2000 and 0x3000 (as VirtualQuery reports .text split by page protection).
struct SplitImage {
	uintptr_t begin = 0, end = 0;
	bool      lastReadable = true; // [0x3000, 0x4000)
};

bool SplitRegion(uintptr_t at, uintptr_t* end, void* user) {
	const auto* s = static_cast<const SplitImage*>(user);
	if (at < s->begin || at >= s->end) {
		*end = at + 1;
		return false;
	}
	const uintptr_t rva = at - s->begin;
	const uintptr_t to  = rva < 0x1000 ? 0x1000 : rva < 0x2000 ? 0x2000 : rva < 0x3000 ? 0x3000 : 0x4000;
	*end                = s->begin + to;
	return to != 0x4000 || s->lastReadable;
}

void RegionBoundaries() {
	std::vector<uint8_t> buf(0x4000, 0xcc);
	constexpr uint32_t pe = 0x80, sec = pe + 24 + 240;
	buf[0] = 'M';
	buf[1] = 'Z';
	std::memcpy(&buf[0x3c], &pe, 4);
	std::memcpy(&buf[pe], "PE\0\0", 4);
	const uint16_t sections = 1, optSize = 240;
	std::memcpy(&buf[pe + 6], &sections, 2);
	std::memcpy(&buf[pe + 20], &optSize, 2);
	std::memcpy(&buf[sec], ".text\0\0\0", 8);
	const uint32_t vsize = 0x3000, va = 0x1000;
	std::memcpy(&buf[sec + 8], &vsize, 4);
	std::memcpy(&buf[sec + 12], &va, 4);

	// A: its key (bytes 6..9) crosses the 0x2000 boundary. B: its key is before 0x3000, its tail
	// after it. Both have a wrong known place, so they are found only by the search.
	static const uint8_t a[16]    = { 0x48, 0x8b, 0x05, 0x11, 0x22, 0x33, 0x44, 0x48, 0x85, 0xc0, 0x74, 0x07, 0x8b, 0x40, 0x10, 0xc3 };
	static const uint8_t b[16]    = { 0x40, 0x53, 0x48, 0x83, 0xec, 0x20, 0x8b, 0xd9, 0xe8, 0x55, 0x66, 0x77, 0x88, 0x48, 0x8b, 0xc8 };
	static const uint8_t mask[16] = { 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1 };
	constexpr uint32_t   aAt = 0x2000 - 8, bAt = 0x3000 - 12;
	std::memcpy(&buf[aAt], a, sizeof(a));
	std::memcpy(&buf[bAt], b, sizeof(b));
	gp::Pattern p[2] {};
	p[0].name     = "boundary key";
	p[0].kind     = gp::Kind::Site;
	p[0].knownRva = 0x1100;
	p[0].target   = aAt;
	p[0].size     = 16;
	p[0].anchor   = 6;
	p[0].bytes    = a;
	p[0].mask     = mask;
	p[0].parent   = -1;
	p[1]          = p[0];
	p[1].name     = "boundary tail";
	p[1].target   = bAt;
	p[1].anchor   = 0;
	p[1].bytes    = b;

	for (const bool lastReadable : { true, false }) {
		SplitImage split;
		split.begin        = reinterpret_cast<uintptr_t>(buf.data());
		split.end          = split.begin + buf.size();
		split.lastReadable = lastReadable;
		gp::Image img;
		img.base      = split.begin;
		img.textBegin = split.begin + 0x1000;
		img.textEnd   = split.begin + 0x4000;
		img.region    = SplitRegion;
		img.user      = &split;
		gp::Result r[2];
		const gp::Summary sum = gp::Resolve(p, 2, img, r);
		std::printf("  region boundaries (%s): %d known, %d moved, %d missing, %d ambiguous\n",
			lastReadable ? "all readable" : "last region unreadable", sum.known, sum.moved, sum.missing, sum.ambiguous);
		EXPECT(r[0].how == gp::How::Moved && r[0].address == split.begin + aAt, "%s: %s", p[0].name, gp::HowText(r[0].how));
		if (lastReadable) {
			EXPECT(r[1].how == gp::How::Moved && r[1].address == split.begin + bAt, "%s: %s", p[1].name, gp::HowText(r[1].how));
		} else {
			EXPECT(!gp::Found(r[1]), "%s: found although its tail is not readable", p[1].name);
		}
	}
}

bool Load(const char* path, std::vector<uint8_t>& buf) {
	std::ifstream f(path, std::ios::binary | std::ios::ate);
	if (!f) {
		return false;
	}
	const std::streamsize size = f.tellg();
	if (size <= 0) {
		return false;
	}
	buf.resize(static_cast<size_t>(size));
	f.seekg(0);
	return static_cast<bool>(f.read(reinterpret_cast<char*>(buf.data()), size));
}

} // namespace

int main(int argc, char** argv) {
	if (argc < 2) {
		std::printf("usage: %s <dump> [<dump> ...] [--dirty <dump>]\n", argv[0]);
		return 2;
	}
	std::printf("synthetic image, .text split into 3 regions\n");
	const int beforeSynthetic = failures;
	RegionBoundaries();
	std::printf("  %s\n", failures == beforeSynthetic ? "PASS" : "FAIL");
	for (int i = 1; i < argc; ++i) {
		bool dirty = false;
		if (std::strcmp(argv[i], "--dirty") == 0 && i + 1 < argc) {
			dirty = true;
			++i;
		}
		std::vector<uint8_t> buf;
		if (!Load(argv[i], buf)) {
			std::printf("%s: cannot read\n", argv[i]);
			++failures;
			continue;
		}
		const int before = failures;
		std::printf("%s%s (%d sites)\n", argv[i], dirty ? " (dirty: taken with the plugin running)" : "", T::Count);
		KnownPlace(buf, dirty);
		Moved(buf, dirty);
		OneChanged(buf, dirty);
		if (!dirty) {
			Hooks(buf);
		}
		std::printf("  %s\n", failures == before ? "PASS" : "FAIL");
	}
	std::printf("%s: %d failure(s)\n", failures == 0 ? "PASS" : "FAIL", failures);
	return failures == 0 ? 0 : 1;
}
