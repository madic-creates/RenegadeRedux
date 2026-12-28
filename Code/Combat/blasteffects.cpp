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


#include "blasteffects.h"
#include "dx8wrapper.h"
#include "combat.h"
#include "phys.h"
#include "pscene.h"
#include "physcoltest.h"
#include "timemgr.h"
#include "w3d_file.h"
#include "rhi/rhi.h"
#include "assetmgr.h"
#include "part_emt.h"
#include "texture.h"
#include "v3_rnd.h"
#include "smoke_column.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <string>

namespace
{
	// Dust of a ground of this kind; false: none (water, metal, flesh).
	bool Dust_Color(unsigned surface, Vector3 &color)
	{
		switch (surface) {
			case SURFACE_TYPE_LIGHT_METAL:
			case SURFACE_TYPE_HEAVY_METAL:
			case SURFACE_TYPE_CONCRETE:
			case SURFACE_TYPE_ROCK:
			case SURFACE_TYPE_DEFAULT:
				color.Set(0.50f, 0.47f, 0.43f);
				return true;
			case SURFACE_TYPE_SAND:
				color.Set(0.66f, 0.55f, 0.40f);
				return true;
			case SURFACE_TYPE_DIRT:
			case SURFACE_TYPE_MUD:
			case SURFACE_TYPE_TIBERIUM_FIELD:
				color.Set(0.47f, 0.37f, 0.27f);
				return true;
			case SURFACE_TYPE_GRASS:
			case SURFACE_TYPE_FOLIAGE_PERMEABLE:
				color.Set(0.43f, 0.38f, 0.27f);
				return true;
			case SURFACE_TYPE_SNOW:
			case SURFACE_TYPE_ICE:
				color.Set(0.82f, 0.86f, 0.92f);
				return true;
			default:
				return false;
		}
	}

	/*
	** The lingering smoke columns (smoke_column.h, VU-16). An emitter made here, named "smoke_column" so the particle
	** buffer takes it as a gas: with volumetric smoke its particles are marched as a medium (vk_smoke.cpp), without it
	** they are alpha-blended sprites. Its picture is the smoke cell of a stock smoke emitter of always.dat.
	*/
	struct Column
	{
		ParticleEmitterClass *Emitter;		// one reference; null: free
		float Born;
		float Life;
	};
	Column Columns[SMOKE_COLUMNS_MAX] = {};	// released by Reset (level unload) and Shutdown

	// OPENW3D_SMOKE_COLUMN=0: none (measuring and comparing).
	bool Columns_Enabled(void)
	{
		static const bool on = getenv("OPENW3D_SMOKE_COLUMN") == nullptr || atoi(getenv("OPENW3D_SMOKE_COLUMN")) != 0;
		return on;
	}

	// The stock smoke emitter whose texture, frame mode and smoke cell the column uses; null if none loads.
	ParticleEmitterClass *SmokeProto = nullptr;	// kept until BlastEffects::Shutdown
	bool SmokeProtoTried = false;

	ParticleEmitterClass *Smoke_Prototype(void)
	{
		ParticleEmitterClass *&proto = SmokeProto;
		if (!SmokeProtoTried) {
			SmokeProtoTried = true;
			for (const char *name : { "e_smk_black1", "e_19_smoke1", "e_smoke2" }) {
				RenderObjClass *obj = WW3DAssetManager::Get_Instance()->Create_Render_Obj(name);
				if (obj != nullptr && obj->Class_ID() == RenderObjClass::CLASSID_PARTICLEEMITTER) {
					proto = static_cast<ParticleEmitterClass *>(obj);
					break;
				}
				if (obj != nullptr) {
					obj->Release_Ref();
				}
			}
		}
		return proto;
	}

	void Remove_Column(Column &column)
	{
		if (column.Emitter != nullptr) {
			column.Emitter->Remove_Buffer_From_Scene();
			column.Emitter->Remove();
			column.Emitter->Release_Ref();
		}
		column = {};
	}

	ParticleEmitterClass *Make_Column_Emitter(const SmokeColumn &column)
	{
		ParticleEmitterClass *proto = Smoke_Prototype();
		if (proto == nullptr) {
			return nullptr;
		}
		const float feed = Smoke_Column_Feed_Seconds(column);
		const float life = Smoke_Column_Particle_Life(column);
		const float rate = 14.0f;
		const int count = std::max(int(rate * feed + 0.5f), 2);

		// Dark grey; thick soon after birth, thinning out as it climbs and spreads.
		const float grey = 0.12f + 0.40f * (1.0f - column.darkness);
		float color_times[1] = { life };
		Vector3 color_values[1] = { Vector3(grey * 1.15f, grey * 1.1f, grey * 1.05f) };
		ParticlePropertyStruct<Vector3> colors = { Vector3(grey, grey, grey), Vector3(0.03f, 0.03f, 0.03f), 1, color_times, color_values };
		float opacity_times[3] = { life * 0.08f, life * 0.45f, life };
		float opacity_values[3] = { 0.4f, 0.28f, 0.0f };
		ParticlePropertyStruct<float> opacities = { 0.0f, 0.1f, 3, opacity_times, opacity_values };
		const float size0 = 2.0f * column.radius_m;		// a quad's width
		float size_times[2] = { life * 0.3f, life };
		float size_values[2] = { size0 * 1.6f, size0 * SMOKE_COLUMN_GROWTH };
		ParticlePropertyStruct<float> sizes = { size0, size0 * 0.2f, 2, size_times, size_values };
		ParticlePropertyStruct<float> rotations = { 0.0f, 0.06f, 0, nullptr, nullptr };
		ParticlePropertyStruct<float> blur = { 0.0f, 0.0f, 0, nullptr, nullptr };

		// The prototype's smoke cell(s), its key times stretched to this particle life.
		ParticlePropertyStruct<float> frames = {};
		proto->Get_Frame_Key_Frames(frames);
		const float scale = life / std::max(proto->Get_Lifetime(), 0.1f);
		for (unsigned i = 0; i < frames.NumKeyFrames; ++i) {
			frames.KeyTimes[i] = std::min(frames.KeyTimes[i] * scale, life);
		}

		// Alpha blended whatever the prototype does: a dark column cannot be drawn with the "screen" blend.
		ShaderClass shader = proto->Get_Shader();
		shader.Set_Src_Blend_Func(ShaderClass::SRCBLEND_SRC_ALPHA);
		shader.Set_Dst_Blend_Func(ShaderClass::DSTBLEND_ONE_MINUS_SRC_ALPHA);
		shader.Set_Alpha_Test(ShaderClass::ALPHATEST_DISABLE);

		TextureClass *texture = proto->Get_Texture();
		ParticleEmitterClass *emitter = NEW_REF(ParticleEmitterClass, (rate, 1,
			new Vector3SolidSphereRandomizer(column.radius_m * 0.4f),
			Vector3(0.25f, 0.10f, column.rise_mps),		// a slight lean, the same for every column
			new Vector3SolidSphereRandomizer(0.35f), 0.0f, 0.0f,
			colors, opacities, sizes, rotations, 1.0f, frames, blur,
			Vector3(0.0f, 0.0f, 0.0f), life, texture, shader, count, 0, false,
			proto->Get_Render_Mode(), proto->Get_Frame_Mode(), nullptr));
		if (texture != nullptr) {
			texture->Release_Ref();
		}
		delete [] frames.KeyTimes;
		delete [] frames.Values;
		emitter->Set_Name("smoke_column");
		return emitter;
	}

	void Add_Column(const Vector3 &base, float damage_radius)
	{
		SmokeColumn column;
		if (!Columns_Enabled() || !Smoke_Column_For(damage_radius, &column)) {
			return;
		}
		const float now = TimeManager::Get_Total_Seconds();
		float born[SMOKE_COLUMNS_MAX];
		bool live[SMOKE_COLUMNS_MAX];
		for (int i = 0; i < SMOKE_COLUMNS_MAX; ++i) {
			Column &c = Columns[i];
			// Gone: its life is over, or the clock jumped back (another game; level unloads call Reset).
			if (c.Emitter != nullptr && (now - c.Born >= c.Life || now < c.Born)) {
				Remove_Column(c);
			}
			born[i] = c.Born;
			live[i] = c.Emitter != nullptr;
		}
		Column &slot = Columns[Smoke_Column_Slot(born, live)];
		Remove_Column(slot);		// the oldest, when all are taken
		ParticleEmitterClass *emitter = Make_Column_Emitter(column);
		if (emitter == nullptr) {
			return;
		}
		Matrix3D tm(true);
		tm.Set_Translation(base + Vector3(0.0f, 0.0f, column.radius_m * 0.5f));
		emitter->Set_Transform(tm);
		emitter->Start();
		emitter->Enable_Remove_On_Complete(true);
		PhysicsSceneClass::Get_Instance()->Add_Render_Object(emitter);
		slot = { emitter, now, column.life_s };
	}
}

void BlastEffects::Add_Explosion(const Vector3 &pos, const char *explosion_name, float damage_radius)
{
	RhiDevice *device = DX8Wrapper::_Get_D3D_Device8();
	if (device == nullptr || COMBAT_SCENE == nullptr) {
		return;		// dedicated server
	}
	std::string name = explosion_name != nullptr ? explosion_name : "";
	for (char &c : name) {
		c = char(tolower((unsigned char)c));
	}
	for (size_t at; (at = name.find("explosion")) != std::string::npos; ) {
		name.erase(at, 9);		// ("ion" below is the cannon)
	}
	auto has = [&name](std::initializer_list<const char *> words) {
		return std::any_of(words.begin(), words.end(), [&name](const char *word) { return name.find(word) != std::string::npos; });
	};
	// Not fire: energy, Tiberium, gas; and the superweapons have their own show.
	if (has({ "ion", "nuke", "obelisk", "tib", "toxic", "bio", "chem", "disarm", "raveshaw", "emitter" })) {
		return;
	}
	const bool vehicle = has({ "vehicle", "tank", "apc", "humm", "buggy", "harvester", "mrls", "artillery", "truck", "helicopter", "gunboat", "hovercraft" }) &&
		!has({ "shell", "rocket" });
	const bool crate = has({ "crate", "wood" });
	const float size = damage_radius > 0.5f ? damage_radius * 0.55f : 4.0f;

	RhiBlast blast = {};
	blast.Radius = std::min(std::max(vehicle ? std::max(size, 5.0f) : size, 1.2f), 8.0f);
	blast.Sparks = crate ? 0.0f : vehicle ? 1.3f : 1.0f;
	blast.Chunks = crate ? 0.5f : vehicle ? 1.4f : 1.0f;
	blast.Position[0] = pos.X;
	blast.Position[1] = pos.Y;
	blast.Position[2] = pos.Z + 0.15f;

	CastResultStruct result;
	const LineSegClass ray(pos + Vector3(0.0f, 0.0f, 0.6f), pos - Vector3(0.0f, 0.0f, 2.5f));
	PhysRayCollisionTestClass test(ray, &result, TERRAIN_ONLY_COLLISION_GROUP, COLLISION_TYPE_PROJECTILE);
	COMBAT_SCENE->Cast_Ray(test);
	Vector3 dust;
	Vector3 base = pos;
	if (result.Fraction < 1.0f && !result.StartBad) {
		ray.Compute_Point(result.Fraction, &base);
	}
	if (result.Fraction < 1.0f && !result.StartBad && result.Normal.Z > 0.6f && Dust_Color(result.SurfaceType, dust)) {
		const Vector3 ground = base;
		blast.GroundValid = true;
		for (int i = 0; i < 3; ++i) {
			blast.Ground[i] = ground[i];
			blast.Normal[i] = result.Normal[i];
			blast.Dust[i] = dust[i];
		}
	}
	device->AddBlast(blast);
	if (!crate) {
		Add_Column(base, damage_radius);
	}
}

void BlastEffects::Reset(void)
{
	for (Column &column : Columns) {
		Remove_Column(column);
	}
}

void BlastEffects::Shutdown(void)
{
	Reset();
	if (SmokeProto != nullptr) {
		SmokeProto->Release_Ref();
		SmokeProto = nullptr;
	}
	SmokeProtoTried = true;	// no new prototype after the asset manager is gone
}

void BlastEffects::Submit(void)
{
	if (RhiDevice *device = DX8Wrapper::_Get_D3D_Device8()) {
		device->SetEffectTime(TimeManager::Get_Total_Seconds());
	}
}
