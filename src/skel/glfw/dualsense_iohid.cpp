#if defined(__APPLE__)

#include <GLFW/glfw3.h>
#include <IOKit/hid/IOHIDDevice.h>
#include <IOKit/hid/IOHIDManager.h>
#include <CoreFoundation/CoreFoundation.h>
#include <cstring>

#include "dualsense_iohid.h"

namespace DualSenseIOHID
{
namespace
{
	// Sony DualSense, USB and Bluetooth share the IDs.
	const int kVendorId  = 0x054c;
	const int kProductId = 0x0ce6;

	// Report IDs / total lengths including the report ID byte.
	const uint32_t kReportBT  = 0x31;
	const uint32_t kReportUSB = 0x01;
	const CFIndex  kLengthBT  = 78;
	const CFIndex  kLengthUSB = 64;
	const CFIndex  kCommonMin = 16;   // bytes of the common struct we need

	IOHIDManagerRef gManager = nullptr;
	IOHIDDeviceRef  gDevice  = nullptr;
	uint8_t         gReportBuffer[kLengthBT] = {};
	uint8_t         gReport[kLengthBT] = {};
	volatile int32_t gReportLength = 0;   // published last, read first: lock-free snapshot

	/*
	 * Common input report, right after the header (BT: [id][seq_tag], USB: [id]):
	 *   [0] x   [1] y   [2] rx   [3] ry   [4] z (L2)   [5] rz (R2)   [6] seq
	 *   [7] buttons0   low nibble = hat (0 = N .. 7 = NW, 8 = neutral),
	 *                  bit4 Square, bit5 Cross, bit6 Circle, bit7 Triangle
	 *   [8] buttons1   bit0 L1, bit1 R1, bit2 L2, bit3 R2, bit4 Create, bit5 Options, bit6 L3, bit7 R3
	 *   [9] buttons2   bit0 PS, bit1 touchpad, bit2 mic mute
	 */
	void reportCallback(void *, IOReturn, void *, IOHIDReportType, uint32_t reportID, uint8_t *data, CFIndex length)
	{
		const uint8_t *common;
		CFIndex commonLength;

		if (reportID == kReportBT && length == kLengthBT) {
			common = data + 2;
			commonLength = length - 2;
		} else if (reportID == kReportUSB && length == kLengthUSB) {
			common = data + 1;
			commonLength = length - 1;
		} else
			return;

		if (commonLength < kCommonMin)
			return;

		memcpy(gReport, common, commonLength);
		gReportLength = (int32_t)commonLength;
	}

	void deviceMatched(void *, IOReturn, void *, IOHIDDeviceRef device)
	{
		if (gDevice)
			return;

		CFTypeRef vendorRef = IOHIDDeviceGetProperty(device, CFSTR(kIOHIDVendorIDKey));
		CFTypeRef productRef = IOHIDDeviceGetProperty(device, CFSTR(kIOHIDProductIDKey));
		int vendor = 0, product = 0;
		if (vendorRef)  CFNumberGetValue((CFNumberRef)vendorRef,  kCFNumberIntType, &vendor);
		if (productRef) CFNumberGetValue((CFNumberRef)productRef, kCFNumberIntType, &product);
		if (vendor != kVendorId || product != kProductId)
			return;

		// Shared open: GLFW's own IOHIDManager keeps working alongside this one.
		if (IOHIDDeviceOpen(device, kIOHIDOptionsTypeNone) != kIOReturnSuccess)
			return;

		CFRetain(device);
		gDevice = device;
		gReportLength = 0;

		IOHIDDeviceRegisterInputReportCallback(device, gReportBuffer, sizeof(gReportBuffer), reportCallback, nullptr);
		IOHIDDeviceScheduleWithRunLoop(device, CFRunLoopGetMain(), kCFRunLoopDefaultMode);
		printf("[DBG]: DualSense connected - reading its input reports directly (macOS gets its buttons wrong)\n");
	}

	void deviceRemoved(void *, IOReturn, void *, IOHIDDeviceRef device)
	{
		if (device != gDevice)
			return;

		IOHIDDeviceUnscheduleFromRunLoop(device, CFRunLoopGetMain(), kCFRunLoopDefaultMode);
		IOHIDDeviceClose(device, kIOHIDOptionsTypeNone);
		CFRelease(gDevice);
		gDevice = nullptr;
		gReportLength = 0;
		printf("[DBG]: DualSense disconnected\n");
	}

	inline float axis(uint8_t v)
	{
		return (2.0f * v / 255.0f) - 1.0f;
	}

	inline float deadzone(float v)
	{
		return (v > -0.12f && v < 0.12f) ? 0.0f : v;
	}

	inline unsigned char pressed(bool down)
	{
		return down ? GLFW_PRESS : GLFW_RELEASE;
	}
}

void
init(void)
{
	if (gManager)
		return;

	gManager = IOHIDManagerCreate(kCFAllocatorDefault, kIOHIDOptionsTypeNone);
	if (!gManager)
		return;

	int vendor = kVendorId, product = kProductId;
	CFNumberRef vendorRef = CFNumberCreate(kCFAllocatorDefault, kCFNumberIntType, &vendor);
	CFNumberRef productRef = CFNumberCreate(kCFAllocatorDefault, kCFNumberIntType, &product);
	CFMutableDictionaryRef matching = CFDictionaryCreateMutable(kCFAllocatorDefault, 2,
	                                                           &kCFTypeDictionaryKeyCallBacks,
	                                                           &kCFTypeDictionaryValueCallBacks);
	CFDictionarySetValue(matching, CFSTR(kIOHIDVendorIDKey), vendorRef);
	CFDictionarySetValue(matching, CFSTR(kIOHIDProductIDKey), productRef);

	IOHIDManagerSetDeviceMatching(gManager, matching);
	IOHIDManagerRegisterDeviceMatchingCallback(gManager, deviceMatched, nullptr);
	IOHIDManagerRegisterDeviceRemovalCallback(gManager, deviceRemoved, nullptr);
	IOHIDManagerScheduleWithRunLoop(gManager, CFRunLoopGetMain(), kCFRunLoopDefaultMode);
	IOHIDManagerOpen(gManager, kIOHIDOptionsTypeNone);

	CFRelease(matching);
	CFRelease(vendorRef);
	CFRelease(productRef);
}

bool
read(GLFWgamepadstate *state)
{
	const int32_t length = gReportLength;
	if (!state || length < kCommonMin)
		return false;

	// Snapshot under a consistent length.
	uint8_t r[kLengthBT];
	memcpy(r, gReport, length);

	const uint8_t x  = r[0], y  = r[1], rx = r[2], ry = r[3];
	const uint8_t l2 = r[4], r2 = r[5];
	const uint8_t buttons0 = r[7], buttons1 = r[8], buttons2 = r[9];

	memset(state, 0, sizeof(*state));

	// Stick axes are -1..1 with -Y = up, the convention of SDL/GLFW gamepad state and of re3's own
	// XInput path (LeftStickY = -ly * 128); the raw report bytes are 0 at the top, so they map
	// directly. Triggers are -1 released .. +1 fully pressed.
	state->axes[GLFW_GAMEPAD_AXIS_LEFT_X]       = deadzone(axis(x));
	state->axes[GLFW_GAMEPAD_AXIS_LEFT_Y]       = deadzone(axis(y));
	state->axes[GLFW_GAMEPAD_AXIS_RIGHT_X]      = deadzone(axis(rx));
	state->axes[GLFW_GAMEPAD_AXIS_RIGHT_Y]      = deadzone(axis(ry));
	state->axes[GLFW_GAMEPAD_AXIS_LEFT_TRIGGER]  = axis(l2);
	state->axes[GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER] = axis(r2);

	// GLFW's gamepad layout is Xbox-style: A = bottom, B = right, X = left, Y = top.
	state->buttons[GLFW_GAMEPAD_BUTTON_A]            = pressed(buttons0 & 0x20);   // Cross
	state->buttons[GLFW_GAMEPAD_BUTTON_B]            = pressed(buttons0 & 0x40);   // Circle
	state->buttons[GLFW_GAMEPAD_BUTTON_X]            = pressed(buttons0 & 0x10);   // Square
	state->buttons[GLFW_GAMEPAD_BUTTON_Y]            = pressed(buttons0 & 0x80);   // Triangle
	state->buttons[GLFW_GAMEPAD_BUTTON_LEFT_BUMPER]  = pressed(buttons1 & 0x01);   // L1
	state->buttons[GLFW_GAMEPAD_BUTTON_RIGHT_BUMPER] = pressed(buttons1 & 0x02);   // R1
	state->buttons[GLFW_GAMEPAD_BUTTON_BACK]         = pressed(buttons1 & 0x10);   // Create
	state->buttons[GLFW_GAMEPAD_BUTTON_START]        = pressed(buttons1 & 0x20);   // Options
	state->buttons[GLFW_GAMEPAD_BUTTON_LEFT_THUMB]   = pressed(buttons1 & 0x40);   // L3
	state->buttons[GLFW_GAMEPAD_BUTTON_RIGHT_THUMB]  = pressed(buttons1 & 0x80);   // R3
	state->buttons[GLFW_GAMEPAD_BUTTON_GUIDE]        = pressed(buttons2 & 0x01);   // PS button

	const int hat = buttons0 & 0x0f;
	const bool up    = (hat == 0 || hat == 1 || hat == 7);
	const bool right = (hat == 1 || hat == 2 || hat == 3);
	const bool down  = (hat == 3 || hat == 4 || hat == 5);
	const bool left  = (hat == 5 || hat == 6 || hat == 7);
	state->buttons[GLFW_GAMEPAD_BUTTON_DPAD_UP]    = pressed(up);
	state->buttons[GLFW_GAMEPAD_BUTTON_DPAD_RIGHT] = pressed(right);
	state->buttons[GLFW_GAMEPAD_BUTTON_DPAD_DOWN]  = pressed(down);
	state->buttons[GLFW_GAMEPAD_BUTTON_DPAD_LEFT]  = pressed(left);

	return true;
}

}

#endif
