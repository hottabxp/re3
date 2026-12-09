#pragma once

/*
 * DualSense (PS5 controller) input via raw IOKit HID reports.
 *
 * Why this exists: over Bluetooth the DualSense streams report 0x31, which its report
 * descriptor does not describe (the descriptor only covers the USB report 0x01), so macOS
 * synthesises the HID element values itself and gets them wrong for this controller --
 * GLFW sees face buttons stuck on and triggers swapped. This module reads the raw report
 * straight from IOKit and converts it into a GLFW gamepad state using the layout documented
 * by the Linux driver (drivers/hid/hid-playstation.c, struct dualsense_input_report).
 *
 * All entry points must be called on the main thread; the report callbacks are delivered
 * on the main run loop, which GLFW's event polling runs once per frame.
 */

#if defined(__APPLE__)

#include <stdint.h>

struct GLFWgamepadstate;

namespace DualSenseIOHID
{
	// Start looking for the controller. Safe to call more than once.
	void init(void);

	// Fill 'state' from the most recent report. Returns false if no report has arrived yet
	// (caller should fall back to GLFW's own reading of the joystick).
	bool read(GLFWgamepadstate *state);

	// Drive the two rumble motors (0..255 each). Sends an output report only when the value
	// changes. Returns false if no controller is connected or the report was rejected.
	bool rumble(uint8_t left, uint8_t right);
}

#endif
