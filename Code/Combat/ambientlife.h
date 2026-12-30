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
** Ambient life (AmbientLife option, rules in ww3d2/rhi/rhi_ambient_life.h): dust behind driving vehicles, sparks on
** bullet hits against metal, leaves and dust blown by the wind around the camera, birds over outdoor maps. Render
** only: W3D particle emitters with pictures made in code, added to the physics scene like the surface effects.
** The impact packages of bullet hits (ImpactEffects, rhi_impact_effects.h) live here too and share the pictures and
** emitters, under their own option; Update runs them whichever of the two is on.
*/

#pragma once

class VehicleGameObj;
class Matrix3D;
class CameraClass;

namespace AmbientLife
{
	// The option, or OPENW3D_AMBIENT_LIFE over it; read every frame.
	bool On( void );

	// Every frame from CombatManager (beside the weather): wind drift and birds around the camera, retires the dust of
	// vehicles that are gone, ends everything when the option is turned off.
	void Update( CameraClass * camera );

	// From VehicleGameObj::Update_Wheel_Effects: the dust its wheels kick up.
	void Vehicle_Moved( VehicleGameObj * vehicle );

	// The ImpactEffects option, or OPENW3D_IMPACT_EFFECTS over it; read every frame.
	bool Impacts_On( void );

	// From SurfaceEffectsManager::Apply_Effect for an effect that is near and in view: sparks on metal (ambient life)
	// and the impact package of the surface (impact effects, rhi_impact_effects.h).
	void Surface_Hit( int surface_type, int hitter_type, const Matrix3D & tm );

	// From SurfaceEffectsManager::Apply_Effect: the game's own emitter for a bullet on water at night, dimmed like the impact
	// package's water parts (impact effects on). False: not such a hit, the caller spawns it as always.
	bool Spawn_Dimmed_Splash( const char * emitter_name, int surface_type, int hitter_type, const Matrix3D & tm );

	// Level end: drops every emitter and picture.
	void Shutdown( void );
}
