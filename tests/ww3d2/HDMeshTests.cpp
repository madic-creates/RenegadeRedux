// Smooth vehicle meshes (hdmesh_index.h, GEO-02): the meshes.json index the HD generator writes and the lookup the
// asset manager does before it loads a .w3d file.

#include "hdmesh_index.h"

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

	if (Failures == 0) {
		std::printf("HDMeshTests: all passed\n");
	}
	return Failures == 0 ? 0 : 1;
}
