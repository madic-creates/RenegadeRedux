/*
**	Command & Conquer Renegade(tm)
**	Copyright 2026 OpenW3D.
**
**	This program is free software: you can redistribute it and/or modify
**	it under the terms of the GNU General Public License as published by
**	the Free Software Foundation, either version 3 of the License, or
**	(at your option) any later version.
**
**	This program is distributed in the hope that it will be useful,
**	but WITHOUT ANY WARRANTY; without even the implied warranty of
**	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**	GNU General Public License for more details.
**
**	You should have received a copy of the GNU General Public License
**	along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/
#pragma once

// ----------------------------------------------------------------------------
//
// HD cutscene movies (RhiEnhancement::HD_MOVIES, option HdMovies, --hd-movies, OPENW3D_HD_MOVIES; on by default).
//
// The setup can upscale the player's own Bink movies (setup/hd/make_movies.py with the moviehd tool,
// Code/MovieHD): each Data\Movies\<name>.BIK becomes <HD folder>\movies\<name>.mkv (MPEG-4 video at twice the
// size, FLAC sound, same frame rate and length). With the option on, the FFmpeg movie player plays that file
// when it exists and the original otherwise; subtitles stay keyed to the original name. Nothing is shipped:
// without the setup step there are no files and the option does nothing.
//
// ----------------------------------------------------------------------------

#include <string>

namespace HDMovie
{
	// "data\MOVIES\R_L01.BIK" (any path, any extension) -> "<hd_dir>\movies\R_L01.mkv". Empty when the name has no stem.
	inline std::string Path_For(const char *movie_file, const std::string &hd_dir)
	{
		if (movie_file == nullptr) {
			return std::string();
		}
		const char *base = movie_file;
		for (const char *p = movie_file; *p; ++p) {
			if (*p == '\\' || *p == '/') {
				base = p + 1;
			}
		}
		std::string stem(base);
		const size_t dot = stem.find_last_of('.');
		if (dot != std::string::npos) {
			stem.resize(dot);
		}
		if (stem.empty()) {
			return std::string();
		}
		std::string path = hd_dir;
		if (!path.empty() && path.back() != '\\' && path.back() != '/') {
			path += '\\';
		}
		return path + "movies\\" + stem + ".mkv";
	}
}
