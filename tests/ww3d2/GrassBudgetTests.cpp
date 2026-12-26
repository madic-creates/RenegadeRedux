// Grass planting spread over frames (vk_grass_budget.h, Device::Grass_Plant): a surface seen for the first time is
// planted in steps within a time budget per frame, so the first frame after the load screen does not stall for the
// whole level's grass (about 21 ms on C&C_Field), and the planted grass is the same as when planted at once.

#include "vk_grass_budget.h"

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

	// The clock is looked at after GRASS_PLANT_STEP work only (triangles plus tufts), so a step always gets some done.
	Check(!Grass_Plant_Pause(0, 99.0, 3.0), "no pause before the first triangle of a step");
	Check(!Grass_Plant_Pause(GRASS_PLANT_STEP - 1, 99.0, 3.0), "no pause between clock looks");
	Check(Grass_Plant_Pause(GRASS_PLANT_STEP, 3.0, 3.0), "pause once the budget is spent");
	Check(Grass_Plant_Pause(GRASS_PLANT_STEP + 700, 4.5, 3.0), "one triangle with many tufts passes the step: pause");
	Check(GRASS_PLANT_STEP <= 1024, "the clock is looked at often enough for a fine budget");
	Check(!Grass_Plant_Pause(GRASS_PLANT_STEP, 2.9, 3.0), "go on while budget is left");
	// Budget 0 (OPENW3D_GRASS_PLANT_MS=0): everything at once, as before.
	Check(!Grass_Plant_Pause(GRASS_PLANT_STEP, 1000.0, 0.0), "budget 0 never pauses");

	// A surface not begun yet starts only while the frame has budget left.
	Check(Grass_Plant_May_Start(0.0, 3.0), "fresh frame: start");
	Check(!Grass_Plant_May_Start(3.0, 3.0), "spent budget: wait for the next frame");
	Check(Grass_Plant_May_Start(50.0, 0.0), "budget 0: always start");

	// The tuft cap counts tufts stored and those of surfaces planted in part.
	Check(Grass_Tuft_Room(0, 0, 0, 10), "empty: room");
	Check(!Grass_Tuft_Room(6, 4, 0, 10), "partly planted surfaces count against the cap");
	Check(!Grass_Tuft_Room(5, 0, 5, 10), "the current step counts");
	Check(Grass_Tuft_Room(5, 2, 2, 10), "below the cap: room");

	// Render capture stills plant at once: a view is captured a few frames after the camera jumped there, before a
	// spread planting would be complete (Islands shore view: about 9 frames). An explicit OPENW3D_GRASS_PLANT_MS wins.
	Check(Grass_Plant_Budget(3.0, false, false) == 3.0, "game and capture play: the configured budget");
	Check(Grass_Plant_Budget(3.0, false, true) == 0.0, "capture stills: all at once");
	Check(Grass_Plant_Budget(2.0, true, true) == 2.0, "capture stills with OPENW3D_GRASS_PLANT_MS set: that budget");
	Check(Grass_Plant_Budget(0.0, true, false) == 0.0, "OPENW3D_GRASS_PLANT_MS=0: all at once");

	// The default keeps a 60 fps frame well clear of a stall.
	Check(GRASS_PLANT_BUDGET_MS > 0.0 && GRASS_PLANT_BUDGET_MS <= 4.0, "default budget a few milliseconds");

	if (Failures == 0) {
		std::cout << "grass budget tests passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
