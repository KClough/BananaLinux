// Open RetroArch with RetroArch hidden in Shown systems: launchOffRow's shelf of its own, for that start only. A rescan
// between Open RetroArch and the start keeps it (dropped, the waiting start ran the first shelf's game), the row and
// the collections never show it, and a favourite star or a search (arrange) leaves it last, where dropOffRow takes it.
//   offrow-test [dir]     (tests/run.sh runs it)
#include "library.h"
#include "theme.h"
#include "../rnds/RndsRaster.h"
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <unistd.h>

namespace banana { std::string themedIcon(const std::string&, const std::string& def) { return def; } }
namespace rnds { Bitmap romIcon(const std::string&) { return Bitmap(); } }
extern "C" int stbi_write_png(char const*, int, int, int, const void*, int) { return 0; }
namespace fs = std::filesystem;

static int fails = 0;
static void check(bool ok, const std::string& what)
{
	if (!ok) { fprintf(stderr, "FAIL %s\n", what.c_str()); fails++; }
}

static void writeFile(const std::string& path, const std::string& content)
{
	fs::create_directories(fs::path(path).parent_path());
	std::ofstream(path) << content;
}

// the place on the row of the shelf with that id, -1 when it isn't there
static int place(banana::Library& lib, const std::string& id)
{
	for (int i = 0; i < lib.systemCount(); i++)
		if (lib.shelf(i).def.id == id) return i;
	return -1;
}

// the start waiting, as the menu's loop takes it: the game's path, "" for none (or one past the shelf's games)
static std::string pending(banana::Library& lib)
{
	int g = lib.pendingLaunch();
	if (g < 0 || g >= lib.gameCount()) return "";
	return lib.gameAt(g).path;
}

int main(int argc, char** argv)
{
	std::string root = std::string(argc > 1 ? argv[1] : "/tmp") + "/offrow-test-" + std::to_string((long)getpid());
	std::string roms = root + "/roms", data = root + "/data", ra = root + "/ra/RetroArch.app";
	writeFile(root + "/systems.conf",
		"[nds]\nname = Nintendo DS\nmaker = Nintendo\next = nds\n\n"
		"[gba]\nname = Game Boy Advance\nmaker = Nintendo\next = gba\n\n"
		"[retroarch]\nname = RetroArch\nmaker = Libretro\nfolder = " + root + "/ra\next = app\n");
	writeFile(roms + "/nds/Peel.nds", "x");
	writeFile(roms + "/gba/Banana.gba", "x");
	writeFile(ra, "");
	writeFile(data + "/settings.conf", "shelf.retroarch = hide\n");
	setenv("BANANA_RUN", (root + "/run").c_str(), 1);

	{
		banana::Library lib(root + "/systems.conf", roms, data, root + "/assets");
		lib.scan();
		// a played game: Recently played first on the row
		lib.openLibrary(place(lib, "gba"));
		lib.recordPlay(0, 60);
		lib.arrange();
		const int rows = lib.systemCount();
		check(place(lib, "retroarch") < 0, "RetroArch hidden, but on the row");

		lib.openLibrary(place(lib, "gba"));
		lib.scan();
		check(lib.shelf(lib.currentShelf()).def.id == "gba", "a rescan with Recently played lost the last visible shelf");
		const std::string priorShelf = lib.shelf(lib.currentShelf()).def.id;
		check(lib.launchOffRow(ra), "launchOffRow refused RetroArch's entry");
		check(pending(lib) == ra, "Open RetroArch: the start waiting is \"" + pending(lib) + "\", not RetroArch");

		// the games on the card changed before the start (a scrape's media, a copy): the menu reads them again
		lib.scan();
		check(pending(lib) == ra, "a rescan before the start: the start waiting is \"" + pending(lib) + "\", not RetroArch");
		check(lib.systemCount() == rows && place(lib, "retroarch") < 0, "a rescan before the start put RetroArch on the row");

		// a search and a favourite star meanwhile (arrange): still last, still off the row, in no collection
		lib.toggleSystemFav(place(lib, "nds"));
		lib.setSearch("a");
		check(pending(lib) == ra, "arrange before the start: the start waiting is \"" + pending(lib) + "\", not RetroArch");
		check(place(lib, "retroarch") < 0, "arrange before the start put RetroArch on the row");
		for (int i = 0; i < lib.systemCount(); i++)
			if (lib.shelf(i).favorites)
				for (auto& g : lib.shelf(i).games)
					check(g.path != ra, "RetroArch's entry is in the collection " + lib.shelf(i).def.id);

		lib.clearLaunch();
		lib.recordPlay(0, 60);
		check(lib.dropOffRow(), "dropOffRow: no off-row shelf left to drop");
		check(!lib.dropOffRow(), "dropOffRow dropped a second shelf");
		check(lib.shelf(lib.currentShelf()).def.id == priorShelf, "the shelf open before the start was not restored after a rescan");
		check(place(lib, "nds") >= 0 && place(lib, "gba") >= 0, "the systems gone from the row after the start");
		for (int i = 0; i < lib.systemCount(); i++)
		{
			const auto& s = lib.shelf(i);
			check(s.def.id != "retroarch", "RetroArch on the row after its start");
			for (int k : s.sysOf) check(k >= 0 && k < lib.systemCount() + 8, "a collection points past the shelves");
		}
	}
	fs::remove_all(root);
	if (fails) return 1;
	fprintf(stderr, "offrow-test: all passed\n");
	return 0;
}
