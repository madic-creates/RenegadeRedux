// Which movies the game plays at startup (startupmovies.h): capture/bench runs skip the intro.

#include "startupmovies.h"

#include <iostream>

namespace {

int Failures = 0;

void Expect(bool test_movie, bool skip_all, bool capture, StartupMovies expected)
{
	StartupMovies got = Select_Startup_Movies(test_movie, skip_all, capture);
	if (got != expected) {
		std::cerr << "test_movie=" << test_movie << " skip_all=" << skip_all << " capture=" << capture << ": got "
			<< int(got) << ", expected " << int(expected) << "\n";
		++Failures;
	}
}

} // namespace

int main()
{
	// Normal start: the EA/Westwood logo, then the Renegade intro.
	Expect(false, false, false, StartupMovies::Intro);
	// Registry SkipAllIntroMovies: straight to the main menu.
	Expect(false, true, false, StartupMovies::Skip);
	// Capture runs (--capture-map): straight to the main menu, with or without the registry option.
	Expect(false, false, true, StartupMovies::Skip);
	Expect(false, true, true, StartupMovies::Skip);
	// OPENW3D_PLAY_MOVIE (also used by capture runs to picture a movie) still plays its movie.
	Expect(true, false, false, StartupMovies::TestMovie);
	Expect(true, true, false, StartupMovies::TestMovie);
	Expect(true, false, true, StartupMovies::TestMovie);
	return Failures == 0 ? 0 : 1;
}
