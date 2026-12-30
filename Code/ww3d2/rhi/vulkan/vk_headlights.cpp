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
** Vehicle headlights as spot lights on screen (RhiEnhancement::HEADLIGHTS, --headlights, default on; OPENW3D_HEADLIGHTS=0/1
** overrides it), and the flashes and blasts (POINT lights, RhiEnhancement::DYNAMIC_LIGHTS) when the RT dynamic light pass does
** not light them. Who lights what: vk_headlights.h. Made with the HDR resources (in place on SceneColor, as SSAO and the
** contact shadows).
**
** One compute pass when the world pass ends (after the contact shadows, before the RT passes, the haze and tone mapping), on
** a push-descriptor layout of its own: headlights.comp, per render pixel, reads the depth (+ grass height) and this frame's
** dynamic lights (the game's beams, and its flashes and blasts without RT; SetDynamicLights) moved into view space, the 16
** strongest at the camera, in a uniform block from the ring. Runs only on frames with such a light. Overrides: OPENW3D_HEADLIGHT_STRENGTH (surfaces), OPENW3D_HEADLIGHT_BEAM (the beam in the air per
** metre, 0 none), OPENW3D_HEADLIGHT_SHADOWS=0 (no shadow march), OPENW3D_HEADLIGHT_DEBUG=1 (the added light alone),
** OPENW3D_DYNAMIC_LIGHT_STRENGTH (flashes and blasts, as with RT).
*/

#include "vk_device.h"
#include "vk_headlights.h"
#include "headlights_comp.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace vkrhi {

VkPipeline Rt_Compute_Pipeline(VkDevice device, VkPipelineLayout layout, const uint32_t *code, size_t size,
	const VkSpecializationInfo *specialization = nullptr);	// vk_upscale.cpp
bool Invert(const D3DMATRIX &in, D3DMATRIX &out);			// vk_upscale.cpp

namespace {

// headlights.comp's push constants.
struct HeadlightConstants
{
	D3DMATRIX inverse_proj;
	D3DMATRIX proj;
	float size[4];		// render size, light count, noise seed
	float params[4];	// unused, light level, beam density, unused
	float flags[4];		// surfaces, beam, debug
	float up[4];		// world up in view space
};
static_assert(sizeof(HeadlightConstants) == 192, "push constant layout");

// headlights.comp's uniform block (std140).
struct HeadlightData
{
	float position[4];		// view space, w = fall-off start
	float direction[4];		// view space unit axis, w = cos of the half angle
	float color[4];			// rgb, w = range
	float extra[4];			// surface strength (0: none), shadow march, beam in the air, point (capped)
};
struct HeadlightBlock
{
	HeadlightData lights[HEADLIGHT_MAX];
};

// headlights.comp's specialization constants.
struct HeadlightSpecialization
{
	int shadow_steps, beam_steps;
	float beam_g, beam_near, thickness, thickness_per_m, bias, bias_per_m, lamp_gap, shadow_floor;
	int max_lights;
	float point_max, point_near_max, point_near_m, point_far_m;
};

float Env_Float(const char *name, float value, float low, float high)
{
	const char *text = getenv(name);
	return text != nullptr ? std::min(std::max(float(atof(text)), low), high) : value;
}

// A world point / direction in view space (D3D row vectors: v_view = v_world x view; view row-major [16]).
void View_Point(const float view[16], const float world[3], float out[3])
{
	for (int j = 0; j < 3; ++j) {
		out[j] = world[0] * view[0 * 4 + j] + world[1] * view[1 * 4 + j] + world[2] * view[2 * 4 + j] + view[3 * 4 + j];
	}
}

bool View_Direction(const float view[16], const float world[3], float out[3])
{
	for (int j = 0; j < 3; ++j) {
		out[j] = world[0] * view[0 * 4 + j] + world[1] * view[1 * 4 + j] + world[2] * view[2 * 4 + j];
	}
	const float len = std::sqrt(out[0] * out[0] + out[1] * out[1] + out[2] * out[2]);
	if (!(len > 1e-6f)) {
		return false;
	}
	for (int j = 0; j < 3; ++j) {
		out[j] /= len;
	}
	return true;
}

} // namespace

bool Device::Headlights_Wanted(void)
{
	return Enhancement_Wanted(RhiEnhancement::HEADLIGHTS);
}

// Called by Create_Hdr_Resources once HDR is known to work.
bool Device::Create_Headlight_Resources(void)
{
	PointLightsWanted = Enhancement_Wanted(RhiEnhancement::DYNAMIC_LIGHTS);
	HeadlightsActive = Headlights_Pass_Active(Headlights_Wanted(), PointLightsWanted, HdrOn);
	if (!HeadlightsActive) {
		Log("Headlights: screen-space pass off (%s)%c", HdrOn ? "options off" : "no HDR", 10);
		return true;
	}
	PointLightStrength = Env_Float("OPENW3D_DYNAMIC_LIGHT_STRENGTH", 1.0f, 0.0f, 8.0f) * HEADLIGHT_POINT_STRENGTH;
	HeadlightStrength = Env_Float("OPENW3D_HEADLIGHT_STRENGTH", HEADLIGHT_STRENGTH, 0.0f, 8.0f);
	HeadlightBeam = Env_Float("OPENW3D_HEADLIGHT_BEAM", HEADLIGHT_BEAM, 0.0f, 1.0f);
	HeadlightShadows = !(getenv("OPENW3D_HEADLIGHT_SHADOWS") != nullptr && atoi(getenv("OPENW3D_HEADLIGHT_SHADOWS")) == 0);
	HeadlightDebug = getenv("OPENW3D_HEADLIGHT_DEBUG") != nullptr && atoi(getenv("OPENW3D_HEADLIGHT_DEBUG")) != 0;
	const HeadlightSpecialization spec = { HEADLIGHT_SHADOW_STEPS, HEADLIGHT_BEAM_STEPS, HEADLIGHT_BEAM_G, HEADLIGHT_BEAM_NEAR,
		HEADLIGHT_SHADOW_THICKNESS, HEADLIGHT_SHADOW_THICKNESS_PER_METRE, HEADLIGHT_SHADOW_BIAS, HEADLIGHT_SHADOW_BIAS_PER_METRE,
		HEADLIGHT_SHADOW_LAMP_GAP, HEADLIGHT_SHADOW_FLOOR, HEADLIGHT_MAX, HEADLIGHT_POINT_MAX, HEADLIGHT_POINT_NEAR_MAX,
		HEADLIGHT_POINT_NEAR_M, HEADLIGHT_POINT_FAR_M };
	const VkSpecializationMapEntry entries[15] = {
		{ 0, offsetof(HeadlightSpecialization, shadow_steps), sizeof(int) },
		{ 1, offsetof(HeadlightSpecialization, beam_steps), sizeof(int) },
		{ 2, offsetof(HeadlightSpecialization, beam_g), sizeof(float) },
		{ 3, offsetof(HeadlightSpecialization, beam_near), sizeof(float) },
		{ 4, offsetof(HeadlightSpecialization, thickness), sizeof(float) },
		{ 5, offsetof(HeadlightSpecialization, thickness_per_m), sizeof(float) },
		{ 6, offsetof(HeadlightSpecialization, bias), sizeof(float) },
		{ 7, offsetof(HeadlightSpecialization, bias_per_m), sizeof(float) },
		{ 8, offsetof(HeadlightSpecialization, lamp_gap), sizeof(float) },
		{ 9, offsetof(HeadlightSpecialization, shadow_floor), sizeof(float) },
		{ 10, offsetof(HeadlightSpecialization, max_lights), sizeof(int) },
		{ 11, offsetof(HeadlightSpecialization, point_max), sizeof(float) },
		{ 12, offsetof(HeadlightSpecialization, point_near_max), sizeof(float) },
		{ 13, offsetof(HeadlightSpecialization, point_near_m), sizeof(float) },
		{ 14, offsetof(HeadlightSpecialization, point_far_m), sizeof(float) },
	};
	const VkSpecializationInfo specialization = { 15, entries, sizeof(spec), &spec };

	// 0 depth, 1 grass height, 2 scene (storage), 3 the lights.
	const VkDescriptorType types[4] = {
		VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
		VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
	};
	VkDescriptorSetLayoutBinding bindings[4] = {};
	for (uint32_t i = 0; i < 4; ++i) {
		bindings[i] = { i, types[i], 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr };
	}
	VkDescriptorSetLayoutCreateInfo set_info = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
	set_info.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;
	set_info.bindingCount = 4;
	set_info.pBindings = bindings;
	const VkPushConstantRange range = { VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(HeadlightConstants) };
	VkPipelineLayoutCreateInfo layout_info = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
	layout_info.setLayoutCount = 1;
	layout_info.pSetLayouts = &HeadlightSetLayout;
	layout_info.pushConstantRangeCount = 1;
	layout_info.pPushConstantRanges = &range;
	if (vkCreateDescriptorSetLayout(Dev, &set_info, nullptr, &HeadlightSetLayout) != VK_SUCCESS ||
		vkCreatePipelineLayout(Dev, &layout_info, nullptr, &HeadlightLayout) != VK_SUCCESS) {
		Log("Headlights: pipeline layout failed; screen-space pass off%c", 10);
		Destroy_Headlight_Resources();
		return true;
	}
	HeadlightPipeline = Rt_Compute_Pipeline(Dev, HeadlightLayout, headlights_comp_spv, sizeof(headlights_comp_spv), &specialization);
	if (HeadlightPipeline == VK_NULL_HANDLE) {
		Log("Headlights: pipeline creation failed; screen-space pass off%c", 10);
		Destroy_Headlight_Resources();
		return true;
	}
	Log("Headlights: screen-space pass on (strength %.2f, beam %.3f per m, shadow march %s, %d steps; weapon lights %s, strength %.2f)%c",
		HeadlightStrength, HeadlightBeam, HeadlightShadows ? "on" : "off", HEADLIGHT_SHADOW_STEPS, PointLightsWanted ? "on" : "off",
		PointLightStrength, 10);
	return true;
}

void Device::Destroy_Headlight_Resources(void)
{
	if (HeadlightPipeline != VK_NULL_HANDLE) {
		vkDestroyPipeline(Dev, HeadlightPipeline, nullptr);
		HeadlightPipeline = VK_NULL_HANDLE;
	}
	if (HeadlightLayout != VK_NULL_HANDLE) {
		vkDestroyPipelineLayout(Dev, HeadlightLayout, nullptr);
		HeadlightLayout = VK_NULL_HANDLE;
	}
	if (HeadlightSetLayout != VK_NULL_HANDLE) {
		vkDestroyDescriptorSetLayout(Dev, HeadlightSetLayout, nullptr);
		HeadlightSetLayout = VK_NULL_HANDLE;
	}
	HeadlightsActive = false;
}

// Whether the RT dynamic light pass will light this frame's beams on the surfaces (vk_raytrace.cpp Rt_End_World).
bool Device::Rt_Lights_Headlights(void) const
{
	return RtEnabled && RtLayout != VK_NULL_HANDLE && RtDynLightPipeline != VK_NULL_HANDLE && (DynamicLightsOn || EmissiveLightsOn) &&
		DynamicLightStrength > 0.0f;
}

// Whether the RT dynamic light pass lights this frame's flashes and blasts (it takes the POINT lights only with Weapon lights on).
bool Device::Rt_Lights_Points(void) const
{
	return RtEnabled && RtLayout != VK_NULL_HANDLE && RtDynLightPipeline != VK_NULL_HANDLE && DynamicLightsOn;
}

/*
** SceneDepth (+ grass height) + this frame's beams (and flashes and blasts) -> SceneColor (in place). Does nothing when inactive, without a world
** camera or a beam, or when the scene image cannot be written in place.
*/
void Device::Headlight_Pass(VkCommandBuffer cmd)
{
	if (!HeadlightsActive || HeadlightPipeline == VK_NULL_HANDLE || !HaveWorldCamera || !SceneStorage ||
		SceneColor.Format != VK_FORMAT_R16G16B16A16_SFLOAT || SceneDepth.Image == VK_NULL_HANDLE || SceneDepth.Width != SceneColor.Width ||
		SceneDepth.Height != SceneColor.Height) {
		return;
	}
	const bool spot_surfaces = Headlight_Surfaces_On_Screen(Rt_Lights_Headlights()) && HeadlightStrength > 0.0f;
	const bool beam = Headlight_Beam_On_Screen(HeadlightBeam);
	const bool points = Point_Lights_On_Screen(PointLightsWanted, Rt_Lights_Points()) && PointLightStrength > 0.0f;
	if (!spot_surfaces && !beam && !points && !HeadlightDebug) {
		return;
	}
	// Candidates in view space, then the 16 strongest at the camera (Headlight_Select).
	// (SetDynamicLights keeps at most RT_MAX_DYNAMIC_LIGHTS = 48.)
	constexpr int MAX_CANDIDATES = 64;
	HeadlightData candidates[MAX_CANDIDATES];
	float scores[MAX_CANDIDATES];
	bool is_point[MAX_CANDIDATES];
	int n = 0;
	const float *view = &WorldView._11;
	// The world's global ambient: RT keeps the one its lit draws used; without RT the render state the last world draw left.
	const DWORD global_ambient = RtGlobalAmbient != 0 ? RtGlobalAmbient : DWORD(RenderStates[D3DRS_AMBIENT]);
	const float ambient[3] = { float((global_ambient >> 16) & 255) / 255.0f, float((global_ambient >> 8) & 255) / 255.0f,
		float(global_ambient & 255) / 255.0f };
	const float light_level = Headlight_Light_Level(ambient, SunColor);
	for (const RtLight &light : RtDynamicLights) {
		if (n >= MAX_CANDIDATES) {
			break;
		}
		if (!(light.atten_end > 0.0f)) {
			continue;
		}
		const bool spot = light.spot_cos > -1.5f;
		const bool in_air = spot && beam && Headlight_Beam_Shows(light.spot_cos);
		if (spot ? !(spot_surfaces || in_air) : !points) {
			continue;
		}
		HeadlightData out = {};
		View_Point(view, light.position, out.position);
		if (spot) {
			if (!View_Direction(view, light.spot, out.direction)) {
				continue;
			}
			out.direction[3] = light.spot_cos;
		} else {
			out.direction[3] = -2.0f;		// no cone
		}
		out.position[3] = light.atten_start;
		memcpy(out.color, light.color, sizeof(light.color));
		out.color[3] = light.atten_end;
		out.extra[0] = spot ? (spot_surfaces ? HeadlightStrength : 0.0f) : PointLightStrength;
		if (spot && !Headlight_Beam_Shows(light.spot_cos)) {
			out.extra[0] *= Headlight_Lamp_Strength(light_level);		// an aircraft's lamp
		}
		out.extra[2] = in_air ? 1.0f : 0.0f;
		out.extra[3] = spot ? 0.0f : 1.0f;
		const float eye_distance = std::sqrt(out.position[0] * out.position[0] + out.position[1] * out.position[1] +
			out.position[2] * out.position[2]);
		candidates[n] = out;
		scores[n] = Headlight_Light_Score(light.color, light.atten_end, eye_distance);
		is_point[n] = !spot;
		++n;
	}
	int order[HEADLIGHT_MAX];
	bool shadow[HEADLIGHT_MAX];
	const int count = Headlight_Select(scores, is_point, n, HeadlightShadows, order, shadow);
	HeadlightBlock block = {};
	bool surfaces = false;
	int point_count = 0;
	for (int k = 0; k < count; ++k) {
		block.lights[k] = candidates[order[k]];
		block.lights[k].extra[1] = shadow[k] ? 1.0f : 0.0f;
		surfaces |= block.lights[k].extra[0] > 0.0f;
		point_count += block.lights[k].extra[3] > 0.5f ? 1 : 0;
	}
	if (count == 0) {
		return;
	}
	D3DMATRIX inverse;
	if (!Invert(WorldProjection, inverse)) {
		return;
	}
	VkDeviceSize offset = 0;
	uint8_t *ptr = Allocate_Ring(sizeof(HeadlightBlock), UniformAlignment, offset);
	if (ptr == nullptr) {
		return;
	}
	memcpy(ptr, &block, sizeof(block));
	const VkDescriptorBufferInfo lights_info = { Frames[FrameIndex].Ring, offset, sizeof(HeadlightBlock) };

	const bool temporal = Temporal_Active();
	HeadlightConstants constants = {};
	constants.inverse_proj = inverse;
	constants.proj = WorldProjection;
	constants.size[0] = float(SceneColor.Width);
	constants.size[1] = float(SceneColor.Height);
	constants.size[2] = float(count);
	constants.size[3] = temporal ? float((HeadlightFrame++ & 1023) + 1) : 0.0f;
	constants.params[1] = light_level;
	constants.params[2] = HeadlightBeam;
	constants.flags[0] = surfaces ? 1.0f : 0.0f;
	constants.flags[1] = beam ? 1.0f : 0.0f;
	constants.flags[2] = HeadlightDebug ? 1.0f : 0.0f;
	const float up_world[3] = { 0.0f, 0.0f, 1.0f };
	View_Direction(view, up_world, constants.up);
	const bool grass = GrassHeightFrame == FrameNumber && GrassHeight.View != VK_NULL_HANDLE && GrassHeight.Width == SceneColor.Width &&
		GrassHeight.Height == SceneColor.Height;

	Barrier_All(cmd);
	Init_Layout(cmd, SceneColor);
	Init_Layout(cmd, SceneDepth);
	if (grass) {
		Init_Layout(cmd, GrassHeight);
	}
	const VkDescriptorImageInfo depth_info = { PointClamp, SceneDepth.View, VK_IMAGE_LAYOUT_GENERAL };
	const VkDescriptorImageInfo grass_info = { PointClamp, (grass ? GrassHeight : DummyTexture).View, VK_IMAGE_LAYOUT_GENERAL };
	const VkDescriptorImageInfo scene_info = { VK_NULL_HANDLE, SceneColor.View, VK_IMAGE_LAYOUT_GENERAL };
	const VkWriteDescriptorSet writes[4] = {
		{ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 0, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &depth_info, nullptr, nullptr },
		{ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 1, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &grass_info, nullptr, nullptr },
		{ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 2, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &scene_info, nullptr, nullptr },
		{ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 3, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &lights_info, nullptr },
	};
	vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, HeadlightPipeline);
	vkCmdPushDescriptorSetKHR(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, HeadlightLayout, 0, 4, writes);
	vkCmdPushConstants(cmd, HeadlightLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(constants), &constants);
	vkCmdDispatch(cmd, (SceneColor.Width + 7) / 8, (SceneColor.Height + 7) / 8, 1);
	SceneColor.WrittenByGpu = true;
	Barrier_All(cmd);
	Invalidate_Bound_State();
	static unsigned logged = 0;
	if (logged < 1) {
		++logged;
		Log("Headlights: %ux%u, %d light(s) (%d point), surfaces %s, beam in the air %s, light level %.2f (ambient %08x, sun %.2f %.2f %.2f)%c",
			SceneColor.Width, SceneColor.Height, count, point_count, surfaces ? "on screen" : "by RT", beam ? "on" : "off", constants.params[1],
			unsigned(global_ambient), SunColor[0], SunColor[1], SunColor[2], 10);
	}
}

} // namespace vkrhi
