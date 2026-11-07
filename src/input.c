#include "input.h"

#include <string.h>

#include <orbis/Pad.h>
#include <orbis/Sysmodule.h>
#include <orbis/UserService.h>
#include <orbis/libkernel.h>

#include <chiaki/controller.h>
#include <chiaki/thread.h>

#include "stream.h"

void logf_(const char *fmt, ...);

static int g_pad = -1;
static volatile uint32_t g_pressed;
static ChiakiThread g_thread;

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

			if(!chiaki_controller_state_equals(&st, &sent))
			{
				stream_set_controller(&st);
				sent = st;
			}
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
	if(g_pad < 0)
		return false;
	return chiaki_thread_create(&g_thread, input_thread, NULL) == CHIAKI_ERR_SUCCESS;
}

uint32_t input_take_pressed(void)
{
	uint32_t p = g_pressed;
	g_pressed &= ~p;
	return p;
}
