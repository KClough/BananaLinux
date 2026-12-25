// Y (Favorite) on the home row (#553): a system takes a star, kept in favorite-systems.txt and first on the row; the
// collections (Favorites, Recently played) take none and write nothing; a collection's id left in the file by an older
// version lights no star.
//   collection-fav-test [dir]     (tests/run.sh runs it)
#include "library.h"
#include "theme.h"
#include "../rnds/RndsRaster.h"
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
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

static std::string readFile(const std::string& path)
{
	std::ifstream f(path);
	std::stringstream s;
	s << f.rdbuf();
	return s.str();
}

// the place on the row of the shelf with that id, -1 when it isn't there
static int place(banana::Library& lib, const std::string& id)
{
	for (int i = 0; i < lib.systemCount(); i++)
		if (lib.shelf(i).def.id == id) return i;
	return -1;
}

int main(int argc, char** argv)
{
	std::string root = std::string(argc > 1 ? argv[1] : "/tmp") + "/collection-fav-test-" + std::to_string((long)getpid());
	std::string roms = root + "/roms", data = root + "/data";
	const std::string favs = data + "/favorite-systems.txt";
	fs::create_directories(data);
	writeFile(root + "/systems.conf",
		"[nds]\nname = Nintendo DS\nmaker = Nintendo\next = nds\n\n"
		"[gba]\nname = Game Boy Advance\nmaker = Nintendo\next = gba\n");
	writeFile(roms + "/nds/Peel.nds", "x");
	writeFile(roms + "/gba/Banana.gba", "x");
	setenv("BANANA_RUN", (root + "/run").c_str(), 1);
	// an older version's file: the Favorites collection starred
	writeFile(favs, "favorites\n");

	{
		banana::Library lib(root + "/systems.conf", roms, data, root + "/assets");
		lib.scan();
		// a starred game and a played one: both collections on the row
		lib.openLibrary(place(lib, "nds"));
		lib.toggleGameFav(0);
		lib.recordPlay(0, 60);
		lib.arrange();
		const int fav = place(lib, "favorites"), rec = place(lib, "recently-played");
		check(fav >= 0 && rec >= 0, "Favorites and Recently played aren't both on the row");
		if (fav < 0 || rec < 0) { fs::remove_all(root); return 1; }
		check(!lib.system(fav).fav, "Favorites shows the star an older version left in favorite-systems.txt");

		// Y on a collection: no star, nothing written
		lib.toggleSystemFav(rec);
		check(!lib.system(place(lib, "recently-played")).fav, "Y on Recently played starred it");
		check(readFile(favs) == "favorites\n", "Y on Recently played wrote favorite-systems.txt: \"" + readFile(favs) + "\"");
		lib.toggleSystemFav(place(lib, "favorites"));
		check(!lib.system(place(lib, "favorites")).fav, "Y on Favorites starred it");
		check(readFile(favs) == "favorites\n", "Y on Favorites wrote favorite-systems.txt: \"" + readFile(favs) + "\"");

		// Y on a system: starred, kept, and the first system on the row after the collections
		lib.toggleSystemFav(place(lib, "gba"));
		lib.arrange();
		const int gba = place(lib, "gba");
		check(gba >= 0 && lib.system(gba).fav, "Y on Game Boy Advance didn't star it");
		check(readFile(favs).find("gba\n") != std::string::npos, "Game Boy Advance's star isn't in favorite-systems.txt");
		check(gba >= 0 && gba < place(lib, "nds"), "the starred Game Boy Advance isn't before the DS on the row");
		// and Y again takes it off
		lib.toggleSystemFav(gba);
		check(!lib.system(place(lib, "gba")).fav && readFile(favs).find("gba") == std::string::npos, "Y again didn't take Game Boy Advance's star off");
	}
	fs::remove_all(root);
	if (!fails) fprintf(stderr, "collection-fav-test: all passed\n");
	return fails ? 1 : 0;
}
