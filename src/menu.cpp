#include "menu.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ui/orbis_menu_paint.h"
#include "ui/orbis_menu_ui.h"

extern "C" void logf_(const char *fmt, ...);

#define MENU_W 1920
#define MENU_H 1080

static UiCanvas g_canvas;
static UiCanvas g_backdrop; // painted once: GamepadUI's dark fill and gradient
static MenuModel g_last;
static bool g_painted;

extern "C" bool menu_init(const char *font_dir)
{
	g_canvas.w = g_backdrop.w = MENU_W;
	g_canvas.h = g_backdrop.h = MENU_H;
	g_canvas.px = (uint32_t *)malloc((size_t)MENU_W * MENU_H * 4);
	g_backdrop.px = (uint32_t *)malloc((size_t)MENU_W * MENU_H * 4);
	if(!g_canvas.px || !g_backdrop.px)
		return false;
	int fonts = Ui_Init(font_dir);
	logf_("menu: fonts from %s: %s", font_dir, fonts ? "ok" : "missing (8x8 font)");
	Ui_Backdrop(&g_backdrop, NULL, 0);
	return true;
}

static void paint_list(const MenuModel *m)
{
	UiListView v;
	memset(&v, 0, sizeof(v));
	v.title = "Remote Play";
	v.notice.head = m->notice_head[0] ? m->notice_head : NULL;
	v.notice.line = m->notice_line[0] ? m->notice_line : NULL;
	static char names[MENU_MAX_CONSOLES][192];
	v.n = m->n;
	v.sel = m->sel;
	for(int i = 0; i < m->n; i++)
	{
		snprintf(names[i], sizeof(names[i]), "%s   %s", m->console[i].name, m->console[i].line);
		v.name[i] = names[i];
	}
	// linked consoles that did not answer: GamepadUI's "Not ready" block under the list
	v.nbad = m->nmissing;
	for(int i = 0; i < m->nmissing; i++)
	{
		v.badId[i] = m->missing[i].name;
		v.badWhy[i] = m->missing[i].line;
	}
	v.backdrop = &g_backdrop;
	static char cross[48], psn[48], quality[64];
	snprintf(cross, sizeof(cross), "{cross} %s", m->cross);
	snprintf(psn, sizeof(psn), "{r1} %s", m->psn);
	int f = 0;
	if(m->n)
		v.foot.item[f++] = cross;
	if(m->n && m->psn[0])
		v.foot.item[f++] = psn;
	snprintf(quality, sizeof(quality), "{left}{right} %s", m->quality);
	if(m->quality[0])
		v.foot.item[f++] = quality;
	v.foot.item[f++] = "{square} Add console"; // triangle still searches again, but the app does so by itself every 2 s
	v.foot.n = f;
	v.foot.back = m->n == 0 ? "Looking for consoles on your network..." : NULL;
	Ui_PaintList(&g_canvas, &v);
}

static void paint_text(const MenuModel *m, bool link)
{
	static const char *lines[9];
	int n = 0;
	for(int i = 0; i < 8 && m->lines[i][0]; i++)
		lines[n++] = m->lines[i];
	lines[n] = NULL;
	UiHelpView v;
	memset(&v, 0, sizeof(v));
	v.title = m->title;
	if(m->screen == MENU_ADD)
	{
		v.foot.item[v.foot.n++] = "{cross} Add";
		v.foot.item[v.foot.n++] = "{triangle} Remove";
		v.foot.item[v.foot.n++] = "{square} Next saved";
	}
	v.lines = lines;
	v.url = link ? m->url : NULL;
	v.qrCaption = link ? m->url : NULL;
	v.backdrop = &g_backdrop;
	v.foot.back = link ? "{circle} Back" : "{circle} Cancel";
	Ui_PaintHelp(&g_canvas, &v);
}

extern "C" const uint32_t *menu_paint(const MenuModel *m, int *w, int *h, bool *dirty)
{
	*w = MENU_W;
	*h = MENU_H;
	*dirty = !g_painted || memcmp(m, &g_last, sizeof(*m)) != 0;
	if(*dirty)
	{
		if(m->screen == MENU_LIST)
			paint_list(m);
		else
			paint_text(m, m->screen == MENU_LINK);
		g_last = *m;
		g_painted = true;
	}
	return g_canvas.px;
}
