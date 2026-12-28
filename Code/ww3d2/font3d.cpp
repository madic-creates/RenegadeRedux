/*
**	Command & Conquer Renegade(tm)
**	Copyright 2025 Electronic Arts Inc.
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

/***********************************************************************************************
 ***                            Confidential - Westwood Studios                              ***
 ***********************************************************************************************
 *                                                                                             *
 *                 Project Name : Commando / G 3D Library                                      *
 *                                                                                             *
 *                     $Archive:: /Commando/Code/ww3d2/font3d.cpp                             $*
 *                                                                                             *
 *                      $Author:: Jani_p                                                      $*
 *                                                                                             *
 *                     $Modtime:: 4/11/01 10:17p                                              $*
 *                                                                                             *
 *                    $Revision:: 16                                                          $*
 *                                                                                             *
 *---------------------------------------------------------------------------------------------*
 * Functions:                                                                                  *
 * - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - */

#include "font3d.h"
#include "assetmgr.h"
#include "texture.h"
#include <assert.h>
#include <wwdebug.h>
#include "surfaceclass.h"
#include "texture.h"
#include "vector2i.h"
#include "wwlib/wwstring.h"
#include "font3d_sharp.h"
#include "render2dsentence.h"
#include "rhi/rhi.h"
#include "rhi/rhi_live_options.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>

static	SurfaceClass	*_surface;

/***********************************************************************************************
 *                                                                                             *
 * Font3DDataClass::Font3DDataClass -- constructor																	  *
 *                                                                                             *
 * Constructs and load a Targa font image to create a texture matetial								  *
 *                                                                                             *
 ***********************************************************************************************/
Font3DDataClass::Font3DDataClass( const char *filename )
{
	Texture = nullptr;
	memset( SharpTexture, 0, sizeof( SharpTexture ) );
	memset( SharpFailed, 0, sizeof( SharpFailed ) );
	Load_Font_Image( filename);
	Name = strdup( filename);
    Name = openw3d::string_to_upper( Name);
}


/***********************************************************************************************
 *                                                                                             *
 * Font3DDataClass::~Font3DDataClass -- destructor																	  *
 *                                                                                             *
 ***********************************************************************************************/
Font3DDataClass::~Font3DDataClass(void)
{
	if (Name != nullptr) {
		free(Name);
		Name = nullptr;
	}

	REF_PTR_RELEASE(Texture);
	for ( int i = 0; i < int( sizeof( SharpTexture ) / sizeof( SharpTexture[0] ) ); i++ ) {
		REF_PTR_RELEASE( SharpTexture[i] );
	}
}


/***********************************************************************************************
 * Sharp HUD text (font3d_sharp.h)                                                             *
 ***********************************************************************************************/
bool	Font3DDataClass::Sharp_Text_Enabled( void )
{
	static const char *env = getenv( Rhi_Enhancement_Info( RhiEnhancement::SHARP_HUD_TEXT ).env );
	return Env_Switch_On( env != nullptr && env[0] != 0 ? env : nullptr, Rhi_Get_Enhancement( RhiEnhancement::SHARP_HUD_TEXT ) );
}

// The TrueType font file the setup installs; registered with the font system once.
static bool Sharp_Font_Installed( void )
{
	static int state = -1;
	if ( state < 0 ) {
		FILE *file = fopen( SharpFont::FILE_NAME, "rb" );
		state = file != nullptr ? 1 : 0;
		if ( file != nullptr ) {
			fclose( file );
			FontCharsClass::Add_Font( SharpFont::FILE_NAME );
		} else {
			WWDEBUG_SAY(( "Sharp HUD text: %s not found, the HUD keeps its bitmap fonts\n", SharpFont::FILE_NAME ));
		}
	}
	return state == 1;
}

// Rows of a rasterized character that have any coverage: [top, bottom], false if none.
static bool Glyph_Rows( FontCharsClass *font, unichar_t ch, int &top, int &bottom )
{
	const int w = font->Get_Char_Width( ch ), h = font->Get_Char_Height();
	if ( w <= 0 || h <= 0 ) {
		return false;
	}
	uint16 *buffer = new uint16[w * h];
	memset( buffer, 0, sizeof( uint16 ) * w * h );
	font->Blit_Char( ch, buffer, w * int( sizeof( uint16 ) ), 0, 0 );
	top = -1;
	bottom = -1;
	for ( int y = 0; y < h; y++ ) {
		for ( int x = 0; x < w; x++ ) {
			if ( ( buffer[y * w + x] & 0xF000 ) != 0 ) {
				if ( top < 0 ) {
					top = y;
				}
				bottom = y;
				break;
			}
		}
	}
	delete [] buffer;
	return top >= 0;
}

bool	Font3DDataClass::Build_Sharp( int oversample )
{
	if ( !Sharp_Font_Installed() || CharHeight == 0 ) {
		return false;
	}
	const SharpFont::Layout layout = SharpFont::Atlas_Layout( CharHeight, oversample );
	const int wanted = int( SharpFont::DIGIT_HEIGHT * CharHeight * oversample + 0.5f );

	// One measurement at a first guess, then the point size whose digits have the wanted height.
	int point_size = CharHeight * oversample;
	FontCharsClass *font = NEW_REF( FontCharsClass, () );
	font->Initialize_GDI_Font( SharpFont::FACE_NAME, point_size, true );
	int top = 0, bottom = 0;
	if ( !Glyph_Rows( font, (unichar_t)'0', top, bottom ) ) {
		REF_PTR_RELEASE( font );
		WWDEBUG_SAY(( "Sharp HUD text: %s draws no digits\n", SharpFont::FACE_NAME ));
		return false;
	}
	point_size = SharpFont::Point_Size_For( point_size, bottom - top + 1, wanted );
	REF_PTR_RELEASE( font );
	font = NEW_REF( FontCharsClass, () );
	font->Initialize_GDI_Font( SharpFont::FACE_NAME, point_size, true );
	if ( !Glyph_Rows( font, (unichar_t)'0', top, bottom ) ) {
		REF_PTR_RELEASE( font );
		return false;
	}
	const int line_height = font->Get_Char_Height();

	SurfaceClass *surface = NEW_REF( SurfaceClass, ( layout.width, layout.height, WW3D_FORMAT_A4R4G4B4, SurfaceClass::POOL_SYSTEMMEM ) );
	int pitch = 0;
	uint16 *bits = (uint16 *)surface->Lock( &pitch );
	if ( bits == nullptr ) {
		REF_PTR_RELEASE( surface );
		REF_PTR_RELEASE( font );
		return false;
	}
	const int stride = pitch / int( sizeof( uint16 ) );
	for ( int y = 0; y < layout.height; y++ ) {
		memset( bits + y * stride, 0, sizeof( uint16 ) * layout.width );
	}

	// Cell 0: the block character (Render2DTextClass::Draw_Block), solid white.
	for ( int y = 0; y < layout.cell; y++ ) {
		for ( int x = 0; x < layout.cell; x++ ) {
			bits[y * stride + x] = 0xFFFF;
		}
	}

	// Every character the original font has, but the controls (0x7F..0x9F) and the space.
	uint16 *glyph = new uint16[layout.cell * 2 * line_height];
	for ( int code = 0x21; code < 256; code++ ) {
		if ( ( code >= 0x7F && code <= 0x9F ) || CharWidthTable[code] == 0 ) {
			continue;
		}
		const int w = font->Get_Char_Width( (unichar_t)code );
		if ( w <= 0 || w > layout.cell * 2 ) {
			continue;
		}
		memset( glyph, 0, sizeof( uint16 ) * w * line_height );
		font->Blit_Char( (unichar_t)code, glyph, w * int( sizeof( uint16 ) ), 0, 0 );
		const int gx = SharpFont::Glyph_X( layout, code, w );
		const int gy = SharpFont::Line_Y( layout, code, top, bottom );
		const int cx0 = SharpFont::Cell_X( layout, code ), cy0 = SharpFont::Cell_Y( layout, code );
		for ( int y = 0; y < line_height; y++ ) {
			const int ty = gy + y;
			if ( ty < cy0 || ty >= cy0 + layout.cell ) {
				continue;		// outside the cell (a tall accent at small sizes)
			}
			for ( int x = 0; x < w; x++ ) {
				const int tx = gx + x;
				if ( tx < cx0 || tx >= cx0 + layout.cell ) {
					continue;
				}
				bits[ty * stride + tx] = glyph[y * w + x];
			}
		}
	}
	delete [] glyph;

	// The dark rim, half an original font pixel wide (a square dilation of the glyph coverage, rows then columns),
	// under every glyph; cell 0 (the block) stays solid white.
	{
		const int r = SharpFont::Rim_Radius( oversample );
		const int n = layout.width * layout.height;
		uint8 *cover = new uint8[n];
		uint8 *tmp = new uint8[n];
		for ( int y = 0; y < layout.height; y++ ) {
			for ( int x = 0; x < layout.width; x++ ) {
				cover[y * layout.width + x] = uint8( bits[y * stride + x] >> 12 );
			}
		}
		for ( int y = 0; y < layout.height; y++ ) {
			for ( int x = 0; x < layout.width; x++ ) {
				uint8 m = 0;
				for ( int dx = -r; dx <= r; dx++ ) {
					const int xx = x + dx;
					if ( xx >= 0 && xx < layout.width && cover[y * layout.width + xx] > m ) {
						m = cover[y * layout.width + xx];
					}
				}
				tmp[y * layout.width + x] = m;
			}
		}
		for ( int y = 0; y < layout.height; y++ ) {
			for ( int x = 0; x < layout.width; x++ ) {
				if ( x < layout.cell && y < layout.cell ) {
					continue;		// the block
				}
				uint8 m = 0;
				for ( int dy = -r; dy <= r; dy++ ) {
					const int yy = y + dy;
					if ( yy >= 0 && yy < layout.height && tmp[yy * layout.width + x] > m ) {
						m = tmp[yy * layout.width + x];
					}
				}
				const SharpFont::Texel t = SharpFont::Over_Rim( cover[y * layout.width + x] / 15.0f, m / 15.0f );
				const uint16 a = uint16( t.alpha * 15.0f + 0.5f );
				const uint16 g = uint16( t.white * 15.0f + 0.5f );
				bits[y * stride + x] = uint16( ( a << 12 ) | ( g << 8 ) | ( g << 4 ) | g );
			}
		}
		delete [] tmp;
		delete [] cover;
	}
	surface->Unlock();
	REF_PTR_RELEASE( font );

	SharpTexture[oversample] = NEW_REF( TextureClass, ( surface, TextureClass::MIP_LEVELS_1 ) );
	REF_PTR_RELEASE( surface );
	WWDEBUG_SAY(( "Sharp HUD text: %s %dx: %s %d pt, %dx%d atlas\n", Name != nullptr ? Name : "?", oversample,
		SharpFont::FACE_NAME, point_size, layout.width, layout.height ));
	return true;
}

TextureClass *	Font3DDataClass::Peek_Sharp_Texture( int oversample )
{
	if ( oversample < 1 || oversample > SharpFont::MAX_OVERSAMPLE ) {
		return nullptr;
	}
	if ( SharpTexture[oversample] == nullptr && !SharpFailed[oversample] ) {
		SharpFailed[oversample] = !Build_Sharp( oversample );
	}
	return SharpTexture[oversample];
}

RectClass	Font3DDataClass::Sharp_Char_UV( int oversample, unichar_t ch )
{
	const SharpFont::Layout layout = SharpFont::Atlas_Layout( CharHeight, oversample );
	const SharpFont::Rect uv = SharpFont::Cell_UV( layout, ch & 0xFF );
	return RectClass( uv.left, uv.top, uv.right, uv.bottom );
}


/***********************************************************************************************
 *                                                                                             *
 * FontClass::Minimize_Font_Image																				  *
 *                                                                                             *
 * Rebuilds the give image to better pack characters and to insure a square power of two size  *
 * Must be called AFTER Make_Proportional() so each chars minimal bounding box is known        *
 * Will only create a new texture of size 128x128 or 256x256, dependant on original width      *
 *                                                                                             *
 ***********************************************************************************************/
SurfaceClass *Font3DDataClass::Minimize_Font_Image( SurfaceClass *surface )
{
	SurfaceClass::SurfaceDescription sd;

	surface->Get_Description(sd);

	float current_width = float(sd.Width);
	float current_height = float(sd.Height);

	// determine new width make the size of the new image either 128x128 or 256x256,
	// dependant on the width of the original image
   int new_width;
	if (current_width < 256) {
		new_width = 128;
	} else {
		new_width = 256;
	}

   int new_height = new_width;
	//  create a new 4 bit alpha image to build into
	// We dont support non-homogeneous copies just yet
	SurfaceClass	*new_surface = NEW_REF(SurfaceClass,(new_width, new_height,WW3D_FORMAT_A4R4G4B4));
	//SurfaceClass	*new_surface0 = NEW_REF(SurfaceClass,(new_width, new_height,sd.Format));

	// fill with transparent black
	new_surface->Clear();

	// indices for the location of each added char
	int	new_x = 0;
	int	new_y = 0;

	// for each character, copy minimum bounding area to (new_x, new_y) in the new image
	for (int char_index = 0; char_index < 256; char_index++) {

		// find the lop left coordinate and the height and width of the char's bounding box
		// (must convert the normalized uv tables to pixels and round off)
		int src_x = (int)(UOffsetTable[ char_index ] * current_width + 0.5);
		int src_y = (int)(VOffsetTable[ char_index ] * current_height + 0.5);
		int width = (int)(UWidthTable[ char_index ] * current_width + 0.5);
		int height = (int)(VHeight * current_height + 0.5);

		// if the character has any visible pixels at all...
		if (width != 0) {

			// if this charactger will not fit on the current line, goto the next line
			if (new_x + width > new_width) {
				new_x = 0;
				new_y += height;

				// if we have run out of lines, we have a problem
				// we assert because we have already modified tables for some of the chars
				if (new_y + height > new_height) {
					new_y -= height;
					WWDEBUG_SAY(( "Font doesn't fit texture 2 on char %c\n", char_index ));
				}
			}

			// blit from original image to new image

			new_surface->Copy(new_x, new_y,src_x,src_y,width,height,surface);

		}

		// update the U and V tables to show new character location
		UOffsetTable[ char_index ] = (float)(new_x) / (float)new_width;
		VOffsetTable[ char_index ] = (float)(new_y) / (float)new_width;

		// update width in terms of new normal image width
		UWidthTable[ char_index ] *= (float)current_width / (float)new_width;

		new_x += width;
	}

	// update height in terms of new normal image height
	VHeight *= (float)current_height / (float)new_height;

	// be sure the new image is SMALLER than the old image
//	assert ( (new_width * new_height) <= (current_width * current_height));

	// release the old surface and return the new one
	REF_PTR_RELEASE(surface);

	_surface = new_surface;

	return _surface;
}

/***********************************************************************************************
 *                                                                                             *
 * FontClass::Make_Proportional																					  *
 *                                                                                             *
 * Modifys U and Width tables to convert a monospace font into a proportional font.  Hieght	  *
 * remains the same.  Performed by getting the current mono-space bounding box and bringing	  *
 * in the left and right edges to the first non-transparent ( != 0 ) pixel.  Then the U and	  *
 * width tables are updated with the new values.  The image itself is not modified unless...	  *
 * 																														  *
 * we complete by calling Minimize_Font_Image to shink the image & insure a power of 2 square  *
 *                                                                                             *
 ***********************************************************************************************/
SurfaceClass *Font3DDataClass::Make_Proportional( SurfaceClass	*surface )
{
	SurfaceClass::SurfaceDescription sd;
	surface->Get_Description(sd);
	float width  =	float(sd.Width);
	float height =	float(sd.Height);

	// for each character in the font...
	for (int char_index = 0; char_index < 256; char_index++) {

		// find the current bounding box
		// (must convert the normalized uv tables to pixels and round off)
		int x0 = (int)(UOffsetTable[ char_index ] * width + 0.5);
		int y0 = (int)(VOffsetTable[ char_index ] * height + 0.5);
		int x1 = x0 + (int)(UWidthTable[ char_index ] * width + 0.5);
		int y1 = y0 + (int)(VHeight * height + 0.5);

		//	find minimum bounding box by finding the minimum and maximum non-0 x pixel location
		Vector2i minb(x0,y0);
		Vector2i maxb(x1,y1);

		surface->FindBB(&minb,&maxb);

		// set the new edges
		x0 = minb.I;
		x1 = maxb.I+1;

		// if we didn't find ANY non-transparent pixels, the char has no width.
		if (x1 < x0) {
			x1 = x0;
		}

		// turn off all character after del
		if (char_index > 0x80 && !(CharHeight <= 8 && char_index >= 0xC0)) {		// the small fonts have accented letters
			x1 = x0;
		}

		// update the U and width tables
		UOffsetTable[ char_index ] = (float)x0 / width;
		UWidthTable[ char_index ] = (float)( x1 - x0 ) / width;
		CharWidthTable[ char_index ] = static_cast<unsigned char>(x1 - x0);
	}

	// now shink the image given the minimum char sizes
//	surface = Minimize_Font_Image( surface );
	Minimize_Font_Image( _surface );
	return nullptr;
}

/***********************************************************************************************
 * Add_Accented_Characters (OpenW3D)                                                           *
 *                                                                                             *
 * The small picture fonts (score lists, system messages) only have the ASCII characters, so   *
 * German and French texts lost letters. Draws the missing ones into their empty cells: the    *
 * plain letter plus its accent.                                                               *
 ***********************************************************************************************/
static bool Draw_Accented_Character( unsigned char *pixels, int pitch, int bytes, int cell_width, int cell_height, int code, char base, char accent )
{
	unsigned char *from = pixels + (base / 16) * cell_height * pitch + (base % 16) * cell_width * bytes;
	unsigned char *to = pixels + (code / 16) * cell_height * pitch + (code % 16) * cell_width * bytes;
	auto lit = [&]( unsigned char *cell, int x, int y ) {
		const unsigned char *pixel = cell + y * pitch + x * bytes;
		return bytes == 4 ? pixel[3] != 0 : (pixel[1] & 0xF0) != 0;		// its alpha
	};

	int left = cell_width, right = -1, top = cell_height, bottom = -1;
	const unsigned char *ink = nullptr;
	for (int y = 0; y < cell_height; y++) {
		for (int x = 0; x < cell_width; x++) {
			if (lit( to, x, y )) return false;			// the font has it
			if (lit( from, x, y )) {
				left = x < left ? x : left;
				right = x > right ? x : right;
				top = y < top ? y : top;
				bottom = y;
				ink = from + y * pitch + x * bytes;
			}
		}
	}
	if (ink == nullptr) return false;

	auto put = [&]( int x, int y ) {
		if (x >= 0 && x < cell_width && y >= 0 && y < cell_height) {
			memcpy( to + y * pitch + x * bytes, ink, bytes );
		}
	};

	if (accent == 's') {									// sharp s
		static const char *rows[] = { " ## ", "#  #", "# # ", "#  #", "#  #", "# # " };
		for (int y = 0; y < 6; y++) {
			for (int x = 0; x < 4; x++) {
				if (rows[y][x] == '#') put( left + x, top + y );
			}
		}
		return true;
	}

	for (int y = 0; y < cell_height; y++) {
		memcpy( to + y * pitch, from + y * pitch, cell_width * bytes );
	}
	const int middle = (left + right) / 2;
	const int row = top >= 2 ? top - 2 : 0;			// one free row between letter and accent, if there is room
	switch (accent) {
		case ':':	put( middle - 1, row ); put( middle + 1, row ); break;
		case '/':	put( middle + 1, row > 0 ? row - 1 : 0 ); put( middle, row ); break;
		case '`':	put( middle - 1, row > 0 ? row - 1 : 0 ); put( middle, row ); break;
		case '^':	put( middle, row > 0 ? row - 1 : 0 ); put( middle - 1, row ); put( middle + 1, row ); break;
		case '~':	put( middle - 1, row ); put( middle, row > 0 ? row - 1 : 0 ); put( middle + 1, row ); break;
		case ',':	put( middle, bottom + 1 ); break;
	}
	return true;
}

static void Add_Accented_Characters( SurfaceClass *surface )
{
	static const struct { unsigned char Code; char Base; char Accent; } table[] = {
		{ 0xC4, 'A', ':' }, { 0xD6, 'O', ':' }, { 0xDC, 'U', ':' }, { 0xE4, 'a', ':' }, { 0xF6, 'o', ':' }, { 0xFC, 'u', ':' }, { 0xDF, 'B', 's' },
		{ 0xE0, 'a', '`' }, { 0xE2, 'a', '^' }, { 0xE7, 'c', ',' }, { 0xE8, 'e', '`' }, { 0xE9, 'e', '/' }, { 0xEA, 'e', '^' }, { 0xEB, 'e', ':' },
		{ 0xEE, 'i', '^' }, { 0xEF, 'i', ':' }, { 0xF4, 'o', '^' }, { 0xF9, 'u', '`' }, { 0xFB, 'u', '^' }, { 0xE1, 'a', '/' }, { 0xED, 'i', '/' },
		{ 0xF3, 'o', '/' }, { 0xFA, 'u', '/' }, { 0xF1, 'n', '~' }, { 0xC0, 'A', '`' }, { 0xC7, 'C', ',' }, { 0xC8, 'E', '`' }, { 0xC9, 'E', '/' }, { 0xCA, 'E', '^' },
	};
	SurfaceClass::SurfaceDescription sd;
	surface->Get_Description( sd );
	const int bytes = int(surface->PixelSize( sd ));
	int pitch = 0;
	unsigned char *pixels = (unsigned char *)surface->Lock( &pitch );
	if (pixels != nullptr && bytes >= 2) {
		for (const auto &entry : table) {
			Draw_Accented_Character( pixels, pitch, bytes, sd.Width / 16, sd.Height / 16, entry.Code, entry.Base, entry.Accent );
		}
	}
	surface->Unlock();
}


/***********************************************************************************************
 *                                                                                             *
 * Font3DDataClass::Load_Font_Image( SR_SCENE *scene, char *filename )								  *
 *                                                                                             *
 * Loads a targa font image file, arranged as 16x16 characters, and builds u v tables to 		  *
 * find each character.  Converts the mono-space font into a proportional font, then uploads	  *
 * the image to the scene as a textur material.                                                *
 *                                                                                             *
 ***********************************************************************************************/
bool	Font3DDataClass::Load_Font_Image( const char *filename )
{
	// get the font surface
	SurfaceClass	*surface = NEW_REF(SurfaceClass,(filename));
	WWASSERT(surface);

	SurfaceClass::SurfaceDescription sd;
	surface->Get_Description(sd);

	// If input is a font strike (strip) process it as such
	if ( sd.Width > 8 * sd.Height ) {

 		// the height of the strike is the height of the characters
		VHeight = 1;
		CharHeight = static_cast<unsigned char>(sd.Height);

		int	column = 0;
		int	width = sd.Width;


		// for each char, find the uv start location and set the
		// mono-spaced width and height in normalized screen units
		for (int char_index = 0; char_index < 256; char_index++) {

			if ( char_index >= 0x7F ) {

				UOffsetTable[ char_index ] = 0;
				VOffsetTable[ char_index ] = 0;
				UWidthTable[ char_index ] = 0;
				CharWidthTable[ char_index ] = 0;

			} else {

				// find the first non-transparent column...
				while (( column < width ) && ( surface->Is_Transparent_Column(column) )) column++;
				int start = column;

				// find the first transparent column...
				while (( column < width ) && ( !surface->Is_Transparent_Column(column) )) column++;
				int end = column;

				if ( end <= start ) {
					WWDEBUG_SAY(( "Error Char %d start %d end %d width %d\n", char_index, start, end, width ));
				}

//				WWASSERT( end > start );

				UOffsetTable[ char_index ] = (float)start / width;
				VOffsetTable[ char_index ] = 0;
				UWidthTable[ char_index ] = (float)(end - start) / width;
				CharWidthTable[ char_index ] = static_cast<unsigned char>(end - start);
			}

		}

		// convert the just created mon-spaced font to proportional (optional)
//		surface = Make_Proportional( surface );
		_surface = surface;
		surface = nullptr;
		Minimize_Font_Image( _surface );

	} else {

		// Determine the width and height of each mono spaced character in pixels
		// (assumes 16x16 array of chars)
		float	font_width = float(sd.Width);
		float	font_height = float(sd.Height);
		float	mono_pixel_width = (font_width / 16);
		float	mono_pixel_height = (font_height / 16);

		// for each char, find the uv start location and set the
		// mono-spaced width and height in normalized screen units
		for (int char_index = 0; char_index < 256; char_index++) {
			UOffsetTable[ char_index ] = (float)((char_index % 16) * mono_pixel_width) / font_width;
			VOffsetTable[ char_index ] = (float)((char_index / 16) * mono_pixel_height) / font_height;
			UWidthTable[ char_index ] = mono_pixel_width / font_width;
			CharWidthTable[ char_index ] = static_cast<unsigned char>(mono_pixel_width);
		}
		VHeight = mono_pixel_height / font_height;
		CharHeight = static_cast<unsigned char>(mono_pixel_height);

		// convert the just created mon-spaced font to proportional (optional)

		_surface = surface;
		surface = nullptr;
		if (CharHeight <= 8) {
			Add_Accented_Characters( _surface );
		}
		Make_Proportional( _surface );
	}

	// create the texture
	if ( _surface ) {
		Texture = NEW_REF(TextureClass,(_surface,TextureClass::MIP_LEVELS_1));
		REF_PTR_RELEASE(_surface);
	}

	// return SUCCESS!
	return true;
}


/***********************************************************************************************
 *                                                                                             *
 * Font3DInstanceClass::Font3DInstanceClass -- constructor											     *
 *                                                                                             *
 * Constructs and load a Targa font image to create a texture matetial								  *
 *                                                                                             *
 ***********************************************************************************************/
Font3DInstanceClass::Font3DInstanceClass( const char *filename )
{
	FontData = WW3DAssetManager::Get_Instance()->Get_Font3DData( filename);
	MonoSpacing = 0.0f;
	Scale = 1.0f;
	SpaceSpacing = FontData->Char_Width('H') / 2.0f;
	InterCharSpacing = 1;
	Build_Cached_Tables();
}

/***********************************************************************************************
 *                                                                                             *
 * Font3DInstanceClass::~Font3DInstanceClass -- destructor																	  *
 *                                                                                             *
 ***********************************************************************************************/
Font3DInstanceClass::~Font3DInstanceClass(void)
{
	REF_PTR_RELEASE(FontData);
}

/*
**
*/
void	Font3DInstanceClass::Set_Mono_Spaced( void )
{
	MonoSpacing = float(FontData->Char_Width('W') + 1);
	Build_Cached_Tables();
}

void	Font3DInstanceClass::Build_Cached_Tables()
{
	// Rebuild the cached tables
	for (int a=0;a<256;++a) {
		float width = (float)FontData->Char_Width(unichar_t(a));
		if ( a == ' ' ) {
			width = SpaceSpacing;
		}

		ScaledWidthTable[a] = Scale * width;
		if (MonoSpacing != 0.0f) {
			ScaledSpacingTable[a] = Scale * MonoSpacing;
		} else {
			ScaledSpacingTable[a] = Scale * (width + InterCharSpacing);
		}
	}
	ScaledHeight = WWMath::Floor(Scale * (float)FontData->Char_Height('A'));
}

/***********************************************************************************************
 *                                                                                             *
 * Font3DInstanceClass::String_Screen_Width( char *test_str )									        *
 *                                                                                             *
 * Finds the normalized screenspace width of a character string - useful for checking before   *
 * printing to avoid overflowing the screen.																	  *                                                                                             *
 ***********************************************************************************************/
float	Font3DInstanceClass::String_Width( const unichar_t *test_str )
{
	float width = 0.0;
	for (; *test_str; test_str++) {
		width += Char_Spacing(*test_str);
	}

	return width;
}

float	Font3DInstanceClass::String_Width( const char *test_str )
{
	float width = 0.0;
	for (; *test_str; test_str++) {
		width += Char_Spacing(*test_str);
	}

	return width;
}

