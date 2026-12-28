// Geometry probe 1 (docs/plans/2026-12-27-visual-geometry-audit.md, Task 4): tessellated rock displaced by its relief.
// The edge level depends only on the edge (its length and distance), so both patches at an edge agree; far rock stays
// one triangle; the displacement fades out before the tessellation stops, so nothing pops where it starts. The option
// (RockDisplacement, RockDisplacementHeight) and when it is effective.

#include "vk_displace.h"

#include <cmath>
#include <cstring>
#include <iostream>

namespace {

int Failures = 0;

void Check(bool ok, const char *what)
{
	if (!ok) {
		std::cerr << "FAIL: " << what << "\n";
		++Failures;
	}
}

bool Near(float a, float b)
{
	return std::fabs(a - b) < 1e-4f;
}

} // namespace

int main()
{
	using namespace vkrhi;

	// 1440 px high, 60 degree vertical field of view: cot(30 deg) = 1.732; one metre at 10 m is ~125 px.
	const float scale = 1.7320508f * 0.5f * 1440.0f;
	DisplaceSettings s;
	s.PixelsPerSegment = 8.0f;
	s.MaxLevel = 16.0f;
	s.FarMetres = 40.0f;

	Check(Near(Displace_Edge_Level(1.0f, 10.0f, scale, s), 124.7077f / 8.0f), "1 m at 10 m: 125 px / 8 px");
	Check(Near(Displace_Edge_Level(10.0f, 10.0f, scale, s), 16.0f), "long edge: clamped to the maximum level");
	Check(Near(Displace_Edge_Level(0.01f, 10.0f, scale, s), 1.0f), "tiny edge: at least level 1");
	Check(Near(Displace_Edge_Level(2.0f, 40.0f, scale, s), 1.0f), "at the far cut-off: not tessellated");
	Check(Near(Displace_Edge_Level(2.0f, 80.0f, scale, s), 1.0f), "beyond the far cut-off: not tessellated");
	Check(Displace_Edge_Level(2.0f, 39.0f, scale, s) > 1.0f, "just before the cut-off: still tessellated");
	Check(Near(Displace_Edge_Level(1.0f, 0.0f, scale, s), 16.0f), "distance 0 does not divide by zero");

	// Displacement fade: full near, none from the far cut-off on, falling in between.
	Check(Near(Displace_Fade(5.0f, s), 1.0f), "near: full displacement");
	Check(Near(Displace_Fade(s.FarMetres, s), 0.0f), "at the cut-off: none");
	Check(Near(Displace_Fade(100.0f, s), 0.0f), "far: none");
	const float mid = Displace_Fade(s.FarMetres * 0.8f, s);
	Check(mid > 0.0f && mid < 1.0f, "between: partly");
	Check(Displace_Fade(20.0f, s) >= Displace_Fade(25.0f, s), "fade falls with distance");

	// RockDisplacement option and RockDisplacementHeight (cm, clamped 35..100, default 70).
	Check(!Displace_From_Options(false, 70).On, "option off: off");
	Check(Displace_From_Options(true, 70).On, "option on: on");
	Check(Near(Displace_From_Options(true, 70).HeightMetres, 0.70f), "70 cm");
	Check(Near(Displace_From_Options(true, 20).HeightMetres, 0.35f), "below 35 cm: clamped to 35 cm");
	Check(Near(Displace_From_Options(true, 200).HeightMetres, 1.00f), "above 100 cm: clamped to 100 cm");
	Check(Near(DisplaceSettings().HeightMetres, 0.70f) && DISPLACE_HEIGHT_DEFAULT_CM == 70, "default 70 cm");
	Check(Near(Displace_From_Options(true, 70).PixelsPerSegment, 6.0f), "6 px per segment, a constant");
	Check(Displace_Height_Cm(20) == 35 && Displace_Height_Cm(200) == 100 && Displace_Height_Cm(55) == 55, "height clamp in cm");

	// Effective only with the option, Bump maps (the rock relief) and tessellation.
	Check(Displace_Effective(true, true, true), "all three: displaced");
	Check(!Displace_Effective(false, true, true), "option off: today's rock");
	Check(!Displace_Effective(true, false, true), "Bump maps off: today's rock");
	Check(!Displace_Effective(true, true, false), "no tessellation: today's rock");
	Check(!Displace_Effective(false, false, false), "nothing: today's rock");

	// Without tessellation the switch is a failed enhancement ("Could not turn on"); with Bump maps off it is only inactive.
	Check(Displace_Failed(true, false), "wanted without tessellation: failed");
	Check(!Displace_Failed(true, true), "wanted with tessellation: fine");
	Check(!Displace_Failed(false, false), "not wanted: not failed");

	// Open edges (td-d406e0, M01): an edge only one rock triangle uses is where rock meets water, ground, a prop's open
	// base or a neighbour mesh that is not welded to it; its places must not move, or a gap opens to the sky.
	{
		DisplaceEdges edges;
		edges.Add_Triangle(0, 1, 2);
		Check(edges.Open(0) && edges.Open(1) && edges.Open(2), "lone triangle: every corner on an open edge");
		edges.Add_Triangle(2, 1, 3);		// shares edge 1-2 (other winding)
		Check(edges.Open(1) && edges.Open(2), "two triangles: the shared edge's ends still lie on outer edges");
		// Close a fan around place 4: 0-1-2-3 ring, every edge to 4 shared by two triangles.
		DisplaceEdges fan;
		fan.Add_Triangle(4, 0, 1);
		fan.Add_Triangle(4, 1, 2);
		fan.Add_Triangle(4, 2, 3);
		Check(fan.Open(4), "open fan: centre on an open edge");
		fan.Add_Triangle(4, 3, 0);
		Check(!fan.Open(4), "closed fan: centre inside, displaced");
		Check(fan.Open(0) && fan.Open(3), "ring places: on the outer edge");
		fan.Add_Triangle(4, 3, 0);			// the same triangle again (another pass, another index range)
		Check(!fan.Open(4), "a triangle seen twice counts once");
		fan.Add_Triangle(0, 3, 4);			// and with its corners rotated and wound the other way
		Check(!fan.Open(4), "a triangle in another corner order counts once");
		Check(!fan.Open(99), "a place no triangle uses: not open");
		fan.Add_Triangle(5, 5, 6);			// collapsed (two corners in one place): ignored
		Check(!fan.Open(5) && !fan.Open(6), "collapsed triangle: ignored");
		Check(fan.Version() > 0, "version counts changes");
		fan.Clear();
		Check(!fan.Open(0) && !fan.Open(4), "cleared: nothing open");
	}

	// Walkable rock (floors, gentle slopes) and the ceilings over it stay where their collision is: full displacement on
	// walls and steep overhangs, none facing up or down flatter than about 37 degrees (world normal |z| 0.8), smooth in
	// between. A ceiling moved down (td-175228, C&C_Canyon overhang over a brick wall): the overhang grew thicker and its
	// lip, where the face meets the underside, stretched into a band of streaks.
	Check(Near(Displace_Slope_Share(0.0f), 1.0f), "wall: full");
	Check(Near(Displace_Slope_Share(-0.5f), 1.0f), "steep overhang, 60 degrees: full");
	Check(Near(Displace_Slope_Share(-1.0f), 0.0f), "ceiling: none");
	Check(Near(Displace_Slope_Share(-0.85f), 0.0f), "underside of a ledge: none");
	Check(Near(Displace_Slope_Share(-0.7f), Displace_Slope_Share(0.7f)), "facing down as facing up");
	Check(Near(Displace_Slope_Share(1.0f), 0.0f), "floor: none");
	Check(Near(Displace_Slope_Share(0.85f), 0.0f), "gentle slope: none");
	Check(Near(Displace_Slope_Share(0.5f), 1.0f), "60 degree slope: full");
	const float slope_mid = Displace_Slope_Share(0.7f);
	Check(slope_mid > 0.0f && slope_mid < 1.0f, "45 degrees: partly");

	// How far a place may move out (td-0998e0): a share of the rounding radius its faces make there (their edges over the
	// spread of their normals), so small, hard-edged boulders are not pulled into flaps and concave corners do not fold.
	{
		const float flat = Displace_Place_Reach(3.0f, 1.0f);
		Check(flat >= 1.0f, "flat place: not limited below a metre");
		const float gentle = Displace_Place_Reach(3.0f, std::cos(0.26f));		// cliff, faces 15 degrees apart from the normal
		Check(gentle >= DISPLACE_HEIGHT_MAX_CM * 0.01f, "gently curved cliff, 3 m edges: the full height");
		const float corner = Displace_Place_Reach(0.8f, 0.577f);					// box corner of a small boulder
		Check(corner > 0.0f && corner <= 0.05f, "boulder corner, 80 cm edges: a few centimetres at most");
		const float crease = Displace_Place_Reach(0.8f, 0.707f);					// 90 degree edge of that boulder
		Check(crease > corner && crease <= 0.05f, "boulder edge: little, a bit more than its corner");
		// Big hard-edged boulders (td-2c8beb, M02): 3.6-4.5 m faces meeting at about 45 degrees to the normal. Their size
		// alone allowed half a metre, which swelled them round and pulled their faces into flaps; hard edges keep a smaller
		// share of their radius.
		Check(Displace_Place_Reach(3.6f, 0.732f) <= 0.15f, "big boulder, 43 degree edge: at most 15 cm");
		Check(Displace_Place_Reach(4.46f, 0.678f) <= 0.15f, "big boulder, 47 degree corner: at most 15 cm");
		Check(Displace_Place_Reach(10.0f, std::cos(0.70f)) >= 0.5f, "mountain ridge, 10 m faces at 40 degrees: half a metre or more");
		Check(Displace_Place_Reach(8.0f, std::cos(0.52f)) >= DISPLACE_HEIGHT_MAX_CM * 0.01f, "craggy cliff, 8 m faces at 30 degrees: the full height");
		// A smoothed mesh (edges halved, the faces' angle to the normal halved) is as round as before: about the same reach.
		const float coarse = Displace_Place_Reach(2.0f, std::cos(0.5f)), fine = Displace_Place_Reach(1.0f, std::cos(0.25f));
		Check(std::fabs(coarse - fine) < 0.1f * coarse, "subdivided mesh: the same reach");
		Check(Displace_Place_Reach(0.8f, 0.5f) < Displace_Place_Reach(0.8f, 0.8f), "sharper: less");
		Check(Displace_Place_Reach(0.4f, 0.7f) < Displace_Place_Reach(0.8f, 0.7f), "smaller: less");
		Check(Displace_Place_Reach(0.0f, 1.0f) == 0.0f, "no edges: does not move");
		Check(Displace_Place_Reach(1.0f, 0.0f) >= 0.0f && Displace_Place_Reach(1.0f, -0.5f) >= 0.0f, "opposed faces: not negative");
		Check(Displace_Place_Reach(1e6f, 1.0f) <= DISPLACE_REACH_MAX_METRES, "bounded");
	}

	// Rock blended over another base (td-098764): a rock picture laid by alpha over sand. Its base does not move, so the
	// layer must not either: only opaque rock feeds the open edges and the reach; blended rock only the smooth normals (its
	// shading needs them) and takes its movement from the opaque rock under it (none over sand).
	{
		const DisplaceFeeds solid = Displace_Feeds(true, false), layer = Displace_Feeds(true, true), soil = Displace_Feeds(false, false);
		Check(solid.Normals && solid.Reach, "opaque rock: normals and reach");
		Check(layer.Normals && !layer.Reach, "rock blended over a base: normals only");
		Check(!soil.Normals && !soil.Reach && !Displace_Feeds(false, true).Reach, "not rock: nothing");
		// Opaque rock 0-1-2, a blended rock triangle 1-3-2 over the sand next to it: the shared edge stays open, the rock
		// stays on the sand there.
		DisplaceEdges edges;
		const uint32_t tris[2][3] = { { 0, 1, 2 }, { 1, 3, 2 } };
		for (int t = 0; t < 2; ++t) {
			if (Displace_Feeds(true, t == 1).Reach) {
				edges.Add_Triangle(tris[t][0], tris[t][1], tris[t][2]);
			}
		}
		Check(edges.Open(1) && edges.Open(2), "rock next to a blended rock layer over sand: its edge stays pinned");
		Check(!edges.Open(3), "a place only the blended layer uses: no rock triangle, does not move");
		Check(Displace_Layer(false, false) && Displace_Layer(false, true), "opaque rock: displaced");
		Check(Displace_Layer(true, false), "rock blended over rock alone: moves with it");
		Check(!Displace_Layer(true, true), "rock blended over another base: drawn flat like its base");
	}

	// Near an open edge a place moves at most a share of its distance to it (td-ff62b8): on M08 a rock strip 0.6 m tall and
	// 10 m long, pinned at its foot on the sand, moved 70 cm at its top, swelled over a door and stretched its texture.
	{
		// A lone sliver: all its corners lie on open edges. A closed fan whose centre has an open ring place 0.6 m away.
		DisplaceEdges strip;
		const float foot = 0.6f, along = 10.0f;
		strip.Add_Triangle(0, 1, 2, along, std::sqrt(along * along + foot * foot), foot);
		Check(strip.Open_Distance(2) == 0.0f, "lone triangle: its corners are open themselves");
		DisplaceEdges fan;
		const float spoke[4] = { 0.6f, 3.0f, 3.0f, 3.0f };		// centre 4 to ring places 0..3
		for (uint32_t i = 0; i < 4; ++i) {
			const uint32_t j = (i + 1) % 4;
			fan.Add_Triangle(4, i, j, spoke[i], 4.0f, spoke[j]);
		}
		Check(!fan.Open(4), "closed fan: centre not open");
		Check(Near(fan.Open_Distance(4), 0.6f), "closed fan: the shortest edge to an open ring place");
		Check(fan.Open_Distance(0) == 0.0f, "an open place: distance 0");
		fan.Add_Triangle(4, 1, 0, 3.0f, 4.0f, 0.6f);		// the same triangle again, other order: lengths unchanged
		Check(Near(fan.Open_Distance(4), 0.6f), "a triangle seen twice keeps its lengths");
		Check(fan.Open_Distance(99) > 1e6f, "a place no triangle uses: no open neighbour");
		DisplaceEdges plain;
		plain.Add_Triangle(0, 1, 2);
		Check(plain.Open(0), "lengths are optional");

		Check(Near(Displace_Open_Reach(0.0f), 0.0f), "open reach: none on the edge");
		Check(Near(Displace_Open_Reach(1.0f), DISPLACE_OPEN_SHARE), "open reach: a share of the distance");
		Check(Displace_Open_Reach(0.6f) <= 0.2f, "M08 strip, 0.6 m tall: at most 20 cm at its top");
		Check(Displace_Open_Reach(4.0f) >= DISPLACE_HEIGHT_DEFAULT_CM * 0.01f, "4 m from an open edge: the full default height");
		Check(Displace_Open_Reach(1e9f) >= DISPLACE_HEIGHT_MAX_CM * 0.01f, "no open edge near: not limited");
	}

	// How far a place may move, as rock_normal.w (td-2eadeb): the slope share goes into it too, so a ceiling or floor place
	// holds its neighbours like an open edge. The M08 slab over the path to the prison door has a ceiling underside whose
	// places had 1.4 to 3.2 m of reach; the shader stops the underside itself by its interpolated normal, but on the lip row
	// between the slab's side (6 cm) and the underside the big reach was interpolated while the normal was still steep, so
	// the lip swung half a metre out and down over the door frame behind it.
	{
		Check(Near(Displace_Place_Move(1.97f, 1e30f, -0.94f), 0.0f), "ceiling place: does not move, whatever its reach");
		Check(Near(Displace_Place_Move(3.0f, 1e30f, 0.95f), 0.0f), "floor place: does not move");
		Check(Near(Displace_Place_Move(0.5f, 2.0f, 0.0f), 0.5f), "wall: its place reach");
		Check(Near(Displace_Place_Move(3.0f, 0.08f, 0.0f), 0.08f), "wall near an open edge: the open reach");
		Check(Near(Displace_Place_Move(1.0f, 1e30f, -0.7f), Displace_Slope_Share(-0.7f)), "45 degrees down: the slope share of it");
		Check(Displace_Place_Move(-1.0f, 1.0f, 0.0f) == 0.0f, "nonsense in: nothing");
	}

	// Close to the camera (td-635f25): a low rock wall right under the M01 intro camera, lifted by its full 70 cm toward
	// it, rose over the tank and the soldiers behind it. A place moves at most a share of its distance from the camera, so
	// the bulge covers at most a fixed angle of the view: full height from a few metres on, less the closer it is.
	{
		const DisplaceSettings d = Displace_From_Options(true, DISPLACE_HEIGHT_DEFAULT_CM);
		Check(Near(Displace_View_Reach(10.0f), DISPLACE_NEAR_SHARE * 10.0f), "a share of the distance");
		Check(Displace_View_Reach(5.0f) >= d.HeightMetres, "from 5 m on: the full default height");
		Check(Displace_View_Reach(1.5f) < 0.5f * d.HeightMetres, "1.5 m from the camera: under half of it");
		Check(Displace_View_Reach(0.0f) == 0.0f && Displace_View_Reach(-1.0f) == 0.0f, "at the camera: does not move");
		Check(Displace_View_Reach(1.0f) < Displace_View_Reach(2.0f), "closer: less");
		// The angle the bulge covers (reach over distance) is bounded wherever the limit acts.
		for (float at = 0.25f; at < 5.0f; at += 0.25f) {
			Check(std::min(d.HeightMetres, Displace_View_Reach(at)) / at <= DISPLACE_NEAR_SHARE + 1e-6f, "bounded angle");
		}
	}

	// Ray traced passes find each pixel's surface in the scene, which has the rock undisplaced (td-e54357): displaced rock
	// further out than the view ray's tolerance found nothing, level relighting skipped it (dark patches on the M08 rock
	// bank). Such a pixel is looked for back along the rock's normal, far enough for the most the rock may move there.
	{
		const DisplaceSettings d = Displace_From_Options(true, DISPLACE_HEIGHT_DEFAULT_CM);
		const float tolerance = 15.0f * 0.02f + 0.05f;		// rt_primary_tolerance at 15 m
		Check(Near(Displace_Normal_Search(0.0f, 15.0f, tolerance), 2.0f * tolerance), "no displacement: the tolerance");
		Check(Displace_Normal_Search(d.HeightMetres, 15.0f, tolerance) >= d.HeightMetres + 2.0f * tolerance, "the full height and both tolerances");
		// The relief normal leans from the smooth one: at 60 degrees the way back to the undisplaced surface is twice as long.
		Check(Displace_Normal_Search(d.HeightMetres, 15.0f, tolerance) >= 2.0f * d.HeightMetres, "a normal leaning 60 degrees: still found");
		Check(Near(Displace_Normal_Search(d.HeightMetres, 2.0f, 0.0f), 2.0f * Displace_View_Reach(2.0f)), "close to the camera: as far as it may move there");
		Check(Displace_Normal_Search(DISPLACE_HEIGHT_MAX_CM * 0.01f, 100.0f, 0.0f) <= 2.0f * DISPLACE_HEIGHT_MAX_CM * 0.01f + 1e-6f, "bounded by the height");
		Check(Near(Displace_Normal_Search(-1.0f, 15.0f, -1.0f), 0.0f), "nonsense in: nothing");
	}

	// A welded place's smooth normal and reach (vk_rocks.cpp Rock_Normals and the ground clutter lift share it, td-3972f5).
	{
		// A flat floor of four 1 m triangles around the place: normal up, the reach of a flat surface (capped).
		const float sum[3] = { 4.0f, 0.0f, 0.0f }, solid[3] = { 4.0f, 0.0f, 0.0f };		// a wall
		const DisplacePlace flat = Displace_Place(sum, solid, 4.0f, 8.0f, 8u, 1e30f);
		Check(Near(flat.Normal[0], 1.0f) && Near(flat.Normal[1], 0.0f) && Near(flat.Normal[2], 0.0f), "place: the normalized sum");
		Check(Near(flat.Reach, Displace_Place_Reach(1.0f, 1.0f)), "place: reach by the mean edge and the coherence");
		const float up[3] = { 0.0f, 0.0f, 4.0f };
		Check(Displace_Place(up, up, 4.0f, 8.0f, 8u, 1e30f).Reach == 0.0f, "floor place: does not move (td-2eadeb)");
		Check(Displace_Place(sum, solid, 4.0f, 8.0f, 8u, 0.0f).Reach == 0.0f, "place on an open edge: does not move");
		const float none[3] = {};
		Check(Displace_Place(sum, none, 0.0f, 0.0f, 0u, 1e30f).Reach == 0.0f, "no opaque rock there: does not move");
		const DisplacePlace empty = Displace_Place(none, none, 0.0f, 0.0f, 0u, 1e30f);
		Check(empty.Normal[0] == 0.0f && empty.Normal[1] == 0.0f && empty.Normal[2] == 0.0f && empty.Reach == 0.0f, "no rock at all: nothing");
		// A corner of 90 degrees: coherence 0.707, the hard edge's small share.
		const float corner[3] = { 1.0f, 1.0f, 0.0f };
		const DisplacePlace edge = Displace_Place(corner, corner, 2.0f, 4.0f, 4u, 1e30f);
		Check(Near(edge.Reach, Displace_Place_Reach(1.0f, std::sqrt(2.0f) / 2.0f)), "place at a hard edge: its reach");
		// Near an open edge a share of the distance at most (Displace_Open_Reach), as Rock_Normals moves the rock there.
		const float cliff[3] = { 4.0f, 0.0f, 0.0f };
		const float free_reach = Displace_Place(cliff, cliff, 4.0f, 64.0f, 8u, 1e30f).Reach;
		Check(free_reach > Displace_Open_Reach(0.6f), "place: a big flat cliff reaches more than the M08 strip's top may");
		Check(Near(Displace_Place(cliff, cliff, 4.0f, 64.0f, 8u, 0.6f).Reach, Displace_Open_Reach(0.6f)), "place 0.6 m from an open edge: the open cap");
		Check(Near(Displace_Place(cliff, cliff, 4.0f, 64.0f, 8u, 0.6f, 0.1f).Reach, Displace_Open_Reach(0.6f, 0.1f)), "place: the share passed on");
		Check(Near(Displace_Place(cliff, cliff, 4.0f, 64.0f, 8u, 1000.0f).Reach, free_reach), "place far from an open edge: not capped");
		Check(Near(Displace_Place(cliff, cliff, 4.0f, 64.0f, 8u, 0.6f, 100.0f).Reach, free_reach), "place: share 100 = no limit");
	}

	// Ground clutter on displaced rock (td-3972f5): chips are planted on the undisplaced triangles (vk_scatter.cpp); each
	// carries its place's smooth normal and reach, and scatter.vert lifts it as ffp_disp.tese moves the rock there.
	{
		DisplacePlace corners[3] = {};
		const float up[3] = { 0.0f, 0.0f, 1.0f }, side[3] = { 1.0f, 0.0f, 0.0f };
		memcpy(corners[0].Normal, up, sizeof(up));
		memcpy(corners[1].Normal, side, sizeof(side));
		memcpy(corners[2].Normal, side, sizeof(side));
		corners[0].Reach = 0.2f;
		corners[1].Reach = 0.6f;
		corners[2].Reach = 0.0f;
		const float at_first[3] = { 1.0f, 0.0f, 0.0f };
		const DisplacePlace first = Displace_Place_At(corners, at_first);
		Check(Near(first.Normal[2], 1.0f) && Near(first.Reach, 0.2f), "at a corner: that place");
		const float middle[3] = { 0.5f, 0.5f, 0.0f };
		const DisplacePlace half = Displace_Place_At(corners, middle);
		Check(Near(half.Reach, 0.4f), "between: reach linear, as the evaluation shader interpolates it");
		Check(Near(half.Normal[0], std::sqrt(0.5f)) && Near(half.Normal[2], std::sqrt(0.5f)), "between: normals interpolated and normalized");

		int8_t packed[4];
		Displace_Pack_Place(up, 0.5f, packed);
		Check(packed[0] == 0 && packed[1] == 0 && packed[2] == 127 && packed[3] == 64, "packed: snorm normal, reach over the highest height");
		Displace_Pack_Place(side, 3.0f, packed);
		Check(packed[0] == 127 && packed[3] == 127, "packed: reach past the highest height is the highest (min with the height in the shader)");
		Displace_Pack_Place(up, -1.0f, packed);
		Check(packed[3] == 0, "packed: no negative reach");
		Check(Near(Displace_Unpack_Reach(64), 64.0f / 127.0f * DISPLACE_HEIGHT_MAX_CM * 0.01f), "unpacked reach");

		const DisplaceSettings d = Displace_From_Options(true, DISPLACE_HEIGHT_DEFAULT_CM);
		// The bug: chips grow on faces up to SCATTER_MIN_UP (0.72), and rock there is displaced.
		Check(Displace_Slope_Share(0.72f) > 0.0f, "faces chips grow on can be displaced");
		Check(Displace_Lift(1.0f, 0.5f, d.HeightMetres, 10.0f, DISPLACE_NEAR_SHARE, d, 0.9f) == 0.0f, "walkable rock: no lift");
		Check(Near(Displace_Lift(0.5f, 0.5f, d.HeightMetres, 10.0f, DISPLACE_NEAR_SHARE, d, 0.3f), 0.25f), "steep rock near: relief times reach");
		Check(Near(Displace_Lift(1.0f, 5.0f, d.HeightMetres, 10.0f, DISPLACE_NEAR_SHARE, d, 0.3f), d.HeightMetres), "no further than the height");
		Check(Near(Displace_Lift(1.0f, 5.0f, d.HeightMetres, 2.0f, DISPLACE_NEAR_SHARE, d, 0.3f), Displace_View_Reach(2.0f)), "close to the camera: a share of the distance");
		Check(Displace_Lift(1.0f, 5.0f, d.HeightMetres, d.FarMetres * 0.9f, DISPLACE_NEAR_SHARE, d, 0.3f) == 0.0f, "far: faded out");
		Check(Displace_Lift(1.0f, 5.0f, 0.0f, 10.0f, DISPLACE_NEAR_SHARE, d, 0.3f) == 0.0f, "displacement off (height 0): no lift");
		const float mid_up = 0.675f;
		Check(Near(Displace_Lift(1.0f, 0.5f, d.HeightMetres, 25.0f, DISPLACE_NEAR_SHARE, d, mid_up),
			0.5f * Displace_Fade(25.0f, d) * Displace_Slope_Share(mid_up)), "fade and slope share as the evaluation shader");
	}

	if (Failures == 0) {
		std::cout << "DisplaceTests: all passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
