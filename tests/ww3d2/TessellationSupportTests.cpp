// GPU tessellation is optional (docs/specs/visual-geometry.md, decision 4): a device without tessellationShader, or with
// OPENW3D_NO_TESSELLATION=1, is created without it, draws today's look and reports Smooth silhouettes as failed.

#include "vk_tessellation.h"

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

} // namespace

int main()
{
	using namespace vkrhi;

	Check(Tessellation_Usable(true, false), "supported and not disabled: usable");
	Check(!Tessellation_Usable(false, false), "unsupported: not usable");
	Check(!Tessellation_Usable(false, true), "unsupported and disabled: not usable");
	Check(!Tessellation_Usable(true, true), "supported but OPENW3D_NO_TESSELLATION: not usable");

	Check(!Tessellation_Env_Disabled(nullptr), "variable not set: not disabled");
	Check(Tessellation_Env_Disabled("1"), "OPENW3D_NO_TESSELLATION=1 disables");
	Check(!Tessellation_Env_Disabled("0"), "OPENW3D_NO_TESSELLATION=0 does not disable");
	Check(!Tessellation_Env_Disabled(""), "empty value does not disable");

	// Smooth silhouettes count as failed only when the player wants them and tessellation is missing.
	Check(Smooth_Silhouettes_Failed(true, false), "wanted without tessellation: failed");
	Check(!Smooth_Silhouettes_Failed(true, true), "wanted with tessellation: on");
	Check(!Smooth_Silhouettes_Failed(false, false), "not wanted: nothing failed");

	if (Failures == 0) {
		std::cout << "tessellation support tests passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
