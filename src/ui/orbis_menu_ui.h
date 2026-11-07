// chiakiPs4: copied from SourceEngine ps4/source (the HL2 port's menu); changes are marked "chiakiPs4".
#pragma once
/* 14.23: the eboot's own screens (game list, options, help) in GamepadUI's look: its fonts (Alte DIN 1451, Noto Sans,
 * through FreeType), colours and proportional sizes, drawn by the CPU into a canvas in ordinary memory. No PS4 calls,
 * so tools/menu_preview builds the same code on the Mac. */
#include <stdint.h>

struct UiCanvas {
  uint32_t *px; /* R in the low byte, as the VideoOut buffer */
  int w, h;
};

struct UiCol {
  unsigned char r, g, b, a;
};

enum UiFont { kUiDin = 0, kUiNoto = 1 };

/* fontDir holds din1451alt.ttf and notosans-regular.ttf. -> 1 with both; else the 8x8 font draws the text. */
int Ui_Init(const char *fontDir);

/* GamepadUI's proportional unit: the scheme values are for a screen 480 high. */
static inline int Ui_P(const UiCanvas *c, float v) { return (int)(v * (float)c->h / 480.f + 0.5f); }

void Ui_Fill(UiCanvas *c, UiCol col);
void Ui_Rect(UiCanvas *c, int x, int y, int w, int h, UiCol col);
/* vgui DrawFilledRectFade: alpha a0 at the top (V) or left (H) edge, a1 at the other one */
void Ui_FadeV(UiCanvas *c, int x, int y, int w, int h, UiCol col, int a0, int a1);
void Ui_FadeH(UiCanvas *c, int x, int y, int w, int h, UiCol col, int a0, int a1);

/* The game's frame behind a screen: an eighth of its size, blurred (`small` gets its own buffer; -> 0 without memory),
 * and stretched back over the whole canvas. */
int Ui_Shrink(const UiCanvas *src, UiCanvas *small);
void Ui_Stretch(UiCanvas *c, const UiCanvas *small);

/* "{cross}", "{l1}", ...: the DS4 icon GamepadUI shows, about the height of a capital letter and a half. */
int Ui_TextW(UiFont f, int size, const char *s);
int Ui_LineH(UiFont f, int size);
/* y is the top of the line box (Ui_LineH high). -> the width drawn. */
int Ui_Text(UiCanvas *c, UiFont f, int size, int x, int y, const char *s, UiCol col);
/* s split at spaces into lines no wider than maxW; -> the count (<= maxLines) */
int Ui_Wrap(UiFont f, int size, const char *s, int maxW, char (*out)[160], int maxLines);
void Ui_Icon(UiCanvas *c, int x, int y, int size, const char *name, unsigned alpha);
