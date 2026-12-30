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
#include "transientlights.h"
#include "transientlights_scale.h"
#include "aircraft_lamp.h"
#include "headlight_place.h"
#include "timemgr.h"
#include "dx8wrapper.h"
#include "phys.h"
#include "pscene.h"
#include "light.h"
#include "rhi/rhi.h"
#include "rendobj.h"
#include "combat.h"
#include "ccamera.h"
#include "part_emt.h"
#include "texture.h"
#include "shader.h"
#include "animobj.h"
#include "gameobjmanager.h"
#include "physicalgameobj.h"
#include "vehicle.h"
#include "dazzle.h"
#include "aabox.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>

namespace
{
	struct Light
	{
		Vector3 Pos;
		Vector3 Color;
		float Radius;
		float Born;
		float Life;
	};
	std::vector<Light> Lights;
	std::vector<Light> FrameLights;		// for one submitted frame

	struct Headlight
	{
		const void *Owner;
		Vector3 Pos, Direction, Color;
		float Range;
		float Born;
		float Start = 0.15f;		// share of the range at full strength
		float SpotCos = 0.82f;	// 35 degrees to each side, soft towards the edge
	};
	std::vector<Headlight> Headlights;
	std::vector<Headlight> Spots;		// this frame's: the headlights and the lamps of aircraft
	const size_t MAX_HEADLIGHT_BEAMS = 10;		// the nearest ones; each costs a shadow ray per pixel it reaches
	const size_t MAX_LIGHTS = 48;		// RT_MAX_DYNAMIC_LIGHTS in vk_raytrace.cpp

	std::string Lower(const char *text)
	{
		std::string s = text != nullptr ? text : "";
		for (char &c : s) {
			c = char(tolower((unsigned char)c));
		}
		return s;
	}

	bool Has(const std::string &s, const char *word)
	{
		return s.find(word) != std::string::npos;
	}

	// "ion" alone would match every "explosion".
	bool Ion(const std::string &s)
	{
		return Has(s, "ioncannon") || Has(s, "ion_cannon") || Has(s, "ion cannon") || Has(s, "ion_beacon");
	}

	// Mean colour per animation cell of the textures glowing emitters use (hdtex/build_fx_colors.py).
	struct CellColors
	{
		const char *Texture;
		int Grid;
		std::vector<float> Rgb;
	};
	const CellColors CELL_COLORS[] = {
#include "effectcolors.inc"
	};

	float Luma(const Vector3 &c)
	{
		return c.X * 0.299f + c.Y * 0.587f + c.Z * 0.114f;
	}

	// Colour of the cells [first, last] of this texture split into grid x grid cells; white if unknown.
	Vector3 Texture_Color(const std::string &texture, int grid, int first, int last)
	{
		for (const CellColors &entry : CELL_COLORS) {
			if (texture != entry.Texture || entry.Grid != grid) {
				continue;
			}
			const int cells = grid * grid;
			Vector3 sum(0, 0, 0);
			int count = 0;
			for (int f = first; f <= last && count < cells; ++f, ++count) {
				const int c = ((f % cells) + cells) % cells;
				sum += Vector3(entry.Rgb[c * 3], entry.Rgb[c * 3 + 1], entry.Rgb[c * 3 + 2]);
			}
			return count > 0 ? sum / float(count) : Vector3(1, 1, 1);
		}
		return Vector3(1, 1, 1);
	}

	std::string Texture_Stem(TextureClass *texture)
	{
		std::string name = texture != nullptr ? Lower(texture->Get_Texture_Name()) : "";
		const size_t slash = name.find_last_of("/\\");
		if (slash != std::string::npos) {
			name = name.substr(slash + 1);
		}
		const size_t dot = name.find_last_of('.');
		return dot != std::string::npos ? name.substr(0, dot) : name;
	}

	// The glowing (additive or screen-blended) emitters of a model: their colour keys times the colour of
	// the texture cells they animate through, each weighted by its brightness.
	void Accumulate_Emitters(RenderObjClass *obj, Vector3 &sum, float &weight, int depth)
	{
		if (obj == nullptr || depth > 8) {
			return;
		}
		if (obj->Class_ID() == RenderObjClass::CLASSID_PARTICLEEMITTER) {
			ParticleEmitterClass *emitter = static_cast<ParticleEmitterClass *>(obj);
			const ShaderClass shader = emitter->Get_Shader();
			const int dst = shader.Get_Dst_Blend_Func();
			if (dst == ShaderClass::DSTBLEND_ONE || dst == ShaderClass::DSTBLEND_ONE_MINUS_SRC_COLOR) {
				ParticlePropertyStruct<Vector3> colors;
				emitter->Get_Color_Key_Frames(colors);
				Vector3 color = colors.Start;
				for (unsigned i = 0; i < colors.NumKeyFrames; ++i) {
					color += colors.Values[i];
				}
				color /= float(colors.NumKeyFrames + 1);
				delete [] colors.KeyTimes;
				delete [] colors.Values;

				ParticlePropertyStruct<float> frames;
				emitter->Get_Frame_Key_Frames(frames);
				float lo = frames.Start, hi = frames.Start;
				for (unsigned i = 0; i < frames.NumKeyFrames; ++i) {
					lo = std::min(lo, frames.Values[i]);
					hi = std::max(hi, frames.Values[i]);
				}
				delete [] frames.KeyTimes;
				delete [] frames.Values;

				TextureClass *texture = emitter->Get_Texture();
				const int grid = 1 << std::min(std::max(emitter->Get_Frame_Mode(), 0), 4);
				const Vector3 texel = Texture_Color(Texture_Stem(texture), grid, int(floorf(lo)), int(floorf(hi)));
				if (texture != nullptr) {
					texture->Release_Ref();
				}
				const Vector3 c(color.X * texel.X, color.Y * texel.Y, color.Z * texel.Z);
				const float w = Luma(c);
				sum += c * w;
				weight += w;
			}
		}
		for (int i = 0; i < obj->Get_Num_Sub_Objects(); ++i) {
			RenderObjClass *sub = obj->Get_Sub_Object(i);
			Accumulate_Emitters(sub, sum, weight, depth + 1);
			if (sub != nullptr) {
				sub->Release_Ref();
			}
		}
	}

	// The effect's colour (brightest channel 1), cached per model; false if it has no glowing emitter.
	bool Effect_Color(RenderObjClass *model, Vector3 &out)
	{
		static std::map<std::string, std::pair<bool, Vector3>> cache;
		if (model == nullptr || model->Get_Name() == nullptr) {
			return false;
		}
		const std::string key = Lower(model->Get_Name());
		auto it = cache.find(key);
		if (it == cache.end()) {
			Vector3 sum(0, 0, 0);
			float weight = 0.0f;
			Accumulate_Emitters(model, sum, weight, 0);
			std::pair<bool, Vector3> result(false, Vector3(1, 1, 1));
			if (weight > 1e-4f) {
				Vector3 c = sum / weight;
				const float peak = std::max(c.X, std::max(c.Y, c.Z));
				if (peak > 1e-3f) {
					result = std::make_pair(true, c / peak);
				}
			}
			it = cache.emplace(key, result).first;
			if (getenv("OPENW3D_FLASH_LOG") != nullptr) {
				if (FILE *log = fopen("_flashlights.log", "a")) {
					fprintf(log, "%s: %s %.2f %.2f %.2f\n", key.c_str(), result.first ? "effect" : "none",
						result.second.X, result.second.Y, result.second.Z);
					fclose(log);
				}
			}
		}
		out = it->second.second;
		return it->second.first;
	}

	float Strength(void)
	{
		static const float strength = getenv("OPENW3D_FLASH_SCALE") ? std::max(float(atof(getenv("OPENW3D_FLASH_SCALE"))), 0.0f) : 1.0f;
		return strength;
	}
}

void TransientLights::Add(const Vector3 &pos, const Vector3 &color, float radius, float seconds)
{
	if (radius <= 0.0f || seconds <= 0.0f) {
		return;
	}
	Light light = { pos, color * Strength(), radius, TimeManager::Get_Total_Seconds(), seconds };
	if (Lights.size() >= MAX_LIGHTS) {
		// Replace the one closest to fading out.
		auto weakest = std::min_element(Lights.begin(), Lights.end(), [](const Light &a, const Light &b) {
			return a.Born + a.Life < b.Born + b.Life;
		});
		*weakest = light;
		return;
	}
	Lights.push_back(light);
}

void TransientLights::Add_Muzzle_Flash(const Vector3 &pos, const char *weapon_name)
{
	const std::string name = Lower(weapon_name);
	Vector3 color(1.2f, 0.85f, 0.45f);		// powder flash
	float radius = 7.0f;
	if (Has(name, "laser")) {
		color.Set(1.6f, 0.3f, 0.2f);
	} else if (Has(name, "volt") || Has(name, "pic") || Has(name, "rail") || Has(name, "particle") || Ion(name) || Has(name, "obelisk")) {
		color.Set(0.6f, 0.9f, 1.8f);
		radius = 9.0f;
	} else if (Has(name, "flame") || Has(name, "chem")) {
		color = Has(name, "chem") ? Vector3(0.7f, 1.5f, 0.4f) : Vector3(1.8f, 0.9f, 0.3f);
		radius = 9.0f;
	} else if (Has(name, "tank") || Has(name, "cannon") || Has(name, "artillery") || Has(name, "mrls") || Has(name, "rocket") || Has(name, "turret")) {
		radius = 12.0f;
		color *= 1.3f;
	} else if (Has(name, "silenced") || Has(name, "repair") || Has(name, "beacon") || Has(name, "c4")) {
		return;
	}
	Add(pos, color, radius, 0.07f);
}

void TransientLights::Add_Explosion(const Vector3 &pos, const char *explosion_name, float damage_radius, RenderObjClass *model)
{
	const std::string name = Lower(explosion_name);
	Vector3 color(1.3f, 0.8f, 0.35f);
	Vector3 effect;
	if (Effect_Color(model, effect)) {
		// The effect's hue at the default flash's brightness (a white flash a little warm: fire light).
		effect = effect * 0.85f + Vector3(1.0f, 0.75f, 0.45f) * 0.15f;
		color = effect * (Luma(color) / std::max(Luma(effect), 1e-3f));
	} else if (Has(name, "tiberium") || Has(name, "toxic") || Has(name, "bio")) {
		color.Set(0.5f, 1.1f, 0.3f);
	} else if (Ion(name)) {
		color.Set(0.6f, 0.9f, 1.5f);
	}
	// Heavy blasts light a larger area and brighter, capped (transientlights_scale.h).
	float radius = Explosion_Light_Radius(damage_radius);
	float life = Explosion_Light_Life(damage_radius);
	float height = Explosion_Light_Height(damage_radius);
	if (!Ion(name)) {
		color *= Explosion_Light_Gain(damage_radius);
	} else {
		height = EXPLOSION_LIGHT_MIN_HEIGHT;
		radius = 170.0f;		// the strike's burst
		life = 2.5f;
		color *= 1.8f;
	}
	if (Has(name, "harmless")) {
		radius *= 0.7f;
	}
	// Above the ground point, so the light reaches over the ground: a little for small blasts, in the fireball for heavy ones.
	Add(pos + Vector3(0.0f, 0.0f, height), color, radius, life);
}

void TransientLights::Add_Beam(const Vector3 &p0, const Vector3 &p1, const Vector3 &beam_color, float seconds)
{
	const float length = (p1 - p0).Length();
	if (length < 0.1f) {
		return;
	}
	Vector3 color = beam_color;
	const float peak = std::max(color.X, std::max(color.Y, color.Z));
	if (peak < 1e-3f) {
		return;
	}
	color /= peak;
	seconds = std::min(std::max(seconds, 0.1f), 1.5f);
	// Lights every ~7 m along the beam (at most 5), and the hit.
	const int count = std::min(std::max(int(length / 7.0f), 1), 5);
	for (int i = 0; i < count; ++i) {
		const float t = (i + 0.5f) / float(count + 1);
		Add(p0 + (p1 - p0) * t, color * 1.4f, 7.0f, seconds);
	}
	Add(p1 - (p1 - p0) * (0.4f / length), color * 3.0f, 10.0f, seconds);
}

void TransientLights::Add_Frame(const Vector3 &pos, const Vector3 &color, float radius)
{
	if (radius <= 0.0f || FrameLights.size() >= 4) {
		return;
	}
	Light light = { pos, color * Strength(), radius, 0.0f, 0.0f };
	FrameLights.push_back(light);
}

float	TransientLights::Get_Daylight( void )
{
	if ( COMBAT_SCENE == nullptr ) {
		return 0.0f;
	}
	Vector3 day = COMBAT_SCENE->Get_Ambient_Light();
	LightClass * sun = COMBAT_SCENE->Get_Sun_Light();
	if ( sun != nullptr ) {
		Vector3 diffuse( 0, 0, 0 );
		sun->Get_Diffuse( &diffuse );
		day += diffuse;
		sun->Release_Ref();
	}
	return ( day.X + day.Y + day.Z ) / 3.0f;
}

float	TransientLights::Get_Headlight_Need( void )
{
	return WWMath::Clamp( ( 1.2f - Get_Daylight() ) / 0.25f, 0.0f, 1.0f );
}

void TransientLights::Add_Headlight(const void *owner, const Vector3 &pos, const Vector3 &direction, const Vector3 &color, float range)
{
	const Headlight light = { owner, pos, direction, color, range, TimeManager::Get_Total_Seconds() };
	for (Headlight &known : Headlights) {
		if (known.Owner == owner) {
			known = light;
			return;
		}
	}
	Headlights.push_back(light);
}

Vector3	TransientLights::Lamp_Outside_Model( RenderObjClass * model, const Vector3 & pos, const Vector3 & axis )
{
	Vector3 lamp = pos;
	for ( int pass = 0; pass < 4; pass++ ) {
		float moved = 0.0f;
		for ( int i = 0; i < model->Get_Num_Sub_Objects(); i++ ) {
			RenderObjClass * sub = model->Get_Sub_Object( i );
			if ( sub == nullptr ) {
				continue;
			}
			// Hidden by the animation counts too (a muzzle flash mesh between shots).
			if ( sub->Class_ID() == RenderObjClass::CLASSID_MESH && !sub->Is_Hidden() && !sub->Is_Animation_Hidden() ) {
				Vector3 local_lamp, local_axis;
				Matrix3D::Inverse_Transform_Vector( sub->Get_Transform(), lamp, &local_lamp );
				Matrix3D::Inverse_Rotate_Vector( sub->Get_Transform(), axis, &local_axis );
				AABoxClass box;
				sub->Get_Obj_Space_Bounding_Box( box );
				const float exit = Box_Exit_Distance( &local_lamp.X, &local_axis.X, &box.Center.X, &box.Extent.X );
				if ( exit > 0.0f ) {
					lamp += axis * exit;
					moved += exit;
				}
			}
			sub->Release_Ref();
		}
		if ( moved == 0.0f ) {
			break;
		}
	}
	return lamp;
}

// Type name of a light sprite; nullptr for any other object.
static const char *Dazzle_Type_Name( RenderObjClass * obj )
{
	if ( obj == nullptr || obj->Class_ID() != RenderObjClass::CLASSID_DAZZLE ) {
		return nullptr;
	}
	return DazzleRenderObjClass::Get_Type_Name( static_cast<DazzleRenderObjClass *>( obj )->Get_Dazzle_Type() );
}

// OPENW3D_AIRCRAFT_LAMPS: strength of the aircraft lamps, 0 = none (the headlight beam an aircraft has at night stays).
static float Aircraft_Lamp_Strength( void )
{
	static const float strength = getenv( "OPENW3D_AIRCRAFT_LAMPS" ) != nullptr ?
		WWMath::Clamp( float( atof( getenv( "OPENW3D_AIRCRAFT_LAMPS" ) ) ), 0.0f, 8.0f ) : 1.0f;
	return strength;
}

// Whether the model is an aircraft with light sprites (aircraft_lamp.h).
static bool Has_Aircraft_Lamps( RenderObjClass * model )
{
	if ( model == nullptr || model->Class_ID() != RenderObjClass::CLASSID_HLOD ) {
		return false;
	}
	bool found = false;
	for ( int i = 0; i < model->Get_Num_Sub_Objects() && !found; i++ ) {
		RenderObjClass * sub = model->Get_Sub_Object( i );
		found = Aircraft_Lamp_Marks( Dazzle_Type_Name( sub ) );
		REF_PTR_RELEASE( sub );
	}
	return found;
}

/*
** The lamps of every aircraft near the eye: vehicles as well as the props of a mission's cinematics (M01's transports are such),
** so by the light sprites on the model, not by a vehicle's bones. A lamp shines while its sprite shows (blinking lights hide
** theirs, an Apache with its engine off has a black one).
*/
static void Add_Aircraft_Lamps( const Vector3 & eye, float night )
{
	const float strength = Aircraft_Lamp_Strength();
	if ( strength <= 0.0f ) {
		return;
	}
	for ( SLNode<BaseGameObj> * node = GameObjManager::Get_Game_Obj_List()->Head(); node != nullptr; node = node->Next() ) {
		PhysicalGameObj * obj = node->Data()->As_PhysicalGameObj();
		RenderObjClass * model = obj != nullptr ? obj->Peek_Model() : nullptr;
		if ( model == nullptr || !model->Is_Not_Hidden_At_All() || (model->Get_Position() - eye).Length2() > 250.0f * 250.0f ||
			!Has_Aircraft_Lamps( model ) ) {
			continue;
		}
		if ( obj->As_VehicleGameObj() != nullptr && obj->As_VehicleGameObj()->Is_Stealthed() ) {
			continue;
		}
		const Matrix3D & tm = model->Get_Transform();
		const size_t first = Spots.size();
		for ( int i = 0; i < model->Get_Num_Sub_Objects(); i++ ) {
			RenderObjClass * sub = model->Get_Sub_Object( i );
			const AircraftLamp kind = Aircraft_Lamp_Kind( Dazzle_Type_Name( sub ) );
			if ( kind != AircraftLamp::NONE && sub->Is_Not_Hidden_At_All() &&
				static_cast<DazzleRenderObjClass *>( sub )->Get_Dazzle_Color().Length2() > 0.0f ) {
				const AircraftLampLight light = Aircraft_Lamp_Light( kind, night );
				Vector3 direction;
				Matrix3D::Rotate_Vector( tm, Vector3( light.Direction[0], light.Direction[1], light.Direction[2] ), &direction );
				Vector3 pos = sub->Get_Position();
				if ( kind == AircraftLamp::LANDING ) {
					pos = TransientLights::Lamp_Outside_Model( model, pos, -tm.Get_Z_Vector() );
				}
				pos += direction * 0.1f;
				// The Apache has its sprites once per level of detail.
				bool known = false;
				for ( size_t k = first; k < Spots.size() && !known; k++ ) {
					known = (Spots[k].Pos - pos).Length2() < 0.3f * 0.3f;
				}
				const float weight = strength * Aircraft_Lamp_Distance_Weight( (pos - eye).Length() );
				if ( !known && weight > 0.0f ) {
					Headlight lamp = { obj, pos, direction, Vector3( light.Color[0], light.Color[1], light.Color[2] ) * weight, light.Range, 0.0f };
					lamp.Start = 0.05f;
					lamp.SpotCos = light.SpotCos;
					Spots.push_back( lamp );
				}
			}
			REF_PTR_RELEASE( sub );
		}
	}
}

/*
** The ion cannon strike is a plain animated model (XG_IonC_Part1: rays gather from frame 60, the beam stands from
** 150, bursts from 320; Part2: the aftermath). Its light: cyan, seen across the base. Returns false for anything else.
*/
static RenderObjClass *TestStrike = nullptr;

void TransientLights::Set_Test_Strike(RenderObjClass *model)
{
	TestStrike = model;
}

static bool Add_Strike_Light(RenderObjClass *model)
{
	const char *name = model != nullptr ? model->Get_Name() : nullptr;
	if (name == nullptr || (name[0] | 32) != 'x' || (_strnicmp(name, "XG_AG_IonC", 10) != 0 && _strnicmp(name, "XG_IonC", 7) != 0)) {
		return false;
	}
	const bool aftermath = name[strlen(name) - 1] == '2';
	float frame = 250.0f;
	if (model->Class_ID() == RenderObjClass::CLASSID_HLOD) {
		frame = static_cast<Animatable3DObjClass *>(model)->Get_Animation_Frame();
	}
	float power;
	if (aftermath) {
		power = 2.2f * std::pow(std::max(1.0f - frame / 60.0f, 0.0f), 2.0f);
	} else if (frame < 60.0f) {
		power = 0.0f;
	} else if (frame < 150.0f) {
		power = 0.25f * (frame - 60.0f) / 90.0f;
	} else if (frame < 320.0f) {
		power = 0.45f + 0.65f * (frame - 150.0f) / 170.0f;
	} else {
		power = 2.0f;
	}
	if (power > 0.0f) {
		power *= 0.92f + 0.08f * sinf(TimeManager::Get_Total_Seconds() * 31.0f);		// it crackles
		const Vector3 at = model->Get_Position();
		TransientLights::Add_Frame(at + Vector3(0.0f, 0.0f, 5.0f), Vector3(0.45f, 0.95f, 1.1f) * power, 130.0f);
		TransientLights::Add_Frame(at + Vector3(0.0f, 0.0f, 32.0f), Vector3(0.5f, 0.85f, 1.15f) * power, 190.0f);
	}
	return true;
}

void TransientLights::Submit(void)
{
	if (!Add_Strike_Light(TestStrike)) {
		for (SLNode<BaseGameObj> *node = GameObjManager::Get_Game_Obj_List()->Head(); node != nullptr; node = node->Next()) {
			PhysicalGameObj *obj = node->Data()->As_PhysicalGameObj();
			if (obj != nullptr && Add_Strike_Light(obj->Peek_Model())) {
				break;
			}
		}
	}

	const float now = TimeManager::Get_Total_Seconds();
	static std::vector<RhiLightSource> sources;
	sources.clear();
	size_t kept = 0;
	for (size_t i = 0; i < Lights.size(); ++i) {
		const Light &light = Lights[i];
		const float age = now - light.Born;
		if (age > light.Life || age < -1.0f) {
			continue;		// expired (or the clock was reset)
		}
		Lights[kept++] = light;
		// Quick fade: full for the first fifth, then a quadratic fall.
		const float t = std::max(age / light.Life - 0.2f, 0.0f) / 0.8f;
		const float fade = (1.0f - t) * (1.0f - t);
		RhiLightSource source = {};
		source.type = RhiLightSource::POINT;
		source.position[0] = light.Pos.X;
		source.position[1] = light.Pos.Y;
		source.position[2] = light.Pos.Z;
		source.diffuse[0] = light.Color.X * fade;
		source.diffuse[1] = light.Color.Y * fade;
		source.diffuse[2] = light.Color.Z * fade;
		source.atten_start = 0.0f;
		source.atten_end = light.Radius;
		sources.push_back(source);
	}
	Lights.resize(kept);
	for (const Light &light : FrameLights) {
		RhiLightSource source = {};
		source.type = RhiLightSource::POINT;
		source.position[0] = light.Pos.X;
		source.position[1] = light.Pos.Y;
		source.position[2] = light.Pos.Z;
		source.diffuse[0] = light.Color.X;
		source.diffuse[1] = light.Color.Y;
		source.diffuse[2] = light.Color.Z;
		source.atten_start = 0.0f;
		source.atten_end = light.Radius;
		sources.insert(sources.begin(), source);	// first: kept if the renderer's list is full
	}
	FrameLights.clear();

	// Headlights last: flashes and explosions come first if the renderer's list is full.
	Headlights.erase(std::remove_if(Headlights.begin(), Headlights.end(), [now](const Headlight &light) {
		return now - light.Born > 0.25f || now < light.Born - 1.0f;
	}), Headlights.end());
	Spots = Headlights;
	float first_dropped = -1.0f;
	Vector3 eye(0.0f, 0.0f, 0.0f);
	if (COMBAT_CAMERA != nullptr) {
		eye = COMBAT_CAMERA->Get_Position();
		Add_Aircraft_Lamps(eye, Get_Headlight_Need());
	}
	const auto priority = [&eye](const Headlight &light) { return Spot_Light_Priority((light.Pos - eye).Length(), light.Range); };
	if (Spots.size() > MAX_HEADLIGHT_BEAMS) {
		std::sort(Spots.begin(), Spots.end(), [&priority](const Headlight &a, const Headlight &b) { return priority(a) < priority(b); });
		first_dropped = priority(Spots[MAX_HEADLIGHT_BEAMS]);
	}
	for (size_t i = 0; i < Spots.size() && i < MAX_HEADLIGHT_BEAMS; ++i) {
		const Headlight &light = Spots[i];
		const float weight = Spot_Light_Cap_Weight(priority(light), first_dropped);
		if (weight <= 0.0f) {
			continue;
		}
		RhiLightSource source = {};
		source.type = RhiLightSource::SPOT;
		for (int k = 0; k < 3; ++k) {
			source.position[k] = light.Pos[k];
			source.diffuse[k] = light.Color[k] * weight;
			source.spot_direction[k] = light.Direction[k];
		}
		source.atten_start = light.Range * light.Start;
		source.atten_end = light.Range;
		source.spot_cos = light.SpotCos;
		sources.push_back(source);
	}
	DX8Wrapper::Set_Dynamic_Lights(unsigned(sources.size()), sources.empty() ? nullptr : sources.data());
}

void TransientLights::Reset(void)
{
	Lights.clear();
	FrameLights.clear();
	Headlights.clear();
	Spots.clear();
}
