// the systems artworks are fetched for (artsystems.h) against the image's systems.conf: every system with game files
// has a thumbnails collection, else Scrape artworks > Systems never lists it and banana-scrape skips its games (#589:
// the Dreamcast had none)
#include "artsystems.h"
#include <cstdio>
#include <fstream>
#include <set>
#include <string>
static int fails;
int main(int argc, char** argv)
{
	if (argc < 2) { fprintf(stderr, "usage: artsystems-test <systems.conf>\n"); return 2; }
	std::ifstream f(argv[1]);
	if (!f) { fprintf(stderr, "FAIL can't read %s\n", argv[1]); return 1; }
	// the ones libretro's thumbnails have nothing for: a PICO-8 cart (.p8.png) is its own picture; Game & Watch's
	// files are MAME set names (gnw_*) the "Handheld Electronic Game" collection isn't named after
	const std::set<std::string> NONE = { "pico-8", "gameandwatch" };
	const auto& art = banana::artCollections();
	std::string sys, ln;
	int seen = 0;
	while (std::getline(f, ln))
	{
		if (!ln.empty() && ln[0] == '[') { sys = ln.substr(1, ln.find(']') - 1); continue; }
		if (ln.compare(0, 3, "ext") || sys.empty()) continue;
		std::string exts = ln.substr(ln.find('=') + 1);
		// (apps and launchers: .app folders and .sh scripts, no game for a collection to name)
		if (exts == " app" || exts == " sh") continue;
		seen++;
		if (!art.count(sys) && !NONE.count(sys)) { fprintf(stderr, "FAIL %s: games (%s) and no thumbnails collection\n", sys.c_str(), exts.c_str() + 1); fails++; }
	}
	auto dc = art.find("dreamcast");
	if (dc == art.end() || dc->second != "Sega - Dreamcast") { fprintf(stderr, "FAIL the Dreamcast's collection is libretro's \"Sega - Dreamcast\"\n"); fails++; }
	if (seen < 40) { fprintf(stderr, "FAIL only %d systems with games in %s\n", seen, argv[1]); fails++; }
	return fails ? 1 : 0;
}
