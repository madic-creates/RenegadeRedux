// Smooth vehicle meshes (hdmesh_index.h, GEO-02): the meshes.json index the HD generator writes and the lookup the
// asset manager does before it loads a .w3d file.

#include "hdmesh_index.h"

#include <cstdint>
#include <cstdio>

static int Failures = 0;

#define CHECK(cond) \
	do { \
		if (!(cond)) { \
			std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #cond); \
			++Failures; \
		} \
	} while (0)

int main()
{
	using hdmesh::Index;
	using hdmesh::Parse_Index;

	// Base names: path stripped, lower case.
	CHECK(hdmesh::Base_Name("Data\\V_Humvee.W3D") == "v_humvee.w3d");
	CHECK(hdmesh::Base_Name("a/b\\c/V_A.w3d") == "v_a.w3d");
	CHECK(hdmesh::Base_Name("v_a.w3d") == "v_a.w3d");
	CHECK(hdmesh::Base_Name(nullptr).empty());

	// The index: only the "files" array counts ("pending" is the generator's own bookkeeping while it runs).
	const std::string json =
		"{\n \"version\": 5,\n \"level\": 2,\n \"skins\": true,\n \"pending\": [\n  \"v_b.w3d\"\n ],\n"
		" \"files\": [\n  \"V_Humvee.w3d\",\n  \"p_crate.w3d\"\n ]\n}\n";
	const auto files = Parse_Index(json);
	CHECK(files.size() == 2);
	CHECK(files.count("v_humvee.w3d") == 1);
	CHECK(files.count("p_crate.w3d") == 1);
	CHECK(files.count("v_b.w3d") == 0);
	CHECK(Parse_Index("{\"files\": []}").empty());
	CHECK(Parse_Index("").empty());
	CHECK(Parse_Index("{\"level\": 1}").empty());
	CHECK(Parse_Index("{\"files\": [\"v_a.w3d\"").empty());			// cut off: nothing
	CHECK(Parse_Index("{\"files\": [1, 2]}").empty());				// not a list of names
	CHECK(Parse_Index("{\"files\": [\"..\\\\x.w3d\"]}").empty());	// no paths

	// Find: case-insensitive, path stripped, false when not indexed or disabled.
	{
		Index index;
		index.Set_Files(files);
		CHECK(index.Is_Enabled());			// default on (the code default) once the meshes are generated
		CHECK(index.Find("V_HUMVEE.W3D"));
		CHECK(index.Find("Data\\v_humvee.w3d"));
		CHECK(index.Find("models/p_crate.w3d"));
		CHECK(!index.Find("v_mammoth.w3d"));
		CHECK(!index.Find(""));
		CHECK(!index.Find(nullptr));
		index.Set_Enabled(false);
		CHECK(!index.Is_Enabled());
		CHECK(!index.Find("v_humvee.w3d"));
		index.Set_Enabled(true);
		CHECK(index.Find("v_humvee.w3d"));
	}

	// An empty index: disabled whatever the switch says.
	{
		Index index;
		CHECK(!index.Is_Enabled());
		CHECK(!index.Has_Files());
		index.Set_Enabled(true);
		CHECK(!index.Is_Enabled());
		CHECK(!index.Find("v_humvee.w3d"));
		index.Set_Files(Parse_Index("{\"files\": []}"));
		CHECK(!index.Is_Enabled());
	}

	// Default versus explicit values; capture runs count the default as off.
	{
		Index index;
		index.Set_Files(files);
		index.Set_Default(false);
		CHECK(!index.Is_Enabled());
		index.Set_Default(true);
		CHECK(index.Is_Enabled());
		index.Set_Capture_Mode(true);
		CHECK(!index.Is_Enabled());			// --capture-map with --visual-defaults: baselines without the meshes
		index.Set_Enabled(true);			// --smooth-vehicles on
		CHECK(index.Is_Enabled());
		index.Set_Default(false);			// an explicit value is not changed by the default
		CHECK(index.Is_Enabled());
		index.Set_Enabled(false);
		CHECK(!index.Is_Enabled());
	}

	// Characters (c_* files, SmoothCharacters) have a switch of their own; every other file follows SmoothVehicles.
	{
		using hdmesh::Group;
		CHECK(hdmesh::Group_Of("C_GDI_GR_L0.W3D") == Group::CHARACTERS);
		CHECK(hdmesh::Group_Of("Data\\c_havoc_head.w3d") == Group::CHARACTERS);
		CHECK(hdmesh::Group_Of("v_humvee.w3d") == Group::VEHICLES);
		CHECK(hdmesh::Group_Of("dsp_chain.w3d") == Group::VEHICLES);
		CHECK(hdmesh::Group_Of("cc_x.w3d") == Group::VEHICLES);		// only the c_ prefix
		CHECK(hdmesh::Group_Of(nullptr) == Group::VEHICLES);

		const auto both = Parse_Index("{\"files\": [\"v_humvee.w3d\", \"c_gdi_gr_l0.w3d\", \"c_gdi_gr_head.w3d\"]}");
		Index index;
		index.Set_Files(both);
		CHECK(index.Count() == 3);
		CHECK(index.Count(Group::CHARACTERS) == 2);
		CHECK(index.Count(Group::VEHICLES) == 1);
		CHECK(index.Has_Files(Group::CHARACTERS) && index.Has_Files(Group::VEHICLES));
		CHECK(index.Is_Enabled(Group::CHARACTERS) && index.Is_Enabled(Group::VEHICLES));	// both on by default
		CHECK(index.Find("c_gdi_gr_l0.w3d") && index.Find("v_humvee.w3d"));

		index.Set_Enabled(false, Group::CHARACTERS);		// --smooth-characters off
		CHECK(!index.Find("c_gdi_gr_l0.w3d"));
		CHECK(!index.Find("C_GDI_GR_HEAD.W3D"));
		CHECK(index.Find("v_humvee.w3d"));
		index.Set_Enabled(true, Group::CHARACTERS);
		index.Set_Enabled(false);							// --smooth-vehicles off leaves characters alone
		CHECK(index.Find("c_gdi_gr_l0.w3d"));
		CHECK(!index.Find("v_humvee.w3d"));

		// Defaults and capture runs, per group.
		Index cap;
		cap.Set_Files(both);
		cap.Set_Capture_Mode(true);
		CHECK(!cap.Is_Enabled(Group::CHARACTERS));
		cap.Set_Enabled(true, Group::CHARACTERS);			// --smooth-characters on in a capture run
		CHECK(cap.Find("c_gdi_gr_l0.w3d"));
		CHECK(!cap.Find("v_humvee.w3d"));
		cap.Set_Default(false, Group::CHARACTERS);			// explicit value kept
		CHECK(cap.Is_Enabled(Group::CHARACTERS));

		// Generated for vehicles only (an index of an older setup): the characters' switch has nothing to do.
		Index old;
		old.Set_Files(files);
		CHECK(!old.Has_Files(Group::CHARACTERS));
		CHECK(!old.Is_Enabled(Group::CHARACTERS));
		CHECK(old.Is_Enabled(Group::VEHICLES));
	}

	// Base buildings (mg*_ / mn*_ files: GDI and Nod structures, exteriors and interiors) follow SmoothBuildings.
	{
		using hdmesh::Group;
		CHECK(hdmesh::Group_Of("mgbar_ag_2.w3d") == Group::BUILDINGS);
		CHECK(hdmesh::Group_Of("Data\\MNHND_INT_N.W3D") == Group::BUILDINGS);
		CHECK(hdmesh::Group_Of("mnobl_ag_2.w3d") == Group::BUILDINGS);
		CHECK(hdmesh::Group_Of("mg.w3d") == Group::VEHICLES);		// prefix plus a structure name only
		CHECK(hdmesh::Group_Of("mx_thing.w3d") == Group::VEHICLES);
		CHECK(hdmesh::Group_Of("c_gdi_gr_l0.w3d") == Group::CHARACTERS);

		const auto all = Parse_Index("{\"files\": [\"v_humvee.w3d\", \"c_gdi_gr_l0.w3d\", \"mgbar_ag_2.w3d\", \"mnhnd_int_n.w3d\"]}");
		Index index;
		index.Set_Files(all);
		CHECK(index.Count(Group::BUILDINGS) == 2);
		CHECK(index.Count(Group::VEHICLES) == 1 && index.Count(Group::CHARACTERS) == 1);
		CHECK(index.Is_Enabled(Group::BUILDINGS));							// on by default
		CHECK(index.Find("mgbar_ag_2.w3d") && index.Find("MNHND_INT_N.W3D"));
		index.Set_Enabled(false, Group::BUILDINGS);							// --smooth-buildings off
		CHECK(!index.Find("mgbar_ag_2.w3d"));
		CHECK(index.Find("v_humvee.w3d") && index.Find("c_gdi_gr_l0.w3d"));
		index.Set_Enabled(true, Group::BUILDINGS);
		index.Set_Enabled(false);											// --smooth-vehicles off leaves buildings alone
		CHECK(index.Find("mgbar_ag_2.w3d"));

		Index cap;
		cap.Set_Files(all);
		cap.Set_Capture_Mode(true);
		CHECK(!cap.Is_Enabled(Group::BUILDINGS));							// a default counts as off in capture runs
		cap.Set_Enabled(true, Group::BUILDINGS);
		CHECK(cap.Find("mnhnd_int_n.w3d") && !cap.Find("v_humvee.w3d"));

		Index old;															// an index of an older setup run
		old.Set_Files(files);
		CHECK(!old.Has_Files(Group::BUILDINGS) && !old.Is_Enabled(Group::BUILDINGS));

		// Map terrain files with bevelled building shells (mp_field.w3d) are listed under "buildings" too.
		const std::string json = "{\"files\": [\"mp_field.w3d\", \"v_humvee.w3d\"], \"buildings\": [\"MP_Field.w3d\"]}";
		CHECK(Parse_Index(json, "buildings").size() == 1);
		CHECK(Parse_Index(json, "buildings").count("mp_field.w3d") == 1);
		CHECK(Parse_Index("{\"files\": []}", "buildings").empty());
		Index terrain;
		terrain.Set_Files(Parse_Index(json), Parse_Index(json, "buildings"));
		CHECK(terrain.Group_Of("Data\\MP_FIELD.W3D") == Group::BUILDINGS);
		CHECK(terrain.Group_Of("mp_city.w3d") == Group::VEHICLES);			// not listed
		CHECK(terrain.Group_Of("mgbar_ag_2.w3d") == Group::BUILDINGS);
		CHECK(terrain.Count(Group::BUILDINGS) == 1 && terrain.Count(Group::VEHICLES) == 1);
		terrain.Set_Enabled(false, Group::BUILDINGS);
		CHECK(!terrain.Find("mp_field.w3d") && terrain.Find("v_humvee.w3d"));
		terrain.Set_Enabled(true, Group::BUILDINGS);
		terrain.Set_Enabled(false);
		CHECK(terrain.Find("mp_field.w3d"));

		// Since HD version 17 such a terrain file holds only its bevelled meshes ("overlays"): the game loads the
		// original and takes those meshes in their place. An index of an older run has whole copies.
		const std::string json17 = "{\"files\": [\"mp_field.w3d\", \"mgbar_ag_2.w3d\"], \"buildings\": [\"mp_field.w3d\"], "
			"\"overlays\": [\"mp_field.w3d\"]}";
		Index overlays;
		overlays.Set_Files(Parse_Index(json17), Parse_Index(json17, "buildings"), Parse_Index(json17, "overlays"));
		CHECK(overlays.Is_Overlay("Data\\MP_FIELD.W3D"));
		CHECK(!overlays.Is_Overlay("mgbar_ag_2.w3d"));
		CHECK(overlays.Find("mp_field.w3d"));
		CHECK(!terrain.Is_Overlay("mp_field.w3d"));
		Index stray;														// an overlay name that is not a file
		stray.Set_Files(Parse_Index("{\"files\": [\"v_humvee.w3d\"]}"), {}, { "mp_city.w3d" });
		CHECK(!stray.Is_Overlay("mp_city.w3d"));
	}

	// A level's vertex light solve (the .lsd user lighting, C&C_Glacier_Flying) is stored per vertex of the original
	// mesh; a bevelled replacement takes it at each of its vertices from the nearest point of the original triangles.
	{
		// One quad (two triangles) in z = 0 with a colour per corner (ARGB bytes).
		const float src_pos[] = { 0, 0, 0, 2, 0, 0, 2, 2, 0, 0, 2, 0 };
		const uint32_t src_tris[] = { 0, 1, 2, 0, 2, 3 };
		const uint32_t src_col[] = { 0xFF000000u, 0xFF0000C8u, 0xFF00C8C8u, 0xFF000000u };
		// A corner, a point on an edge, a point inside, and one off the surface (lifted and outside the quad).
		const float dst_pos[] = { 0, 0, 0, 1, 0, 0, 1.5f, 1, 0, 3, 1, 0.5f };
		uint32_t dst_col[4] = {};
		hdmesh::Remap_Vertex_Colors(src_pos, 4, src_tris, 2, src_col, dst_pos, 4, dst_col);
		CHECK(dst_col[0] == 0xFF000000u);
		CHECK(dst_col[1] == 0xFF000064u);				// half way along the bottom edge: blue 100
		CHECK(dst_col[2] == 0xFF006496u);				// x 1.5, y 1 (triangle 0): blue 150, green 100
		CHECK(dst_col[3] == 0xFF0064C8u);				// nearest point (2, 1, 0) on the right edge
		// No triangles: the nearest vertex.
		uint32_t one = 0;
		const float far_pos[] = { 1.9f, 2.1f, 0 };
		hdmesh::Remap_Vertex_Colors(src_pos, 4, src_tris, 0, src_col, far_pos, 1, &one);
		CHECK(one == 0xFF00C8C8u);
	}

	if (Failures == 0) {
		std::printf("HDMeshTests: all passed\n");
	}
	return Failures == 0 ? 0 : 1;
}
