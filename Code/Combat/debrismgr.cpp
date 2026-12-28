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
#include "debrismgr.h"
#include "debris_rules.h"
#include "combat.h"
#include "pscene.h"
#include "rbody.h"
#include "octbox.h"
#include "boxrobj.h"
#include "assetmgr.h"
#include "rendobj.h"
#include "mesh.h"
#include "meshmdl.h"
#include "texture.h"
#include "physcoltest.h"
#include "w3d_file.h"
#include "gameobjmanager.h"
#include "smartgameobj.h"
#include "vehicle.h"
#include "timemgr.h"
#include "wwdebug.h"

#include <algorithm>
#include <cstdlib>
#include <vector>

// debris_rules.h numbers the surfaces itself (its tests have no game headers).
static_assert(DEBRIS_SURFACE_LIGHT_METAL == SURFACE_TYPE_LIGHT_METAL && DEBRIS_SURFACE_HEAVY_METAL == SURFACE_TYPE_HEAVY_METAL, "surface numbers");
static_assert(DEBRIS_SURFACE_SAND == SURFACE_TYPE_SAND && DEBRIS_SURFACE_DIRT == SURFACE_TYPE_DIRT && DEBRIS_SURFACE_MUD == SURFACE_TYPE_MUD, "surface numbers");
static_assert(DEBRIS_SURFACE_GRASS == SURFACE_TYPE_GRASS && DEBRIS_SURFACE_CONCRETE == SURFACE_TYPE_CONCRETE && DEBRIS_SURFACE_ROCK == SURFACE_TYPE_ROCK, "surface numbers");
static_assert(DEBRIS_SURFACE_SNOW == SURFACE_TYPE_SNOW && DEBRIS_SURFACE_DEFAULT == SURFACE_TYPE_DEFAULT, "surface numbers");
static_assert(DEBRIS_SURFACE_TIBERIUM_FIELD == SURFACE_TYPE_TIBERIUM_FIELD && DEBRIS_SURFACE_FOLIAGE_PERMEABLE == SURFACE_TYPE_FOLIAGE_PERMEABLE, "surface numbers");
static_assert(DEBRIS_SURFACE_UNDERWATER_DIRT == SURFACE_TYPE_UNDERWATER_DIRT && DEBRIS_SURFACE_UNDERWATER_TIBERIUM_DIRT == SURFACE_TYPE_UNDERWATER_TIBERIUM_DIRT, "surface numbers");

namespace
{
	const float		MIN_LIFE				= 6.0f;		// seconds of game time before sinking away
	const float		MAX_LIFE				= 10.0f;
	const float		SINK_SECONDS		= 1.5f;
	const float		STUCK_SECONDS		= 4.0f;		// not moved STUCK_DISTANCE in this long: sink early
	const float		STUCK_DISTANCE		= 0.05f;
	const float		CHUNK_MASS			= 40.0f;
	const float		CHUNK_ELASTICITY	= 0.25f;

	/*
	** The pieces (debris_rules.h): small metal pieces of the vehicle death-explosion models for vehicle deaths, rock
	** pieces for every other explosion, retextured after the ground the blast hit (dirt, concrete or the rocks' own).
	** A vehicle's death explosion loads its own container, so its pieces are normally there already when the debris is
	** thrown; see Create_Chunk_Model.
	*/
	struct PieceListClass
	{
		const DebrisPieceSet	Set;
		const float				Scale;				// drawn size; pieces at another scale than 1 are made once and cloned
		const char * const	Texture;				// nullptr: the pieces' own; else every piece is made once with it and cloned
		std::vector<char>		Missing;
		std::vector<RenderObjClass *> Scaled;		// kept until DebrisManager::Shutdown

		PieceListClass(bool vehicle_death, float scale, const char *texture) :
			Set(Debris_Pieces(vehicle_death)), Scale(scale), Texture(texture), Missing(size_t(Set.Count), 0), Scaled(size_t(Set.Count), nullptr) {}
	};

	PieceListClass & Piece_List(bool vehicle_death, DebrisGround ground = DEBRIS_GROUND_ROCK)
	{
		static PieceListClass vehicle_pieces(true, 1.0f, nullptr);
		static PieceListClass rock_pieces(false, DEBRIS_GROUND_CHUNK_SCALE, Debris_Ground_Texture(DEBRIS_GROUND_ROCK));
		static PieceListClass dirt_pieces(false, DEBRIS_GROUND_CHUNK_SCALE, Debris_Ground_Texture(DEBRIS_GROUND_DIRT));
		static PieceListClass concrete_pieces(false, DEBRIS_GROUND_CHUNK_SCALE, Debris_Ground_Texture(DEBRIS_GROUND_CONCRETE));
		if (vehicle_death) {
			return vehicle_pieces;
		}
		return ground == DEBRIS_GROUND_DIRT ? dirt_pieces : ground == DEBRIS_GROUND_CONCRETE ? concrete_pieces : rock_pieces;
	}

	void Release_Scaled(PieceListClass &list)
	{
		for (RenderObjClass *&piece : list.Scaled) {
			REF_PTR_RELEASE(piece);
		}
	}

	/*
	** A chunk's mesh. The only difference from a plain mesh: it stays out of the predictive LOD budget.
	** Every visible dynamic object either joins the LOD optimizer or adds its polygons to the fixed cost
	** of the dynamic budget (RenderObjClass::Prepare_LOD); with the budget used up the optimizer takes
	** LOD-capable objects down, and particle buffers go down by decimating particles, up to all of them.
	** Debris must not thin out the very smoke and fire of the explosion that threw it.
	*/
	class DebrisMeshClass : public MeshClass
	{
	public:
		DebrisMeshClass(const MeshClass &src) : MeshClass(src) {}
		virtual RenderObjClass * Clone(void) const override { return NEW_REF(DebrisMeshClass, (*this)); }
		virtual void Prepare_LOD(CameraClass & /*camera*/) override {}
	};

	// Wraps a mesh made by the asset manager (or cloned) into a DebrisMeshClass; takes over the reference.
	RenderObjClass * Make_Debris_Mesh(RenderObjClass *obj)
	{
		if (obj == nullptr || obj->Class_ID() != RenderObjClass::CLASSID_MESH) {
			REF_PTR_RELEASE(obj);
			return nullptr;
		}
		RenderObjClass *mesh = NEW_REF(DebrisMeshClass, (*static_cast<MeshClass *>(obj)));
		obj->Release_Ref();
		return mesh;
	}

	/*
	** Gives a mesh (not yet drawn) its own copy of the model with every first-stage texture replaced by 'texture'.
	** MeshModelClass::Replace_Texture is compiled out, but a model that was never drawn has no renderer state to update,
	** so setting the material description is enough. The copy shares nothing with the asset manager's prototype.
	*/
	void Retexture(MeshClass *mesh, WW3DAssetManager *assets, const char *texture)
	{
		TextureClass *tex = assets->Get_Texture(texture);
		if (tex == nullptr) {
			return;		// keep the piece's own texture
		}
		mesh->Make_Unique();
		MeshModelClass *model = mesh->Get_Model();
		if (model != nullptr) {
			for (int pass = 0; pass < model->Get_Pass_Count(); ++pass) {
				if (model->Has_Texture_Array(pass, 0)) {
					for (int i = 0; i < model->Get_Polygon_Count(); ++i) {
						if (model->Peek_Texture(i, pass, 0) != nullptr) {
							model->Set_Texture(i, tex, pass, 0);
						}
					}
				} else if (model->Peek_Single_Texture(pass, 0) != nullptr) {
					model->Set_Single_Texture(tex, pass, 0);
				}
			}
			model->Release_Ref();
		}
		tex->Release_Ref();
	}

	// A listed piece; at a scale other than 1 or with a texture of its own from its cached copy (made on first use,
	// scaling copies the geometry, retexturing the materials).
	RenderObjClass * Create_Listed_Chunk(WW3DAssetManager *assets, PieceListClass &list, int index)
	{
		if (list.Scale == 1.0f && list.Texture == nullptr) {
			return Make_Debris_Mesh(assets->Create_Render_Obj(list.Set.Names[index]));
		}
		if (list.Scaled[index] == nullptr) {
			RenderObjClass *proto = Make_Debris_Mesh(assets->Create_Render_Obj(list.Set.Names[index]));
			if (proto == nullptr) {
				return nullptr;
			}
			if (list.Scale != 1.0f) {
				proto->Scale(list.Scale);
			}
			if (list.Texture != nullptr) {
				Retexture(static_cast<MeshClass *>(proto), assets, list.Texture);
			}
			list.Scaled[index] = proto;
		}
		return list.Scaled[index]->Clone();
	}

	// Local generator: debris must never draw from a random stream gameplay might depend on.
	unsigned int Seed = 0x9E3779B9u;
	float Rand(float lo, float hi)
	{
		Seed ^= Seed << 13;
		Seed ^= Seed >> 17;
		Seed ^= Seed << 5;
		return lo + (hi - lo) * float(Seed & 0xFFFFFF) / float(0xFFFFFF);
	}

	int EnvMode(void)
	{
		static const int mode = getenv("OPENW3D_DEBRIS") ? atoi(getenv("OPENW3D_DEBRIS")) : -1;
		return mode;
	}

	bool						EnabledSetting = false;
	std::vector<int>		VehicleExplosions;

	// The last vehicle that threw debris: one death is seen by several explosions (its own death
	// explosion, the explosion that killed it, a death reported twice) but throws once.
	int						LastBurstVehicle = 0;
	float						LastBurstTime = -100.0f;

	/*
	** The definition the chunks share (rigid bodies read drag and collision settings from it).
	** Never registered with the definition manager.
	*/
	class DebrisDefClass : public RigidBodyDefClass
	{
	public:
		DebrisDefClass(void)
		{
			ModelName = "";			// the model is set by hand
			Mass = CHUNK_MASS;
			Elasticity = CHUNK_ELASTICITY;
			AerodynamicDragCoefficient = 0.0f;
			CollisionDisabled = false;
		}
	};

	DebrisDefClass & Debris_Def(void)
	{
		static DebrisDefClass *def = new DebrisDefClass;	// kept for the life of the program
		return *def;
	}

	/*
	** A chunk: a rigid body with a collision box fitted to its (small) model. It ages itself in the
	** scene's timestep and asks the scene to remove it when done.
	*/
	class DebrisChunkClass : public RigidBodyClass
	{
	public:
		DebrisChunkClass(void) :
			Age(0.0f),
			Life(MIN_LIFE),
			StillTime(0.0f),
			RestPos(0, 0, 0),
			FloorZ(-1000.0f),
			Sinking(false),
			SinkTime(0.0f),
			SinkDepth(1.0f),
			SinkStart(1),
			Done(false)
		{
		}

		void Setup(RenderObjClass *model, const Matrix3D &tm, float life, float floor_z)
		{
			Init(Debris_Def());		// flags, mass, elasticity

			// Bypass RigidBodyClass::Set_Model: it would look for a "WorldBox" and make a 2 m box.
			MoveablePhysClass::Set_Model(model);
			Set_Collision_Group(TERRAIN_ONLY_COLLISION_GROUP);
			Enable_Dont_Save(true);
			Enable_Shadow_Generation(false);

			AABoxClass objbox;
			Model->Get_Obj_Space_Bounding_Box(objbox);
			Vector3 extent(std::max(objbox.Extent.X, 0.02f), std::max(objbox.Extent.Y, 0.02f), std::max(objbox.Extent.Z, 0.02f));
			float smallest = std::min(extent.X, std::min(extent.Y, extent.Z));
			ContactThickness = std::min(std::max(smallest, 0.03f), 0.12f);

			// The contact surface is the box grown by the thickness, so shrink the box by it.
			Vector3 inner(std::max(extent.X - ContactThickness, 0.01f),
							  std::max(extent.Y - ContactThickness, 0.01f),
							  std::max(extent.Z - ContactThickness, 0.01f));
			REF_PTR_RELEASE(Box);
			Box = new OBBoxRenderObjClass(OBBoxClass(objbox.Center, inner));
			Box->Set_Collision_Type(COLLISION_TYPE_PHYSICAL);

			Model->Set_Transform(Matrix3D(1));
			if (ContactBox != nullptr) {
				delete ContactBox;
			}
			ContactBox = new OctBoxClass(*this, Box->Get_Box());
			ContactBox->Set_Thickness(ContactThickness);
			ContactBox->Update_Contact_Parameters();

			Compute_Inertia();
			Set_Transform(tm);		// state, model, contact box, cull box

			Life = life;
			FloorZ = floor_z;
			RestPos = tm.Get_Translation();
			SinkDepth = 2.0f * extent.Length() + 0.1f;
		}

		virtual void Timestep(float dt) override
		{
			if (Done) {
				return;
			}
			Age += dt;

			if (!Sinking) {
				RigidBodyClass::Timestep(dt);

				Vector3 pos = Get_Transform().Get_Translation();
				if (!pos.Is_Valid() || pos.Z < FloorZ) {
					Finish();	// fell out of the level
					return;
				}
				if ((pos - RestPos).Length2() > STUCK_DISTANCE * STUCK_DISTANCE) {
					RestPos = pos;
					StillTime = 0.0f;
				} else {
					StillTime += dt;
				}
				if (Age >= Life || StillTime >= STUCK_SECONDS) {
					Sinking = true;
					SinkTime = 0.0f;
					SinkStart = Get_Transform();
				}
				return;
			}

			// Sink into the ground, then go.
			SinkTime += dt;
			float t = SinkTime / SINK_SECONDS;
			if (t >= 1.0f) {
				Finish();
				return;
			}
			Matrix3D tm = SinkStart;
			tm.Set_Translation(SinkStart.Get_Translation() - Vector3(0.0f, 0.0f, SinkDepth * t * t));
			Set_Transform(tm);
		}

		void Finish(void)
		{
			if (!Done) {
				Done = true;
				if (Model != nullptr) {
					Model->Set_Hidden(true);
				}
				PhysicsSceneClass *scene = PhysicsSceneClass::Get_Instance();
				if (scene != nullptr && Get_Culling_System() != nullptr) {
					scene->Delayed_Remove_Object(this);
				}
			}
		}

		bool Is_Done(void) const { return Done; }
		float Get_Age(void) const { return Age; }

	private:
		float			Age;
		float			Life;
		float			StillTime;
		Vector3		RestPos;
		float			FloorZ;
		bool			Sinking;
		float			SinkTime;
		float			SinkDepth;
		Matrix3D		SinkStart;
		bool			Done;
	};

	std::vector<DebrisChunkClass *> Chunks;	// one reference each; released by Reset (level unload) and Shutdown

	// Drops chunks that finished or that the scene let go of (level unload).
	void Prune(void)
	{
		for (size_t i = 0; i < Chunks.size(); ) {
			DebrisChunkClass *chunk = Chunks[i];
			if (chunk->Is_Done() || chunk->Get_Culling_System() == nullptr) {
				chunk->Release_Ref();
				Chunks.erase(Chunks.begin() + i);
			} else {
				++i;
			}
		}
	}

	/*
	** A chunk model, preferring ones that need no loading: loading a W3D file builds collision trees
	** (rand()) and costs a hitch in the middle of a fight. 1) a listed piece whose container is already
	** loaded (a vehicle's death explosion has just loaded its own), 2) a small mesh of the dying vehicle,
	** 3) as a last resort a listed piece loaded on demand (once per missing container; OPENW3D_DEBRIS=2
	** tests with explosions that load none of these). list: the pieces of this kind of explosion
	** (debris_rules.h); a piece scaled once before needs no loading either.
	*/
	RenderObjClass * Create_Chunk_Model(RenderObjClass *source_model, PieceListClass &list)
	{
		WW3DAssetManager *assets = WW3DAssetManager::Get_Instance();
		if (assets == nullptr) {
			return nullptr;
		}
		const int num = list.Set.Count;
		const int start = int(Rand(0.0f, float(num) - 0.001f));
		for (int n = 0; n < num; n++) {
			int index = (start + n) % num;
			bool ready = list.Scaled[index] != nullptr;
			if (ready || (!list.Missing[index] && assets->Render_Obj_Exists(list.Set.Names[index]))) {
				RenderObjClass *model = Create_Listed_Chunk(assets, list, index);
				if (model != nullptr) {
					return model;
				}
			}
		}

		if (source_model != nullptr) {
			int count = source_model->Get_Num_Sub_Objects();
			int first = count > 0 ? int(Rand(0.0f, float(count) - 0.001f)) : 0;
			for (int n = 0; n < count; n++) {
				RenderObjClass *sub = source_model->Get_Sub_Object((first + n) % count);
				if (sub == nullptr) {
					continue;
				}
				RenderObjClass *copy = nullptr;
				if (sub->Class_ID() == RenderObjClass::CLASSID_MESH && sub->Is_Not_Hidden_At_All()) {
					AABoxClass box;
					sub->Get_Obj_Space_Bounding_Box(box);
					if (box.Extent.X < 0.8f && box.Extent.Y < 0.8f && box.Extent.Z < 0.8f) {
						copy = Make_Debris_Mesh(sub->Clone());
					}
				}
				sub->Release_Ref();
				if (copy != nullptr) {
					return copy;
				}
			}
		}

		for (int n = 0; n < num; n++) {
			int index = (start + n) % num;
			if (list.Missing[index]) {
				continue;
			}
			RenderObjClass *model = Create_Listed_Chunk(assets, list, index);
			if (model != nullptr) {
				return model;
			}
			WWDEBUG_SAY(("DebrisManager: chunk model %s missing\n", list.Set.Names[index]));
			list.Missing[index] = 1;
		}
		return nullptr;
	}

	void Spawn_Chunks(const Vector3 &pos, int count, float scale, const Vector3 &base_velocity, const Vector3 &spread, RenderObjClass *source_model, PieceListClass &list)
	{
		PhysicsSceneClass *scene = PhysicsSceneClass::Get_Instance();
		if (scene == nullptr || count <= 0) {
			return;
		}
		Prune();

		Vector3 level_min, level_max;
		scene->Get_Level_Extents(level_min, level_max);
		float floor_z = level_min.Z - 10.0f;

		for (int i = 0; i < count; i++) {

			// At the cap the oldest chunk makes room.
			while (int(Chunks.size()) >= DEBRIS_MAX_LIVE) {
				DebrisChunkClass *oldest = Chunks.front();
				oldest->Finish();
				oldest->Release_Ref();
				Chunks.erase(Chunks.begin());
			}

			RenderObjClass *model = Create_Chunk_Model(source_model, list);
			if (model == nullptr) {
				return;
			}

			// Start inside the wreck, above the ground; give up on spots inside the terrain.
			Vector3 start = pos + Vector3(Rand(-spread.X, spread.X), Rand(-spread.Y, spread.Y), Rand(0.6f, 0.6f + spread.Z));
			float radius = std::max(model->Get_Bounding_Sphere().Radius, 0.1f);
			bool clear = false;
			for (int tries = 0; tries < 3 && !clear; tries++) {
				clear = !scene->Intersection_Test(AABoxClass(start, Vector3(radius, radius, radius)), TERRAIN_ONLY_COLLISION_GROUP, COLLISION_TYPE_PHYSICAL);
				if (!clear) {
					start.Z += 0.75f;
				}
			}
			if (!clear) {
				model->Release_Ref();
				continue;
			}

			Matrix3D tm(1);
			tm.Rotate_Z(Rand(0.0f, 6.2831853f));
			tm.Rotate_X(Rand(0.0f, 6.2831853f));
			tm.Rotate_Y(Rand(0.0f, 6.2831853f));
			tm.Set_Translation(start);

			DebrisChunkClass *chunk = new DebrisChunkClass;		// reference held by Chunks
			chunk->Setup(model, tm, Rand(MIN_LIFE, MAX_LIFE), floor_z);
			model->Release_Ref();

			// Outward and upward, scaled by the blast, plus a tumble.
			Vector3 out = start - pos;
			out.Z = 0.0f;
			if (out.Length2() < 1e-4f) {
				out.Set(Rand(-1.0f, 1.0f), Rand(-1.0f, 1.0f), 0.0f);
			}
			if (out.Length2() > 1e-6f) {
				out.Normalize();
			}
			Vector3 velocity = out * (Rand(3.0f, 8.0f) * scale) + Vector3(0.0f, 0.0f, Rand(5.0f, 10.0f) * scale) + base_velocity;
			chunk->Set_Angular_Velocity(Vector3(Rand(-8.0f, 8.0f), Rand(-8.0f, 8.0f), Rand(-8.0f, 8.0f)));
			Vector3 hit = start + Vector3(Rand(-0.1f, 0.1f), Rand(-0.1f, 0.1f), Rand(-0.1f, 0.1f));
			chunk->Apply_Impulse(velocity * CHUNK_MASS, hit);

			scene->Add_Dynamic_Object(chunk);
			Chunks.push_back(chunk);
		}
	}

	/*
	** Keeps the C library's rand() stream the same whether or not debris is made. Making debris can
	** draw from it (loading a chunk model on demand builds AABTrees, which pick split planes with
	** rand()), and the camera shake, particle emitters and more draw from the same stream right after
	** (WWMath::Random_Float), so the shake of the very explosion that threw the debris would differ.
	** The guard draws one value up front and reseeds with it on the way out, which is used on every
	** explosion, debris or not, so the stream after it never depends on what the debris did.
	*/
	class RandStreamGuardClass
	{
	public:
		RandStreamGuardClass(void) : Seed(unsigned(rand())) {}
		~RandStreamGuardClass(void) { srand(Seed); }
	private:
		unsigned int Seed;
	};

	/*
	** The ground an explosion that kills no vehicle tears up (debris_rules.h): the surface right below it (a short ray
	** down, as the blast's ground dust), else the nearest wall beside it (a rocket against a building), else none.
	*/
	// OPENW3D_DEBRIS_SURFACE=0: every ground throws the plain rock pieces (comparing, captures).
	bool Surface_Matching(void)
	{
		static const bool on = getenv("OPENW3D_DEBRIS_SURFACE") == nullptr || atoi(getenv("OPENW3D_DEBRIS_SURFACE")) != 0;
		return on;
	}

	DebrisGround Ground_At(const Vector3 &pos)
	{
		PhysicsSceneClass *scene = PhysicsSceneClass::Get_Instance();
		if (scene == nullptr || !Surface_Matching()) {
			return DEBRIS_GROUND_ROCK;
		}
		auto cast = [scene](const Vector3 &from, const Vector3 &to, float *fraction) {
			CastResultStruct result;
			LineSegClass ray(from, to);
			PhysRayCollisionTestClass test(ray, &result, TERRAIN_ONLY_COLLISION_GROUP, COLLISION_TYPE_PROJECTILE);
			scene->Cast_Ray(test);
			if (result.Fraction < 1.0f && !result.StartBad) {
				*fraction = result.Fraction;
				return int(result.SurfaceType);
			}
			return int(DEBRIS_SURFACE_NONE);
		};
		float fraction = 1.0f;
		int surface = cast(pos + Vector3(0.0f, 0.0f, 0.6f), pos - Vector3(0.0f, 0.0f, 2.5f), &fraction);
		if (surface == DEBRIS_SURFACE_NONE) {
			const Vector3 sides[] = { Vector3(1.5f, 0, 0), Vector3(-1.5f, 0, 0), Vector3(0, 1.5f, 0), Vector3(0, -1.5f, 0) };
			float best = 1.0f;
			for (const Vector3 &side : sides) {
				int found = cast(pos, pos + side, &fraction);
				if (found != DEBRIS_SURFACE_NONE && fraction < best) {
					best = fraction;
					surface = found;
				}
			}
		}
		return Debris_Ground(surface);
	}

	bool Is_Vehicle_Explosion(int explosion_def_id)
	{
		return std::find(VehicleExplosions.begin(), VehicleExplosions.end(), explosion_def_id) != VehicleExplosions.end();
	}
}

void DebrisManager::Set_Enabled(bool onoff)
{
	EnabledSetting = onoff;
	if (!Is_Enabled()) {
		Reset();
	}
}

bool DebrisManager::Is_Enabled(void)
{
	return EnvMode() >= 0 ? EnvMode() > 0 : EnabledSetting;
}

void DebrisManager::Register_Vehicle_Explosion(int explosion_def_id)
{
	if (explosion_def_id != 0 && !Is_Vehicle_Explosion(explosion_def_id)) {
		VehicleExplosions.push_back(explosion_def_id);
	}
}

void DebrisManager::On_Explosion(int explosion_def_id, const Vector3 &pos, float damage_radius)
{
	// Off: nothing at all happens here, so the game (and its rand() stream) is exactly the original.
	if (!Is_Enabled() || !pos.Is_Valid()) {
		return;
	}
	RandStreamGuardClass guard;		// model loading draws from rand(): keep the stream independent of debris

	/*
	** The vehicle this explosion kills: a dead one near the blast (PhysicalGameObj::Completely_Damaged
	** explodes at the vehicle's position, on the server and on clients alike), or, for the explosion
	** a vehicle dies with, one right at it (VehicleGameObj::Object_Expired, flipped or timed out).
	*/
	VehicleGameObj *vehicle = nullptr;
	const bool killed_explosion = Is_Vehicle_Explosion(explosion_def_id);
	float best = 1e9f;
	for (SLNode<SmartGameObj> *node = GameObjManager::Get_Smart_Game_Obj_List()->Head(); node != nullptr; node = node->Next()) {
		VehicleGameObj *candidate = node->Data()->As_VehicleGameObj();
		if (candidate == nullptr || candidate->Peek_Physical_Object() == nullptr) {
			continue;
		}
		bool dying = candidate->Get_Defense_Object()->Get_Health() <= 0.0f || candidate->Is_Delete_Pending();
		float reach = dying ? 4.0f : (killed_explosion ? 0.5f : 0.0f);
		Vector3 vpos;
		candidate->Get_Position(&vpos);
		float d2 = (vpos - pos).Length2();
		if (d2 < reach * reach && d2 < best) {
			best = d2;
			vehicle = candidate;
		}
	}

	// Not a vehicle death: heavy explosions (damage radius from DEBRIS_HEAVY_RADIUS) throw a few chunks, small ones none.
	bool vehicle_death = vehicle != nullptr;
	int heavy_count = vehicle_death ? 0 : Debris_Count(false, damage_radius);
	if (!vehicle_death && heavy_count == 0 && EnvMode() != 2) {
		return;
	}

	float now = TimeManager::Get_Total_Seconds();
	if (vehicle_death && vehicle->Get_ID() == LastBurstVehicle && now - LastBurstTime < 3.0f && now >= LastBurstTime) {
		return;		// this death has thrown its debris already
	}

	Vector3 base_velocity(0, 0, 0);
	Vector3 spread(1.0f, 1.0f, 1.0f);
	RenderObjClass *source_model = nullptr;
	int count;
	float scale;
	if (vehicle_death) {
		LastBurstTime = now;
		LastBurstVehicle = vehicle->Get_ID();
		scale = 1.0f;
		count = Debris_Count(true, damage_radius) + int(Rand(0.0f, DEBRIS_VEHICLE_EXTRA + 0.999f));		// 4 - 8
		if (vehicle != nullptr) {
			source_model = vehicle->Peek_Model();
			if (source_model != nullptr) {
				const AABoxClass &box = source_model->Get_Bounding_Box();
				spread.Set(std::min(box.Extent.X * 0.6f, 2.5f), std::min(box.Extent.Y * 0.6f, 2.5f), std::min(box.Extent.Z, 2.0f));
				float size = std::max(box.Extent.X, box.Extent.Y);
				scale = std::min(std::max(size / 2.5f, 0.8f), 1.3f);
				if (size > 3.0f) {
					count = std::min(count + 2, DEBRIS_VEHICLE_MAX);	// big tanks throw more
				}
			}
			MoveablePhysClass *phys = vehicle->Peek_Physical_Object()->As_MoveablePhysClass();
			if (phys != nullptr) {
				phys->Get_Velocity(&base_velocity);
				if (!base_velocity.Is_Valid() || base_velocity.Length2() > 30.0f * 30.0f) {
					base_velocity.Set(0, 0, 0);
				}
			}
		}
	} else {
		// Heavy explosions: a few rock pieces (never vehicle parts), in the look of the ground they hit, launched hard
		// enough to leave the fireball (debris_rules.h). OPENW3D_DEBRIS=2 throws 4 - 8 of them from any explosion,
		// launched as before (tests).
		if (EnvMode() == 2) {
			scale = std::min(std::max(damage_radius / 5.0f, 0.6f), 1.5f);
			count = std::min(std::max(int(damage_radius) + 2, 4), 8);
		} else {
			scale = Debris_Heavy_Launch(damage_radius);
			count = heavy_count;
		}
		float r = std::min(std::max(damage_radius * 0.25f, 0.5f), 2.0f);
		spread.Set(r, r, 1.0f);
	}

	const DebrisGround ground = vehicle_death ? DEBRIS_GROUND_ROCK : Ground_At(pos);
	Spawn_Chunks(pos, count, scale, base_velocity, spread, source_model, Piece_List(vehicle_death, ground));
}

void DebrisManager::Spawn(const Vector3 &pos, int count, float scale, const Vector3 &base_velocity, const Vector3 &spread)
{
	if (Is_Enabled()) {
		RandStreamGuardClass guard;
		Spawn_Chunks(pos, count, scale, base_velocity, spread, nullptr, Piece_List(false));
	}
}

int DebrisManager::Get_Live_Count(void)
{
	Prune();
	return int(Chunks.size());
}

void DebrisManager::Reset(void)
{
	PhysicsSceneClass *scene = PhysicsSceneClass::Get_Instance();
	for (DebrisChunkClass *chunk : Chunks) {
		if (scene != nullptr && chunk->Get_Culling_System() != nullptr) {
			scene->Remove_Object(chunk);
		}
		chunk->Release_Ref();
	}
	Chunks.clear();
	LastBurstVehicle = 0;
	LastBurstTime = -100.0f;
}

void DebrisManager::Shutdown(void)
{
	Reset();
	Release_Scaled(Piece_List(true));
	Release_Scaled(Piece_List(false, DEBRIS_GROUND_ROCK));
	Release_Scaled(Piece_List(false, DEBRIS_GROUND_DIRT));
	Release_Scaled(Piece_List(false, DEBRIS_GROUND_CONCRETE));
}
