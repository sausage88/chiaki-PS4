// chiakiPs4: copied from SourceEngine ps4/source/orbis_menu_paint.cpp (HL2 port); changes are marked "chiakiPs4".
#include "orbis_menu_paint.h"

#include "qrcodegen/qrcodegen.h"

#include <stdio.h>
#include <string.h>

/* GamepadUI's colours (gamepadui/scheme*.res) */
static const UiCol kWhite = {255, 255, 255, 255};
static const UiCol kText = {255, 255, 255, 150};    /* Button.Text.Out */
static const UiCol kTextDim = {255, 255, 255, 60};
static const UiCol kBlack = {0, 0, 0, 255};         /* Button.Text.Over on the options */
static const UiCol kDesc = {0, 0, 0, 200};
static const UiCol kMenuText = {227, 224, 224, 255}; /* the main menu */
static const UiCol kOrange = {255, 134, 44, 255};
static const UiCol kMenuOver = {25, 13, 5, 120};

static UiCol alpha(UiCol c, int a) {
  c.a = (unsigned char)(a < 0 ? 0 : a > 255 ? 255 : a);
  return c;
}

void Ui_Backdrop(UiCanvas *c, const UiCanvas *frame, int options) {
  if (frame && frame->px) {
    Ui_Stretch(c, frame);
  } else { /* no map behind the screen */
    Ui_Fill(c, UiCol{0x1c, 0x20, 0x28, 255});
    Ui_FadeV(c, 0, 0, c->w, c->h, kBlack, 0, 200);
  }
  if (options) { /* GamepadUIOptionsPanel::UpdateGradients: Up {1, 1}, Down {1, 0.5} */
    Ui_FadeV(c, 0, 0, c->w, c->h, kBlack, 0, 255);
    Ui_FadeV(c, 0, 0, c->w, c->h, kBlack, 127, 0);
  } else { /* GamepadUIMainMenu: Left {1, 0.666} */
    Ui_FadeH(c, 0, 0, c->w, c->h, kBlack, 170, 0);
  }
}

static void backdrop(UiCanvas *c, const UiCanvas *ready, int options) {
  if (ready && ready->px && ready->w == c->w && ready->h == c->h)
    memcpy(c->px, ready->px, (size_t)c->w * (size_t)c->h * 4);
  else
    Ui_Backdrop(c, NULL, options);
}

static void title(UiCanvas *c, const char *s) {
  Ui_Text(c, kUiDin, Ui_P(c, 44), Ui_P(c, 64), Ui_P(c, 48), s, kWhite);
}

/* GamepadUI has no such panel: the title's DIN in orange and a line of Noto, right-aligned on the title's row */
static void notice(UiCanvas *c, const UiNotice *n) {
  if (!n->head)
    return;
  const int hs = Ui_P(c, 20), ls = Ui_P(c, 14), xr = c->w - Ui_P(c, 64), y = Ui_P(c, 48);
  Ui_Text(c, kUiDin, hs, xr - Ui_TextW(kUiDin, hs, n->head), y, n->head, kOrange);
  if (n->line)
    Ui_Text(c, kUiNoto, ls, xr - Ui_TextW(kUiNoto, ls, n->line), y + Ui_LineH(kUiDin, hs), n->line, alpha(kWhite, 200));
}

/* the footer buttons (GamepadUIFrame::LayoutFooterButtons): Back on the left, the rest from the right edge leftwards */
static void footer(UiCanvas *c, const UiFooter *f) {
  const int size = Ui_P(c, 20), bh = Ui_P(c, 32), pad = Ui_P(c, 10);
  const int y = c->h - Ui_P(c, 48) - bh + (bh - Ui_LineH(kUiNoto, size)) / 2;
  const UiCol col = {255, 255, 255, 230};
  if (f->back)
    Ui_Text(c, kUiNoto, size, Ui_P(c, 64) + pad, y, f->back, col);
  int x = c->w - Ui_P(c, 64) - pad;
  for (int i = 0; i < f->n; i++) {
    x -= Ui_TextW(kUiNoto, size, f->item[i]);
    Ui_Text(c, kUiNoto, size, x, y, f->item[i], col);
    x -= Ui_P(c, 8) + 2 * pad;
  }
}

static void not_ready(UiCanvas *c, int x, int y, int bottom, int n, const char *const *id, const char *const *why) {
  if (n <= 0)
    return;
  const int hs = Ui_P(c, 18), s = Ui_P(c, 14);
  if (y + Ui_LineH(kUiDin, hs) + Ui_LineH(kUiNoto, s) > bottom)
    return;
  Ui_Text(c, kUiDin, hs, x, y, "Not ready", kOrange);
  y += Ui_LineH(kUiDin, hs);
  const int idW = Ui_P(c, 90);
  for (int i = 0; i < n && y + Ui_LineH(kUiNoto, s) <= bottom; i++, y += Ui_LineH(kUiNoto, s)) {
    Ui_Text(c, kUiNoto, s, x, y, id[i], kText);
    Ui_Text(c, kUiNoto, s, x + idW, y, why[i], alpha(kText, 110));
  }
}

/* GamepadUIMainMenu: buttons with the orange left border and text when selected */
void Ui_PaintList(UiCanvas *c, const UiListView *v) {
  backdrop(c, v->backdrop, 0);
  title(c, v->title);
  notice(c, &v->notice);
  const int x = Ui_P(c, 64), size = Ui_P(c, 25);
  const int hOut = Ui_P(c, 30), hOver = Ui_P(c, 36), gap = Ui_P(c, 6);
  int bw = Ui_P(c, 260);
  for (int i = 0; i < v->n; i++) {
    const int tw = Ui_TextW(kUiDin, size, v->name[i]) + Ui_P(c, 18) + Ui_P(c, 16);
    if (tw > bw)
      bw = tw;
  }
  const int top = Ui_P(c, 120), bottom = c->h - Ui_P(c, 48) - Ui_P(c, 32) - Ui_P(c, 16);
  const int visible = (bottom - top - (hOver - hOut)) / (hOut + gap);
  int first = 0;
  if (visible > 0 && v->sel >= visible)
    first = v->sel - visible + 1;
  int y = top;
  for (int i = first; i < v->n; i++) {
    const int over = i == v->sel, bh = over ? hOver : hOut;
    if (y + bh > bottom)
      break;
    if (over) {
      Ui_Rect(c, x, y, bw, bh, kMenuOver);
      Ui_Rect(c, x, y, Ui_P(c, 8), bh, kOrange);
    }
    Ui_Text(c, kUiDin, size, x + Ui_P(c, over ? 18 : 8), y + (bh - Ui_LineH(kUiDin, size)) / 2, v->name[i],
            over ? kOrange : kMenuText);
    y += bh + gap;
  }
  not_ready(c, x, y + Ui_P(c, 16), bottom, v->nbad, v->badId, v->badWhy);
  footer(c, &v->foot);
}

/* 13.76: the Counter-Strike controller layout, as the Controls page of a console shooter: a DualShock 4 in the middle,
 * each control's action beside it with a leader line. Keep it in step with cstrike/cfg/autoexec.cfg. */
struct CtlLabel {
  int right;  /* 0: left column, 1: right column */
  int ex, ey; /* the control, in units of the 1080p layout relative to the pad centre */
  const char *name, *what;
};
static void controls(UiCanvas *c, int top) {
  const float u = (float)c->h / 1080.f;
#define U(v) ((int)((v) * u))
  const int cx = c->w / 2, cy = top + U(285);
  const int ts = Ui_P(c, 16), lh = Ui_LineH(kUiNoto, ts);
  const UiCol body = {255, 255, 255, 28}, dark = {0, 0, 0, 110}, line = {255, 255, 255, 70};
  const UiCol tri = {0x08, 0xbf, 0xb5, 255}, cir = {0xd6, 0x5c, 0x5c, 255}, crs = {0x82, 0x90, 0xba, 255},
              sqr = {0xd9, 0x8c, 0xb2, 255};
  /* the pad: shoulders, body, grips, touchpad, sticks, D-pad, face buttons */
  Ui_Rect(c, cx - U(250), cy - U(190), U(110), U(34), body); /* L2 */
  Ui_Rect(c, cx + U(140), cy - U(190), U(110), U(34), body); /* R2 */
  Ui_Rect(c, cx - U(250), cy - U(146), U(110), U(18), body); /* L1 */
  Ui_Rect(c, cx + U(140), cy - U(146), U(110), U(18), body); /* R1 */
  Ui_Rect(c, cx - U(270), cy - U(120), U(540), U(200), body);
  Ui_Rect(c, cx - U(270), cy + U(80), U(160), U(150), body);
  Ui_Rect(c, cx + U(110), cy + U(80), U(160), U(150), body);
  Ui_Rect(c, cx - U(90), cy - U(110), U(180), U(100), dark); /* touchpad */
  Ui_Rect(c, cx - 1, cy - U(110), 2, U(100), line);           /* 13.77: its halves */
  const int ss = Ui_P(c, 15);
  Ui_Text(c, kUiDin, ss, cx - U(45) - Ui_TextW(kUiDin, ss, "SCORE") / 2, cy - U(70), "SCORE", kText);
  Ui_Text(c, kUiDin, ss, cx + U(45) - Ui_TextW(kUiDin, ss, "BUY") / 2, cy - U(70), "BUY", kOrange);
  Ui_Rect(c, cx + U(105), cy - U(112), U(14), U(24), dark); /* Options */
  Ui_Rect(c, cx - U(120), cy + U(30), U(70), U(70), dark);  /* left stick */
  Ui_Rect(c, cx + U(50), cy + U(30), U(70), U(70), dark);   /* right stick */
  Ui_Rect(c, cx - U(200), cy - U(65), U(30), U(90), dark);  /* D-pad */
  Ui_Rect(c, cx - U(230), cy - U(35), U(90), U(30), dark);
  Ui_Rect(c, cx + U(170), cy - U(80), U(30), U(30), tri); /* face */
  Ui_Rect(c, cx + U(210), cy - U(40), U(30), U(30), cir);
  Ui_Rect(c, cx + U(170), cy, U(30), U(30), crs);
  Ui_Rect(c, cx + U(130), cy - U(40), U(30), U(30), sqr);

  static const CtlLabel kL[] = {
      {0, -195, -173, "{l2}", "Crouch + scope; knife: stab"},
      {0, -195, -137, "{l1}", "Jump"},
      {0, -185, -58, "{up}", "Primary weapon"},
      {0, -222, -20, "{left}", "Pistol"},
      {0, -185, 18, "{down}", "Grenades  (hold: drop)"},
      {0, -148, -20, "{right}", "C4  (hold: night vision)"},
      {0, -115, 40, "{l3}", "Swap weapon"},
      {0, -85, 85, "{lstick}", "Move; light tilt: walk"},
      {1, 195, -173, "{r2}", "Fire"},
      {1, 195, -137, "{r1}", "Grenades"},
      {1, 185, -65, "{triangle}", "Swap (hold: silencer)"},
      {1, 225, -25, "{circle}", "Crouch"},
      {1, 185, 15, "{cross}", "Jump (as {l1})"},
      {1, 145, -25, "{square}", "Reload  (hold: use)"},
      {1, 115, 40, "{r3}", "Knife (again: back)"},
      {1, 85, 85, "{rstick}", "Look"},
  };
  const int colL = c->w / 16, colR = c->w - c->w / 16, sp = Ui_P(c, 4);
  int rowL = 0, rowR = 0;
  for (const CtlLabel &l : kL) {
    int &row = l.right ? rowR : rowL;
    const int ly = cy - U(205) + row * U(52);
    row++;
    const int nameW = Ui_TextW(kUiNoto, ts, l.name), whatW = Ui_TextW(kUiNoto, ts, l.what);
    const int textW = nameW + sp + whatW;
    const int ex = cx + U(l.ex), ey = cy + U(l.ey);
    int lx0, lx1;
    if (!l.right) {
      Ui_Text(c, kUiNoto, ts, colL, ly, l.name, kWhite);
      Ui_Text(c, kUiNoto, ts, colL + nameW + sp, ly, l.what, alpha(kWhite, 210));
      lx0 = colL + textW + 2 * sp;
      lx1 = cx - U(300);
    } else {
      const int tx = colR - textW;
      Ui_Text(c, kUiNoto, ts, tx, ly, l.name, kWhite);
      Ui_Text(c, kUiNoto, ts, tx + nameW + sp, ly, l.what, alpha(kWhite, 210));
      lx0 = cx + U(300);
      lx1 = tx - 2 * sp;
    }
    /* leader: along the label's row to the pad's edge, then to the control */
    const int my = ly + lh / 2;
    if (lx1 > lx0)
      Ui_Rect(c, lx0, my, lx1 - lx0, 2, line);
    const int edge = l.right ? lx0 : lx1;
    const int x0 = edge < ex ? edge : ex, x1 = edge < ex ? ex : edge;
    const int y0 = my < ey ? my : ey, y1 = my < ey ? ey : my;
    Ui_Rect(c, x0, my, x1 - x0 + 2, 2, line);
    Ui_Rect(c, ex, y0, 2, y1 - y0 + 2, line);
    Ui_Rect(c, ex - 3, ey - 3, 8, 8, kOrange);
  }
  static const char kFoot1[] = "{touchpad} left: score   right: buy, + D-pad: preset, hold: rebuy";
  static const char kFoot2[] = "{options} pause.  Hold = 0.4 s; the short press then comes on release.";
  const int by = cy + U(245);
  Ui_Text(c, kUiNoto, ts, cx - Ui_TextW(kUiNoto, ts, kFoot1) / 2, by, kFoot1, kText);
  Ui_Text(c, kUiNoto, ts, cx - Ui_TextW(kUiNoto, ts, kFoot2) / 2, by + lh + sp, kFoot2, kText);
#undef U
}

/* GamepadUIOptionsPanel: tabs between the L1 and R1 glyphs, rows of sliders and wheels, white when focused */
void Ui_PaintOptions(UiCanvas *c, const UiOptView *v) {
  backdrop(c, v->backdrop, 1);
  title(c, v->title);
  notice(c, &v->notice);

  const int x0 = Ui_P(c, 64);
  const int tabsY = Ui_P(c, 96), tabH = Ui_P(c, 32), tabSize = Ui_P(c, 20);
  int tabW[8], total = 0;
  for (int k = 0; k < v->ntab; k++) {
    tabW[k] = Ui_TextW(kUiDin, tabSize, v->tabName[k]) + Ui_P(c, 20);
    if (tabW[k] < Ui_P(c, 108))
      tabW[k] = Ui_P(c, 108);
    total += tabW[k];
  }
  const int glyph = tabH * 9 / 10;
  const int room = c->w - 2 * x0 - 2 * (glyph + glyph / 4);
  if (total > room)
    for (int k = 0; k < v->ntab; k++)
      tabW[k] = tabW[k] * room / total;
  Ui_Icon(c, x0 - glyph - glyph / 4, tabsY + (tabH - glyph) / 2, glyph, "l1", 255);
  int tx = x0;
  for (int k = 0; k < v->ntab; k++) {
    const int on = k == v->tab;
    if (on)
      Ui_Rect(c, tx, tabsY, tabW[k], tabH, kWhite);
    const int tw = Ui_TextW(kUiDin, tabSize, v->tabName[k]);
    Ui_Text(c, kUiDin, tabSize, tx + (tabW[k] - tw) / 2, tabsY + (tabH - Ui_LineH(kUiDin, tabSize)) / 2 + Ui_P(c, 1),
            v->tabName[k], on ? kBlack : kText);
    tx += tabW[k];
  }
  Ui_Icon(c, tx + glyph / 4, tabsY + (tabH - glyph) / 2, glyph, "r1", 255);

  const int listTop = tabsY + tabH + Ui_P(c, 8);
  const int listBot = c->h - Ui_P(c, 48) - Ui_P(c, 32) - Ui_P(c, 8);
  if (v->controls) {
    controls(c, listTop);
    footer(c, &v->foot);
    return;
  }

  int rowW = Ui_P(c, 648);
  if (rowW > c->w - 2 * x0)
    rowW = c->w - 2 * x0;
  const int rowH = Ui_P(c, 28), pad = Ui_P(c, 10);
  const int size = Ui_P(c, 18), dsize = Ui_P(c, 16);
  const int lineH = Ui_LineH(kUiNoto, size), dLineH = Ui_LineH(kUiNoto, dsize);
  const int slW = Ui_P(c, 160), slH = Ui_P(c, 11);
  char help[4][160];
  const int nHelp = v->sel < v->nrow ? Ui_Wrap(kUiNoto, dsize, v->row[v->sel].help, rowW - 2 * pad, help, 4) : 0;
  const int selExtra = nHelp ? nHelp * dLineH + Ui_P(c, 6) : 0;

  /* scroll so the focused row and its description fit */
  int selTop = 0, content = 0;
  for (int i = 0; i < v->nrow; i++) {
    if (i == v->sel)
      selTop = content;
    content += rowH + (i == v->sel ? selExtra : 0);
  }
  const int area = listBot - listTop;
  int scroll = 0;
  if (selTop + rowH + selExtra > area)
    scroll = selTop + rowH + selExtra - area;
  if (content > area && v->sel + 1 < v->nrow && scroll + area < content) /* keep the next row in sight */
    scroll += rowH / 2;
  if (scroll > content - area)
    scroll = content - area;
  if (scroll < 0)
    scroll = 0;

  int y = listTop - scroll;
  for (int i = 0; i < v->nrow; i++) {
    const UiOptRow &r = v->row[i];
    const int on = i == v->sel, h = rowH + (on ? selExtra : 0);
    if (y >= listTop - 1 && y + h <= listBot + 1) {
      if (on)
        Ui_Rect(c, x0, y, rowW, h, kWhite);
      else
        Ui_Rect(c, x0, y, rowW, h, i % 2 ? UiCol{0, 0, 0, 20} : UiCol{255, 255, 255, 3});
      const UiCol tc = on ? kBlack : r.dim ? kTextDim : kText;
      const int ty = y + (rowH - lineH) / 2;
      Ui_Text(c, kUiNoto, size, x0 + pad, ty, r.label, tc);
      const int xr = x0 + rowW - pad;
      if (r.fill >= 0.f) {
        const int sy = y + (rowH - slH) / 2;
        Ui_Rect(c, xr - slW, sy, slW, slH, on ? UiCol{0, 0, 0, 140} : UiCol{255, 255, 255, 22});
        Ui_Rect(c, xr - slW, sy, (int)(slW * (r.fill > 1.f ? 1.f : r.fill) + 0.5f), slH, on ? kBlack : kWhite);
        Ui_Text(c, kUiNoto, size, xr - slW - pad - Ui_TextW(kUiNoto, size, r.value), ty, r.value, tc);
      } else if (on && !r.text) {
        char buf[112];
        snprintf(buf, sizeof(buf), "<  %s  >", r.value);
        Ui_Text(c, kUiNoto, size, xr - Ui_TextW(kUiNoto, size, buf), ty, buf, tc);
      } else {
        Ui_Text(c, kUiNoto, size, xr - Ui_TextW(kUiNoto, size, r.value), ty, r.value, tc);
      }
      if (on)
        for (int k = 0; k < nHelp; k++)
          Ui_Text(c, kUiNoto, dsize, x0 + pad, y + rowH - Ui_P(c, 3) + k * dLineH, help[k], kDesc);
    }
    y += h;
  }
  if (content > area) { /* the scrollbar */
    const int sbH = Ui_P(c, 60);
    const int sbY = listTop + (int)((long long)(area - sbH) * scroll / (content - area));
    Ui_Rect(c, x0 + Ui_P(c, 656), sbY, Ui_P(c, 7), sbH, UiCol{255, 255, 255, 200});
  }
  footer(c, &v->foot);
}

/* 14.13: a QR code (qrcodegen, MIT) at x, y, about `size` pixels wide with its white border. -> its side, 0 if
 * the text does not fit. */
static int qr(UiCanvas *c, int x, int y, int size, const char *s) {
  uint8_t code[qrcodegen_BUFFER_LEN_FOR_VERSION(6)];
  uint8_t tmp[qrcodegen_BUFFER_LEN_FOR_VERSION(6)];
  if (!qrcodegen_encodeText(s, tmp, code, qrcodegen_Ecc_MEDIUM, 1, 6, qrcodegen_Mask_AUTO, true))
    return 0;
  const int n = qrcodegen_getSize(code);
  const int m = size / (n + 8); /* module in pixels; 4 modules of border on each side */
  if (m < 1)
    return 0;
  const int side = m * (n + 8);
  Ui_Rect(c, x, y, side, side, kWhite);
  for (int r = 0; r < n; r++)
    for (int k = 0; k < n; k++)
      if (qrcodegen_getModule(code, k, r))
        Ui_Rect(c, x + (k + 4) * m, y + (r + 4) * m, m, m, kBlack);
  return side;
}

void Ui_PaintHelp(UiCanvas *c, const UiHelpView *v) {
  backdrop(c, v->backdrop, 0);
  title(c, v->title);
  const int x = Ui_P(c, 64), size = Ui_P(c, 16), lineH = Ui_LineH(kUiNoto, size);
  int y = Ui_P(c, 120);
  const int qrSize = c->h * 2 / 5; /* chiakiPs4: bigger than the HL2 port's quarter, read from a sofa */
  const int side = v->url ? qr(c, c->w - x - qrSize, y, qrSize, v->url) : 0; /* chiakiPs4: a screen without a code */
  if (side)
    Ui_Text(c, kUiNoto, Ui_P(c, 14), c->w - x - side, y + side + Ui_P(c, 4), v->qrCaption, kText);
  for (int i = 0; v->lines[i]; i++, y += lineH)
    Ui_Text(c, kUiNoto, size, x, y, v->lines[i], alpha(kWhite, 210));
  not_ready(c, x, y + lineH / 2, c->h - Ui_P(c, 48) - Ui_P(c, 32) - Ui_P(c, 8), v->nbad, v->badId, v->badWhy);
  footer(c, &v->foot);
}
