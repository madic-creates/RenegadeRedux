// Blast light through the volumetric smoke (vk_smoke_flash.h, rt_smoke.comp prepass): a dynamic light (explosion,
// muzzle flash) is attenuated by the plume between it and each particle, so a dense cloud glows on its fire side and
// stays dark at the rim and the far side. OPENW3D_SMOKE_FLASH_SHADOW sets the strength (0 = off, the old even light).

#include "vk_smoke_flash.h"

#include <cmath>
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

	// The option: on by default, 0 turns it off, 1 is the default strength, values are clamped.
	Check(Smoke_Flash_Shadow(nullptr) == SMOKE_FLASH_SHADOW_DEFAULT, "default strength without the env");
	Check(SMOKE_FLASH_SHADOW_DEFAULT > 0.0f, "on by default");
	Check(Smoke_Flash_Shadow("0") == 0.0f, "0 turns it off");
	Check(Smoke_Flash_Shadow("1") == SMOKE_FLASH_SHADOW_DEFAULT, "1 is the default strength");
	Check(Smoke_Flash_Shadow("2") == 2.0f * SMOKE_FLASH_SHADOW_DEFAULT, "2 doubles it");
	Check(Smoke_Flash_Shadow("-3") == 0.0f, "negative is off");
	Check(Smoke_Flash_Shadow("100") == SMOKE_FLASH_SHADOW_MAX * SMOKE_FLASH_SHADOW_DEFAULT, "clamped high");

	// The share of a light that reaches a particle through optical depth tau (rt_smoke.comp flash_transmittance).
	Check(Smoke_Flash_Transmittance(5.0f, 0.0f) == 1.0f, "strength 0: unoccluded");
	Check(Smoke_Flash_Transmittance(0.0f, 1.0f) == 1.0f, "no plume in between: unoccluded");
	Check(Smoke_Flash_Transmittance(1.0f, 1.0f) < 1.0f, "some plume dims it");
	Check(Smoke_Flash_Transmittance(4.0f, 1.0f) < Smoke_Flash_Transmittance(1.0f, 1.0f), "more plume dims it more");
	Check(Smoke_Flash_Transmittance(40.0f, 1.0f) < 0.05f, "a thick plume all but blocks it (dark rim)");
	Check(std::fabs(Smoke_Flash_Transmittance(2.0f, 0.5f) - Smoke_Flash_Transmittance(1.0f, 1.0f)) < 1e-6f,
		"strength scales the optical depth");

	if (Failures == 0) {
		std::cout << "SmokeFlashShadowTests: all passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
