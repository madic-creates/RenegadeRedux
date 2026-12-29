// Glowing surfaces as RT lights (vk_emissive_pick.h): the light a surface gives, and which surfaces near the eye are picked,
// from the level's list (whatever the camera looks at) and this frame's draws (not again what the list already has).

#include "vk_emissive_pick.h"

#include <cmath>
#include <iostream>
#include <vector>

namespace {

int Failures = 0;

void Check(bool ok, const char *what)
{
	if (!ok) {
		std::cerr << "FAILED: " << what << "\n";
		++Failures;
	}
}

bool Near(float a, float b, float eps = 1e-4f)
{
	return std::fabs(a - b) <= eps;
}

const float AXES[3][3] = { { 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f, 1.0f } };
const float WHITE[3] = { 1.0f, 1.0f, 1.0f };

vkrhi::RtEmissiveCandidate Lamp(float x, float y, float z, float hx, float hy, float hz, bool level)
{
	vkrhi::RtEmissiveCandidate c = {};
	const float centre[3] = { x, y, z };
	const float half[3] = { hx, hy, hz };
	const char *why = vkrhi::Rt_Emissive_From_Box(WHITE, centre, AXES, half, 0.4f, c);
	Check(why == nullptr, "test lamp is a light");
	c.Level = level;
	return c;
}

} // namespace

int main()
{
	using vkrhi::RtEmissiveCandidate;
	using vkrhi::Rt_Emissive_From_Box;

	// The light of a box, as Rt_Add_Emissive made it from a draw: a 1.2 x 0.6 m ceiling panel (0 thick).
	{
		RtEmissiveCandidate c = {};
		const float centre[3] = { 26.3f, -13.7f, 4.2f };
		const float half[3] = { 0.6f, 0.3f, 0.0f };
		Check(Rt_Emissive_From_Box(WHITE, centre, AXES, half, 0.4f, c) == nullptr, "panel: a light");
		const float size = 2.0f * std::sqrt(0.36f + 0.09f);
		Check(Near(c.Radius, std::min(std::max(2.5f + 1.5f * size, 2.5f), 8.0f)), "panel: range 2.5 + 1.5 size");
		Check(Near(c.Color[0], 0.4f * std::min(std::max(size, 0.4f), 1.5f) * 0.2f), "panel: intensity by size");
		Check(Near(c.Position[2], 4.2f), "panel: at its centre");
		Check(c.Flat, "panel: flat");
		Check(Near(std::fabs(c.Normal[2]), 1.0f), "panel: normal is the thin (zero) axis, z");
		Check(Near(c.Reach, 0.5f * size), "panel: reach half its diagonal");
	}
	// A scaled axis: the half extent is in metres, the axis may carry the scale (as a world matrix row does).
	{
		RtEmissiveCandidate a = {}, b = {};
		const float centre[3] = { 0.0f, 0.0f, 3.0f };
		const float half[3] = { 0.5f, 0.5f, 0.02f };
		const float scaled[3][3] = { { 2.0f, 0.0f, 0.0f }, { 0.0f, 2.0f, 0.0f }, { 0.0f, 0.0f, 2.0f } };
		Check(Rt_Emissive_From_Box(WHITE, centre, AXES, half, 0.4f, a) == nullptr && Rt_Emissive_From_Box(WHITE, centre, scaled, half, 0.4f, b) == nullptr,
			"scaled axes: lights");
		Check(Near(a.Radius, b.Radius) && Near(a.Color[0], b.Color[0]) && Near(a.Axes[0], b.Axes[0]) && Near(b.Normal[2], 1.0f), "scaled axes: same light");
	}
	// Too dark, degenerate and whole level chunks give no light.
	{
		RtEmissiveCandidate c = {};
		const float centre[3] = { 0.0f, 0.0f, 0.0f };
		const float half[3] = { 0.5f, 0.5f, 0.0f };
		const float dark[3] = { 0.1f, 0.1f, 0.1f };
		Check(Rt_Emissive_From_Box(dark, centre, AXES, half, 0.4f, c) != nullptr, "dark: none");
		const float tiny[3] = { 0.01f, 0.01f, 0.0f };
		Check(Rt_Emissive_From_Box(WHITE, centre, AXES, tiny, 0.4f, c) != nullptr, "degenerate: none");
		const float chunk[3] = { 20.0f, 20.0f, 1.0f };
		Check(Rt_Emissive_From_Box(WHITE, centre, AXES, chunk, 0.4f, c) != nullptr, "level chunk: none");
	}

	// The int_ref_mct case (C&C_Field): the ceiling lamp overhead is not drawn this frame (out of the frustum), but it is in
	// the level's list, so it is picked; picking does not depend on where the camera looks.
	{
		const float eye[3] = { 27.0f, -16.0f, 1.7f };
		std::vector<RtEmissiveCandidate> level = { Lamp(26.3f, -13.7f, 4.2f, 0.6f, 0.3f, 0.0f, true), Lamp(200.0f, 0.0f, 4.0f, 0.6f, 0.3f, 0.0f, true) };
		std::vector<RtEmissiveCandidate> frame = { Lamp(30.0f, -18.0f, 1.0f, 0.2f, 0.2f, 0.0f, false) };
		std::vector<vkrhi::RtEmissiveOrder> order;
		vkrhi::Rt_Order_Emissive(level, frame, eye, order);
		Check(order.size() == 2, "overhead lamp: the near level lamp and the drawn screen, not the far lamp");
		bool overhead = false;
		for (const auto &o : order) overhead = overhead || (o.Candidate->Level && Near(o.Candidate->Position[2], 4.2f));
		Check(overhead, "overhead lamp: picked though not drawn");
		Check(order.size() < 2 || order[0].Score >= order[1].Score, "ordered brightest towards the eye first");
	}
	// A level lamp drawn this frame comes once: the draw's candidate is dropped (its bounds hold the lamp's centre), even when
	// its centre is not exactly the level one's (the draw's bounds are its vertex range's).
	{
		const float eye[3] = { 0.0f, 0.0f, 1.7f };
		std::vector<RtEmissiveCandidate> level = { Lamp(2.0f, 0.0f, 4.0f, 0.6f, 0.3f, 0.0f, true) };
		std::vector<RtEmissiveCandidate> frame = { Lamp(2.3f, 0.1f, 4.0f, 0.9f, 0.3f, 0.0f, false),	// the same lamp, drawn
			Lamp(6.0f, 0.0f, 1.0f, 0.3f, 0.3f, 0.3f, false) };										// a glowing unit part
		std::vector<vkrhi::RtEmissiveOrder> order;
		vkrhi::Rt_Order_Emissive(level, frame, eye, order);
		Check(order.size() == 2, "drawn level lamp: once, plus the unit's glow");
		int levels = 0;
		for (const auto &o : order) levels += o.Candidate->Level ? 1 : 0;
		Check(levels == 1, "drawn level lamp: the level's copy kept");
	}
	// Without a level list (not handed yet, or no engine support) the frame's draws are all there is, as before.
	{
		const float eye[3] = { 0.0f, 0.0f, 1.7f };
		std::vector<RtEmissiveCandidate> level;
		std::vector<RtEmissiveCandidate> frame = { Lamp(2.0f, 0.0f, 4.0f, 0.6f, 0.3f, 0.0f, false), Lamp(100.0f, 0.0f, 4.0f, 0.6f, 0.3f, 0.0f, false) };
		std::vector<vkrhi::RtEmissiveOrder> order;
		vkrhi::Rt_Order_Emissive(level, frame, eye, order);
		Check(order.size() == 1 && !order[0].Candidate->Level, "no level list: the near draw only");
	}

	if (Failures == 0) std::cout << "EmissivePickTests: all passed\n";
	return Failures == 0 ? 0 : 1;
}
