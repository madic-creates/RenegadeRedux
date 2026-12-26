#pragma once

// What MovieGameModeClass::Startup_Movies plays when the game starts. Capture, bench and live-check runs
// (--capture-map) go straight to the main menu: the logo and intro cost time on every run and play sound on the
// user's desktop. OPENW3D_PLAY_MOVIE is a test hook (capture runs use it to picture a movie), so it still plays.
enum class StartupMovies
{
	Intro,		// EA/Westwood logo, then the Renegade intro
	Skip,		// no movie: straight to the main menu
	TestMovie,	// the movie OPENW3D_PLAY_MOVIE names
};

inline StartupMovies Select_Startup_Movies(bool test_movie, bool skip_all_intro_movies, bool capture)
{
	if (test_movie) {
		return StartupMovies::TestMovie;
	}
	if (skip_all_intro_movies || capture) {
		return StartupMovies::Skip;
	}
	return StartupMovies::Intro;
}
