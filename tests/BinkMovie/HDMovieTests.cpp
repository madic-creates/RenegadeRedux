// HD cutscene movies (hdmovie.h): where the setup's upscaled copy of a movie is looked for.

#include "hdmovie.h"

#include <cstdio>

static int Failures = 0;

#define CHECK(cond) \
	do { \
		if (!(cond)) { \
			std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #cond); \
			++Failures; \
		} \
	} while (0)

int main()
{
	using HDMovie::Path_For;

	// The names the campaign and the movie menu use; path and extension are dropped, the case is kept.
	CHECK(Path_For("data\\MOVIES\\R_L01.BIK", "Data\\HD") == "Data\\HD\\movies\\R_L01.mkv");
	CHECK(Path_For("MOVIES\\R_Intro.bik", "Data\\HD") == "Data\\HD\\movies\\R_Intro.mkv");
	CHECK(Path_For("Data/Movies/EA_WW.BIK", "Data\\HD") == "Data\\HD\\movies\\EA_WW.mkv");
	CHECK(Path_For("R_Finale.BIK", "Data\\HD") == "Data\\HD\\movies\\R_Finale.mkv");
	CHECK(Path_For("R_Finale", "Data\\HD") == "Data\\HD\\movies\\R_Finale.mkv");

	// An override folder (--hd-textures-dir), with or without a trailing separator.
	CHECK(Path_For("R_L02.BIK", "Z:\\tmp\\hd\\") == "Z:\\tmp\\hd\\movies\\R_L02.mkv");
	CHECK(Path_For("R_L02.BIK", "Z:/tmp/hd/") == "Z:/tmp/hd/movies\\R_L02.mkv");

	// Nothing to look for.
	CHECK(Path_For(nullptr, "Data\\HD").empty());
	CHECK(Path_For("", "Data\\HD").empty());
	CHECK(Path_For("data\\MOVIES\\", "Data\\HD").empty());
	CHECK(Path_For(".BIK", "Data\\HD").empty());

	if (Failures == 0) {
		std::printf("HD movie tests passed\n");
	}
	return Failures == 0 ? 0 : 1;
}
