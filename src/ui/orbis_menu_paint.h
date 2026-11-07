// chiakiPs4: copied from SourceEngine ps4/source (the HL2 port's menu); changes are marked "chiakiPs4".
#pragma once
/* 14.23: the game list, options and help screens in GamepadUI's look, from plain data (orbis_gamelist.cpp fills it). */
#include "orbis_menu_ui.h"

struct UiFooter {
  const char *back;    /* bottom left: "{circle} Back", or NULL */
  const char *item[4]; /* bottom right, right to left: "{cross} Start", ... */
  int n;
};

/* 14.24: a newer release, top right: "UPDATE 14.25", "Download it at github.com/..."; NULL: none */
struct UiNotice {
  const char *head, *line;
};

struct UiListView {
  const char *title;
  UiNotice notice;
  int n, sel;
  const char *name[32];
  int nbad;
  const char *badId[32], *badWhy[32];
  const UiCanvas *backdrop; /* Ui_Backdrop of this screen, or NULL: drawn each time */
  UiFooter foot;
};

struct UiOptRow {
  const char *label, *help;
  char value[96];
  float fill;  /* 0..1: a slider; < 0: a choice, < value > */
  int dim;     /* unavailable */
  int text;    /* a value without < > (the name) */
};

struct UiOptView {
  const char *title;
  UiNotice notice;
  int ntab, tab;
  const char *tabName[8];
  int nrow, sel;
  UiOptRow row[32];
  int controls;        /* the Counter-Strike controls diagram instead of rows */
  const UiCanvas *backdrop;
  UiFooter foot;
};

struct UiHelpView {
  const char *title;
  const char *const *lines; /* NULL-terminated */
  const char *url, *qrCaption;
  int nbad;
  const char *badId[32], *badWhy[32];
  const UiCanvas *backdrop;
  UiFooter foot;
};

/* The full-screen layer under a screen, made once per screen: the game's frame (Ui_Shrink) or a dark fill, and
 * GamepadUI's gradients of the main menu or (options) of its options panel. */
void Ui_Backdrop(UiCanvas *c, const UiCanvas *frame, int options);

void Ui_PaintList(UiCanvas *c, const UiListView *v);
void Ui_PaintOptions(UiCanvas *c, const UiOptView *v);
void Ui_PaintHelp(UiCanvas *c, const UiHelpView *v);
