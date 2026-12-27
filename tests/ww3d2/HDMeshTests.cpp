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

	if (Failures == 0) {
		std::printf("HDMeshTests: all passed\n");
	}
	return Failures == 0 ? 0 : 1;
}
