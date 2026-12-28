# moviehd: decodes the player's Bink movies to raw pictures and encodes the upscaled pictures with the movie's sound
# (setup/hd/make_movies.py, BinkMovie/hdmovie.h). Only FFmpeg, no game code.
add_executable(moviehd moviehd.cpp)
target_link_libraries(moviehd PRIVATE ffmpeg)
