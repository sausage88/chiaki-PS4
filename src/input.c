#include "input.h"

#include <string.h>

#include <orbis/Pad.h>
#include <orbis/Sysmodule.h>
#include <orbis/UserService.h>
#include <orbis/libkernel.h>

#include <chiaki/controller.h>
#include <chiaki/orientation.h>
#include <chiaki/thread.h>
#include <chiaki/base64.h>

#include "stream.h"

void logf_(const char *fmt, ...);

static int g_pad = -1;
static volatile uint32_t g_pressed, g_held;
static ChiakiThread g_thread;
static volatile bool g_motion_reset;
#define HAPTIC_HOLD_US 60000      // 04.05: no haptics frame this long → motors off
static volatile uint64_t g_haptic_us; // last haptics frame that vibrated (sceKernelGetProcessTime, us)
static volatile bool g_haptic_on;

// 04.03: libScePad has it; OpenOrbis' Pad.h declares it `void f()`, so call it through the real signature
typedef int32_t (*PadSetMotionSensorState)(int32_t handle, bool enable);

// DS4 touchpad → the host's: chiaki-ng streamsession.cpp scales to 1919x1079 for a PS5, 1920x942 for a PS4.
#define DS4_TOUCH_W 1920
#define DS4_TOUCH_H 943

static int16_t stick_axis(uint8_t v)
{
	int s = ((int)v - 128) * 256;
	return (int16_t)(s > 32767 ? 32767 : s);
}

static void map_touch(ChiakiControllerState *st, const OrbisPadData *d, int8_t ids[2], uint8_t fingers[2], bool ps5)
{
	float max_x = ps5 ? 1919.0f : 1920.0f, max_y = ps5 ? 1079.0f : 942.0f;
	bool seen[2] = { false, false };
	for(int i = 0; i < d->touch.fingers && i < ORBIS_PAD_MAX_TOUCH_NUM; i++)
	{
		const OrbisPadTouch *t = &d->touch.touch[i];
		uint16_t x = (uint16_t)(t->x * max_x / DS4_TOUCH_W), y = (uint16_t)(t->y * max_y / DS4_TOUCH_H);
		int slot = -1;
		for(int k = 0; k < 2; k++)
			if(ids[k] >= 0 && fingers[k] == t->finger)
				slot = k;
		if(slot >= 0)
			chiaki_controller_state_set_touch_pos(st, (uint8_t)ids[slot], x, y);
		else
			for(int k = 0; k < 2 && slot < 0; k++)
				if(ids[k] < 0)
				{
					slot = k;
					ids[k] = chiaki_controller_state_start_touch(st, x, y);
					fingers[k] = t->finger;
				}
		if(slot >= 0)
			seen[slot] = true;
	}
	for(int k = 0; k < 2; k++)
		if(ids[k] >= 0 && !seen[k])
		{
			chiaki_controller_state_stop_touch(st, (uint8_t)ids[k]);
			ids[k] = -1;
		}
}

static void *input_thread(void *user)
{
	(void)user;
	ChiakiControllerState st, sent;
	chiaki_controller_state_set_idle(&st);
	chiaki_controller_state_set_idle(&sent);
	// 04.03: motion. scePad gives the DS4 gyro in rad/s and accel in g (the units chiaki wants);
	// chiaki's Madgwick tracker turns them into the orientation quaternion, as chiaki-ng does for SDL.
	ChiakiOrientationTracker orient;
	chiaki_orientation_tracker_init(&orient);
	ChiakiAccelNewZero accel_zero, real_accel;
	chiaki_accel_new_zero_set_inactive(&accel_zero, false);
	chiaki_accel_new_zero_set_inactive(&real_accel, true);
	uint64_t motion_logs = 0;
	int8_t touch_ids[2] = { -1, -1 };
	uint8_t touch_fingers[2] = { 0, 0 };
	uint32_t prev = 0;
	for(;;)
	{
		OrbisPadData d;
		memset(&d, 0, sizeof(d));
		if(scePadReadState(g_pad, &d) == 0 && d.connected)
		{
			uint32_t b = d.buttons;
			g_pressed |= b & ~prev;
			g_held = b;
			prev = b;

			st.buttons = 0;
			if(b & ORBIS_PAD_BUTTON_CROSS) st.buttons |= CHIAKI_CONTROLLER_BUTTON_CROSS;
			if(b & ORBIS_PAD_BUTTON_CIRCLE) st.buttons |= CHIAKI_CONTROLLER_BUTTON_MOON;
			if(b & ORBIS_PAD_BUTTON_SQUARE) st.buttons |= CHIAKI_CONTROLLER_BUTTON_BOX;
			if(b & ORBIS_PAD_BUTTON_TRIANGLE) st.buttons |= CHIAKI_CONTROLLER_BUTTON_PYRAMID;
			if(b & ORBIS_PAD_BUTTON_LEFT) st.buttons |= CHIAKI_CONTROLLER_BUTTON_DPAD_LEFT;
			if(b & ORBIS_PAD_BUTTON_RIGHT) st.buttons |= CHIAKI_CONTROLLER_BUTTON_DPAD_RIGHT;
			if(b & ORBIS_PAD_BUTTON_UP) st.buttons |= CHIAKI_CONTROLLER_BUTTON_DPAD_UP;
			if(b & ORBIS_PAD_BUTTON_DOWN) st.buttons |= CHIAKI_CONTROLLER_BUTTON_DPAD_DOWN;
			if(b & ORBIS_PAD_BUTTON_L1) st.buttons |= CHIAKI_CONTROLLER_BUTTON_L1;
			if(b & ORBIS_PAD_BUTTON_R1) st.buttons |= CHIAKI_CONTROLLER_BUTTON_R1;
			if(b & ORBIS_PAD_BUTTON_L3) st.buttons |= CHIAKI_CONTROLLER_BUTTON_L3;
			if(b & ORBIS_PAD_BUTTON_R3) st.buttons |= CHIAKI_CONTROLLER_BUTTON_R3;
			if(b & ORBIS_PAD_BUTTON_TOUCH_PAD) st.buttons |= CHIAKI_CONTROLLER_BUTTON_TOUCHPAD;
			// The PS and Share buttons stay with the PS4 system. Options alone is Options;
			// touchpad click + Options is the host's PS button, touchpad click + L1 its Share/Create.
			if((b & ORBIS_PAD_BUTTON_OPTIONS) && (b & ORBIS_PAD_BUTTON_TOUCH_PAD))
				st.buttons = (st.buttons & ~CHIAKI_CONTROLLER_BUTTON_TOUCHPAD) | CHIAKI_CONTROLLER_BUTTON_PS;
			else if((b & ORBIS_PAD_BUTTON_L1) && (b & ORBIS_PAD_BUTTON_TOUCH_PAD))
				st.buttons = (st.buttons & ~(CHIAKI_CONTROLLER_BUTTON_TOUCHPAD | CHIAKI_CONTROLLER_BUTTON_L1))
					| CHIAKI_CONTROLLER_BUTTON_SHARE;
			else if(b & ORBIS_PAD_BUTTON_OPTIONS)
				st.buttons |= CHIAKI_CONTROLLER_BUTTON_OPTIONS;
			st.l2_state = d.analogButtons.l2;
			st.r2_state = d.analogButtons.r2;
			st.left_x = stick_axis(d.leftStick.x);
			st.left_y = stick_axis(d.leftStick.y);
			st.right_x = stick_axis(d.rightStick.x);
			st.right_y = stick_axis(d.rightStick.y);
			map_touch(&st, &d, touch_ids, touch_fingers, stream_is_ps5());

			// 04.04: OpenOrbis' OrbisPadData names these two the wrong way round. Sony's ScePadData is
			// orientation, acceleration, angularVelocity: at rest 04.03 logged "vel" = (0, 1, 0) (gravity, g)
			// and "acell" = 0. So .vel is the accelerometer and .acell the gyro.
			float ax = d.vel.x, ay = d.vel.y, az = d.vel.z, gx = d.acell.x, gy = d.acell.y, gz = d.acell.z;
			chiaki_accel_new_zero_set_active(&real_accel, ax, ay, az, true);
			if(g_motion_reset)
			{
				// the host asked to recentre: the current pull of gravity becomes "level"
				chiaki_accel_new_zero_set_active(&accel_zero, ax, ay, az, false);
				chiaki_orientation_tracker_init(&orient);
				g_motion_reset = false;
			}
			chiaki_orientation_tracker_update(&orient, gx, gy, gz, ax, ay, az, &accel_zero, false, (uint32_t)d.timestamp);
			chiaki_orientation_tracker_apply_to_controller_state(&orient, &st);
			if(motion_logs < 3 || (motion_logs % 15000) == 0) // the first samples, then once a minute
				logf_("input: gyro %.2f %.2f %.2f rad/s, accel %.2f %.2f %.2f g, ts %llu", gx, gy, gz, ax, ay, az,
					(unsigned long long)d.timestamp);
			motion_logs++;

			if(!chiaki_controller_state_equals(&st, &sent))
			{
				stream_set_controller(&st);
				sent = st;
			}
		}
		if(g_haptic_on && sceKernelGetProcessTime() - g_haptic_us > HAPTIC_HOLD_US)
		{
			g_haptic_on = false;
			input_rumble(0, 0);
		}
		sceKernelUsleep(INPUT_POLL_MS * 1000);
	}
	return NULL;
}

bool input_init(void)
{
	sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_PAD);
	sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_USER_SERVICE);
	int r = scePadInit();
	if(r < 0)
	{
		logf_("input: scePadInit %#x", r);
		return false;
	}
	sceUserServiceInitialize(NULL);
	int32_t uid = -1;
	sceUserServiceGetInitialUser(&uid);
	g_pad = scePadOpen(uid, ORBIS_PAD_PORT_TYPE_STANDARD, 0, NULL);
	if(g_pad < 0)
		g_pad = scePadGetHandle(uid, ORBIS_PAD_PORT_TYPE_STANDARD, 0);
	logf_("input: user %d, pad handle %d", uid, g_pad);
	// 05.17: the NP account id of each logged-in PS4 user, in the base64 chiaki's regist wants (as
	// `make account-id` prints it). If it matches the PS5 owner's, the app can link without the Mac.
	{
		OrbisUserServiceLoginUserIdList list;
		memset(&list, 0, sizeof(list));
		if(sceUserServiceGetLoginUserIdList(&list) == 0)
			for(int i = 0; i < 4; i++)
			{
				if(list.userId[i] <= 0)
					continue;
				uint64_t np = 0;
				char name[32] = "?", b64[24] = "";
				int r = sceUserServiceGetNpAccountId(list.userId[i], &np);
				sceUserServiceGetUserName(list.userId[i], name, sizeof(name));
				chiaki_base64_encode((const uint8_t *)&np, sizeof(np), b64, sizeof(b64));
				logf_("input: PS4 user %d \"%s\": NP account id %#x, %s", list.userId[i], name, (unsigned)r, r == 0 ? b64 : "-");
			}
	}
	if(g_pad < 0)
		return false;
	logf_("input: motion sensors %#x", ((PadSetMotionSensorState)scePadSetMotionSensorState)(g_pad, true));
	return chiaki_thread_create(&g_thread, input_thread, NULL) == CHIAKI_ERR_SUCCESS;
}

uint32_t input_take_pressed(void)
{
	uint32_t p = g_pressed;
	g_pressed &= ~p;
	return p;
}

void input_rumble(uint8_t left, uint8_t right)
{
	if(g_pad < 0)
		return;
	OrbisPadVibeParam v = { .lgMotor = left, .smMotor = right };
	scePadSetVibration(g_pad, &v);
}

void input_lightbar(uint8_t r, uint8_t g, uint8_t b)
{
	if(g_pad < 0)
		return;
	OrbisPadColor c = { .r = r, .g = g, .b = b, .a = 0xff };
	scePadSetLightBar(g_pad, &c);
}

void input_motion_reset(void)
{
	g_motion_reset = true;
}

// 04.05: PS5 games vibrate through DualSense haptics, an audio stream (stereo int16, 3 kHz), not through
// rumble events. As chiaki-ng does for non-DualSense pads (streamsession.cpp PushHapticsFrame, "Normal"):
// mean |amplitude| * 2 per channel, below HAPTIC_MIN is nothing, the top byte drives the motor.
// input_thread stops the motors once frames stop coming.
#define HAPTIC_MIN 100
void input_haptics_frame(const uint8_t *buf, size_t size)
{
	size_t n = size / 4;
	if(!n || g_pad < 0)
		return;
	uint32_t suml = 0, sumr = 0;
	for(size_t i = 0; i < n; i++)
	{
		int16_t l, r;
		memcpy(&l, buf + i * 4, 2);
		memcpy(&r, buf + i * 4 + 2, 2);
		suml += (uint32_t)(l < 0 ? -l : l) * 2;
		sumr += (uint32_t)(r < 0 ? -r : r) * 2;
	}
	uint32_t left = suml / n, right = sumr / n;
	left = left > HAPTIC_MIN ? left : 0;
	right = right > HAPTIC_MIN ? right : 0;
	if(!left && !right)
		return;
	left = left > 0xffff ? 0xffff : left;
	right = right > 0xffff ? 0xffff : right;
	// 8-bit motors: keep any felt vibration at least 1
	uint8_t lg = (uint8_t)(left >> 8), sm = (uint8_t)(right >> 8);
	if(left && !lg) lg = 1;
	if(right && !sm) sm = 1;
	static uint32_t frames;
	if(frames++ < 3)
		logf_("input: haptics %zu bytes -> motors %u/%u", size, lg, sm);
	input_rumble(lg, sm);
	g_haptic_us = sceKernelGetProcessTime();
	g_haptic_on = true;
}

uint32_t input_held(void)
{
	return g_held;
}
