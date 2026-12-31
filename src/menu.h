// The app's screens (06.02), in GamepadUI's look: the HL2 port's menu painter (src/ui/, from
// SourceEngine ps4/source/orbis_menu_*) draws into a CPU canvas; display.c shows it as one texture.
// The model is plain data the main loop fills each frame; menu_paint repaints only when it changed.
#ifndef CHIAKIPS4_MENU_H
#define CHIAKIPS4_MENU_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MENU_MAX_CONSOLES 8

typedef enum
{
	MENU_LIST, // the consoles on the network
	MENU_LINK, // link one: the steps and the phone page's QR code
	MENU_BUSY, // waking / connecting
	MENU_PAUSED, // the host shows content that cannot be streamed
} MenuScreen;

typedef struct
{
	char name[64];
	char line[96]; // "PS5 · Ready · Linked"
} MenuConsole;

typedef struct
{
	MenuScreen screen;
	int n, sel;
	MenuConsole console[MENU_MAX_CONSOLES];
	int nmissing; // linked, not on the network
	MenuConsole missing[MENU_MAX_CONSOLES];
	char notice_head[64], notice_line[128]; // top right
	char cross[32];                          // the ✕ action of the selected console: "Connect", "Link"
	char square[32];
	char quality[32];                        // 06.16: "720p 30 fps", changed with ← →                         // 06.11: the □ action ("Connect over the internet"), "" for none
	char title[64];
	char lines[8][160]; // MENU_LINK / MENU_BUSY text
	char url[64];       // MENU_LINK: the phone page
} MenuModel;

// fonts in font_dir: din1451alt.ttf, notosans-regular.ttf (without them, the built-in 8x8 font)
bool menu_init(const char *font_dir);

// Paints m when it differs from the last call; *dirty says so. The canvas: RGBA, w x h.
const uint32_t *menu_paint(const MenuModel *m, int *w, int *h, bool *dirty);

#ifdef __cplusplus
}
#endif

#endif
