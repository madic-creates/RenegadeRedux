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

#include <algorithm>
#include <cfloat>
#include "dlgconfigvideotab.h"
#include "rendercapture.h"
#include "capturestar.h"
#include "capturefade.h"
#include "nettest.h"

#include "ccamera.h"
#include "combat.h"
#include "dlgmainmenu.h"
#include "dlgtechoptions.h"
#include "dx8wrapper.h"
#include "liveoptions.h"
#include "gameinitmgr.h"
#include "campaign.h"
#include "savegame.h"
#include "gamedata.h"
#include "god.h"
#include "WWAudio.h"
#include "renegadedialogmgr.h"
#include "dialogmgr.h"
#include "movie.h"
#include "gamemode.h"
#include "hud.h"
#include "directinput.h"
#include "input.h"
#include "mainloop.h"
#include "pscene.h"
#include "vehicledirt.h"
#include "physcoltest.h"
#include "soldier.h"
#include "damage.h"
#include "gameobjmanager.h"
#include "spawn.h"
#include "vehicle.h"
#include "explosion.h"
#include "assetmgr.h"
#include "objlibrary.h"
#include "physicalgameobj.h"
#include "part_emt.h"
#include "mesh.h"
#include "matinfo.h"
#include "movephys.h"
#include "encyclopediamgr.h"
#include "dlgevaencyclopedia.h"
#include "menutour.h"
#include "mapper.h"
#include "part_buf.h"
#include "pointgr.h"
#include "rhi/rhi.h"
#include "v3_rnd.h"
#include "crandom.h"
#include "hanim.h"
#include "bullet.h"
#include "scriptcommands.h"
#include "staticanimphys.h"
#include "weaponmanager.h"
#include "weaponbag.h"
#include "weapons.h"
#include "transientlights.h"
#include "traces.h"
#include "definitionmgr.h"
#include "combatchunkid.h"
#include <cctype>
#include "timemgr.h"
#include "ww3d.h"
#include "wwdebug.h"
#include "win.h"

#include "capturerecord.h"
#include "capturepath.h"
#include "screenfademanager.h"

#include <chrono>
#include <thread>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace
{

struct CaptureView
{
	std::string Name;
	Vector3 Eye;
	Vector3 Target;
};

enum class CaptureState
{
	DISABLED,
	WAIT_MENU,
	WAIT_LEVEL,
	SETTLE,
	SETUP_VIEW,
	PLAY,
	PREROLL,
	CAPTURING,
	LEAVING,
	DONE,
};

// Settings
bool			Enabled = false;
std::string	MapName;
std::string	OutDir;
std::string	ViewsFile;
int			SettleFrames = 150;					// game frames at a fixed 1/30 s before freezing time

// Timing constants
const int	STEP_TICKS = TICKS_PER_SECOND / 30;
const int	MENU_WAIT_FRAMES = 30;				// frames to let the menu finish appearing
int			PrerollFrames = 3;					// frames rendered at a view before capturing (--capture-preroll)
bool		MenuShot = false;					// --capture-menu-shot: also save the main menu as menu.tga
int			PlaySeconds = 0;					// --capture-play N: after settling, run N s in real time with real focus, logging frame times
FILE			*PlayLog = nullptr;
std::chrono::steady_clock::time_point PlayStart;
double		PlayGameSeconds = 0.0;
int			PlayBlastStep = -1;					// last 1/30 s step of the play that OPENW3D_CAPTURE_BLASTS saw
int			PlayFrames = 0;						// frames of the play so far (OPENW3D_CAPTURE_FIRE counts them)
float			TimeoutSeconds = 300.0f;			// give up after 5 minutes of real time (OPENW3D_CAPTURE_TIMEOUT=seconds overrides)
const int	LEAVE_MAX_FRAMES = 600;			// frames to wait for the level to unload before exiting anyway

// Runtime state
CaptureState					State = CaptureState::DISABLED;
int								StateFrames = 0;
float							StartSeconds = 0.0f;
std::vector<CaptureView>	Views;
size_t							CurrentView = 0;
std::vector<std::string>	Manifest;
bool								AnyFailure = false;
float								LevelFloorZ = -FLT_MAX;		// lowest point of the level's geometry (capturestar.h)
bool								StarOutReported = false;

const char *State_Name(CaptureState state)
{
	switch (state) {
		case CaptureState::DISABLED:		return "DISABLED";
		case CaptureState::WAIT_MENU:		return "WAIT_MENU";
		case CaptureState::WAIT_LEVEL:	return "WAIT_LEVEL";
		case CaptureState::SETTLE:			return "SETTLE";
		case CaptureState::SETUP_VIEW:	return "SETUP_VIEW";
		case CaptureState::PLAY:			return "PLAY";
		case CaptureState::PREROLL:		return "PREROLL";
		case CaptureState::CAPTURING:		return "CAPTURING";
		case CaptureState::LEAVING:		return "LEAVING";
		case CaptureState::DONE:			return "DONE";
	}
	return "?";
}

void Set_State(CaptureState state)
{
	State = state;
	StateFrames = 0;
}

std::string View_Path(const CaptureView &view)
{
	return (std::filesystem::path(OutDir) / (view.Name + ".tga")).string();
}

void Add_View(const char *name, const Vector3 &eye, const Vector3 &target)
{
	Views.push_back({name, eye, target});
}

bool Load_Views_File(void)
{
	std::ifstream in(ViewsFile);
	if (!in) {
		return false;
	}
	Views.clear();		// several hooks of one run load it
	std::string line;
	while (std::getline(in, line)) {
		if (line.empty() || line[0] == '#') {
			continue;
		}
		char name[128] = {};
		float ex, ey, ez, tx, ty, tz;
		if (sscanf(line.c_str(), "%127s %f %f %f %f %f %f", name, &ex, &ey, &ez, &tx, &ty, &tz) == 7) {
			Add_View(name, Vector3(ex, ey, ez), Vector3(tx, ty, tz));
		}
	}
	return !Views.empty();
}

// Terrain (buildings included) under a point, down to below the level's floor.
static bool Ground_Below(const Vector3 &pos)
{
	CastResultStruct result;
	LineSegClass ray(pos + Vector3(0.0f, 0.0f, 1.0f), Vector3(pos.X, pos.Y, std::min(LevelFloorZ, pos.Z) - 10.0f));
	PhysRayCollisionTestClass test(ray, &result, TERRAIN_ONLY_COLLISION_GROUP, COLLISION_TYPE_PROJECTILE);
	COMBAT_SCENE->Cast_Ray(test);
	return result.Fraction < 1.0f;
}

// Once the level is loaded, before the settle frames: a player with nothing under it (a mission map loaded as a
// practice map puts it at the origin, under M05 and M07) goes to the mission's start spawner (capturestar.h).
static void Place_Star_Safely(void)
{
	Vector3 wmin, wmax;
	PhysicsSceneClass::Get_Instance()->Get_Level_Extents(wmin, wmax);
	LevelFloorZ = wmin.Z;
	SoldierGameObj *star = COMBAT_STAR;
	Vector3 pos;
	star->Get_Position(&pos);
	const bool ground = Ground_Below(pos);
	char line[256];
	snprintf(line, sizeof(line), "star spawn %.2f %.2f %.2f ground %s", pos.X, pos.Y, pos.Z, ground ? "yes" : "no");
	Manifest.push_back(line);
	if (NetTest::Wanted()) {
		return;		// the server placed it
	}
	SpawnerClass *primary = ground ? nullptr : SpawnManager::Get_Primary_Spawner();
	std::vector<bool> candidates;
	if (primary != nullptr) {
		candidates.push_back(Ground_Below(primary->Get_TM().Get_Translation()));
	}
	const int choice = Choose_Capture_Star_Spawn(ground, candidates);
	if (choice == 0) {
		const Matrix3D tm = primary->Get_TM();
		star->Set_Transform(tm);
		const Vector3 to = tm.Get_Translation();
		snprintf(line, sizeof(line), "star moved to the primary spawner %s at %.2f %.2f %.2f (no ground under the spawn)",
			primary->Get_Definition().Get_Name(), to.X, to.Y, to.Z);
		Manifest.push_back(line);
	} else if (choice == CAPTURE_STAR_NOWHERE) {
		Manifest.push_back("star has no ground under the spawn and no spawner with ground: it will fall out of the map");
	}
	// OPENW3D_CAPTURE_PLAYER_AT="x y facing_degrees [z]" (capturestar.h): the player starts there, e.g. in front of a
	// building corner that OPENW3D_PLAY_INPUT then walks into. Without z on the topmost terrain under x y (a roof
	// counts: inside a building give z, the floor's height).
	CaptureStarAt at;
	if (Parse_Capture_Star_At(getenv("OPENW3D_CAPTURE_PLAYER_AT"), at)) {
		Vector3 to(at.X, at.Y, at.Z);
		if (!at.HasZ) {
			CastResultStruct result;
			LineSegClass ray(Vector3(at.X, at.Y, 500.0f), Vector3(at.X, at.Y, std::min(LevelFloorZ, 0.0f) - 10.0f));
			PhysRayCollisionTestClass test(ray, &result, TERRAIN_ONLY_COLLISION_GROUP, COLLISION_TYPE_PROJECTILE);
			COMBAT_SCENE->Cast_Ray(test);
			ray.Compute_Point(result.Fraction, &to);
			if (result.Fraction >= 1.0f) {
				Manifest.push_back("star player_at: no ground under the position, the player will fall");
			}
		}
		Matrix3D tm(true);
		tm.Translate(to + Vector3(0.0f, 0.0f, 0.2f));
		tm.Rotate_Z(DEG_TO_RADF(at.Degrees));
		star->Set_Transform(tm);
		// The star turns with the camera (SoldierGameObj takes no turn input of its own), so the facing goes there.
		COMBAT_CAMERA->Force_Heading(DEG_TO_RADF(at.Degrees));
		snprintf(line, sizeof(line), "star moved to %.2f %.2f %.2f facing %.1f (OPENW3D_CAPTURE_PLAYER_AT)", to.X, to.Y, to.Z + 0.2f,
			at.Degrees);
		Manifest.push_back(line);
	}
}

// During --capture-play or a recorded scene with OPENW3D_CAPTURE_PLAYER_AT or OPENW3D_PLAY_INPUT: where the player is,
// once a second (capture.txt "star play <s> <x> <y> <z> facing <deg>"), so a scripted walk shows where it stopped.
static void Log_Star_In_Play(double wall)
{
	static const bool wanted = getenv("OPENW3D_CAPTURE_PLAYER_AT") != nullptr || getenv("OPENW3D_PLAY_INPUT") != nullptr;
	static int logged = -1;
	SoldierGameObj *star = COMBAT_STAR;
	if (!wanted || star == nullptr || int(wall) <= logged) {
		return;
	}
	logged = int(wall);
	Vector3 pos;
	star->Get_Position(&pos);
	char line[160];
	snprintf(line, sizeof(line), "star play %d %.2f %.2f %.2f facing %.1f", logged, pos.X, pos.Y, pos.Z,
		RAD_TO_DEGF(star->Get_Facing()));
	Manifest.push_back(line);
}

// Each frame in which game time runs: a player that ended up below the level fails the run, since spawn views
// and a play that follows it no longer show the spawn (a deliberately killed player is gone, not checked).
static void Check_Star(const char *state, int frame)
{
	SoldierGameObj *star = COMBAT_STAR;
	if (star == nullptr || StarOutReported) {
		return;
	}
	Vector3 pos;
	star->Get_Position(&pos);
	if (Is_Capture_Star_Out_Of_Map(pos.Z, LevelFloorZ)) {
		char line[256];
		snprintf(line, sizeof(line), "error star out of the map at %s frame %d: z %.2f below the level floor %.2f (at %.2f %.2f)",
			state, frame, pos.Z, LevelFloorZ, pos.X, pos.Y);
		Manifest.push_back(line);
		WWDEBUG_SAY(("Render capture: %s\n", line));
		AnyFailure = true;
		StarOutReported = true;
	}
}

// OPENW3D_CAPTURE_FIND (with generated views or a views file).
static void Find_Objects(void)
{
	// OPENW3D_CAPTURE_FIND=<part of a preset name>: logs those objects (e.g. mission characters) with their
	// positions, and close-ups of the first four from two sides.
	if (const char *find = getenv("OPENW3D_CAPTURE_FIND")) {
		std::string want(find);
		std::transform(want.begin(), want.end(), want.begin(), [](unsigned char c) { return char(tolower(c)); });
		int found = 0;
		for (SLNode<BaseGameObj> *node = GameObjManager::Get_Game_Obj_List()->Head(); node != nullptr; node = node->Next()) {
			PhysicalGameObj *obj = node->Data()->As_PhysicalGameObj();
			if (obj == nullptr) {
				continue;
			}
			std::string name(obj->Get_Definition().Get_Name());
			std::string lower(name);
			std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return char(tolower(c)); });
			if (lower.find(want) == std::string::npos) {
				continue;
			}
			Vector3 pos;
			obj->Get_Position(&pos);
			// OPENW3D_CAPTURE_FIND_MOVE="x y z": the first one found is moved there first (e.g. into a building).
			float mx = 0.0f, my = 0.0f, mz = 0.0f;
			const char *move = getenv("OPENW3D_CAPTURE_FIND_MOVE");
			if (found == 0 && move != nullptr && sscanf(move, "%f %f %f", &mx, &my, &mz) == 3) {
				pos.Set(mx, my, mz);
				obj->Set_Position(pos);
			}
			char text[256];
			snprintf(text, sizeof(text), "found %s at %.2f %.2f %.2f", name.c_str(), pos.X, pos.Y, pos.Z);
			Manifest.push_back(text);
			if (found < 4) {
				const Vector3 target = pos + Vector3(0.0f, 0.0f, 1.0f);
				const std::string base = "find" + std::to_string(found);
				Add_View((base + "_a").c_str(), target + Vector3(2.2f, 1.3f, 0.5f), target);
				Add_View((base + "_b").c_str(), target + Vector3(-1.5f, -2.2f, 0.3f), target);
			}
			++found;
		}
		// Building parts too (by model name, e.g. "mct": the Master Control Terminals).
		RefPhysListIterator parts = PhysicsSceneClass::Get_Instance()->Get_Static_Anim_Object_Iterator();
		for (parts.First(); !parts.Is_Done(); parts.Next()) {
			RenderObjClass *model = parts.Peek_Obj()->Peek_Model();
			std::string name(model != nullptr && model->Get_Name() != nullptr ? model->Get_Name() : "");
			std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return char(tolower(c)); });
			if (name.find(want) == std::string::npos) {
				continue;
			}
			const Matrix3D &tm = model->Get_Transform();
			const Vector3 pos = tm.Get_Translation();
			const float frame = parts.Peek_Obj()->As_StaticAnimPhysClass() != nullptr ?
				parts.Peek_Obj()->As_StaticAnimPhysClass()->Get_Animation_Manager().Get_Current_Frame() : -1.0f;
			char text[256];
			snprintf(text, sizeof(text), "found %s at %.2f %.2f %.2f frame %.1f x %.2f %.2f y %.2f %.2f", name.c_str(), pos.X, pos.Y, pos.Z, frame,
				tm.Get_X_Vector().X, tm.Get_X_Vector().Y, tm.Get_Y_Vector().X, tm.Get_Y_Vector().Y);
			Manifest.push_back(text);
		}
	}
	// OPENW3D_CAPTURE_FIND_STATIC=<part of a model name>: static terrain meshes too (e.g. "tib": the crystals of a
	// tiberium field), each with the centre of its bounds; at most 300 lines.
	if (const char *find_static = getenv("OPENW3D_CAPTURE_FIND_STATIC")) {
		std::string want(find_static);
		std::transform(want.begin(), want.end(), want.begin(), [](unsigned char c) { return char(tolower(c)); });
		int listed = 0, matched = 0;
		RefPhysListIterator statics = PhysicsSceneClass::Get_Instance()->Get_Static_Object_Iterator();
		for (statics.First(); !statics.Is_Done(); statics.Next()) {
			RenderObjClass *model = statics.Peek_Obj()->Peek_Model();
			std::string name(model != nullptr && model->Get_Name() != nullptr ? model->Get_Name() : "");
			std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return char(tolower(c)); });
			if (name.empty() || name.find(want) == std::string::npos) {
				continue;
			}
			++matched;
			if (listed >= 300) {
				continue;
			}
			const Vector3 center = model->Get_Bounding_Box().Center;
			char text[256];
			snprintf(text, sizeof(text), "found static %s at %.2f %.2f %.2f", name.c_str(), center.X, center.Y, center.Z);
			Manifest.push_back(text);
			++listed;
		}
		Manifest.push_back("found static " + std::to_string(matched) + " matching " + want);
	}
}

void Generate_Views(void)
{
	// Overview shots from above each corner of the level, looking at the middle.
	Vector3 wmin, wmax;
	PhysicsSceneClass::Get_Instance()->Get_Level_Extents(wmin, wmax);
	const Vector3 center = (wmin + wmax) * 0.5f;
	const Vector3 size = wmax - wmin;
	const float ground = wmin.Z + size.Z * 0.25f;
	const float height = wmin.Z + size.Z * 0.75f;
	const Vector3 target(center.X, center.Y, ground);
	const float inset = 0.2f;

	Add_View("overview_sw", Vector3(wmin.X + size.X * inset, wmin.Y + size.Y * inset, height), target);
	Add_View("overview_se", Vector3(wmax.X - size.X * inset, wmin.Y + size.Y * inset, height), target);
	Add_View("overview_ne", Vector3(wmax.X - size.X * inset, wmax.Y - size.Y * inset, height), target);
	Add_View("overview_nw", Vector3(wmin.X + size.X * inset, wmax.Y - size.Y * inset, height), target);

	// Eye-level shots from the player's spawn point in four directions.
	if (SoldierGameObj *star = COMBAT_STAR) {
		Vector3 pos;
		star->Get_Position(&pos);
		const Vector3 eye = pos + Vector3(0.0f, 0.0f, 1.6f);
		Add_View("spawn_n", eye, eye + Vector3(0.0f, 10.0f, -0.5f));
		Add_View("spawn_e", eye, eye + Vector3(10.0f, 0.0f, -0.5f));
		Add_View("spawn_s", eye, eye + Vector3(0.0f, -10.0f, -0.5f));
		Add_View("spawn_w", eye, eye + Vector3(-10.0f, 0.0f, -0.5f));
	}

	// OPENW3D_CAPTURE_OBJECTS=1: close-ups of the player's soldier (seen from outside) and up to four
	// vehicles, from two sides each (tests of character / vehicle rendering).
	if (getenv("OPENW3D_CAPTURE_OBJECTS") != nullptr) {
		CombatManager::Set_First_Person(false);	// the player's soldier is drawn (third person)
		int vehicles = 0;
		for (SLNode<SmartGameObj> *node = GameObjManager::Get_Smart_Game_Obj_List()->Head(); node != nullptr; node = node->Next()) {
			SmartGameObj *obj = node->Data();
			const bool soldier = obj == COMBAT_STAR;
			const bool vehicle = obj->As_VehicleGameObj() != nullptr;
			if (!soldier && (!vehicle || vehicles >= 4)) {
				continue;
			}
			Vector3 pos;
			obj->Get_Position(&pos);
			const float d = soldier ? 2.2f : 6.0f;
			const Vector3 target = pos + Vector3(0.0f, 0.0f, soldier ? 1.0f : 1.2f);
			const std::string base = soldier ? std::string("soldier") : "vehicle" + std::to_string(vehicles++);
			Add_View((base + "_a").c_str(), target + Vector3(d, d * 0.6f, d * 0.25f), target);
			Add_View((base + "_b").c_str(), target + Vector3(-d * 0.7f, -d, d * 0.15f), target);
		}
	}

	Find_Objects();

	char line[256];
	snprintf(line, sizeof(line), "daylight %.2f", TransientLights::Get_Daylight());
	Manifest.push_back(line);
	snprintf(line, sizeof(line), "level_extents %.2f %.2f %.2f  %.2f %.2f %.2f",
		wmin.X, wmin.Y, wmin.Z, wmax.X, wmax.Y, wmax.Z);
	Manifest.push_back(line);
}

/*
** OPENW3D_CAPTURE_EMITTER=<emitter name>: a lasting emitter at 'where' too (e.g. e_dsp_smokebig, the
** smoke of burning wrecks): smoke rendering tests.
*/
static void Spawn_Test_Emitter(const Vector3 &where)
{
	const char *emitter_name = getenv("OPENW3D_CAPTURE_EMITTER");
	if (emitter_name == nullptr) {
		return;
	}
	RenderObjClass *emitter = WW3DAssetManager::Get_Instance()->Create_Render_Obj(emitter_name);
	if (emitter == nullptr) {
		Manifest.push_back(std::string("emitter ") + emitter_name + " not found");
		return;
	}
	emitter->Set_Position(where);
	// OPENW3D_CAPTURE_EMITTER_ANIM=<animation>@<frame>: a model (e.g. XG_AG_IonC_P1, the ion cannon strike)
	// held at that frame of its animation.
	if (const char *anim_spec = getenv("OPENW3D_CAPTURE_EMITTER_ANIM")) {
		std::string anim_name(anim_spec);
		float frame = 0.0f;
		const size_t at = anim_name.find('@');
		if (at != std::string::npos) {
			frame = float(atof(anim_name.c_str() + at + 1));
			anim_name.resize(at);
		}
		HAnimClass *anim = WW3DAssetManager::Get_Instance()->Get_HAnim(anim_name.c_str());
		if (anim != nullptr) {
			emitter->Set_Animation(anim, frame, RenderObjClass::ANIM_MODE_MANUAL);
			anim->Release_Ref();
			Manifest.push_back(std::string("emitter_anim ") + anim_spec);
		} else {
			Manifest.push_back(std::string("emitter_anim ") + anim_spec + " not found");
		}
	}
	COMBAT_SCENE->Add_Render_Object(emitter);
	TransientLights::Set_Test_Strike(emitter);
	if (emitter->Class_ID() == RenderObjClass::CLASSID_PARTICLEEMITTER) {
		static_cast<ParticleEmitterClass *>(emitter)->Start();
	}
	emitter->Release_Ref();
	Manifest.push_back(std::string("emitter ") + emitter_name);
	// OPENW3D_CAPTURE_EMITTER_COUNT=<n>: n - 1 more of the same emitter, 4 m apart in a row along x
	// (more smoke particles on screen: measuring the smoke pass against the particle count).
	const char *count_text = getenv("OPENW3D_CAPTURE_EMITTER_COUNT");
	const int count = count_text != nullptr ? std::min(std::max(atoi(count_text), 1), 64) : 1;
	for (int i = 1; i < count; ++i) {
		RenderObjClass *more = WW3DAssetManager::Get_Instance()->Create_Render_Obj(emitter_name);
		if (more == nullptr) {
			break;
		}
		more->Set_Position(where + Vector3(4.0f * float((i + 1) / 2) * ((i & 1) != 0 ? 1.0f : -1.0f), 0.0f, 0.0f));
		COMBAT_SCENE->Add_Render_Object(more);
		if (more->Class_ID() == RenderObjClass::CLASSID_PARTICLEEMITTER) {
			static_cast<ParticleEmitterClass *>(more)->Start();
		}
		more->Release_Ref();
	}
	if (count > 1) {
		Manifest.push_back("emitter_count " + std::to_string(count));
	}
}

// OPENW3D_CAPTURE_DOLLY="dx dy dz": the camera keeps moving by that many metres per frame through the
// preroll and the captured frame, arriving at the view's position as the capture is requested, so the
// renderer sees a moving camera (motion vectors, history, per-frame selections) as when walking.
static void Apply_Dolly(const CaptureView &view, int frame)
{
	static const char *dolly = getenv("OPENW3D_CAPTURE_DOLLY");
	if (dolly == nullptr || *dolly == 0 || COMBAT_CAMERA == nullptr) {
		return;
	}
	Vector3 step(0.0f, 0.0f, 0.0f);
	if (sscanf(dolly, "%f %f %f", &step.X, &step.Y, &step.Z) != 3) {
		return;
	}
	const Vector3 offset = step * float(frame);
	Matrix3D tm(true);
	tm.Look_At(view.Eye + offset, view.Target + offset, 0.0f);
	COMBAT_CAMERA->Set_Capture_Override(tm);
}

// OPENW3D_CAPTURE_OBJECT=<preset>[,<preset>...]: game objects (vehicles, with their own lighting, unlike
// OPENW3D_CAPTURE_EMITTER's bare models) placed 9 m apart along x from the effects spot.
static void Spawn_Test_Objects(const Vector3 &where)
{
	const char *list = getenv("OPENW3D_CAPTURE_OBJECT");
	if (list == nullptr) {
		return;
	}
	std::string names(list);
	size_t start = 0;
	int index = 0;
	while (start <= names.size()) {
		size_t end = names.find(',', start);
		if (end == std::string::npos) {
			end = names.size();
		}
		const std::string name = names.substr(start, end - start);
		start = end + 1;
		if (name.empty()) {
			continue;
		}
		PhysicalGameObj *obj = ObjectLibraryManager::Create_Object(name.c_str());
		if (obj == nullptr) {
			Manifest.push_back("object " + name + " not found");
			continue;
		}
		obj->Start_Observers();
		obj->Set_Position(where + Vector3(9.0f * float(index++), 0.0f, 0.5f));
		Manifest.push_back("object " + name);
	}
}

// OPENW3D_CAPTURE_BEAM=<ammo definition name>: that ammo's beam (Ammo_Obelisk: the Obelisk of Light),
// from 20 m to the west and 15 m up down to the effects spot.
static void Spawn_Test_Beam(const Vector3 &where)
{
	const char *ammo_name = getenv("OPENW3D_CAPTURE_BEAM");
	if (ammo_name == nullptr) {
		return;
	}
	DefinitionClass *def = DefinitionMgrClass::Find_Named_Definition(ammo_name, false);
	if (def == nullptr || def->Get_Class_ID() != CLASSID_DEF_AMMO) {
		Manifest.push_back(std::string("beam ") + ammo_name + " not found");
		return;
	}
	BulletManager::Create_Beam_Effect(static_cast<AmmoDefinitionClass *>(def), where + Vector3(-20.0f, 0.0f, 15.0f), where);
	const AmmoDefinitionClass *ammo = static_cast<AmmoDefinitionClass *>(def);
	char line[256];
	snprintf(line, sizeof(line), "beam %s enabled %d width %.2f time %.2f color %.2f %.2f %.2f", ammo_name, int(ammo->BeamEnabled),
		float(ammo->BeamWidth), float(ammo->BeamTime), ammo->BeamColor.X, ammo->BeamColor.Y, ammo->BeamColor.Z);
	Manifest.push_back(line);
}

/*
** OPENW3D_CAPTURE_EFFECTS=<explosion definition name, or 1 for the first one with "smoke" in its
** name>: explosions 5 m in front of the spawn point to the north and east, OPENW3D_CAPTURE_EFFECTS_FRAMES (45) frames before time
** freezes (smoke, fire and sparks in the spawn views: particle rendering tests). All explosion
** definition names go to the manifest.
*/
/*
** OPENW3D_CAPTURE_MODELS=<model>[,<model>...]: bare models (e.g. vdx_gdi_humvee, a wreck) in a row
** OPENW3D_CAPTURE_MODELS_DIST (12) m in front of the player, OPENW3D_CAPTURE_MODELS_SPACING (10) m
** apart, on the ground, turned by OPENW3D_CAPTURE_MODELS_YAW (90) degrees from the player's facing.
*/
static VehicleGameObj *TestVehicle = nullptr;
GameObjReference TestVehicleRef;	// cleared by the game when the vehicle is destroyed
// OPENW3D_CAPTURE_VEHICLES: placed vehicle game objects (headlight beams at night) and the frames they have been kept awake.
// A plain array: a referencer is a node of its target's list and must not be copied (as a vector would when it grows).
static GameObjReference PlacedVehicles[12];
static int PlacedVehicleCount = 0;
static bool PlacedVehicleHover[12] = {};		// held at its height
static Matrix3D PlacedVehicleHome[12];
static int PlacedVehicleFrames = 0;
static float TestVehicleSpeed = 0.0f;
static float TestVehicleTurn = 0.0f;
static int TestVehicleFrames = 0;

/*
** Crowd soldiers (OPENW3D_CAPTURE_SOLDIERS) kept for OPENW3D_CAPTURE_SOLDIERS_MOVE: their spawn transform and the
** direction they slide in. A fixed array: a GameObjReference links itself into its target's list and must not move.
*/
static const int MAX_TEST_SOLDIERS = 256;
static GameObjReference TestSoldierRefs[MAX_TEST_SOLDIERS];
static Matrix3D TestSoldierHome[MAX_TEST_SOLDIERS];
static Vector3 TestSoldierDir;
static int TestSoldierCount = 0;
static float TestSoldierMoveMetres = 0.0f;
static float TestSoldierMoveSeconds = 0.0f;
static bool TestSoldierMoveCircle = false;
static double TestSoldierSeconds = 0.0;

static void Spawn_Test_Models(void)
{
	static int calls = 0;
	const char *list = getenv("OPENW3D_CAPTURE_MODELS") ? getenv("OPENW3D_CAPTURE_MODELS") :
		((getenv("OPENW3D_CAPTURE_VEHICLE") || getenv("OPENW3D_CAPTURE_SOLDIERS") || getenv("OPENW3D_CAPTURE_VEHICLES")) ? "" : nullptr);
	if (list == nullptr || COMBAT_STAR == nullptr || COMBAT_CAMERA == nullptr || calls >= 2) {
		return;
	}
	++calls;
	const float dist = getenv("OPENW3D_CAPTURE_MODELS_DIST") ? float(atof(getenv("OPENW3D_CAPTURE_MODELS_DIST"))) : 12.0f;
	const float spacing = getenv("OPENW3D_CAPTURE_MODELS_SPACING") ? float(atof(getenv("OPENW3D_CAPTURE_MODELS_SPACING"))) : 10.0f;
	const char *yaw_text = getenv("OPENW3D_CAPTURE_MODELS_YAW");
	const float yaw = (yaw_text ? float(atof(yaw_text)) : 90.0f) * 3.14159265f / 180.0f;
	std::vector<std::string> names;
	std::string all(list);
	for (size_t start = 0; start <= all.size();) {
		size_t end = all.find(',', start);
		if (end == std::string::npos) {
			end = all.size();
		}
		if (end > start) {
			names.push_back(all.substr(start, end - start));
		}
		start = end + 1;
	}
	// OPENW3D_CAPTURE_MODELS_AT="x y facing_degrees": the player is moved there first (outdoors).
	if (const char *at_text = getenv("OPENW3D_CAPTURE_MODELS_AT")) {
		float x = 0.0f, y = 0.0f, deg = 0.0f;
		if (sscanf(at_text, "%f %f %f", &x, &y, &deg) == 3) {
			CastResultStruct result;
			LineSegClass ray(Vector3(x, y, 500.0f), Vector3(x, y, -500.0f));
			PhysRayCollisionTestClass test(ray, &result, TERRAIN_ONLY_COLLISION_GROUP, COLLISION_TYPE_PROJECTILE);
			COMBAT_SCENE->Cast_Ray(test);
			Vector3 ground;
			ray.Compute_Point(result.Fraction, &ground);
			float z = 0.0f;
			if (sscanf(at_text, "%*f %*f %*f %f", &z) == 1) {
				ground.Z = z;		// a fourth number: this height (inside a building)
			}
			Matrix3D tm(true);
			tm.Translate(ground + Vector3(0.0f, 0.0f, 0.2f));
			tm.Rotate_Z(deg * 3.14159265f / 180.0f);
			if (calls == 1) {
				COMBAT_STAR->Set_Transform(tm);
				return;	// the models come on the next call, once the camera has followed
			}
		}
	}
	if (calls == 1 && getenv("OPENW3D_CAPTURE_MODELS_AT") != nullptr) {
		return;
	}
	calls = 2;
	const Matrix3D &cam = COMBAT_CAMERA->Get_Transform();
	Vector3 pos = cam.Get_Translation();
	const Vector3 look = -cam.Get_Z_Vector();
	const float facing = atan2f(look.Y, look.X);
	const Vector3 fwd(cosf(facing), sinf(facing), 0.0f), right(sinf(facing), -cosf(facing), 0.0f);
	for (size_t i = 0; i < names.size(); ++i) {
		RenderObjClass *model = WW3DAssetManager::Get_Instance()->Create_Render_Obj(names[i].c_str());
		if (model == nullptr) {
			Manifest.push_back("model " + names[i] + " not found");
			continue;
		}
		Vector3 at = pos + fwd * dist + right * ((float(i) - 0.5f * float(names.size() - 1)) * spacing);
		CastResultStruct result;
		LineSegClass ray(at + Vector3(0.0f, 0.0f, 30.0f), at - Vector3(0.0f, 0.0f, 30.0f));
		PhysRayCollisionTestClass test(ray, &result, TERRAIN_ONLY_COLLISION_GROUP, COLLISION_TYPE_PROJECTILE);
		COMBAT_SCENE->Cast_Ray(test);
		ray.Compute_Point(result.Fraction, &at);
		Matrix3D tm(true);
		tm.Rotate_Z(facing + yaw);
		tm.Set_Translation(at);
		model->Set_Transform(tm);
		// The lowest point of its visible meshes on the ground: a bare model's origin is not the bottom of its wheels
		// or tracks, which a game object's physics would lift (tracked tanks sank into the ground). Helper boxes
		// (WORLDBOX, BOUNDINGBOX), blob shadows and muzzle flashes do not count.
		model->Update_Sub_Object_Transforms();
		float lowest = FLT_MAX;
		for (int s = 0; s < model->Get_Num_Sub_Objects(); ++s) {
			RenderObjClass *sub = model->Get_Sub_Object(s);
			const char *sub_name = sub->Get_Name();
			if (sub->Class_ID() == RenderObjClass::CLASSID_MESH && !strstr(sub_name, "BOX") &&
				!strstr(sub_name, "SHAD") && !strstr(sub_name, "MUZZLEFLASH") && !strstr(sub_name, "MZ")) {
				const AABoxClass &box = sub->Get_Bounding_Box();
				lowest = std::min(lowest, box.Center.Z - box.Extent.Z);
			}
			sub->Release_Ref();
		}
		if (lowest != FLT_MAX) {
			at.Z += at.Z - lowest;
			tm.Set_Translation(at);
			model->Set_Transform(tm);
		}
		// OPENW3D_CAPTURE_MODELS_ANIM=1: each model loops its own animation "<model>.<model>" (props such as flags,
		// windsocks and swinging chains, whose skins only show their deformation in motion).
		if (const char *anim_flag = getenv("OPENW3D_CAPTURE_MODELS_ANIM"); anim_flag != nullptr && atoi(anim_flag) != 0) {
			const std::string anim = names[i] + "." + names[i];
			if (HAnimClass *hanim = WW3DAssetManager::Get_Instance()->Get_HAnim(anim.c_str())) {
				model->Set_Animation(hanim, 0.0f, RenderObjClass::ANIM_MODE_LOOP);
				char line[160];
				snprintf(line, sizeof(line), "model anim %s %d frames %.2f s", anim.c_str(), hanim->Get_Num_Frames(),
					float(hanim->Get_Num_Frames()) / std::max(hanim->Get_Frame_Rate(), 1.0f));
				Manifest.push_back(line);
				hanim->Release_Ref();
			} else {
				Manifest.push_back("model anim " + anim + " not found");
			}
		}
		// Muzzle flash meshes stay hidden as on a game object (PhysicalGameObj::Hide_Muzzle_Flashes).
		for (int s = 0; s < model->Get_Num_Sub_Objects(); ++s) {
			RenderObjClass *sub = model->Get_Sub_Object(s);
			if (strstr(sub->Get_Name(), "MUZZLEFLASH") || strstr(sub->Get_Name(), "MZ")) {
				sub->Set_Hidden(true);
			}
			sub->Release_Ref();
		}
		// Vehicle models get their dirt as a vehicle game object would (vehicledirt.h; harvesters stay clean).
		RhiVehicleDirt dirt;
		if (strnicmp(names[i].c_str(), "v_", 2) == 0 && !Vehicle_Dirt_Excluded(names[i].c_str()) && VehicleDirtClass::Measure(model, dirt)) {
			VehicleDirtClass::Set(model, dirt, true);
		}
		COMBAT_SCENE->Add_Render_Object(model);
		model->Release_Ref();
		char where[160];
		snprintf(where, sizeof(where), " at %.2f %.2f %.2f", at.X, at.Y, at.Z);
		Manifest.push_back("model " + names[i] + where);
	}
	// OPENW3D_CAPTURE_SOLDIERS="<count> [preset|-] [spacing]": a crowd of soldier game objects (the player's own preset for
	// "-" or none) in rows of 8, spacing (2) m apart, the first row OPENW3D_CAPTURE_MODELS_DIST m in front of the camera,
	// facing it: RT scene cost of many skinned characters in view. OPENW3D_CAPTURE_SOLDIERS_AT="x y degrees [z]": the first row
	// is centred there instead and the rows go on in that direction (for a bench with a views file: the camera of a timed
	// play is placed only after the spawn).
	if (const char *soldiers_text = getenv("OPENW3D_CAPTURE_SOLDIERS")) {
		int count = 0;
		char preset[96] = {};
		float soldier_spacing = 2.0f;
		sscanf(soldiers_text, "%d %95s %f", &count, preset, &soldier_spacing);
		if ((preset[0] == 0 || strcmp(preset, "-") == 0) && COMBAT_STAR != nullptr) {
			snprintf(preset, sizeof(preset), "%s", COMBAT_STAR->Get_Definition().Get_Name());
		}
		Vector3 origin = pos + fwd * dist, rows = fwd, columns = right;
		float soldier_facing = facing + 3.14159265f;
		float at_x = 0.0f, at_y = 0.0f, at_deg = 0.0f, at_z = 0.0f;
		// A fourth word, the height of a floor: the ground is looked for from 1.5 m above it (inside a building; from far
		// above, the soldiers would stand on its roof).
		const int at_words = getenv("OPENW3D_CAPTURE_SOLDIERS_AT") ?
			sscanf(getenv("OPENW3D_CAPTURE_SOLDIERS_AT"), "%f %f %f %f", &at_x, &at_y, &at_deg, &at_z) : 0;
		const bool placed = at_words >= 3;
		const bool on_floor = at_words == 4;
		if (placed) {
			const float a = at_deg * 3.14159265f / 180.0f;
			origin.Set(at_x, at_y, 0.0f);
			rows.Set(cosf(a), sinf(a), 0.0f);
			columns.Set(sinf(a), -cosf(a), 0.0f);
			soldier_facing = a + 3.14159265f;
		}
		// OPENW3D_CAPTURE_SOLDIERS_ANIM="<anim>[,<anim>...]": soldier i loops animation i % n (a name without a dot gets
		// "S_A_HUMAN."), for big pose changes every frame: running (H_A_A0A1), dives (H_A_DIV1), kicks
		// (H_A_CRESENTKICK) instead of the idle stance. A name ending in "!" plays once and then holds its last frame
		// for good (the soldier stays in a locked animation state, as a boss does): death falls (H_A_622A, H_A_632A,
		// H_A_612A, H_A_FLMB), poses that never come back.
		std::vector<std::string> anims;
		std::vector<bool> anim_holds;
		if (const char *anim_text = getenv("OPENW3D_CAPTURE_SOLDIERS_ANIM")) {
			std::string all_anims(anim_text);
			for (size_t start = 0; start <= all_anims.size();) {
				size_t end = all_anims.find(',', start);
				if (end == std::string::npos) {
					end = all_anims.size();
				}
				if (end > start) {
					std::string anim = all_anims.substr(start, end - start);
					const bool hold = anim.back() == '!';
					if (hold) {
						anim.pop_back();
					}
					if (anim.find('.') == std::string::npos) {
						anim = "S_A_HUMAN." + anim;
					}
					HAnimClass *hanim = WW3DAssetManager::Get_Instance()->Get_HAnim(anim.c_str());
					if (hanim != nullptr) {
						char line[160];
						snprintf(line, sizeof(line), "soldier anim %s %d frames %.2f s%s", anim.c_str(), hanim->Get_Num_Frames(),
							float(hanim->Get_Num_Frames()) / std::max(hanim->Get_Frame_Rate(), 1.0f), hold ? " once, held" : "");
						Manifest.push_back(line);
						hanim->Release_Ref();
						anims.push_back(anim);
						anim_holds.push_back(hold);
					} else {
						Manifest.push_back("soldier anim " + anim + " not found");
					}
				}
				start = end + 1;
			}
		}
		// OPENW3D_CAPTURE_SOLDIERS_MOVE="<metres> <seconds>": every soldier also slides back and forth that far along its
		// row, one period in that many seconds of game time, each soldier a little out of step with the next
		// (Update_Test_Soldiers): skins that change place as well as pose, as running characters do. A third word
		// "circle" makes each soldier run round a circle of that diameter about its place instead, facing along the
		// path, one lap in that many seconds: place and heading keep changing, as on a long run across the map.
		if (const char *move_text = getenv("OPENW3D_CAPTURE_SOLDIERS_MOVE")) {
			char mode[16] = {};
			sscanf(move_text, "%f %f %15s", &TestSoldierMoveMetres, &TestSoldierMoveSeconds, mode);
			TestSoldierMoveCircle = strcmp(mode, "circle") == 0;
		}
		TestSoldierDir = columns;
		TestSoldierCount = 0;
		int spawned = 0;
		for (int i = 0; i < count; ++i) {
			PhysicalGameObj *obj = ObjectLibraryManager::Create_Object(preset);
			if (obj == nullptr) {
				Manifest.push_back(std::string("soldier ") + preset + " not found");
				break;
			}
			obj->Start_Observers();
			// OPENW3D_CAPTURE_UNSEEN=1: no enemy AI sees the test soldiers (SmartGameObj::Set_Unseen_By_Enemies), so an
			// enemy soldier placed in a base is not shot by its guard tower or Obelisk before the views (readability_night_far).
			if (getenv("OPENW3D_CAPTURE_UNSEEN") != nullptr && atoi(getenv("OPENW3D_CAPTURE_UNSEEN")) != 0 && obj->As_SmartGameObj() != nullptr) {
				obj->As_SmartGameObj()->Set_Unseen_By_Enemies(true);
			}
			const int row = i / 8, column = i % 8;
			Vector3 at = origin + rows * (float(row) * soldier_spacing) + columns * ((float(column) - 3.5f) * soldier_spacing);
			CastResultStruct result;
			const float reach = placed ? 200.0f : 30.0f;		// (from far above for a place away from the camera)
			at.Z = on_floor ? at_z : pos.Z;
			LineSegClass ray(at + Vector3(0.0f, 0.0f, on_floor ? 1.5f : reach), at - Vector3(0.0f, 0.0f, reach));
			PhysRayCollisionTestClass test(ray, &result, TERRAIN_ONLY_COLLISION_GROUP, COLLISION_TYPE_PROJECTILE);
			COMBAT_SCENE->Cast_Ray(test);
			ray.Compute_Point(result.Fraction, &at);
			Matrix3D tm(true);
			tm.Rotate_Z(soldier_facing);
			tm.Set_Translation(at + Vector3(0.0f, 0.0f, 0.1f));
			obj->Set_Transform(tm);
			if (!anims.empty() && obj->As_SoldierGameObj() != nullptr) {
				const bool hold = anim_holds[i % anims.size()];
				obj->As_SoldierGameObj()->Set_Animation(anims[i % anims.size()].c_str(), !hold);
				if (hold) {	// not back to standing when it ends: the last frame stays
					obj->As_SoldierGameObj()->Get_Human_State()->Set_State(HumanStateClass::LOCKED_ANIMATION);
				}
			}
			if (TestSoldierCount < MAX_TEST_SOLDIERS) {
				TestSoldierRefs[TestSoldierCount] = obj;
				TestSoldierHome[TestSoldierCount] = tm;
				++TestSoldierCount;
			}
			++spawned;
		}
		char line[160];
		snprintf(line, sizeof(line), "soldiers %d of %s%s", spawned, preset,
			getenv("OPENW3D_CAPTURE_UNSEEN") != nullptr && atoi(getenv("OPENW3D_CAPTURE_UNSEEN")) != 0 ? " unseen by enemies" : "");
		Manifest.push_back(line);
	}
	// OPENW3D_CAPTURE_VEHICLES="<preset> x y facing_degrees [ground_z [hover_height]]; ...": real vehicle game objects at those places (on the ground,
	// facing that way), e.g. several vehicles whose headlight beams light the ground and each other at night
	// (VehicleGameObj::Update_Headlight_Beam). Engine on, nobody steers them; they are kept awake while they settle.
	// With a hover height (metres over that ground) an aircraft is held there (its lamps light what is under it).
	if (const char *placed_text = getenv("OPENW3D_CAPTURE_VEHICLES")) {
		std::string all(placed_text);
		for (size_t start = 0; start < all.size() && PlacedVehicleCount < int(sizeof(PlacedVehicles) / sizeof(PlacedVehicles[0]));) {
			size_t end = all.find(';', start);
			if (end == std::string::npos) {
				end = all.size();
			}
			char preset[96] = {};
			float x = 0.0f, y = 0.0f, deg = 0.0f, floor_z = 0.0f, hover = 0.0f;
			const std::string entry = all.substr(start, end - start);
			start = end + 1;
			const int words = sscanf(entry.c_str(), "%95s %f %f %f %f %f", preset, &x, &y, &deg, &floor_z, &hover);
			if (words < 4) {
				continue;
			}
			PhysicalGameObj *obj = ObjectLibraryManager::Create_Object(preset);
			if (obj == nullptr || obj->As_VehicleGameObj() == nullptr) {
				Manifest.push_back(std::string("placed vehicle ") + preset + " not found");
				continue;
			}
			// OPENW3D_CAPTURE_VEHICLE_TEAM applies to these too (an enemy vehicle to target in the readability views).
			if (const char *team = getenv("OPENW3D_CAPTURE_VEHICLE_TEAM")) {
				obj->Set_Player_Type(atoi(team));
			}
			obj->Start_Observers();
			// A fifth number, the height of the ground there: looked for from 1.5 m above it (under an overhang or a roof
			// edge; from far above, the vehicle would stand on top).
			CastResultStruct result;
			LineSegClass ray(Vector3(x, y, words >= 5 ? floor_z + 1.5f : 500.0f), Vector3(x, y, -500.0f));
			PhysRayCollisionTestClass test(ray, &result, TERRAIN_ONLY_COLLISION_GROUP, COLLISION_TYPE_PROJECTILE);
			COMBAT_SCENE->Cast_Ray(test);
			Vector3 ground;
			ray.Compute_Point(result.Fraction, &ground);
			Matrix3D tm(true);
			tm.Rotate_Z(deg * 3.14159265f / 180.0f);
			tm.Set_Translation(ground + Vector3(0.0f, 0.0f, hover > 0.0f ? hover : 1.0f));	// above its collision box, so it drops and settles
			PlacedVehicleHover[PlacedVehicleCount] = hover > 0.0f;
			PlacedVehicleHome[PlacedVehicleCount] = tm;
			obj->Set_Transform(tm);
			obj->As_VehicleGameObj()->Enable_Engine(true);		// headlights shine with the engine on (a stand-in driver sits in)
			// OPENW3D_CAPTURE_UNSEEN=1 hides these from enemy AI as well (see the soldiers).
			if (getenv("OPENW3D_CAPTURE_UNSEEN") != nullptr && atoi(getenv("OPENW3D_CAPTURE_UNSEEN")) != 0) {
				obj->As_VehicleGameObj()->Set_Unseen_By_Enemies(true);
			}
			PlacedVehicles[PlacedVehicleCount++] = obj;
			char line[200];
			snprintf(line, sizeof(line), "placed vehicle %s at %.1f %.1f %.1f facing %.0f", preset, ground.X, ground.Y, ground.Z, deg);
			Manifest.push_back(line);
		}
	}
	// OPENW3D_CAPTURE_VEHICLE="<preset> [metres per frame] [turret degrees per frame]": a real vehicle game object in
	// front of the camera, side on. In sequence mode it slides forward and aims its turret round (Update_Test_Vehicle),
	// so tread scrolling, suspension and turret/barrel bones can be checked.
	if (const char *vehicle_text = getenv("OPENW3D_CAPTURE_VEHICLE")) {
		char preset[96] = {};
		sscanf(vehicle_text, "%95s %f %f", preset, &TestVehicleSpeed, &TestVehicleTurn);
		PhysicalGameObj *obj = ObjectLibraryManager::Create_Object(preset);
		if (obj == nullptr || obj->As_VehicleGameObj() == nullptr) {
			Manifest.push_back(std::string("vehicle ") + preset + " not found");
			return;
		}
		// OPENW3D_CAPTURE_VEHICLE_TEAM=<player type> (0 Nod, 1 GDI): its team, e.g. an enemy target for play checks
		// that shoot at it (a GDI preset is friendly to a GDI player and takes no damage from him).
		if (const char *team = getenv("OPENW3D_CAPTURE_VEHICLE_TEAM")) {
			obj->Set_Player_Type(atoi(team));
		}
		obj->Start_Observers();
		Vector3 at = pos + fwd * dist;
		CastResultStruct result;
		LineSegClass ray(at + Vector3(0.0f, 0.0f, 30.0f), at - Vector3(0.0f, 0.0f, 30.0f));
		PhysRayCollisionTestClass test(ray, &result, TERRAIN_ONLY_COLLISION_GROUP, COLLISION_TYPE_PROJECTILE);
		COMBAT_SCENE->Cast_Ray(test);
		ray.Compute_Point(result.Fraction, &at);
		Matrix3D tm(true);
		tm.Rotate_Z(facing + yaw);
		tm.Set_Translation(at + Vector3(0.0f, 0.0f, 2.0f));	// above its collision box, so it drops and settles
		obj->Set_Transform(tm);
		TestVehicle = obj->As_VehicleGameObj();
		TestVehicleRef = obj;
		TestVehicle->Enable_Engine(TestVehicleSpeed != 0.0f);	// driven vehicles get their stand-in driver
		Manifest.push_back(std::string("vehicle ") + preset);
		// Tread meshes (V_TREAD_* / V_TRACK_*) and whether their material scrolls (linear offset mapper).
		RenderObjClass *model = obj->Peek_Model();
		for (int i = 0; model != nullptr && i < model->Get_Num_Sub_Objects(); ++i) {
			RenderObjClass *sub = model->Get_Sub_Object(i);
			const char *dot = sub ? strchr(sub->Get_Name(), '.') : nullptr;
			if (dot != nullptr && (strnicmp(dot + 1, "V_TREAD", 7) == 0 || strnicmp(dot + 1, "V_TRACK", 7) == 0) && sub->Class_ID() == RenderObjClass::CLASSID_MESH) {
				MaterialInfoClass *info = static_cast<MeshClass *>(sub)->Get_Material_Info();
				int scrolling = 0;
				for (int m = 0; info != nullptr && m < info->Vertex_Material_Count(); ++m) {
					TextureMapperClass *mapper = info->Peek_Vertex_Material(m)->Get_Mapper(0);
					scrolling += mapper != nullptr && mapper->Mapper_ID() == TextureMapperClass::MAPPER_ID_LINEAR_OFFSET;
					REF_PTR_RELEASE(mapper);
				}
				REF_PTR_RELEASE(info);
				Manifest.push_back(std::string("  tread ") + sub->Get_Name() + (scrolling ? " scrolls" : " static"));
			}
			REF_PTR_RELEASE(sub);
		}
	}
}

// Moves the test vehicle and turns its turret through the game's own targeting.
/*
** OPENW3D_CAPTURE_SOLDIERS_MOVE: places each crowd soldier on its slide for this much game time.
*/
static void Update_Test_Soldiers(float frame_seconds)
{
	if (TestSoldierCount == 0 || TestSoldierMoveMetres == 0.0f || TestSoldierMoveSeconds <= 0.0f) {
		return;
	}
	TestSoldierSeconds += frame_seconds;
	for (int i = 0; i < TestSoldierCount; ++i) {
		PhysicalGameObj *obj = TestSoldierRefs[i].Get_Ptr() ? TestSoldierRefs[i].Get_Ptr()->As_PhysicalGameObj() : nullptr;
		if (obj == nullptr) {
			continue;
		}
		const double phase = TestSoldierSeconds / TestSoldierMoveSeconds + double(i) * 0.137;
		const double angle = phase * 2.0 * 3.14159265358979;
		Matrix3D tm = TestSoldierHome[i];
		if (TestSoldierMoveCircle) {
			// Round a circle of diameter TestSoldierMoveMetres that starts at its place, facing along the path.
			const float radius = TestSoldierMoveMetres * 0.5f;
			const Vector3 home = tm.Get_Translation();
			const Vector3 centre = home - TestSoldierDir * radius;
			const Vector3 at = centre + Vector3(float(cos(angle)) * TestSoldierDir.X - float(sin(angle)) * TestSoldierDir.Y,
				float(sin(angle)) * TestSoldierDir.X + float(cos(angle)) * TestSoldierDir.Y, 0.0f) * radius;
			const float heading = atan2f(TestSoldierDir.Y, TestSoldierDir.X) + float(angle) + 3.14159265f * 0.5f;
			tm.Make_Identity();
			tm.Rotate_Z(heading);
			tm.Set_Translation(Vector3(at.X, at.Y, home.Z));
		} else {
			const float offset = TestSoldierMoveMetres * 0.5f * float(sin(angle));
			tm.Set_Translation(tm.Get_Translation() + TestSoldierDir * offset);
		}
		obj->Set_Transform(tm);
	}
}

static void Update_Test_Vehicle(void)
{
	// The placed vehicles (OPENW3D_CAPTURE_VEHICLES) settle like the test vehicle: awake for their first 90 frames.
	for (int i = 0; i < PlacedVehicleCount; ++i) {
		PhysicalGameObj *obj = PlacedVehicleHover[i] && PlacedVehicles[i].Get_Ptr() != nullptr ? PlacedVehicles[i].Get_Ptr()->As_PhysicalGameObj() : nullptr;
		if (obj != nullptr) {
			obj->Set_Transform(PlacedVehicleHome[i]);
			if (obj->Peek_Physical_Object() != nullptr && obj->Peek_Physical_Object()->As_MoveablePhysClass() != nullptr) {
				obj->Peek_Physical_Object()->As_MoveablePhysClass()->Set_Velocity(Vector3(0.0f, 0.0f, 0.0f));
			}
		}
	}
	if (PlacedVehicleCount > 0 && PlacedVehicleFrames < 90) {
		++PlacedVehicleFrames;
		for (int i = 0; i < PlacedVehicleCount; ++i) {
			PhysicalGameObj *obj = PlacedVehicles[i].Get_Ptr() != nullptr ? PlacedVehicles[i].Get_Ptr()->As_PhysicalGameObj() : nullptr;
			if (obj != nullptr && obj->Peek_Physical_Object() != nullptr) {
				obj->Peek_Physical_Object()->Force_Awake();
			}
		}
	}
	if (TestVehicleRef.Get_Ptr() == nullptr) {	// none, or destroyed (an empty helicopter that crashed)
		TestVehicle = nullptr;
	}
	if (TestVehicle == nullptr) {
		return;
	}
	++TestVehicleFrames;
	// Keep it simulated while it settles: a vehicle nobody drives can fall asleep in mid-air at its spawn height.
	if (TestVehicleFrames < 90 && TestVehicle->Peek_Physical_Object() != nullptr) {
		TestVehicle->Peek_Physical_Object()->Force_Awake();
		if (TestVehicleFrames == 1 && TestVehicle->Peek_Physical_Object()->As_MoveablePhysClass() != nullptr) {
			TestVehicle->Peek_Physical_Object()->As_MoveablePhysClass()->Set_Velocity(Vector3(0.0f, 0.0f, -1.0f));
		}
	}
	// OPENW3D_CAPTURE_VEHICLE_ENTER=1: the player gets in once it has settled.
	if (TestVehicleFrames == 60 && getenv("OPENW3D_CAPTURE_VEHICLE_ENTER") != nullptr) {
		TestVehicle->Add_Occupant(COMBAT_STAR);
	}
	// After it has settled: each wheel's hub (WHEELC*) height in the vehicle's own space, to compare with the
	// model's rest pose (how far the suspension holds the wheels below where they were modelled).
	if (TestVehicleFrames == 90 || TestVehicleFrames == 400) {
		RenderObjClass *model = TestVehicle->Peek_Model();
		Matrix3D inv;
		model->Get_Transform().Get_Orthogonal_Inverse(inv);
		{	// the ground under the vehicle's origin, in the vehicle's own space
			const Vector3 at = model->Get_Transform().Get_Translation();
			CastResultStruct result;
			LineSegClass ray(at + Vector3(0.0f, 0.0f, 5.0f), at - Vector3(0.0f, 0.0f, 10.0f));
			PhysRayCollisionTestClass test(ray, &result, TERRAIN_ONLY_COLLISION_GROUP, COLLISION_TYPE_PROJECTILE);
			COMBAT_SCENE->Cast_Ray(test);
			Vector3 hit;
			ray.Compute_Point(result.Fraction, &hit);
			char line[160];
			snprintf(line, sizeof(line), "  ground %.3f below origin frame %d", at.Z - hit.Z, TestVehicleFrames);
			Manifest.push_back(line);
		}
		for (int b = 0; b < model->Get_Num_Bones(); ++b) {
			const char *name = model->Get_Bone_Name(b);
			if (name != nullptr && strnicmp(name, "WHEELC", 6) == 0) {
				const Vector3 p = inv * model->Get_Bone_Transform(b).Get_Translation();
				char line[160];
				snprintf(line, sizeof(line), "  wheel %s settled at %.3f %.3f %.3f frame %d", name, p.X, p.Y, p.Z, TestVehicleFrames);
				Manifest.push_back(line);
			}
		}
	}
	Matrix3D tm = TestVehicle->Get_Transform();
	Vector3 forward;
	tm.Get_X_Vector(&forward);
	forward.Z = 0.0f;
	tm.Set_Translation(tm.Get_Translation() + forward * TestVehicleSpeed);
	if (TestVehicleSpeed != 0.0f) {
		TestVehicle->Set_Transform(tm);
	}
	const float angle = DEG_TO_RADF(TestVehicleTurn * float(TestVehicleFrames));
	Vector3 dir = tm.Rotate_Vector(Vector3(cosf(angle), sinf(angle), 0.0f));
	TestVehicle->Set_Targeting(tm.Get_Translation() + dir * 30.0f + Vector3(0.0f, 0.0f, 1.5f));
}

void Spawn_Test_Effects(void)
{
	Spawn_Test_Models();
	const char *wanted = getenv("OPENW3D_CAPTURE_EFFECTS");
	if (wanted == nullptr || COMBAT_STAR == nullptr) {
		return;
	}
	DefinitionClass *chosen = nullptr, *first = nullptr;
	std::string names = "explosions";
	for (DefinitionClass *def = DefinitionMgrClass::Get_First(CLASSID_DEF_EXPLOSION); def != nullptr;
		def = DefinitionMgrClass::Get_Next(def, CLASSID_DEF_EXPLOSION)) {
		const std::string name = def->Get_Name();
		names += " " + name;
		std::string lower = name;
		for (char &c : lower) {
			c = char(tolower((unsigned char)c));
		}
		if (first == nullptr) {
			first = def;
		}
		if (chosen == nullptr && (strcmp(wanted, "1") == 0 ? lower.find("smoke") != std::string::npos : _stricmp(wanted, name.c_str()) == 0)) {
			chosen = def;
		}
	}
	Manifest.push_back(names);
	if (chosen == nullptr) {
		chosen = first;
	}
	if (chosen == nullptr) {
		return;
	}
	Manifest.push_back(std::string("effect ") + chosen->Get_Name());
	Vector3 pos;
	COMBAT_STAR->Get_Position(&pos);
	// OPENW3D_CAPTURE_EFFECTS_AT="x y": one explosion on the ground there instead (outdoor tests).
	float at_x = 0.0f, at_y = 0.0f;
	const char *at = getenv("OPENW3D_CAPTURE_EFFECTS_AT");
	if (at != nullptr && sscanf(at, "%f %f", &at_x, &at_y) == 2) {
		CastResultStruct result;
		LineSegClass ray(Vector3(at_x, at_y, 500.0f), Vector3(at_x, at_y, -500.0f));
		PhysRayCollisionTestClass test(ray, &result, TERRAIN_ONLY_COLLISION_GROUP, COLLISION_TYPE_PROJECTILE);
		COMBAT_SCENE->Cast_Ray(test);
		Vector3 ground;
		ray.Compute_Point(result.Fraction, &ground);
		Manifest.push_back("effect_at " + std::to_string(ground.X) + " " + std::to_string(ground.Y) + " " + std::to_string(ground.Z));
		Spawn_Test_Emitter(ground + Vector3(0.0f, 0.0f, 0.5f));
		Spawn_Test_Objects(ground);
		Spawn_Test_Beam(ground + Vector3(0.0f, 0.0f, 0.5f));
		ExplosionManager::Create_Explosion_At(chosen->Get_ID(), ground + Vector3(0.0f, 0.0f, 0.2f), nullptr);
		// Particles are simulated where the camera is: the player (and with it the camera) moves next to it.
		COMBAT_STAR->Set_Position(ground + Vector3(0.0f, -10.0f, 1.0f));
		return;
	}
	Spawn_Test_Emitter(pos + Vector3(0.0f, 5.0f, 0.5f));
	ExplosionManager::Create_Explosion_At(chosen->Get_ID(), pos + Vector3(0.0f, 5.0f, 0.2f), nullptr);
	ExplosionManager::Create_Explosion_At(chosen->Get_ID(), pos + Vector3(5.0f, 0.0f, 0.2f), nullptr);
}

/*
** Live graphics options (rrtest.py live-check), with OPENW3D_CAPTURE_SEQUENCE:
** OPENW3D_CAPTURE_SEQUENCE_VIEW=1 (with --capture-views): from frame 2 the camera is fixed at the first view, HUD off.
** OPENW3D_TEST_OPTION="<frame> <IniKey>=<value>[,<IniKey>=<value>...]": at that frame the options are set as the
** options screen sets them (LiveOptions::Set_Option) and applied (LiveOptions::Request_Apply).
** OPENW3D_TEST_OPTION_REPEAT="<count> <every>": after that first change, they flip back and forth 'count' times,
** every 'every' frames (leak runs).
** OPENW3D_TEST_OPTION_THEN="<frame> <IniKey>=<value>[,...]": one more change at a later frame (two applies in a row, e.g.
** Filmic on while HDR is off, then HDR on). Setting a value an option already has changes nothing (apply skipped).
*/
static bool SequenceViewSet = false;

// OPENW3D_CAPTURE_HUD=1 also keeps the HUD in the sequence hooks that turn it off for a clean picture (held view, blasts,
// fire): target outline and health bar over smoke (the readability entries of the visual set).
static bool Capture_Hud_Kept(void)
{
	return getenv("OPENW3D_CAPTURE_HUD") != nullptr;
}

static void Update_Test_Option_Then(int frame)
{
	static const char *spec = getenv("OPENW3D_TEST_OPTION_THEN");
	int at = 0, used = 0;
	if (spec == nullptr || sscanf(spec, "%d %n", &at, &used) < 1 || used == 0 || frame != at) {
		return;
	}
	LiveOptions::Set_Options_From_Text(spec + used);
	LiveOptions::Request_Apply();
	Manifest.push_back("option " + std::string(spec + used) + " at " + std::to_string(frame));
}

static void Update_Test_Option(int frame)
{
	if (frame == 2 && getenv("OPENW3D_CAPTURE_SEQUENCE_VIEW") != nullptr && !ViewsFile.empty() && Load_Views_File() &&
		!Views.empty()) {
		HUDClass::Enable(Capture_Hud_Kept());
		CombatManager::Set_First_Person(false);
		Matrix3D tm(true);
		tm.Look_At(Views[0].Eye, Views[0].Target, 0.0f);
		COMBAT_CAMERA->Set_Capture_Override(tm);
		SequenceViewSet = true;
		Manifest.push_back("sequence view " + Views[0].Name);
	}
	// OPENW3D_CAPTURE_SEQUENCE_SWITCH=<frame>: the held sequence view turns to the views file's second view at that frame, while
	// game time runs (time-dependent effects such as eye adaptation, docs/specs/eye-adaptation.md, ease in the frames after).
	static const char *seq_switch = getenv("OPENW3D_CAPTURE_SEQUENCE_SWITCH");
	if (SequenceViewSet && seq_switch != nullptr && frame == atoi(seq_switch) && Views.size() >= 2) {
		Matrix3D tm(true);
		tm.Look_At(Views[1].Eye, Views[1].Target, 0.0f);
		COMBAT_CAMERA->Set_Capture_Override(tm);
		Manifest.push_back("sequence view " + Views[1].Name + " at " + std::to_string(frame));
	}
	Update_Test_Option_Then(frame);
	static const char *spec = getenv("OPENW3D_TEST_OPTION");
	int at = 0, used = 0;
	if (spec == nullptr || sscanf(spec, "%d %n", &at, &used) < 1 || used == 0) {
		return;
	}
	const char *changed = spec + used;
	static std::string original;		// "Key=old,..." of the keys in the spec, from before the first change
	int count = 0, every = 0;
	if (const char *repeat = getenv("OPENW3D_TEST_OPTION_REPEAT")) {
		sscanf(repeat, "%d %d", &count, &every);
	}
	const char *values = nullptr;
	if (frame == at) {
		original.clear();
		std::string list(changed);
		for (size_t start = 0; start < list.size();) {
			size_t end = list.find(',', start);
			if (end == std::string::npos) {
				end = list.size();
			}
			const std::string key = list.substr(start, list.find('=', start) < end ? list.find('=', start) - start : end - start);
			int value = 0;
			if (LiveOptions::Get_Option(key.c_str(), value)) {
				original += (original.empty() ? "" : ",") + key + "=" + std::to_string(value);
			}
			start = end + 1;
		}
		values = changed;
	} else if (count > 0 && every > 0 && frame > at && (frame - at) % every == 0 && (frame - at) / every <= count) {
		values = ((frame - at) / every) % 2 == 0 ? changed : original.c_str();
	}
	if (values == nullptr) {
		return;
	}
	LiveOptions::Set_Options_From_Text(values);
	LiveOptions::Request_Apply();
	Manifest.push_back("option " + std::string(values) + " at " + std::to_string(frame));
}

/*
** OPENW3D_CAPTURE_BLASTS="first period name,name,..." (with OPENW3D_CAPTURE_SEQUENCE, OPENW3D_CAPTURE_EFFECTS_AT="x y"
** and --capture-views, whose first view is the camera): from frame 'first' on, every 'period' frames the next
** explosion definition goes off there; "@model" places a model or emitter instead, until the next one.
** With --capture-play the frames are 1/30 s steps of the play's wall time and the list starts over at its end
** (a lasting fight for timed runs, the same number of blasts whatever the frame rate).
*/
static void Update_Test_Blasts(int frame, bool wrap = false)
{
	static const char *spec = getenv("OPENW3D_CAPTURE_BLASTS");
	if (spec == nullptr) {
		return;
	}
	int first = 0, period = 0, used = 0;
	float x = 0.0f, y = 0.0f;
	const char *at = getenv("OPENW3D_CAPTURE_EFFECTS_AT");
	if (sscanf(spec, "%d %d %n", &first, &period, &used) < 2 || period <= 0) {
		return;
	}
	if (frame == first - 25) {
		HUDClass::Enable(Capture_Hud_Kept());
		CombatManager::Set_First_Person(false);
		if (!ViewsFile.empty() && Load_Views_File() && !Views.empty()) {
			Matrix3D tm(true);
			tm.Look_At(Views[0].Eye, Views[0].Target, 0.0f);
			COMBAT_CAMERA->Set_Capture_Override(tm);
		}
	}
	if (frame < first || (frame - first) % period != 0 ||
		at == nullptr || sscanf(at, "%f %f", &x, &y) != 2) {
		return;
	}
	std::string names(spec + used), name;
	int index = (frame - first) / period;
	if (wrap) {
		index %= int(std::count(names.begin(), names.end(), ',')) + 1;
	}
	for (int skip = index; skip >= 0; --skip) {
		const size_t comma = names.find(',');
		name = names.substr(0, comma);
		if (comma == std::string::npos) {
			if (skip > 0) {
				name.clear();
			}
			break;
		}
		names.erase(0, comma + 1);
	}
	static RenderObjClass *placed = nullptr;
	if (placed != nullptr) {
		placed->Remove();
		REF_PTR_RELEASE(placed);
	}
	if (name.empty()) {
		return;
	}
	CastResultStruct result;
	LineSegClass ray(Vector3(x, y, Views.empty() ? 60.0f : Views[0].Target.Z + 5.0f), Vector3(x, y, -500.0f));
	PhysRayCollisionTestClass test(ray, &result, TERRAIN_ONLY_COLLISION_GROUP, COLLISION_TYPE_PROJECTILE);
	COMBAT_SCENE->Cast_Ray(test);
	Vector3 ground;
	ray.Compute_Point(result.Fraction, &ground);
	Manifest.push_back("blast " + name + " frame " + std::to_string(frame) + " at " + std::to_string(ground.X) + " " + std::to_string(ground.Y) + " " + std::to_string(ground.Z));
	if (name[0] == '@') {
		placed = WW3DAssetManager::Get_Instance()->Create_Render_Obj(name.c_str() + 1);
		if (placed == nullptr) {
			Manifest.push_back("not found");
			return;
		}
		placed->Set_Position(ground + Vector3(0.0f, 0.0f, 0.3f));
		COMBAT_SCENE->Add_Render_Object(placed);
		if (placed->Class_ID() == RenderObjClass::CLASSID_PARTICLEEMITTER) {
			static_cast<ParticleEmitterClass *>(placed)->Start();
		}
		return;
	}
	DefinitionClass *def = DefinitionMgrClass::Find_Named_Definition(name.c_str(), false);
	if (def == nullptr || def->Get_Class_ID() != CLASSID_DEF_EXPLOSION) {
		std::string all = "not found; explosions";
		for (def = DefinitionMgrClass::Get_First(CLASSID_DEF_EXPLOSION); def != nullptr; def = DefinitionMgrClass::Get_Next(def, CLASSID_DEF_EXPLOSION)) {
			all += std::string(" ") + def->Get_Name();
		}
		Manifest.push_back(all);
		return;
	}
	ExplosionManager::Create_Explosion_At(def->Get_ID(), ground + Vector3(0.0f, 0.0f, 0.2f), nullptr);
}

/*
** OPENW3D_CAPTURE_FIRE="first last [weapon [sweep]]" (with OPENW3D_CAPTURE_SEQUENCE and --capture-views): the
** player stands on the ground under the first view's eye in first person, the camera fixed at that view, and
** holds the primary trigger from frame 'first' to 'last' (muzzle flashes, tracers, impacts, bullet holes).
** 'weapon' is a weapon definition name, given and selected 25 frames before (all names go to the manifest if it
** is unknown; "-" keeps the player's own). 'sweep' moves the aim sideways across that many metres at the target
** during the burst (a row of holes instead of one cluster). The clip never runs dry, so no reload breaks the
** burst. Each frame the aim is 0.3 m in front of what the line from the eye hits: the first-person shot only
** leaves the first-person muzzle when nothing is hit on the way to the aim point (WeaponClass::Fire_Bullet).
** With --capture-play (no sequence needed) the frames are the play's own frames, counted from its start.
*/
static Vector3 Fire_Aim_Point(const Vector3 &eye, const Vector3 &toward, bool *hit_something)
{
	Vector3 dir = toward - eye;
	dir.Normalize();
	CastResultStruct hit;
	LineSegClass line(eye, eye + dir * 200.0f);
	PhysRayCollisionTestClass test(line, &hit, BULLET_COLLISION_GROUP, COLLISION_TYPE_PROJECTILE);
	PhysClass *body = COMBAT_STAR->Peek_Physical_Object();
	body->Inc_Ignore_Counter();		// the eye is inside the player's own collision box
	COMBAT_SCENE->Cast_Ray(test);
	body->Dec_Ignore_Counter();
	Vector3 at;
	line.Compute_Point(hit.Fraction, &at);
	*hit_something = hit.Fraction < 1.0f;
	return *hit_something ? at - dir * 0.3f : toward;
}

static void Update_Test_Fire(int frame)
{
	static const char *spec = getenv("OPENW3D_CAPTURE_FIRE");
	if (spec == nullptr || COMBAT_STAR == nullptr || COMBAT_CAMERA == nullptr || COMBAT_SCENE == nullptr) {
		return;
	}
	int first = 0, last = 0;
	char weapon_name[96] = {};
	float sweep = 0.0f;
	const int fields = sscanf(spec, "%d %d %95s %f", &first, &last, weapon_name, &sweep);
	if (fields < 2 || last < first) {
		return;
	}
	if (frame == first - 25) {
		if (ViewsFile.empty() || !Load_Views_File() || Views.empty()) {
			Manifest.push_back("fire: needs a views file");
			return;
		}
		HUDClass::Enable(Capture_Hud_Kept());
		CombatManager::Set_First_Person(true);
		const CaptureView &view = Views[0];
		Matrix3D cam(true);
		cam.Look_At(view.Eye, view.Target, 0.0f);
		COMBAT_CAMERA->Set_Capture_Override(cam);
		CastResultStruct result;
		LineSegClass ray(view.Eye, view.Eye - Vector3(0.0f, 0.0f, 10.0f));
		PhysRayCollisionTestClass test(ray, &result, TERRAIN_ONLY_COLLISION_GROUP, COLLISION_TYPE_PROJECTILE);
		COMBAT_SCENE->Cast_Ray(test);
		Vector3 ground;
		ray.Compute_Point(result.Fraction, &ground);
		Matrix3D body(true);
		body.Rotate_Z(atan2f(view.Target.Y - view.Eye.Y, view.Target.X - view.Eye.X));
		body.Set_Translation(ground + Vector3(0.0f, 0.0f, 0.05f));
		COMBAT_STAR->Set_Transform(body);
		char line[160];
		snprintf(line, sizeof(line), "fire stand %.2f %.2f %.2f (eye %.2f above)", ground.X, ground.Y, ground.Z, view.Eye.Z - ground.Z);
		Manifest.push_back(line);
		if (fields >= 3 && strcmp(weapon_name, "-") != 0) {
			WeaponBagClass *bag = COMBAT_STAR->Get_Weapon_Bag();
			if (bag->Add_Weapon(weapon_name, 999) != nullptr) {
				bag->Select_Weapon_Name(weapon_name);
			} else {
				std::string all = std::string("fire weapon ") + weapon_name + " not found; weapons";
				for (DefinitionClass *def = DefinitionMgrClass::Get_First(CLASSID_DEF_WEAPON); def != nullptr;
					def = DefinitionMgrClass::Get_Next(def, CLASSID_DEF_WEAPON)) {
					all += std::string(" ") + def->Get_Name();
				}
				Manifest.push_back(all);
			}
		}
	}
	if (frame < first - 25 || Views.empty()) {
		return;
	}
	// Where the aim is in the burst: -0.5 .. 0.5 of the sweep, sideways at the target.
	const CaptureView &view = Views[0];
	const float t = last > first ? std::min(std::max(float(frame - first) / float(last - first), 0.0f), 1.0f) : 0.5f;
	Vector3 side(view.Eye.Y - view.Target.Y, view.Target.X - view.Eye.X, 0.0f);
	if (side.Length2() > 0.0f) {
		side.Normalize();
	}
	bool hit_something = false;
	const Vector3 aim = Fire_Aim_Point(view.Eye, view.Target + side * (sweep * (t - 0.5f)), &hit_something);
	// The fixed camera does not aim for the star (CCameraClass::Update), so aim here, after the game's think.
	COMBAT_STAR->Set_Targeting(aim);
	const bool firing = frame >= first && frame <= last;
	if (firing) {
		GameInFocus = true;		// Input::Update only takes the test values with focus (the window is shown without activation)
		if (WeaponClass *weapon = COMBAT_STAR->Get_Weapon()) {
			weapon->Set_Clip_Rounds(std::max(weapon->Get_Clip_Rounds(), 2));
			if (frame == first || frame == last) {
				char line[200];
				snprintf(line, sizeof(line), "fire %s frame %d with %s aim %.2f %.2f %.2f%s", frame == first ? "start" : "end", frame,
					weapon->Get_Name(), aim.X, aim.Y, aim.Z, hit_something ? "" : " (nothing hit)");
				Manifest.push_back(line);
			}
		}
	}
	Input::Set_Test_Value(INPUT_FUNCTION_FIRE_WEAPON_PRIMARY, firing ? 1.0f : 0.0f);
}

// Restarts every generator that explosions, particles and their textures draw from, with seeds made from
// the frame number. Called each fixed-step frame of the level, so the same frame of two runs gets the same
// random numbers however many were drawn while the menu and the level loaded (that number varies).
void Seed_Effect_Randoms(int frame)
{
	const unsigned seed = 12345u + unsigned(frame) * 2654435761u;
	srand(seed);										// WWMath::Random_Float: camera shake, debris, sounds
	Vector3Randomizer::Seed_Random(seed ^ 0x5bd1e995u);	// emitter positions and velocities
	ParticleBufferClass::Seed_Random(seed ^ 0x27d4eb2fu);		// per-particle color, size, rotation, frame tables
	RandomTextureMapperClass::Seed_Random(seed ^ 0x165667b1u);	// random UV mappers (fire, smoke)
	FreeRandom.Seed(seed ^ 0x9e3779b9u);				// blast orientation and other visual-only picks
}

void Write_Manifest(void)
{
	std::ofstream out(std::filesystem::path(OutDir) / "capture.txt");
	out << "map " << MapName << '\n';
	int w = 0, h = 0, bits = 0;
	bool windowed = false;
	WW3D::Get_Device_Resolution(w, h, bits, windowed);
	out << "resolution " << w << " " << h << '\n';
	out << "settle_frames " << SettleFrames << '\n';
	out << "preroll_frames " << PrerollFrames << '\n';
	out << "result " << (AnyFailure ? "FAILED" : "OK") << '\n';
	for (const std::string &line : Manifest) {
		out << line << '\n';
	}
}

// Writes the manifest, then leaves the level through the normal end-of-game path so the
// program shuts down in the same order as when a player quits (exiting straight out of a
// running level tears things down in an order the engine doesn't support).
void Finish(void)
{
	Write_Manifest();
	WWDEBUG_SAY(("Render capture finished: %s\n", AnyFailure ? "FAILED" : "OK"));

	if (COMBAT_CAMERA != nullptr) {
		COMBAT_CAMERA->Clear_Capture_Override();
	}
	TimeManager::Set_Fixed_Frame_Ticks(STEP_TICKS);
	GameModeClass *combat = GameModeManager::Find("Combat");
	if (combat != nullptr && combat->Is_Active()) {
		GameInitMgrClass::End_Game();
	}
	Set_State(CaptureState::LEAVING);
}

void Fail(const char *reason)
{
	Manifest.push_back(std::string("error ") + reason);
	AnyFailure = true;
	Finish();
}

} // namespace


// OPENW3D_CAPTURE_PATH=1 (see capturepath.h): the held view glides through the views file; 'at' runs from 0 to 1 over the scene.
static void Update_Capture_Path(float at)
{
	static const char *wanted = getenv("OPENW3D_CAPTURE_PATH");
	if (wanted == nullptr || atoi(wanted) == 0 || !SequenceViewSet || Views.size() < 2) {
		return;
	}
	static std::vector<CapturePathPoint> points;
	if (points.empty()) {
		for (const CaptureView &view : Views) {
			points.push_back({ { view.Eye.X, view.Eye.Y, view.Eye.Z, view.Target.X, view.Target.Y, view.Target.Z } });
		}
		Manifest.push_back("camera path of " + std::to_string(points.size()) + " views");
	}
	const CapturePathPoint p = Capture_Path_At(points, at);
	Matrix3D tm(true);
	tm.Look_At(Vector3(p.V[0], p.V[1], p.V[2]), Vector3(p.V[3], p.V[4], p.V[5]), 0.0f);
	COMBAT_CAMERA->Set_Capture_Override(tm);
}


/*
** OPENW3D_CAPTURE_RECORD="start seconds [fps]": plays a scene at normal speed for an outside recorder, see capturerecord.h.
** One call per frame of the settling level; the hooks of OPENW3D_CAPTURE_SEQUENCE work, counted in 1/30 s of game time
** from the level's start, and OPENW3D_PLAY_INPUT in seconds from the marker. Returns false when not set.
*/
static bool Record_Step(void)
{
	using clock = std::chrono::steady_clock;
	enum { LEAD_IN, MARKER, SCENE, END };
	static CaptureRecord record;
	static const bool wanted = Parse_Capture_Record(getenv("OPENW3D_CAPTURE_RECORD"), record);
	static int phase = LEAD_IN;
	static int game_frames = 0;					// frames that game time ran, over all phases
	static int hook_frame = -1;
	static int paced = 0;							// frames since the pace was last set
	static clock::time_point pace_start = clock::now();
	static int late_frames = 0;
	static double worst_late = 0.0;
	if (!wanted) {
		return false;
	}
	const auto seconds_since = [](clock::time_point from) { return std::chrono::duration<double>(clock::now() - from).count(); };
	const auto enter = [&](int next) {
		phase = next;
		paced = 0;
		pace_start = clock::now();
		ScreenFadeManager::Set_White_Marker(next == MARKER || next == END);
	};
	const int start_frames = Capture_Record_Frames(record.Start, record.Fps);
	const int scene_frames = Capture_Record_Frames(record.Seconds, record.Fps);

	if (phase == LEAD_IN && game_frames >= start_frames) {
		enter(MARKER);
	} else if (phase == MARKER && seconds_since(pace_start) >= CAPTURE_RECORD_MARKER_SECONDS) {
		enter(SCENE);
	} else if (phase == SCENE && game_frames >= start_frames + scene_frames) {
		char line[160];
		snprintf(line, sizeof(line), "record %d frames at %d fps in %.3f s, late %d, worst %.1f ms", scene_frames, record.Fps,
			seconds_since(pace_start), late_frames, worst_late * 1000.0);
		Manifest.push_back(line);
		enter(END);
	} else if (phase == END && seconds_since(pace_start) >= CAPTURE_RECORD_END_SECONDS) {
		ScreenFadeManager::Set_White_Marker(false);
		Finish();
		return true;
	}

	if (phase == LEAD_IN || phase == SCENE) {
		for (const int step = Capture_Record_Hook_Frame(game_frames, record.Fps); hook_frame < step;) {
			++hook_frame;
			if (hook_frame == 20 || hook_frame == 40) {
				Spawn_Test_Models();
			}
			Update_Test_Vehicle();
			Update_Test_Blasts(hook_frame);
			Update_Test_Fire(hook_frame);
			Update_Test_Option(hook_frame);
		}
		Update_Test_Soldiers(TimeManager::Get_Frame_Seconds());
		if (phase == SCENE) {
			Update_Capture_Path(float(game_frames - start_frames) / float(std::max(scene_frames - 1, 1)));
			NetTest::Play_Step(double(game_frames - start_frames) / record.Fps, OutDir.c_str());
			Log_Star_In_Play(double(game_frames - start_frames) / record.Fps);
		}
		TimeManager::Set_Fixed_Frame_Ticks(Capture_Record_Ticks(game_frames, record.Fps));
		++game_frames;
	} else {
		if (phase == MARKER) {		// before the scene's second 0 (OPENW3D_PLAY_SHOTS of the marker)
			NetTest::Play_Step(seconds_since(pace_start) - CAPTURE_RECORD_MARKER_SECONDS, OutDir.c_str());
		}
		TimeManager::Set_Fixed_Frame_Ticks(0);
	}

	// The frame waits for its place on the wall clock. After a late one the next do not wait, so the scene catches up.
	const auto due = pace_start + std::chrono::duration_cast<clock::duration>(std::chrono::duration<double>(double(paced++) / record.Fps));
	const double late = seconds_since(due);
	if (late > 0.0) {
		if (phase == SCENE && late > 1.0 / record.Fps) {
			++late_frames;
			worst_late = std::max(worst_late, late);
		}
		return true;
	}
	if (late < -0.002) {
		std::this_thread::sleep_for(std::chrono::duration<double>(-late - 0.0015));
	}
	while (clock::now() < due) {
		std::this_thread::yield();
	}
	return true;
}


int RenderCaptureClass::Parse_Argument(int argc, char *argv[], int i)
{
	const char *cmd = argv[i];
	const bool has_value = (i + 1) < argc;

	if (strcmp(cmd, "--capture-map") == 0) {
		if (!has_value) return -1;
		MapName = argv[i + 1];
		Enabled = true;
		DirectInput::Set_Passive(true);
		return 2;
	}
	if (strcmp(cmd, "--capture-out") == 0) {
		if (!has_value) return -1;
		OutDir = argv[i + 1];
		return 2;
	}
	if (strcmp(cmd, "--capture-views") == 0) {
		if (!has_value) return -1;
		ViewsFile = argv[i + 1];
		return 2;
	}
	if (strcmp(cmd, "--capture-settle") == 0) {
		if (!has_value) return -1;
		SettleFrames = atoi(argv[i + 1]);
		return 2;
	}
	if (strcmp(cmd, "--capture-menu-shot") == 0) {
		MenuShot = true;
		return 1;
	}
	if (strcmp(cmd, "--capture-play") == 0) {
		if (!has_value) return -1;
		PlaySeconds = atoi(argv[i + 1]);
		return 2;
	}
	if (strcmp(cmd, "--capture-preroll") == 0) {
		if (!has_value) return -1;
		PrerollFrames = atoi(argv[i + 1]) > 1 ? atoi(argv[i + 1]) : 1;
		return 2;
	}
	return 0;
}


bool RenderCaptureClass::Overlays_Hidden(void)
{
	return SequenceViewSet;
}

bool RenderCaptureClass::Is_Enabled(void)
{
	return Enabled;
}


bool RenderCaptureClass::Is_Playing(void)
{
	return Enabled && State == CaptureState::PLAY;
}


// OPENW3D_TEST_RESOLUTION="WxH" changes the resolution in the menu (as the Video tab does);
// "WxH@level" changes it once the level is loaded instead (tests what caches the screen size);
// "WxH@options" while the options screen (OPENW3D_OPTIONS_TAB) is open, so the menus are rebuilt.
static void Test_Resolution_Change(bool in_level)
{
	const char *env = getenv("OPENW3D_TEST_RESOLUTION");
	int w = 0, h = 0;
	if (env == nullptr || sscanf(env, "%dx%d", &w, &h) != 2) {
		return;
	}
	if ((strstr(env, "@level") != nullptr) == in_level) {
		// ":f" / ":w" / ":b" also switches to fullscreen / windowed / borderless.
		const char *mode = strchr(env, ':');
		if (mode != nullptr && (mode[1] == 'f' || mode[1] == 'w' || mode[1] == 'b')) {
			DlgConfigVideoTabClass::Request_Display_Mode(mode[1] == 'f' ? DX8Wrapper::DISPLAY_MODE_FULLSCREEN :
				(mode[1] == 'w' ? DX8Wrapper::DISPLAY_MODE_WINDOWED : DX8Wrapper::DISPLAY_MODE_BORDERLESS), w, h);
		} else {
			DlgConfigVideoTabClass::Request_Resolution(w, h);
		}
	}
}

// OPENW3D_CAPTURE_LOADING=N: a picture of the Nth frame of the loading screen (loading.tga).
void RenderCaptureClass::Loading_Frame(void)
{
	static int frames = 0;
	static const int wanted = getenv("OPENW3D_CAPTURE_LOADING") ? atoi(getenv("OPENW3D_CAPTURE_LOADING")) : 0;
	if (Enabled && wanted > 0 && ++frames == wanted) {
		DX8Wrapper::Request_Frame_Capture((std::filesystem::path(OutDir) / "loading.tga").string().c_str());
	}
}

void RenderCaptureClass::Think(void)
{
	NetTest::Think();
	if (!Enabled || State == CaptureState::DONE) {
		return;
	}

	if (State == CaptureState::DISABLED) {
		if (OutDir.empty()) {
			OutDir = "capture";
		}
		std::error_code ec;
		std::filesystem::create_directories(OutDir, ec);
		srand(12345);
		// Ahead of any start-up time, so the clocks only move forward (particles and animations take deltas).
		TimeManager::Set_Capture_Clock(std::max(600000u, WW3D::Get_Sync_Time() + 1000u));
		Input::Set_Ignore_User_Input(true);		// the user's mouse/keyboard must not change the captured scene
		TimeManager::Set_Fixed_Frame_Ticks(STEP_TICKS);
		StartSeconds = TimeManager::Get_Seconds();
		if (const char *timeout = getenv("OPENW3D_CAPTURE_TIMEOUT"); timeout != nullptr && atof(timeout) > 0.0) {
			TimeoutSeconds = float(atof(timeout));
		}
		Set_State(CaptureState::WAIT_MENU);
	}

	++StateFrames;
	if (TimeManager::Get_Seconds() - StartSeconds > TimeoutSeconds) {
		Fail((std::string("timeout in state ") + State_Name(State)).c_str());
		return;
	}

	switch (State) {
		case CaptureState::WAIT_MENU:
		{
			// OPENW3D_CAPTURE_MOVIE=frames: a picture (movie.tga) of the movie OPENW3D_PLAY_MOVIE starts with, then stop it.
			if (const char *movie_at = getenv("OPENW3D_CAPTURE_MOVIE")) {
				static bool taken = false;
				GameModeClass *movie = GameModeManager::Find("Movie");
				if (movie != nullptr && movie->Is_Active() && !DX8Wrapper::Is_Frame_Capture_Pending()) {
					if (taken) {
						static_cast<MovieGameModeClass *>(movie)->Movie_Done();
					} else if (StateFrames > atoi(movie_at)) {
						DX8Wrapper::Request_Frame_Capture((std::filesystem::path(OutDir) / "movie.tga").string().c_str());
						taken = true;
					}
				}
			}
			MainMenuDialogClass *menu = MainMenuDialogClass::Get_Current();
			const int menu_frames = MenuShot ? 200 : MENU_WAIT_FRAMES;
			const int options_at = getenv("OPENW3D_TEST_RESOLUTION") ? 100 : 60;	// after a test resolution change the menus are rebuilt and replay their transition
			if (menu != nullptr && MenuShot && StateFrames == options_at && getenv("OPENW3D_OPTIONS_TAB") != nullptr) {
				START_DIALOG(TechOptionsMenuClass);	// menu shot of the graphics options
			}
			const bool test_at_options = getenv("OPENW3D_TEST_RESOLUTION") && strstr(getenv("OPENW3D_TEST_RESOLUTION"), "@options");
			if (menu != nullptr && StateFrames == (test_at_options ? options_at + 20 : 30)) {
				Test_Resolution_Change(false);
			}
			if (MenuTour::Is_Wanted(false)) {		// OPENW3D_CAPTURE_TOUR: pictures of the menus, then finish
				if (StateFrames > options_at && MenuTour::Think(OutDir)) {
					Finish();
				}
				break;
			}
			if (menu != nullptr && MenuShot && StateFrames == options_at + 60) {
				DX8Wrapper::Request_Frame_Capture((std::filesystem::path(OutDir) / "menu.tga").string().c_str());
			}
			if (menu != nullptr && StateFrames > menu_frames && !DX8Wrapper::Is_Frame_Capture_Pending()) {
				// Freeze game time while the level loads on its worker thread, so the number
				// of loading frames (which varies run to run) doesn't change the captured time.
				TimeManager::Set_Fixed_Frame_Ticks(0);
				if (NetTest::Wanted()) {
					TimeManager::Set_Fixed_Frame_Ticks(-1);		// real time, as the server's
					NetTest::Start(MapName.c_str());
				} else if (const char *save = getenv("OPENW3D_CAPTURE_SAVE")) {
					// A single-player savegame (file name in Data/save), as the Load Game menu loads it.
					StringClass save_name(save, true);
					StringClass map_name(0, true);
					const int mission = SaveGameManager::Peek_Map_Name(save_name, map_name) ?
						cGameData::Get_Mission_Number_From_Map_Name(map_name) : cGameData::Get_Mission_Number_From_Map_Name(save_name);
					CampaignManager::Select_Backdrop_Number(mission);
					GameInitMgrClass::Initialize_SP();
					GameInitMgrClass::Start_Game(save_name, -1, 0);
					cGod::Reset_Inventory();
				} else if (const char *campaign = getenv("OPENW3D_CAPTURE_CAMPAIGN")) {
					// The campaign from its start, as the difficulty menu starts it (value: difficulty 0-3);
					// movies are skipped, the first mission runs with its scripts (intro cutscene).
					GameInitMgrClass::Initialize_SP();
					CampaignManager::Start_Campaign(std::min(std::max(atoi(campaign), 0), 3));
				} else {
					menu->Start_Practice_Map(StringClass(MapName.c_str()));
				}
				Set_State(CaptureState::WAIT_LEVEL);
			}
			break;
		}

		case CaptureState::WAIT_LEVEL:
		{
			if (getenv("OPENW3D_CAPTURE_CAMPAIGN") != nullptr) {
				GameModeClass *movie = GameModeManager::Find("Movie");
				if (movie != nullptr && movie->Is_Active()) {
					static_cast<MovieGameModeClass *>(movie)->Movie_Done();
				}
			}
			GameModeClass *combat = GameModeManager::Find("Combat");
			if (combat != nullptr && combat->Is_Active() &&
				!CombatManager::Is_Loading_Level() &&
				COMBAT_CAMERA != nullptr && COMBAT_STAR != nullptr) {
				TimeManager::Set_Fixed_Frame_Ticks(NetTest::Wanted() ? -1 : STEP_TICKS);
				if (RhiDevice *device = DX8Wrapper::_Get_D3D_Device8()) {
					device->RestartFrameSequence();	// noise and jitter of frame N the same in every run
					// Still views complete; a timed play and a recorded scene keep the spread.
					device->SetSpreadWorkAtOnce(PlaySeconds == 0 && getenv("OPENW3D_CAPTURE_RECORD") == nullptr);
				}
				PointGroupClass::Restart_Fire_Seeds();	// fireball patterns the same in every run
				Manifest.push_back("settle sync_time " + std::to_string(WW3D::Get_Sync_Time()) +
					" total_seconds " + std::to_string(TimeManager::Get_Total_Seconds()));
				Place_Star_Safely();
				// OPENW3D_CAPTURE_TARGET=1: what the crosshair (the middle of each view) points at is targeted as in play, so
				// with OPENW3D_CAPTURE_HUD=1 the target outline and health bar show (readability views).
				if (getenv("OPENW3D_CAPTURE_TARGET") != nullptr) {
					COMBAT_CAMERA->Set_Capture_Targeting(true);
					Manifest.push_back("capture targeting on");
				}
				Set_State(CaptureState::SETTLE);
			}
			break;
		}

		case CaptureState::SETTLE:
			if (!NetTest::Wanted()) {	// fixed time steps (a net test runs in real time)
				Seed_Effect_Randoms(StateFrames);
			}
			Traces::Test_Step();
			Check_Star("SETTLE", StateFrames);
			if (StateFrames == 2) {
				Test_Resolution_Change(true);
			}
			// OPENW3D_CAPTURE_SEQUENCE="start count step [late]": frames start, start+step, ... with the game's own
			// camera while game time runs (cutscenes, scripted intros), seq_000.tga ..., then finish.
			if (MenuTour::Is_Wanted(true)) {
				if (StateFrames == 20 || StateFrames == 40) {
					Spawn_Test_Models();
				}
				Update_Test_Vehicle();
				if (StateFrames <= 60) {
					break;
				}
				if (MenuTour::Think(OutDir)) {
					Finish();
				}
				break;
			}
			if (Record_Step()) {
				break;
			}
			if (const char *sequence = getenv("OPENW3D_CAPTURE_SEQUENCE")) {
				if (StateFrames == 20 || StateFrames == 40) {
					Spawn_Test_Models();
				}
				Update_Test_Vehicle();
				Update_Test_Soldiers(TimeManager::Get_Frame_Seconds());
				Update_Test_Blasts(StateFrames);
				Update_Test_Fire(StateFrames);
				Update_Test_Option(StateFrames);
				// A fourth number "late": one more frame that many frames after the last one (decals that stay, smoke that drifts).
				int start = 0, count = 0, step = 1, late = 0;
				if (sscanf(sequence, "%d %d %d %d", &start, &count, &step, &late) >= 3 && count > 0 && step > 0) {
					const int total = count + (late > 0 ? 1 : 0);
					// OPENW3D_CAPTURE_DOLLY with the held view (OPENW3D_CAPTURE_SEQUENCE_VIEW): the camera moves every frame while
					// game time runs and passes the view's position at the first captured frame (shimmer and ghosting).
					if (SequenceViewSet) {
						Apply_Dolly(Views[0], StateFrames - start);
					}
					static int taken = 0;
					if (DX8Wrapper::Is_Frame_Capture_Pending()) {
						break;
					}
					if (taken >= total) {
						Finish();
						return;
					}
					// OPENW3D_CAPTURE_OPEN_MENU="frame enc|obj|map": open that in-game menu as its key would.
					if (const char *open = getenv("OPENW3D_CAPTURE_OPEN_MENU")) {
						int at = 0;
						char which[16] = {};
						if (sscanf(open, "%d %15s", &at, which) == 2 && StateFrames == at && !GameModeManager::Find("Menu")->Is_Active()) {
							GameModeManager::Find("Combat")->Suspend();
							if (strcmp(which, "veh") == 0 || strcmp(which, "bld") == 0 || strcmp(which, "chr") == 0) {	// a Data Link viewer tab
								EncyclopediaMgrClass::Reveal_All_Objects();
								EVAEncyclopediaMenuClass::Display(strcmp(which, "veh") == 0 ? EVAEncyclopediaMenuClass::TAB_VEHICLES :
									strcmp(which, "bld") == 0 ? EVAEncyclopediaMenuClass::TAB_BUILDINGS : EVAEncyclopediaMenuClass::TAB_CHARACTERS);
							} else {
								RenegadeDialogMgrClass::Goto_Location(strcmp(which, "obj") == 0 ? RenegadeDialogMgrClass::LOC_OBJECTIVES :
									strcmp(which, "map") == 0 ? RenegadeDialogMgrClass::LOC_MAP : RenegadeDialogMgrClass::LOC_ENCYCLOPEDIA);
							}
							Manifest.push_back("opened menu " + std::string(which) + " at " + std::to_string(StateFrames));
						}
					}
					// OPENW3D_CAPTURE_MENU_KEY="frame vk": a key press for the menus (27 = Escape), as WM_KEYDOWN delivers it.
					if (const char *key = getenv("OPENW3D_CAPTURE_MENU_KEY")) {
						int at = 0, vk = 0;
						if (sscanf(key, "%d %d", &at, &vk) == 2 && StateFrames == at) {
							PostMessageA(MainWindow, WM_KEYDOWN, WPARAM(vk), 0x00000001);
							PostMessageA(MainWindow, WM_KEYUP, WPARAM(vk), LPARAM(0xC0000001u));
							Manifest.push_back("menu key " + std::to_string(vk) + " at " + std::to_string(StateFrames));
						}
					}
					// OPENW3D_CAPTURE_KILL="frame [warhead]": lethal damage to the player at that frame (death camera
					// and death popup tests); the warhead defaults to "Death".
					if (const char *kill = getenv("OPENW3D_CAPTURE_KILL")) {
						int at = 0;
						char warhead_name[64] = "Death";
						if (sscanf(kill, "%d %63s", &at, warhead_name) >= 1 && StateFrames == at && COMBAT_STAR != nullptr) {
							OffenseObjectClass offense(100000.0f, ArmorWarheadManager::Get_Warhead_Type(warhead_name), nullptr);
							COMBAT_STAR->Apply_Damage_Extended(offense);
							Manifest.push_back(std::string("kill ") + warhead_name + " at " + std::to_string(StateFrames) +
								(COMBAT_STAR != nullptr ? " star alive" : " star gone"));
						}
					}
					// OPENW3D_CAPTURE_VEHICLE_KILL="frame": lethal damage to the test vehicle (OPENW3D_CAPTURE_VEHICLE) at that
					// frame, so it dies with its own death explosion (vehicle debris tests).
					if (const char *vkill = getenv("OPENW3D_CAPTURE_VEHICLE_KILL")) {
						int at = 0;
						if (sscanf(vkill, "%d", &at) == 1 && StateFrames == at && TestVehicleRef.Get_Ptr() != nullptr && TestVehicle != nullptr) {
							OffenseObjectClass offense(100000.0f, ArmorWarheadManager::Get_Warhead_Type("Death"), nullptr);
							TestVehicle->Apply_Damage_Extended(offense);
							Manifest.push_back(std::string("vehicle kill at ") + std::to_string(StateFrames));
						}
					}
					const int due = taken < count ? start + taken * step : start + (count - 1) * step + late;
					if (StateFrames >= due) {
						char name[32];
						snprintf(name, sizeof(name), "seq_%03d.tga", taken);
						DX8Wrapper::Request_Frame_Capture((std::filesystem::path(OutDir) / name).string().c_str());
						char line[512];
						snprintf(line, sizeof(line), "sequence %s frame %d dialogs %d menu %d combat %d", name, StateFrames,
							DialogMgrClass::Get_Dialog_Count(), int(GameModeManager::Find("Menu")->Is_Active()), int(GameModeManager::Find("Combat")->Is_Active()));
						if (WWAudioClass *audio = WWAudioClass::Get_Instance()) {
							int used2d = 0, used3d = 0;
							for (int i = 0; i < audio->Get_2D_Sample_Count(); ++i) used2d += audio->Peek_2D_Sample(i) != nullptr;
							for (int i = 0; i < audio->Get_3D_Sample_Count(); ++i) used3d += audio->Peek_3D_Sample(i) != nullptr;
							const size_t n = strlen(line);
							snprintf(line + n, sizeof(line) - n, "  audio page %d playlist %d 2d %d/%d 3d %d/%d fx %d", int(audio->Get_Active_Sound_Page()),
								audio->Get_Playlist_Count(), used2d, audio->Get_2D_Sample_Count(), used3d, audio->Get_3D_Sample_Count(),
								int(audio->Are_Sound_Effects_On()));
							char backend[160];
							audio->Debug_Describe(backend, sizeof(backend));
							const size_t m = strlen(line);
							snprintf(line + m, sizeof(line) - m, "  %s", backend);
						}
						Manifest.push_back(line);
						++taken;
					}
					break;
				}
			}
			static const int effect_frames = getenv("OPENW3D_CAPTURE_EFFECTS_FRAMES") ? atoi(getenv("OPENW3D_CAPTURE_EFFECTS_FRAMES")) : 45;
			// OPENW3D_CAPTURE_MODELS_AT takes two calls of Spawn_Test_Models (move the player, then the models once the
			// camera has followed), so an extra first call here: models with a views file (the geo_vehicles entry).
			if (StateFrames == SettleFrames - effect_frames - 20) {
				Spawn_Test_Models();
			}
			if (StateFrames == SettleFrames - effect_frames) {
				Spawn_Test_Effects();
			}
			if (StateFrames >= SettleFrames && PlaySeconds > 0) {
				// Play: real time steps and real focus (focus-loss tests); one log line per frame.
				TimeManager::Set_Fixed_Frame_Ticks(-1);
				Input::Set_Ignore_User_Input(true);
				GameInFocus = true;	// the window was shown without activation; the test posts WM_ACTIVATEAPP to change this
				PlayLog = fopen((std::filesystem::path(OutDir) / "play.log").string().c_str(), "w");
				PlayStart = std::chrono::steady_clock::now();
				PlayGameSeconds = 0.0;
				PlayBlastStep = -1;
				PlayFrames = 0;
				// With --capture-views the play runs with the camera fixed at the first view (a bench away from the spawn).
				if (!ViewsFile.empty() && Load_Views_File()) {
					Matrix3D tm(true);
					tm.Look_At(Views[0].Eye, Views[0].Target, 0.0f);
					COMBAT_CAMERA->Set_Capture_Override(tm);
					CombatManager::Set_First_Person(false);
					Manifest.push_back("play view " + Views[0].Name);
				}
				Set_State(CaptureState::PLAY);
				break;
			}
			if (StateFrames >= SettleFrames) {
				TimeManager::Set_Fixed_Frame_Ticks(0);
				HUDClass::Enable(getenv("OPENW3D_CAPTURE_HUD") != nullptr);	// OPENW3D_CAPTURE_HUD=1 keeps it (HUD tests)
				if (!ViewsFile.empty()) {
					if (!Load_Views_File()) {
						Fail("could not read views file");
						return;
					}
					Find_Objects();
				} else {
					Generate_Views();
				}
				CurrentView = 0;
				Set_State(CaptureState::SETUP_VIEW);
			}
			break;

		case CaptureState::SETUP_VIEW:
		{
			if (CurrentView >= Views.size()) {
				Finish();
				return;
			}
			const CaptureView &view = Views[CurrentView];
			Matrix3D tm(true);
			tm.Look_At(view.Eye, view.Target, 0.0f);
			COMBAT_CAMERA->Set_Capture_Override(tm);
			CaptureFade fade;
			if (Parse_Capture_Fade(getenv("OPENW3D_CAPTURE_FADE"), int(CurrentView), fade)) {
				Get_Script_Commands()->Set_Screen_Fade_Color(fade.Red, fade.Green, fade.Blue, 0.0f);
				Get_Script_Commands()->Set_Screen_Fade_Opacity(fade.Opacity, 0.0f);
			}
			Set_State(CaptureState::PREROLL);
			break;
		}

		case CaptureState::PREROLL:
			Apply_Dolly(Views[CurrentView], StateFrames - PrerollFrames);
			if (StateFrames >= PrerollFrames) {
				DX8Wrapper::Request_Frame_Capture(View_Path(Views[CurrentView]).c_str());
				Set_State(CaptureState::CAPTURING);
			}
			break;

		case CaptureState::CAPTURING:
			if (DX8Wrapper::Is_Frame_Capture_Pending()) {
				Apply_Dolly(Views[CurrentView], StateFrames + 1);
			} else {
				const CaptureView &view = Views[CurrentView];
				const bool ok = DX8Wrapper::Get_Last_Frame_Capture_Succeeded();
				AnyFailure = AnyFailure || !ok;
				char line[256];
				snprintf(line, sizeof(line), "view %s %s  eye %.2f %.2f %.2f  target %.2f %.2f %.2f",
					view.Name.c_str(), ok ? "ok" : "FAILED",
					view.Eye.X, view.Eye.Y, view.Eye.Z, view.Target.X, view.Target.Y, view.Target.Z);
				Manifest.push_back(line);
				++CurrentView;
				Set_State(CaptureState::SETUP_VIEW);
			}
			break;

		case CaptureState::PLAY:
		{
			const double wall = std::chrono::duration<double>(std::chrono::steady_clock::now() - PlayStart).count();
			NetTest::Play_Step(wall, OutDir.c_str());
			Check_Star("PLAY", StateFrames);
			Log_Star_In_Play(wall);
			// OPENW3D_CAPTURE_PLAY_TURN=s (with --capture-views): the camera goes to the next view every s seconds of wall
			// time and starts over after the last, a look around for the same seconds at any frame rate (RT keep window).
			static const double turn = getenv("OPENW3D_CAPTURE_PLAY_TURN") ? atof(getenv("OPENW3D_CAPTURE_PLAY_TURN")) : 0.0;
			if (turn > 0.0 && Views.size() > 1) {
				static size_t shown = 0;
				const size_t view = size_t(wall / turn) % Views.size();
				if (view != shown) {
					shown = view;
					Matrix3D tm(true);
					tm.Look_At(Views[view].Eye, Views[view].Target, 0.0f);
					COMBAT_CAMERA->Set_Capture_Override(tm);
				}
			}
			PlayGameSeconds += TimeManager::Get_Frame_Seconds();
			Update_Test_Soldiers(TimeManager::Get_Frame_Seconds());
			for (const int step = int(wall * 30.0); PlayBlastStep < step;) {
				Update_Test_Blasts(++PlayBlastStep, true);
			}
			// OPENW3D_CAPTURE_FIRE in a timed play: its frames count the play's frames (a sustained burst for benches).
			Update_Test_Fire(PlayFrames++);
			GameModeClass *combat = GameModeManager::Find("Combat");
			if (PlayLog != nullptr) {
				fprintf(PlayLog, "%.4f %.4f %.4f %d %d %u\n", wall, PlayGameSeconds, TimeManager::Get_Frame_Seconds(), GameInFocus ? 1 : 0,
					(combat != nullptr && combat->Is_Active()) ? 1 : 0, WW3D::Get_Sync_Time());
			}
			// Resume a solo game that went to the menu on focus loss 2 s after focus returns (as the Resume button).
			static double focus_back_at = -1.0;
			if (!GameInFocus) {
				focus_back_at = -1.0;
			} else if (focus_back_at < 0.0) {
				focus_back_at = wall;
			}
			if (GameInFocus && combat != nullptr && !combat->Is_Active() && focus_back_at >= 0.0 && wall - focus_back_at > 2.0) {
				GameInitMgrClass::Continue_Game();
				focus_back_at = 1e30;
			}
			if (wall >= PlaySeconds) {
				if (PlayLog != nullptr) {
					fclose(PlayLog);
					PlayLog = nullptr;
				}
				if (NetTest::Next_Level(MapName)) {		// OPENW3D_PLAY_LEVELS: the same again on the next level
					GameInitMgrClass::End_Game();
					GameInitMgrClass::Display_End_Game_Menu();
					TimeManager::Set_Fixed_Frame_Ticks(STEP_TICKS);
					Set_State(CaptureState::WAIT_MENU);
					break;
				}
				Finish();
			}
			break;
		}

		case CaptureState::LEAVING:
		{
			GameModeClass *combat = GameModeManager::Find("Combat");
			const bool left = (combat == nullptr || !combat->Is_Active()) && !CombatManager::Is_Loading_Level();
			if (left || StateFrames >= LEAVE_MAX_FRAMES) {
				Set_State(CaptureState::DONE);
				Stop_Main_Loop(AnyFailure ? 2 : 0);
			}
			break;
		}

		default:
			break;
	}
}
