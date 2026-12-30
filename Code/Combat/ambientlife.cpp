/*
** Command & Conquer Renegade(tm)
** Copyright 2026 OpenW3D Contributors.
**
** This program is free software: you can redistribute it and/or modify
** it under the terms of the GNU General Public License as published by
** the Free Software Foundation, either version 3 of the License, or
** (at your option) any later version.
**
** This program is distributed in the hope that it will be useful,
** but WITHOUT ANY WARRANTY; without even the implied warranty of
** MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
** GNU General Public License for more details.
**
** You should have received a copy of the GNU General Public License
** along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

/*
** Ambient life (see ambientlife.h, the rules in rhi/rhi_ambient_life.h and docs/RHI_DESIGN.md "Ambient life").
** Every effect is a plain ParticleEmitterClass in the physics scene, like the surface effects, with a picture drawn
** here once per level: the Vulkan backend then fades them against the world and lights the alpha-blended ones like
** any particle. Nothing here touches the game state, the network or the saved game.
*/

#include "ambientlife.h"
#include "assetmgr.h"
#include "backgroundmgr.h"
#include "rhi/rhi.h"
#include "dx8wrapper.h"
#include "rhi/rhi_ambient_life.h"
#include "rhi/rhi_impact_effects.h"
#include "rhi/rhi_enhancements.h"
#include "rhi/rhi_live_options.h"
#include "combat.h"
#include "ccamera.h"
#include "pscene.h"
#include "phys.h"
#include "physcoltest.h"
#include "vehicle.h"
#include "vehiclephys.h"
#include "wheel.h"
#include "surfaceeffects.h"
#include "WeatherMgr.h"
#include "timemgr.h"
#include "crandom.h"
#include "part_emt.h"
#include "part_buf.h"
#include "segline.h"
#include "ww3d.h"
#include "texture.h"
#include "surfaceclass.h"
#include "v3_rnd.h"
#include "w3d_file.h"
#include "wwdebug.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

// rhi_ambient_life.h mirrors w3d_file.h W3D_SURFACE_TYPES.
#define AMBIENT_SAME_SURFACE( name ) static_assert( int( AMBIENT_SURFACE_##name ) == int( SURFACE_TYPE_##name ), #name )
AMBIENT_SAME_SURFACE( LIGHT_METAL );
AMBIENT_SAME_SURFACE( HEAVY_METAL );
AMBIENT_SAME_SURFACE( WATER );
AMBIENT_SAME_SURFACE( SAND );
AMBIENT_SAME_SURFACE( DIRT );
AMBIENT_SAME_SURFACE( MUD );
AMBIENT_SAME_SURFACE( GRASS );
AMBIENT_SAME_SURFACE( CONCRETE );
AMBIENT_SAME_SURFACE( ROCK );
AMBIENT_SAME_SURFACE( SNOW );
AMBIENT_SAME_SURFACE( TIBERIUM_FIELD );
AMBIENT_SAME_SURFACE( FOLIAGE_PERMEABLE );
#undef AMBIENT_SAME_SURFACE

// rhi_impact_effects.h mirrors w3d_file.h W3D_SURFACE_TYPES and the SurfaceEffectsManager hitter types.
#define IMPACT_SAME_SURFACE( name ) static_assert( int( IMPACT_SURFACE_##name ) == int( SURFACE_TYPE_##name ), #name )
IMPACT_SAME_SURFACE( LIGHT_METAL );
IMPACT_SAME_SURFACE( HEAVY_METAL );
IMPACT_SAME_SURFACE( WATER );
IMPACT_SAME_SURFACE( SAND );
IMPACT_SAME_SURFACE( DIRT );
IMPACT_SAME_SURFACE( MUD );
IMPACT_SAME_SURFACE( GRASS );
IMPACT_SAME_SURFACE( WOOD );
IMPACT_SAME_SURFACE( CONCRETE );
IMPACT_SAME_SURFACE( FLESH );
IMPACT_SAME_SURFACE( ROCK );
IMPACT_SAME_SURFACE( SNOW );
IMPACT_SAME_SURFACE( ICE );
IMPACT_SAME_SURFACE( DEFAULT );
IMPACT_SAME_SURFACE( GLASS );
IMPACT_SAME_SURFACE( CLOTH );
IMPACT_SAME_SURFACE( TIBERIUM_FIELD );
IMPACT_SAME_SURFACE( FOLIAGE_PERMEABLE );
IMPACT_SAME_SURFACE( WATER_PERMEABLE );
IMPACT_SAME_SURFACE( TIBERIUM_WATER );
IMPACT_SAME_SURFACE( TIBERIUM_WATER_PERMEABLE );
IMPACT_SAME_SURFACE( UNDERWATER_DIRT );
IMPACT_SAME_SURFACE( UNDERWATER_TIBERIUM_DIRT );
#undef IMPACT_SAME_SURFACE
static_assert( int( IMPACT_HITTER_BULLET ) == int( SurfaceEffectsManager::HITTER_TYPE_BULLET ), "bullet" );
static_assert( int( IMPACT_HITTER_BULLET_SHOTGUN ) == int( SurfaceEffectsManager::HITTER_TYPE_BULLET_SHOTGUN ), "shotgun" );
static_assert( int( IMPACT_HITTER_BULLET_SILENCED ) == int( SurfaceEffectsManager::HITTER_TYPE_BULLET_SILENCED ), "silenced" );
static_assert( int( IMPACT_HITTER_BULLET_SNIPER ) == int( SurfaceEffectsManager::HITTER_TYPE_BULLET_SNIPER ), "sniper" );

namespace {

/*
** Pictures, drawn once per level (A8R8G8B8, one level: small enough not to need mips).
** The emitters draw triangles, as the game's own: pointgr.cpp maps a cell onto a triangle inscribed in it, UVs (0.5, 0),
** (0, 0.866), (1, 0.866), so each picture is drawn inside that triangle's incircle (Tri_Picture); a picture filling the
** whole cell came out as straight-edged triangles cut out of it.
*/
TextureClass * PuffTexture = nullptr;		// soft round puff (dust), white
TextureClass * SparkTexture = nullptr;		// hot point with a glow, white
TextureClass * LeafTexture = nullptr;		// 2x2: four leaves of different shape and colour
TextureClass * BirdTexture = nullptr;		// 2x2: a bird's silhouette, wings up, level, down, level
TextureClass * WispTexture = nullptr;		// ragged, soft puff with no edge (impact dust): overlapping ones read as one cloud
TextureClass * ChipTexture = nullptr;		// 2x2: four small angular shards (impact chips, clods, splinters), white
TextureClass * RingTexture = nullptr;		// a strip, soft across its width: the ring on water (a line loop, u across the line)

float Smooth( float a, float b, float x )
{
	const float t = std::min( std::max( ( x - a ) / ( b - a ), 0.0f ), 1.0f );
	return t * t * ( 3.0f - 2.0f * t );
}

// Cheap value noise for the puff's ragged edge (repeatable).
float Hash( int x, int y )
{
	unsigned int h = unsigned( x ) * 374761393u + unsigned( y ) * 668265263u;
	h = ( h ^ ( h >> 13 ) ) * 1274126177u;
	return float( ( h ^ ( h >> 16 ) ) & 0xFFFF ) / 65535.0f;
}

float Value_Noise( float x, float y )
{
	const int ix = int( std::floor( x ) ), iy = int( std::floor( y ) );
	const float fx = x - float( ix ), fy = y - float( iy );
	const float sx = fx * fx * ( 3.0f - 2.0f * fx ), sy = fy * fy * ( 3.0f - 2.0f * fy );
	const float a = Hash( ix, iy ), b = Hash( ix + 1, iy ), c = Hash( ix, iy + 1 ), d = Hash( ix + 1, iy + 1 );
	return ( a + ( b - a ) * sx ) + ( ( c + ( d - c ) * sx ) - ( a + ( b - a ) * sx ) ) * sy;
}

unsigned int Pack( float r, float g, float b, float a )
{
	auto byte = []( float v ) { return unsigned( std::min( std::max( v, 0.0f ), 1.0f ) * 255.0f + 0.5f ); };
	return ( byte( a ) << 24 ) | ( byte( r ) << 16 ) | ( byte( g ) << 8 ) | byte( b );
}

// pixel( u, v, rgba ): u, v in 0..1 over the whole picture, v down. OPENW3D_AMBIENT_DUMP=1 writes each picture as
// ambient_<size>_<n>.tga into the game folder.
template <class F> TextureClass * Make_Texture( int size, F pixel )
{
	static int dumped = 0;
	SurfaceClass * surface = NEW_REF( SurfaceClass, ( size, size, WW3D_FORMAT_A8R8G8B8, SurfaceClass::POOL_SYSTEMMEM ) );
	int pitch = 0;
	unsigned char * bits = (unsigned char *)surface->Lock( &pitch );
	if ( bits == nullptr ) {
		REF_PTR_RELEASE( surface );
		return nullptr;
	}
	for ( int y = 0; y < size; y++ ) {
		unsigned int * row = (unsigned int *)( bits + y * pitch );
		for ( int x = 0; x < size; x++ ) {
			float c[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
			pixel( ( float( x ) + 0.5f ) / float( size ), ( float( y ) + 0.5f ) / float( size ), c );
			row[x] = Pack( c[0], c[1], c[2], c[3] );
		}
	}
	surface->Unlock();
	if ( getenv( "OPENW3D_AMBIENT_DUMP" ) != nullptr && DX8Wrapper::_Get_D3D_Device8() != nullptr ) {
		char path[64];
		snprintf( path, sizeof( path ), "ambient_%d_%d.tga", size, dumped++ );
		DX8Wrapper::_Get_D3D_Device8()->SaveSurfaceToFile( path, RHI_IFF_TGA, surface->Peek_D3D_Surface() );
	}
	TextureClass * texture = new TextureClass( surface, TextureClass::MIP_LEVELS_1 );		// (with mips the sprites showed a flat square)
	REF_PTR_RELEASE( surface );
	texture->Set_U_Addr_Mode( TextureClass::TEXTURE_ADDRESS_CLAMP );
	texture->Set_V_Addr_Mode( TextureClass::TEXTURE_ADDRESS_CLAMP );
	return texture;
}

// Where a pixel lies in its cell's picture: u, v over the whole texture (cells x cells pictures), x, y in -1..1 over the
// incircle of the triangle the cell is drawn on (x right, y down; beyond 1 outside it), cell = its index.
void Tri_Picture( float u, float v, int cells, float & x, float & y, int & cell )
{
	const float n = float( cells );
	const int cu = std::min( int( u * n ), cells - 1 ), cv = std::min( int( v * n ), cells - 1 );
	cell = cv * cells + cu;
	const float lu = u * n - float( cu ), lv = v * n - float( cv );
	x = ( lu - AMBIENT_TRI_CENTRE_U ) / AMBIENT_TRI_INRADIUS;
	y = ( lv - AMBIENT_TRI_CENTRE_V ) / AMBIENT_TRI_INRADIUS;
}

// Distance from p to the segment a-b, and where along it (0..1).
float Segment_Distance( float px, float py, float ax, float ay, float bx, float by, float & t )
{
	const float dx = bx - ax, dy = by - ay;
	t = std::min( std::max( ( ( px - ax ) * dx + ( py - ay ) * dy ) / ( dx * dx + dy * dy ), 0.0f ), 1.0f );
	const float ex = px - ( ax + dx * t ), ey = py - ( ay + dy * t );
	return std::sqrt( ex * ex + ey * ey );
}

void Make_Textures( void )
{
	if ( PuffTexture != nullptr ) {
		return;
	}
	PuffTexture = Make_Texture( 128, []( float u, float v, float * c ) {
		float x, y;
		int cell;
		Tri_Picture( u, v, 1, x, y, cell );
		const float r = std::sqrt( x * x + y * y );
		const float n = 0.6f * Value_Noise( u * 6.0f, v * 6.0f ) + 0.4f * Value_Noise( u * 13.0f + 7.0f, v * 13.0f + 3.0f );
		const float edge = 1.0f - Smooth( 0.35f + 0.35f * n, 1.0f, r );
		c[0] = c[1] = c[2] = 0.9f + 0.1f * n;
		c[3] = edge * ( 0.65f + 0.35f * n );
	} );
	SparkTexture = Make_Texture( 64, []( float u, float v, float * c ) {
		float x, y;
		int cell;
		Tri_Picture( u, v, 1, x, y, cell );
		const float r2 = x * x + y * y;
		const float core = std::exp( -r2 * 22.0f ), glow = std::exp( -r2 * 5.0f ) * 0.35f;
		c[0] = c[1] = c[2] = std::min( core + glow, 1.0f );
		c[3] = c[0];
	} );
	// Four leaves: green, olive, yellow, brown; lens shaped, each turned differently, a darker midrib.
	LeafTexture = Make_Texture( 256, []( float u, float v, float * c ) {
		static const float colors[4][3] = { { 0.32f, 0.45f, 0.16f }, { 0.45f, 0.44f, 0.18f }, { 0.70f, 0.58f, 0.20f }, { 0.48f, 0.30f, 0.14f } };
		static const float turns[4] = { 0.5f, -0.4f, 1.1f, -1.0f };
		static const float widths[4] = { 0.36f, 0.28f, 0.42f, 0.32f };
		float lx, ly;
		int cell;
		Tri_Picture( u, v, 2, lx, ly, cell );
		const float cs = std::cos( turns[cell] ), sn = std::sin( turns[cell] );
		const float x = lx * cs - ly * sn, y = lx * sn + ly * cs;
		const float half = widths[cell] * std::max( 1.0f - ( x / 0.8f ) * ( x / 0.8f ), 0.0f );
		const float inside = 1.0f - Smooth( half - 0.05f, half + 0.02f, std::fabs( y ) );
		const float rib = 1.0f - 0.35f * ( 1.0f - Smooth( 0.0f, 0.035f, std::fabs( y ) ) ) * ( std::fabs( x ) < 0.75f ? 1.0f : 0.0f );
		const float shade = 0.85f + 0.15f * Value_Noise( u * 20.0f, v * 20.0f );
		c[0] = colors[cell][0] * rib * shade;
		c[1] = colors[cell][1] * rib * shade;
		c[2] = colors[cell][2] * rib * shade;
		c[3] = inside;
	} );
	// A bird seen from below or the side: a small body and two bent wings; the four cells are a wing beat.
	BirdTexture = Make_Texture( 256, []( float u, float v, float * c ) {
		static const float elbow[4] = { 0.30f, 0.06f, -0.16f, 0.06f };
		static const float tip[4] = { 0.55f, 0.10f, -0.42f, 0.10f };
		float x, y;
		int cell;
		Tri_Picture( u, v, 2, x, y, cell );
		x *= 1.12f;		// (wing tips inside the circle)
		y *= -1.12f;	// up
		const float ax = std::fabs( x );
		float t1 = 0.0f, t2 = 0.0f;
		const float d1 = Segment_Distance( ax, y, 0.04f, 0.0f, 0.45f, elbow[cell], t1 );
		const float d2 = Segment_Distance( ax, y, 0.45f, elbow[cell], 0.92f, tip[cell], t2 );
		const float wing = std::min( d1 - ( 0.10f - 0.03f * t1 ), d2 - ( 0.07f - 0.05f * t2 ) );
		const float body = std::sqrt( ( x / 0.20f ) * ( x / 0.20f ) + ( ( y + 0.02f ) / 0.08f ) * ( ( y + 0.02f ) / 0.08f ) ) - 1.0f;
		const float shape = std::min( wing, body * 0.08f );
		c[0] = 0.10f;
		c[1] = 0.10f;
		c[2] = 0.11f;
		c[3] = 1.0f - Smooth( -0.015f, 0.02f, shape );
	} );
	// Wisp: density falls off from the middle all the way to the rim, broken up by two octaves of noise that also bend
	// the falloff, so no circle shows and a few overlapping wisps make one ragged cloud.
	WispTexture = Make_Texture( 128, []( float u, float v, float * c ) {
		float x, y;
		int cell;
		Tri_Picture( u, v, 1, x, y, cell );
		const float r = std::sqrt( x * x + y * y );
		const float n1 = Value_Noise( u * 5.0f + 11.0f, v * 5.0f + 5.0f );
		const float n2 = Value_Noise( u * 14.0f + 3.0f, v * 14.0f + 17.0f );
		const float n = 0.65f * n1 + 0.35f * n2;
		const float fall = 1.0f - Smooth( 0.0f, 1.0f, r + 0.45f * ( n - 0.5f ) );
		c[0] = c[1] = c[2] = 0.85f + 0.15f * n;
		c[3] = fall * ( 0.45f + 0.55f * Smooth( 0.2f, 0.7f, n ) ) * 1.25f;
	} );
	// Shards: irregular polygons (five corners at uneven radii), a lighter face and a darker one so they glint as they spin.
	ChipTexture = Make_Texture( 128, []( float u, float v, float * c ) {
		float x, y;
		int cell;
		Tri_Picture( u, v, 2, x, y, cell );
		const float r = std::sqrt( x * x + y * y );
		const int corners = 4;
		const float step = 2.0f * WWMATH_PI / float( corners );
		float a = std::atan2( y, x ) + float( cell ) * 1.3f;
		while ( a < 0.0f ) {
			a += 2.0f * WWMATH_PI;
		}
		const int k = int( a / step ) % corners;
		const float ra = 0.3f + 0.7f * Hash( cell, k ), rb = 0.3f + 0.7f * Hash( cell, ( k + 1 ) % corners );		// (uneven: long sharp shards)
		const float t = std::min( std::max( a / step - std::floor( a / step ), 0.0f ), 1.0f );
		const float edge = ra + ( rb - ra ) * t;
		const float inside = 1.0f - Smooth( edge - 0.06f, edge, r );
		const float face = x * 0.7f - y * 0.7f + float( cell ) * 0.3f > 0.0f ? 1.0f : 0.72f;
		c[0] = c[1] = c[2] = face;
		c[3] = inside;
	} );
	// Ring: bright in the middle of the line's width, soft to both edges.
	RingTexture = Make_Texture( 64, []( float u, float, float * c ) {
		const float d = std::fabs( u - 0.5f ) * 2.0f;
		c[0] = c[1] = c[2] = 1.0f;
		c[3] = 1.0f - Smooth( 0.2f, 1.0f, d );
	} );
}

void Release_Textures( void )
{
	REF_PTR_RELEASE( PuffTexture );
	REF_PTR_RELEASE( SparkTexture );
	REF_PTR_RELEASE( LeafTexture );
	REF_PTR_RELEASE( BirdTexture );
	REF_PTR_RELEASE( WispTexture );
	REF_PTR_RELEASE( ChipTexture );
	REF_PTR_RELEASE( RingTexture );
}

/*
** Emitters.
*/
struct EmitterSetup
{
	float Rate = 1.0f;
	int Burst = 1;
	int MaxParticles = 0;			// 0: endless
	int BufferSize = -1;
	float Life = 1.0f;
	Vector3 BaseVelocity = Vector3( 0, 0, 0 );
	Vector3Randomizer * PositionRandom = nullptr;
	Vector3Randomizer * VelocityRandom = nullptr;
	Vector3 Acceleration = Vector3( 0, 0, 0 );
	Vector3 Color = Vector3( 1, 1, 1 );
	Vector3 ColorEnd = Vector3( 1, 1, 1 );
	Vector3 ColorRandom = Vector3( 0, 0, 0 );
	// Opacity: rises to OpacityPeak at OpacityRise (share of the life), back to 0 at the end.
	float OpacityPeak = 1.0f;
	float OpacityRise = 0.0f;
	float SizeStart = 1.0f;
	float SizeEnd = 1.0f;
	float SizeRandom = 0.0f;
	float Spin = 0.0f;				// random spin, turns a second
	float FrameStart = 0.0f;
	float FrameEnd = 0.0f;
	float FrameRandom = 0.0f;
	TextureClass * Texture = nullptr;
	bool Additive = false;
	int FrameMode = W3D_EMITTER_FRAME_MODE_1x1;
};

// The sprite presets with the particle's colour and opacity (the presets themselves leave the gradient off).
ShaderClass Sprite_Shader( bool additive )
{
	ShaderClass shader = additive ? ShaderClass::_PresetAdditiveSpriteShader : ShaderClass::_PresetAlphaSpriteShader;
	shader.Set_Primary_Gradient( ShaderClass::GRADIENT_MODULATE );
	return shader;
}

ParticleEmitterClass * Make_Emitter( const EmitterSetup & s )
{
	ParticlePropertyStruct<Vector3> color = {};
	float color_times[1] = { s.Life };
	Vector3 color_values[1] = { s.ColorEnd };
	color.Start = s.Color;
	color.Rand = s.ColorRandom;
	color.NumKeyFrames = 1;
	color.KeyTimes = color_times;
	color.Values = color_values;

	ParticlePropertyStruct<float> opacity = {};
	float opacity_times[2] = { std::max( s.OpacityRise * s.Life, 0.001f ), s.Life };
	float opacity_values[2] = { s.OpacityPeak, 0.0f };
	opacity.Start = s.OpacityRise > 0.0f ? 0.0f : s.OpacityPeak;
	opacity.NumKeyFrames = s.OpacityRise > 0.0f ? 2 : 1;
	opacity.KeyTimes = s.OpacityRise > 0.0f ? opacity_times : opacity_times + 1;
	opacity.Values = s.OpacityRise > 0.0f ? opacity_values : opacity_values + 1;

	ParticlePropertyStruct<float> size = {};
	float size_times[1] = { s.Life };
	// Sizes are the picture's width: a triangle particle of size s has its incircle (the picture) 2 s across.
	float size_values[1] = { s.SizeEnd / AMBIENT_TRI_PICTURE_PER_SIZE };
	size.Start = s.SizeStart / AMBIENT_TRI_PICTURE_PER_SIZE;
	size.Rand = s.SizeRandom / AMBIENT_TRI_PICTURE_PER_SIZE;
	size.NumKeyFrames = 1;
	size.KeyTimes = size_times;
	size.Values = size_values;

	ParticlePropertyStruct<float> rotation = {};
	rotation.Rand = s.Spin;

	ParticlePropertyStruct<float> frames = {};
	float frame_times[1] = { s.Life };
	float frame_values[1] = { s.FrameEnd };
	frames.Start = s.FrameStart;
	frames.Rand = s.FrameRandom;
	frames.NumKeyFrames = s.FrameEnd != s.FrameStart ? 1 : 0;
	frames.KeyTimes = frame_times;
	frames.Values = frame_values;

	ParticlePropertyStruct<float> blur = {};

	ParticleEmitterClass * emitter = new ParticleEmitterClass( s.Rate, s.Burst, s.PositionRandom, s.BaseVelocity, s.VelocityRandom, 0.0f, 0.0f,
		color, opacity, size, rotation, s.Spin > 0.0f ? 1.0f : 0.0f, frames, blur, s.Acceleration, s.Life, s.Texture,
		Sprite_Shader( s.Additive ),
		s.MaxParticles, s.BufferSize, false, W3D_EMITTER_RENDER_MODE_TRI_PARTICLES, s.FrameMode );
	emitter->Set_Name( "AmbientLife" );
	return emitter;
}

void Add_To_Scene( ParticleEmitterClass * emitter, const Matrix3D & tm )
{
	emitter->Set_Transform( tm );
	emitter->Start();
	PhysicsSceneClass::Get_Instance()->Add_Render_Object( emitter );
}

void Remove_From_Scene( ParticleEmitterClass * emitter )
{
	if ( emitter == nullptr ) {
		return;
	}
	emitter->Stop();
	if ( emitter->Peek_Scene() != nullptr ) {
		PhysicsSceneClass::Get_Instance()->Remove_Render_Object( emitter );
	}
}

// One-shot emitters (sparks, flocks): they remove themselves when done; kept here to count them.
struct OneShots
{
	std::vector<ParticleEmitterClass *> List;

	int Alive( void )
	{
		for ( size_t i = 0; i < List.size(); ) {
			if ( List[i]->Peek_Scene() == nullptr ) {
				List[i]->Release_Ref();
				List[i] = List.back();
				List.pop_back();
			} else {
				++i;
			}
		}
		return int( List.size() );
	}

	void Add( ParticleEmitterClass * emitter, const Matrix3D & tm )
	{
		emitter->Enable_Remove_On_Complete( true );
		Add_To_Scene( emitter, tm );
		List.push_back( emitter );		// keeps the reference
	}

	void Clear( void )
	{
		for ( ParticleEmitterClass * emitter : List ) {
			Remove_From_Scene( emitter );
			emitter->Release_Ref();
		}
		List.clear();
	}
};

OneShots Sparks;
OneShots Flocks;
OneShots ImpactLeads;		// the longest-lived emitter of each impact package (its count is the packages alive)
OneShots ImpactParts;		// the other emitters of the packages

// The ring of a hit on water: a closed line loop on the surface that grows and fades (rhi_impact_effects.h).
struct ImpactRing
{
	SegmentedLineClass * Line = nullptr;
	Vector3 Centre = Vector3( 0, 0, 0 );
	float Age = 0.0f;
	float Scale = 1.0f;
};
std::vector<ImpactRing> Rings;
bool ImpactsWereOn = false;
int ImpactsThisFrame = 0;
const int RING_POINTS = 32;

// The dust trail of one vehicle.
struct VehicleDust
{
	int Id = 0;
	ParticleEmitterClass * Emitter = nullptr;
	AmbientDust Ground = AmbientDust::NONE;
	float LastSeen = 0.0f;		// AmbientTime
	float Retired = -1.0f;		// AmbientTime it stopped for good (the vehicle is gone), -1 while alive
	Vector3 LastPosition = Vector3( 0, 0, 0 );
	bool HasLastPosition = false;
};

std::vector<VehicleDust> Dusts;
float AmbientTime = 0.0f;		// s since the level started (only while the option is on)

// Wind drift around the camera.
ParticleEmitterClass * LeafEmitter = nullptr;
ParticleEmitterClass * DriftDustEmitter = nullptr;
AmbientDrift DriftGround = AmbientDrift::NONE;
AmbientDrift DriftDustKind = AmbientDrift::NONE;		// the colour DriftDustEmitter has
float NextProbe = 0.0f;
bool Outdoors = false;
Vector3 GroundPoint( 0, 0, 0 );
bool GroundValid = false;
int ProbeSurface = -1;

float LastFlock = 0.0f;
float FlockDelay = AMBIENT_FLOCK_FIRST_DELAY;
bool WasOn = false;

const float DUST_LIFE = 3.2f;		// s (rhi_ambient_life.h budgets it)

float Env_Float( const char * name, float fallback )
{
	const char * text = getenv( name );
	return text != nullptr && text[0] != 0 ? float( atof( text ) ) : fallback;
}

bool Cast( const Vector3 & from, const Vector3 & to, Vector3 & point, int & surface )
{
	if ( COMBAT_SCENE == nullptr ) {
		return false;
	}
	CastResultStruct result;
	LineSegClass ray( from, to );
	PhysRayCollisionTestClass test( ray, &result, TERRAIN_ONLY_COLLISION_GROUP, COLLISION_TYPE_PROJECTILE );
	COMBAT_SCENE->Cast_Ray( test );
	if ( result.StartBad || result.Fraction >= 1.0f || test.CollidedPhysObj == nullptr ) {
		return false;
	}
	ray.Compute_Point( result.Fraction, &point );
	surface = result.SurfaceType;
	return true;
}

Vector3 Wind_Velocity( void )
{
	float heading = 0.0f, speed = 0.0f, variability = 0.0f;
	WeatherMgrClass::Get_Wind( heading, speed, variability );
	const float h = DEG_TO_RADF( heading ) + 0.5f * WWMATH_PI;		// as WindClass::Update
	const float s = Ambient_Wind_Speed( speed );
	return Vector3( std::cos( h ) * s, std::sin( h ) * s, 0.0f );
}

void Dust_Color( AmbientDust ground, Vector3 & color )
{
	float rgb[3];
	Ambient_Dust_Color( ground, rgb );
	color.Set( rgb[0], rgb[1], rgb[2] );
}

ParticleEmitterClass * Make_Vehicle_Dust( AmbientDust ground )
{
	EmitterSetup s;
	s.Rate = AMBIENT_DUST_MAX_RATE;
	s.BufferSize = AMBIENT_DUST_MAX_PARTICLES;
	s.Life = DUST_LIFE;
	s.BaseVelocity.Set( 0.0f, 0.0f, 1.1f );
	s.PositionRandom = new Vector3SolidBoxRandomizer( Vector3( 0.8f, 1.1f, 0.15f ) );
	s.VelocityRandom = new Vector3SolidBoxRandomizer( Vector3( 1.3f, 1.3f, 0.45f ) );
	s.Acceleration.Set( 0.0f, 0.0f, 0.25f );
	Dust_Color( ground, s.Color );
	s.ColorEnd = s.Color;
	s.ColorRandom.Set( 0.04f, 0.04f, 0.04f );
	s.OpacityPeak = ground == AmbientDust::GRASS ? 0.5f : 0.8f;
	s.OpacityRise = 0.12f;
	s.SizeStart = 1.2f;
	s.SizeEnd = 3.8f;
	s.SizeRandom = 0.4f;
	s.Spin = 0.15f;
	s.Texture = PuffTexture;
	return Make_Emitter( s );
}

void Retire_Dust( VehicleDust & dust )
{
	if ( dust.Emitter != nullptr ) {
		dust.Emitter->Stop();
	}
	if ( dust.Retired < 0.0f ) {
		dust.Retired = AmbientTime;
	}
}

void Clear_Impacts( void )
{
	ImpactLeads.Clear();
	ImpactParts.Clear();
	for ( ImpactRing & ring : Rings ) {
		if ( ring.Line->Peek_Scene() != nullptr ) {
			PhysicsSceneClass::Get_Instance()->Remove_Render_Object( ring.Line );
		}
		REF_PTR_RELEASE( ring.Line );
	}
	Rings.clear();
}

// The ambient life parts (everything but the impact packages, which have their own option).
void Clear_Ambient( void )
{
	for ( VehicleDust & dust : Dusts ) {
		Remove_From_Scene( dust.Emitter );
		REF_PTR_RELEASE( dust.Emitter );
	}
	Dusts.clear();
	Sparks.Clear();
	Flocks.Clear();
	Remove_From_Scene( LeafEmitter );
	REF_PTR_RELEASE( LeafEmitter );
	Remove_From_Scene( DriftDustEmitter );
	REF_PTR_RELEASE( DriftDustEmitter );
	DriftGround = AmbientDrift::NONE;
	DriftDustKind = AmbientDrift::NONE;
	GroundValid = false;
	Outdoors = false;
	NextProbe = 0.0f;
}

// What lies under and over the camera, four times a second.
void Probe( const Vector3 & eye )
{
	if ( AmbientTime < NextProbe ) {
		return;
	}
	NextProbe = AmbientTime + 0.25f;
	int surface = -1;
	Vector3 point;
	GroundValid = Cast( eye + Vector3( 0, 0, 0.5f ), eye - Vector3( 0, 0, 60.0f ), point, surface );
	if ( GroundValid ) {
		GroundPoint = point;
	}
	int above = -1;
	Vector3 roof;
	Outdoors = GroundValid && !Cast( eye + Vector3( 0, 0, 0.5f ), eye + Vector3( 0, 0, 70.0f ), roof, above );
	DriftGround = GroundValid ? Ambient_Drift_Ground( surface ) : AmbientDrift::NONE;
	ProbeSurface = GroundValid ? surface : -1;
}

// OPENW3D_AMBIENT_LOG=1: once a second what the camera's probe found, into _ambient.log in the game folder.
void Log_State( const Vector3 & eye )
{
	static const bool wanted = getenv( "OPENW3D_AMBIENT_LOG" ) != nullptr;
	static float next = 0.0f;
	if ( next > AmbientTime + 1.0f ) {
		next = AmbientTime;		// (a new level)
	}
	if ( !wanted || AmbientTime < next ) {
		return;
	}
	next = AmbientTime + 1.0f;
	static FILE * file = fopen( "_ambient.log", "w" );
	if ( file == nullptr ) {
		return;
	}
	const Vector3 wind = Wind_Velocity();
	fprintf( file, "t %.1f eye %.1f %.1f %.1f ground %d %.1f %.1f %.1f surface %d outdoors %d drift %d wind %.1f %.1f leaves %d dust %d "
		"flocks %d vehicles %d\n", AmbientTime, eye.X, eye.Y, eye.Z, int( GroundValid ), GroundPoint.X, GroundPoint.Y, GroundPoint.Z,
		ProbeSurface, int( Outdoors ), int( DriftGround ), wind.X, wind.Y, LeafEmitter != nullptr ? ( LeafEmitter->Peek_Buffer() ? LeafEmitter->Peek_Buffer()->Get_Particle_Count() : -2 ) : -1,
		DriftDustEmitter != nullptr ? ( DriftDustEmitter->Peek_Buffer() ? DriftDustEmitter->Peek_Buffer()->Get_Particle_Count() : -2 ) : -1, int( Flocks.List.size() ), int( Dusts.size() ) );
	// The first time: where leaves would blow (grass, foliage ground), on a 10 m grid around the camera.
	static bool scanned = false;
	if ( !scanned ) {
		scanned = true;
		for ( float y = -200.0f; y <= 200.0f; y += 10.0f ) {
			for ( float x = -200.0f; x <= 200.0f; x += 10.0f ) {
				Vector3 point;
				int surface = -1;
				const Vector3 top( eye.X + x, eye.Y + y, eye.Z + 150.0f );
				if ( Cast( top, top - Vector3( 0, 0, 400.0f ), point, surface ) && Ambient_Drift_Ground( surface ) == AmbientDrift::LEAVES ) {
					fprintf( file, "leaves ground %.0f %.0f %.1f surface %d\n", point.X, point.Y, point.Z, surface );
				}
			}
		}
	}
	fflush( file );
}

void Update_Drift( CameraClass * camera, const Vector3 & eye )
{
	const Vector3 wind = Wind_Velocity();
	const float wind_speed = wind.Length();
	// Born ahead of the camera and upwind of it, so they cross the view.
	Vector3 centre = GroundValid ? GroundPoint : eye - Vector3( 0, 0, 1.7f );
	centre.Z += 0.6f;		// (above the ground: see Vehicle_Moved)
	Vector3 ahead = -camera->Get_Transform().Get_Z_Vector();
	ahead.Z = 0.0f;
	if ( ahead.Length2() > 1e-4f ) {
		ahead.Normalize();
		centre += ahead * ( AMBIENT_DRIFT_AHEAD * AMBIENT_DRIFT_RADIUS );
	}
	if ( wind_speed > 0.01f ) {
		centre -= wind * ( 0.35f * AMBIENT_DRIFT_RADIUS / wind_speed );
	}
	Matrix3D tm( true );
	tm.Set_Translation( centre );

	const float leaf_rate = Ambient_Drift_Rate( DriftGround == AmbientDrift::LEAVES ? AmbientDrift::LEAVES : AmbientDrift::NONE, Outdoors, wind_speed );
	if ( leaf_rate > 0.0f && LeafEmitter == nullptr ) {
		EmitterSetup s;
		s.Rate = 36.0f;
		s.BufferSize = AMBIENT_LEAF_MAX_PARTICLES;
		s.Life = AMBIENT_LEAF_LIFE;
		s.BaseVelocity = wind * 0.85f + Vector3( 0, 0, 0.9f );
		s.PositionRandom = new Vector3SolidBoxRandomizer( Vector3( AMBIENT_DRIFT_RADIUS, AMBIENT_DRIFT_RADIUS, 0.4f ) );
		s.VelocityRandom = new Vector3SolidBoxRandomizer( Vector3( 1.0f, 1.0f, 0.7f ) );
		s.Acceleration.Set( 0.0f, 0.0f, -0.32f );
		s.ColorRandom.Set( 0.08f, 0.08f, 0.05f );
		s.OpacityPeak = 1.0f;
		s.OpacityRise = 0.08f;
		s.SizeStart = 0.45f;
		s.SizeEnd = 0.45f;
		s.SizeRandom = 0.1f;
		s.Spin = 1.4f;
		s.FrameRandom = 4.0f;
		s.FrameMode = W3D_EMITTER_FRAME_MODE_2x2;
		s.Texture = LeafTexture;
		LeafEmitter = Make_Emitter( s );
		Add_To_Scene( LeafEmitter, tm );
	}
	if ( LeafEmitter != nullptr ) {
		LeafEmitter->Set_Transform( tm );
		LeafEmitter->Set_Base_Velocity( wind * 0.85f + Vector3( 0, 0, 0.9f ) );
		if ( leaf_rate > 0.0f ) {
			LeafEmitter->Set_Emission_Rate( leaf_rate );
			if ( LeafEmitter->Is_Stopped() ) {
				LeafEmitter->Start();
			}
		} else {
			LeafEmitter->Stop();
		}
	}

	const AmbientDrift dust_kind = DriftGround == AmbientDrift::DUST || DriftGround == AmbientDrift::SNOW ? DriftGround : AmbientDrift::NONE;
	const float dust_rate = Ambient_Drift_Rate( dust_kind, Outdoors, wind_speed );
	if ( dust_rate > 0.0f && DriftDustEmitter != nullptr && dust_kind != DriftDustKind ) {
		// Another ground (dust, snow): a new emitter in its colour (Reset_Colors on a running emitter gave a pink haze).
		Remove_From_Scene( DriftDustEmitter );
		REF_PTR_RELEASE( DriftDustEmitter );
	}
	if ( dust_rate > 0.0f && DriftDustEmitter == nullptr ) {
		EmitterSetup s;
		s.Rate = 8.0f;
		s.BufferSize = AMBIENT_DRIFT_DUST_MAX_PARTICLES;
		s.Life = AMBIENT_DRIFT_DUST_LIFE;
		s.BaseVelocity = wind;
		s.PositionRandom = new Vector3SolidBoxRandomizer( Vector3( AMBIENT_DRIFT_RADIUS, AMBIENT_DRIFT_RADIUS, 0.3f ) );
		s.VelocityRandom = new Vector3SolidBoxRandomizer( Vector3( 0.6f, 0.6f, 0.15f ) );
		s.BaseVelocity.Z = 0.35f;
		s.Acceleration.Set( 0.0f, 0.0f, 0.08f );
		s.OpacityPeak = 0.45f;
		s.OpacityRise = 0.3f;
		s.SizeStart = 2.0f;
		s.SizeEnd = 4.5f;
		s.SizeRandom = 0.6f;
		s.Spin = 0.05f;
		s.Texture = PuffTexture;
		Dust_Color( dust_kind == AmbientDrift::SNOW ? AmbientDust::SNOW : AmbientDust::SAND, s.Color );
		s.ColorEnd = s.Color;
		DriftDustEmitter = Make_Emitter( s );
		DriftDustKind = dust_kind;
		Add_To_Scene( DriftDustEmitter, tm );
	}
	if ( DriftDustEmitter != nullptr ) {
		DriftDustEmitter->Set_Transform( tm );
		DriftDustEmitter->Set_Base_Velocity( wind + Vector3( 0, 0, 0.35f ) );
		if ( dust_rate > 0.0f ) {
			DriftDustEmitter->Set_Emission_Rate( dust_rate );
			if ( DriftDustEmitter->Is_Stopped() ) {
				DriftDustEmitter->Start();
			}
		} else {
			DriftDustEmitter->Stop();
		}
	}
}

// A flock crossing the sky near the camera, at right angles to the wind's side or at random.
void Send_Flock( CameraClass * camera, const Vector3 & eye, bool in_view )
{
	const int count = Ambient_Flock_Size( FreeRandom.Get_Float( 0.0f, 1.0f ) );
	const float height = Ambient_Flock_Height( FreeRandom.Get_Float( 0.0f, 1.0f ) );
	const float ground = GroundValid ? GroundPoint.Z : eye.Z - 1.7f;
	float angle = FreeRandom.Get_Float( 0.0f, 2.0f * WWMATH_PI );
	float side = FreeRandom.Get_Float( -45.0f, 45.0f );
	Vector3 view_dir( 1, 0, 0 );
	if ( in_view && camera != nullptr ) {
		// (capture runs) across the view at 25 m, from left to right
		view_dir = -camera->Get_Transform().Get_Z_Vector();
		view_dir.Z = 0.0f;
		view_dir.Normalize();
		angle = std::atan2( -view_dir.X, view_dir.Y );
		side = 25.0f;
	}
	const Vector3 dir( std::cos( angle ), std::sin( angle ), 0.0f );
	const Vector3 across( -dir.Y, dir.X, 0.0f );
	const float approach = in_view ? 25.0f : 0.5f * AMBIENT_FLOCK_SPEED * AMBIENT_FLOCK_LIFE;
	Vector3 start = eye - dir * approach + ( in_view ? view_dir * side : across * side );
	start.Z = in_view ? eye.Z + 8.0f : std::max( ground + height, eye.Z + 12.0f );

	EmitterSetup s;
	s.Rate = 50.0f;
	s.Burst = count;
	s.MaxParticles = count;
	s.BufferSize = count;
	s.Life = AMBIENT_FLOCK_LIFE;
	s.BaseVelocity = dir * AMBIENT_FLOCK_SPEED;
	s.PositionRandom = new Vector3SolidBoxRandomizer( Vector3( 7.0f, 7.0f, 2.5f ) );
	s.VelocityRandom = new Vector3SolidBoxRandomizer( Vector3( 0.5f, 0.5f, 0.25f ) );
	s.OpacityPeak = 1.0f;
	s.OpacityRise = 0.04f;
	s.SizeStart = 1.6f;
	s.SizeEnd = 1.6f;
	s.SizeRandom = 0.3f;
	s.FrameEnd = Ambient_Flock_Frame_End( AMBIENT_FLOCK_LIFE );
	s.FrameRandom = 4.0f;
	s.FrameMode = W3D_EMITTER_FRAME_MODE_2x2;
	s.Texture = BirdTexture;
	Matrix3D tm( true );
	tm.Set_Translation( start );
	Flocks.Add( Make_Emitter( s ), tm );
}

/*
** Impact effects (rhi_impact_effects.h): the package of a bullet hit's surface next to the game's own emitter.
*/

// OPENW3D_IMPACT_EFFECTS_SIZE: a multiplier on every package's size and speed (0.25..3, default 1), for tuning and
// for players who want them smaller.
float Impact_Size( void )
{
	static const float size = std::min( std::max( Env_Float( "OPENW3D_IMPACT_EFFECTS_SIZE", 1.0f ), 0.25f ), 3.0f );
	return size;
}

int Render_Height( void )
{
	int w = 0, h = 0, bits = 0;
	bool windowed = false;
	WW3D::Get_Render_Target_Resolution( w, h, bits, windowed );
	return h;
}

Vector3 Color_Of( void ( *rule )( int, float[3] ), int surface )
{
	float rgb[3];
	rule( surface, rgb );
	return Vector3( rgb[0], rgb[1], rgb[2] );
}

bool Moonlit( void )
{
	return BackgroundMgrClass::Get_Light_Source_Type() == BackgroundMgrClass::LIGHT_SOURCE_TYPE_MOON;		// (as RhiWeather::night)
}

// What the water parts' colours are scaled by (Impact_Water_Light). OPENW3D_IMPACT_WATER_NIGHT: the night's level, 1 = as by day.
Vector3 Water_Light( void )
{
	static const float level = Env_Float( "OPENW3D_IMPACT_WATER_NIGHT", IMPACT_WATER_NIGHT_LEVEL );
	float rgb[3];
	Impact_Water_Light( Moonlit(), level, rgb );
	return Vector3( rgb[0], rgb[1], rgb[2] );
}

Vector3 Scaled( const Vector3 & a, const Vector3 & b )
{
	return Vector3( a.X * b.X, a.Y * b.Y, a.Z * b.Z );
}

// The ring's points: a closed loop of RING_POINTS segments, 3 cm over the water.
void Place_Ring( ImpactRing & ring )
{
	Vector3 points[RING_POINTS + 1];
	const float radius = Impact_Ring_Radius( ring.Age ) * ring.Scale;
	for ( int i = 0; i <= RING_POINTS; i++ ) {
		const float a = 2.0f * WWMATH_PI * float( i % RING_POINTS ) / float( RING_POINTS );
		points[i] = ring.Centre + Vector3( std::cos( a ) * radius, std::sin( a ) * radius, 0.03f );
	}
	ring.Line->Set_Points( RING_POINTS + 1, points );
	ring.Line->Set_Opacity( Impact_Ring_Opacity( ring.Age ) );
	ring.Line->Set_Width( IMPACT_RING_WIDTH * ring.Scale * ( 1.0f + 0.6f * ring.Age / IMPACT_RING_LIFE ) );
}

void Update_Rings( float frame )
{
	for ( size_t i = 0; i < Rings.size(); ) {
		ImpactRing & ring = Rings[i];
		ring.Age += frame;
		if ( ring.Age >= IMPACT_RING_LIFE ) {
			if ( ring.Line->Peek_Scene() != nullptr ) {
				PhysicsSceneClass::Get_Instance()->Remove_Render_Object( ring.Line );
			}
			REF_PTR_RELEASE( ring.Line );
			Rings[i] = Rings.back();
			Rings.pop_back();
		} else {
			Place_Ring( ring );
			++i;
		}
	}
}

void Add_Ring( const Vector3 & centre, float scale, const Vector3 & color )
{
	ImpactRing ring;
	ring.Line = NEW_REF( SegmentedLineClass, () );
	ring.Centre = centre;
	ring.Scale = scale;
	ring.Line->Set_Texture( RingTexture );
	ring.Line->Set_Texture_Mapping_Mode( SegLineRendererClass::UNIFORM_WIDTH_TEXTURE_MAP );
	ring.Line->Set_Shader( Sprite_Shader( false ) );		// alpha-blended, as the spray (see Impact_Hit)
	ring.Line->Set_Color( color );
	ring.Line->Set_Noise_Amplitude( 0.0f );
	ring.Line->Set_Subdivision_Levels( 0 );
	ring.Line->Set_Merge_Intersections( false );
	ring.Line->Set_End_Caps( false );
	Place_Ring( ring );
	PhysicsSceneClass::Get_Instance()->Add_Render_Object( ring.Line );
	Rings.push_back( ring );		// keeps the reference
}

// A one-shot burst of 'count' particles.
void Burst_Setup( EmitterSetup & s, int count, float life )
{
	s.Rate = 50.0f;
	s.Burst = count;
	s.MaxParticles = count;
	s.BufferSize = count;
	s.Life = life;
}

void Impact_Hit( int surface_type, int hitter_type, const Matrix3D & tm )
{
	const ImpactPackage package = Impact_Package( surface_type );
	const float weapon = Impact_Weapon_Scale( hitter_type );
	const Vector3 point = tm.Get_Translation();
	float distance = 0.0f;
	float pixels_per_metre = 0.0f;
	if ( COMBAT_CAMERA != nullptr ) {
		distance = ( COMBAT_CAMERA->Get_Position() - point ).Length();
		const float tan_half = std::tan( 0.5f * COMBAT_CAMERA->Get_Vertical_FOV() );
		if ( tan_half > 0.0f ) {
			pixels_per_metre = float( Render_Height() ) / ( 2.0f * tan_half );
		}
	}
	if ( !Impact_Wanted( true, package, weapon, distance, ImpactLeads.Alive(), ImpactsThisFrame ) ) {
		return;
	}
	ImpactsThisFrame++;
	const ImpactCounts counts = Impact_Counts( package, weapon );
	const float base = weapon * Impact_Size();
	const float width = ( package == ImpactPackage::WATER ? IMPACT_MIST_SIZE_END : IMPACT_DUST_SIZE_END ) * base;
	const float size = base * Impact_Distance_Growth( distance, width, pixels_per_metre );
	const Vector3 up( 0.0f, 0.0f, 1.0f );
	// The hit's tm looks into the surface: its Z axis is the surface normal (bullet.cpp Look_At).
	const Vector3 normal = package == ImpactPackage::WATER ? up : tm.Get_Z_Vector();
	const Vector3 dust_color = Color_Of( Impact_Dust_Color, surface_type );
	const Vector3 chip_color = Color_Of( Impact_Chip_Color, surface_type );

	if ( package == ImpactPackage::WATER ) {
		// The column: droplets thrown up, falling back under gravity, and soft white mist rising a little and spreading.
		const Vector3 water_color = Scaled( dust_color, Water_Light() );
		EmitterSetup spray;
		Burst_Setup( spray, counts.Spray, IMPACT_SPRAY_LIFE );
		spray.BaseVelocity = up * ( IMPACT_SPRAY_SPEED * std::sqrt( size ) );
		spray.PositionRandom = new Vector3SolidSphereRandomizer( 0.06f * size );
		spray.VelocityRandom = new Vector3SolidBoxRandomizer( Vector3( 0.7f, 0.7f, 1.6f ) * std::sqrt( size ) );
		spray.Acceleration.Set( 0.0f, 0.0f, -9.8f );
		spray.OpacityPeak = 1.0f;
		spray.SizeStart = IMPACT_SPRAY_SIZE * size;
		spray.SizeEnd = IMPACT_SPRAY_SIZE * 0.6f * size;
		spray.SizeRandom = 0.03f * size;
		spray.Texture = SparkTexture;		// a soft round point
		// Water parts are alpha-blended and lit like the dust; that light is relative to the authored look, so the night's
		// level is already in their colour (Impact_Water_Light).
		spray.Color = water_color;
		spray.ColorEnd = water_color;
		EmitterSetup mist;
		Burst_Setup( mist, counts.Mist, IMPACT_MIST_LIFE );
		mist.BaseVelocity = up * ( 1.4f * std::sqrt( size ) );
		mist.PositionRandom = new Vector3SolidBoxRandomizer( Vector3( 0.08f, 0.08f, 0.2f ) * size );
		mist.VelocityRandom = new Vector3SolidBoxRandomizer( Vector3( 0.5f, 0.5f, 0.9f ) * std::sqrt( size ) );
		mist.Acceleration.Set( 0.0f, 0.0f, -1.5f );
		mist.OpacityPeak = 0.75f;
		mist.Color = water_color;
		mist.ColorEnd = water_color;
		mist.OpacityRise = 0.06f;
		mist.SizeStart = IMPACT_MIST_SIZE_START * size;
		mist.SizeEnd = IMPACT_MIST_SIZE_END * size;
		mist.SizeRandom = 0.15f * size;
		mist.Spin = 0.2f;
		mist.Texture = WispTexture;
		Matrix3D place( true );
		place.Set_Translation( point + up * ( 0.1f * size ) );
		ImpactLeads.Add( Make_Emitter( mist ), place );
		ImpactParts.Add( Make_Emitter( spray ), place );
		if ( counts.Ring ) {
			Add_Ring( point, size, Scaled( Color_Of( Impact_Dust_Color, IMPACT_SURFACE_WATER ), Water_Light() ) );
		}
		return;
	}

	// Dust: a fast burst off the surface that slows (rises a little) and spreads, then fades; born half a puff off the
	// surface so the RT particle light's corner rays do not start inside it (see Vehicle_Moved).
	const bool ground = package == ImpactPackage::GROUND;
	const bool snow = package == ImpactPackage::SNOW;
	EmitterSetup dust;
	Burst_Setup( dust, counts.Dust, IMPACT_DUST_LIFE );
	dust.BaseVelocity = ( normal * ( ground ? 0.7f : 1.0f ) + up * ( ground ? 1.1f : 0.35f ) ) * ( IMPACT_DUST_SPEED * std::sqrt( size ) );
	dust.PositionRandom = new Vector3SolidSphereRandomizer( 0.08f * size );
	dust.VelocityRandom = new Vector3SolidSphereRandomizer( 0.7f * std::sqrt( size ) );
	dust.Acceleration.Set( 0.0f, 0.0f, snow ? -0.6f : 0.25f );
	dust.Color = dust_color;
	dust.ColorEnd = dust_color;
	dust.ColorRandom.Set( 0.04f, 0.04f, 0.04f );
	dust.OpacityPeak = package == ImpactPackage::WOOD ? 0.6f : 0.9f;
	dust.OpacityRise = 0.05f;
	dust.SizeStart = IMPACT_DUST_SIZE_START * size;
	dust.SizeEnd = IMPACT_DUST_SIZE_END * size;
	dust.SizeRandom = 0.15f * size;
	dust.Spin = 0.25f;
	dust.Texture = WispTexture;

	// Chips, clods or splinters on ballistic paths, spinning.
	EmitterSetup chips;
	Burst_Setup( chips, counts.Chips, IMPACT_CHIP_LIFE );
	chips.BaseVelocity = ( normal * 0.6f + up * ( ground ? 0.8f : 0.3f ) ) * ( IMPACT_CHIP_SPEED * std::sqrt( size ) );
	chips.PositionRandom = new Vector3SolidSphereRandomizer( 0.04f * size );
	chips.VelocityRandom = new Vector3SolidSphereRandomizer( 0.6f * IMPACT_CHIP_SPEED * std::sqrt( size ) );
	chips.Acceleration.Set( 0.0f, 0.0f, -9.8f );
	chips.Color = chip_color;
	chips.ColorEnd = chip_color;
	chips.ColorRandom.Set( 0.05f, 0.05f, 0.05f );
	chips.OpacityPeak = 1.0f;
	chips.SizeStart = IMPACT_CHIP_SIZE * ( ground ? 1.3f : 1.0f ) * ( package == ImpactPackage::WOOD ? 1.4f : 1.0f ) * size;
	chips.SizeEnd = chips.SizeStart;
	chips.SizeRandom = 0.4f * chips.SizeStart;
	chips.Spin = 3.0f;
	chips.FrameRandom = 4.0f;
	chips.FrameMode = W3D_EMITTER_FRAME_MODE_2x2;
	chips.Texture = ChipTexture;

	Matrix3D dust_place( true );
	dust_place.Set_Translation( point + normal * ( 0.35f * size ) );
	Matrix3D chip_place( true );
	chip_place.Set_Translation( point + normal * 0.04f );
	ImpactLeads.Add( Make_Emitter( dust ), dust_place );
	ImpactParts.Add( Make_Emitter( chips ), chip_place );
}

} // namespace

bool AmbientLife::On( void )
{
	const char * env = getenv( Rhi_Enhancement_Info( RhiEnhancement::AMBIENT_LIFE ).env );
	return Env_Switch_On( env != nullptr && env[0] != 0 ? env : nullptr, Rhi_Get_Enhancement( RhiEnhancement::AMBIENT_LIFE ) );
}

bool AmbientLife::Impacts_On( void )
{
	const char * env = getenv( Rhi_Enhancement_Info( RhiEnhancement::IMPACT_EFFECTS ).env );
	return Env_Switch_On( env != nullptr && env[0] != 0 ? env : nullptr, Rhi_Get_Enhancement( RhiEnhancement::IMPACT_EFFECTS ) );
}

void AmbientLife::Update( CameraClass * camera )
{
	const bool can = camera != nullptr && PhysicsSceneClass::Get_Instance() != nullptr;
	const bool on = can && On();
	const bool impacts = can && Impacts_On();
	if ( !impacts && ImpactsWereOn ) {
		Clear_Impacts();
	}
	ImpactsWereOn = impacts;
	ImpactsThisFrame = 0;
	if ( !on ) {
		if ( WasOn ) {
			Clear_Ambient();
		}
		WasOn = false;
	}
	if ( !on && !impacts ) {
		return;
	}
	Make_Textures();
	if ( PuffTexture == nullptr || SparkTexture == nullptr || LeafTexture == nullptr || BirdTexture == nullptr ||
		WispTexture == nullptr || ChipTexture == nullptr || RingTexture == nullptr ) {
		WasOn = false;
		ImpactsWereOn = false;
		return;
	}
	const float frame = TimeManager::Get_Frame_Seconds();
	if ( impacts ) {
		Update_Rings( frame );
		ImpactLeads.Alive();
		ImpactParts.Alive();
	}
	if ( !on ) {
		return;
	}
	if ( !WasOn ) {
		LastFlock = AmbientTime;
		FlockDelay = Env_Float( "OPENW3D_AMBIENT_FLOCK_DELAY", AMBIENT_FLOCK_FIRST_DELAY );
	}
	WasOn = true;
	AmbientTime += frame;

	// Dust of vehicles that no longer report (gone, or not drawn): stop it, drop it when its last puff has faded.
	for ( size_t i = 0; i < Dusts.size(); ) {
		VehicleDust & dust = Dusts[i];
		if ( dust.Retired < 0.0f && AmbientTime - dust.LastSeen > 0.5f ) {
			Retire_Dust( dust );
		}
		if ( dust.Retired >= 0.0f && AmbientTime - dust.Retired > DUST_LIFE + 0.5f ) {
			Remove_From_Scene( dust.Emitter );
			REF_PTR_RELEASE( dust.Emitter );
			Dusts[i] = Dusts.back();
			Dusts.pop_back();
		} else {
			++i;
		}
	}

	const Vector3 eye = camera->Get_Position();
	Probe( eye );
	Update_Drift( camera, eye );
	Log_State( eye );

	// (OPENW3D_AMBIENT_FLOCK_DELAY: when the first flock comes; captures set it and get it across the view)
	const bool in_view = getenv( "OPENW3D_AMBIENT_FLOCK_DELAY" ) != nullptr;
	if ( Ambient_Flock_Wanted( true, Outdoors || in_view, Flocks.Alive(), AmbientTime - LastFlock, FlockDelay ) ) {
		Send_Flock( camera, eye, in_view );
		LastFlock = AmbientTime;
		FlockDelay = Ambient_Flock_Delay( FreeRandom.Get_Float( 0.0f, 1.0f ) );
	}
	Sparks.Alive();
}

void AmbientLife::Vehicle_Moved( VehicleGameObj * vehicle )
{
	if ( !WasOn || vehicle == nullptr || vehicle->Peek_Vehicle_Phys() == nullptr || PuffTexture == nullptr ) {
		return;
	}
	VehiclePhysClass * phys = vehicle->Peek_Vehicle_Phys();

	// The ground under the wheels that touch it: the dustiest, and where they touch it.
	AmbientDust ground = AmbientDust::NONE;
	Vector3 sum( 0, 0, 0 );
	int touching = 0;
	if ( !vehicle->Is_Stealthed() ) {
		for ( int i = 0; i < phys->Get_Wheel_Count(); i++ ) {
			SuspensionElementClass * wheel = phys->Peek_Wheel( i );
			if ( wheel == nullptr || !wheel->Get_Flag( SuspensionElementClass::INCONTACT ) ) {
				continue;
			}
			const AmbientDust kind = Ambient_Dust_Ground( wheel->Get_Contact_Surface() );
			if ( kind == AmbientDust::NONE ) {
				continue;
			}
			if ( Ambient_Dust_Amount( kind ) > Ambient_Dust_Amount( ground ) ) {
				ground = kind;
			}
			sum += wheel->Get_Contact_Point();
			touching++;
		}
	}

	const int id = vehicle->Get_ID();
	VehicleDust * dust = nullptr;
	for ( VehicleDust & d : Dusts ) {
		if ( d.Id == id && d.Retired < 0.0f ) {
			dust = &d;
			break;
		}
	}
	if ( dust == nullptr ) {
		if ( touching == 0 ) {
			return;
		}
		Dusts.push_back( VehicleDust() );
		dust = &Dusts.back();
		dust->Id = id;
	}

	// The speed over the ground: the physics' velocity, or how far it moved since the last frame (vehicles a cinematic
	// or a script carries have no velocity of their own).
	Vector3 velocity;
	phys->Get_Velocity( &velocity );
	velocity.Z = 0.0f;
	const Vector3 position = vehicle->Get_Transform().Get_Translation();
	const float frame = TimeManager::Get_Frame_Seconds();
	if ( dust->HasLastPosition && frame > 0.0f ) {
		Vector3 moved = ( position - dust->LastPosition ) * ( 1.0f / frame );
		moved.Z = 0.0f;
		if ( moved.Length2() > velocity.Length2() && moved.Length() < 60.0f ) {		// (not a teleport)
			velocity = moved;
		}
	}
	dust->LastPosition = position;
	dust->HasLastPosition = true;
	dust->LastSeen = AmbientTime;
	const float speed = velocity.Length();
	const float rate = touching > 0 ? Ambient_Dust_Rate( ground, speed ) : 0.0f;
	if ( rate <= 0.0f ) {
		if ( dust->Emitter != nullptr ) {
			dust->Emitter->Stop();
		}
		return;
	}

	// Behind the wheels: puffs are born a little back from where they touch, on the side away from the motion.
	// Born about half a puff above the ground: the RT particle light shades a sprite by a sun ray from each corner, and
	// corners under the ground came out black.
	Vector3 place = sum * ( 1.0f / float( touching ) );
	place -= velocity * ( 0.12f );
	place.Z += 0.7f;
	Matrix3D tm( true );
	tm.Rotate_Z( std::atan2( velocity.Y, velocity.X ) );
	tm.Set_Translation( place );

	if ( dust->Emitter != nullptr && dust->Ground != ground ) {
		// Another ground: the old trail fades out on its own emitter, a new one starts.
		Retire_Dust( *dust );
		VehicleDust next;
		next.Id = id;
		next.LastSeen = AmbientTime;
		next.LastPosition = position;
		next.HasLastPosition = true;
		Dusts.push_back( next );
		dust = &Dusts.back();
	}
	if ( dust->Emitter == nullptr ) {
		dust->Ground = ground;
		dust->Emitter = Make_Vehicle_Dust( ground );
		Add_To_Scene( dust->Emitter, tm );
	} else {
		dust->Emitter->Set_Transform( tm );
		if ( dust->Emitter->Is_Stopped() ) {
			dust->Emitter->Start();
		}
	}
	dust->Emitter->Set_Emission_Rate( rate );
}

bool AmbientLife::Spawn_Dimmed_Splash( const char * emitter_name, int surface_type, int hitter_type, const Matrix3D & tm )
{
	if ( !ImpactsWereOn || !Impact_Dims_Game_Splash( Moonlit(), surface_type, hitter_type ) ) {
		return false;
	}
	RenderObjClass * model = WW3DAssetManager::Get_Instance()->Create_Render_Obj( emitter_name );
	if ( model == nullptr || model->Class_ID() != RenderObjClass::CLASSID_PARTICLEEMITTER ) {
		REF_PTR_RELEASE( model );
		return false;
	}
	ParticleEmitterClass * emitter = static_cast<ParticleEmitterClass *>( model );
	const Vector3 light = Water_Light();
	ParticlePropertyStruct<Vector3> colors = {};
	emitter->Get_Color_Key_Frames( colors );		// (allocates the key arrays)
	colors.Start = Scaled( colors.Start, light );
	colors.Rand = Scaled( colors.Rand, light );
	for ( unsigned int i = 0; i < colors.NumKeyFrames; i++ ) {
		colors.Values[i] = Scaled( colors.Values[i], light );
	}
	emitter->Reset_Colors( colors );		// (before its first particle: on a running emitter it gives a pink haze)
	delete [] colors.KeyTimes;
	delete [] colors.Values;
	ImpactParts.Add( emitter, tm );
	return true;
}

void AmbientLife::Surface_Hit( int surface_type, int hitter_type, const Matrix3D & tm )
{
	if ( ImpactsWereOn && ChipTexture != nullptr ) {
		Impact_Hit( surface_type, hitter_type, tm );
	}
	if ( !WasOn || SparkTexture == nullptr ) {
		return;
	}
	const bool lead = hitter_type == SurfaceEffectsManager::HITTER_TYPE_BULLET || hitter_type == SurfaceEffectsManager::HITTER_TYPE_BULLET_SHOTGUN ||
		hitter_type == SurfaceEffectsManager::HITTER_TYPE_BULLET_SILENCED || hitter_type == SurfaceEffectsManager::HITTER_TYPE_BULLET_SNIPER;
	const int count = Ambient_Spark_Count( true, surface_type, lead );
	if ( count <= 0 || Sparks.Alive() >= AMBIENT_MAX_SPARK_BURSTS ) {
		return;
	}
	if ( COMBAT_CAMERA != nullptr && ( COMBAT_CAMERA->Get_Position() - tm.Get_Translation() ).Length() > AMBIENT_SPARK_MAX_DISTANCE ) {
		return;
	}
	// The hit's tm looks into the surface: its Z axis is the surface normal (bullet.cpp Look_At).
	const Vector3 normal = tm.Get_Z_Vector();
	EmitterSetup s;
	s.Rate = 50.0f;
	s.Burst = count;
	s.MaxParticles = count;
	s.BufferSize = count;
	s.Life = AMBIENT_SPARK_LIFE;
	s.BaseVelocity = normal * ( 0.55f * AMBIENT_SPARK_SPEED );
	s.PositionRandom = new Vector3SolidSphereRandomizer( 0.04f );
	s.VelocityRandom = new Vector3SolidSphereRandomizer( AMBIENT_SPARK_SPEED );
	s.Acceleration.Set( 0.0f, 0.0f, -9.8f );
	s.Color.Set( 1.0f, 0.85f, 0.45f );
	s.ColorEnd.Set( 0.9f, 0.28f, 0.05f );
	s.OpacityPeak = 1.0f;
	s.SizeStart = 0.24f;
	s.SizeEnd = 0.08f;
	s.SizeRandom = 0.06f;
	s.Texture = SparkTexture;
	s.Additive = true;
	Matrix3D place( true );
	place.Set_Translation( tm.Get_Translation() + normal * 0.03f );
	Sparks.Add( Make_Emitter( s ), place );
}

void AmbientLife::Shutdown( void )
{
	Clear_Ambient();
	Clear_Impacts();
	Release_Textures();
	WasOn = false;
	ImpactsWereOn = false;
	AmbientTime = 0.0f;
}
