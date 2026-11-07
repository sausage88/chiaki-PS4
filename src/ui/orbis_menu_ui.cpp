// chiakiPs4: copied from SourceEngine ps4/source (the HL2 port's menu); changes are marked "chiakiPs4".
#include "orbis_menu_ui.h"

#include "orbis_font8x8.h"
#include "orbis_glyphs_ds4.h"

#include <ft2build.h>
#include FT_FREETYPE_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static FT_Library s_ft;
static FT_Face s_face[2];
static int s_faceSize[2];
static int s_ok;

int Ui_Init(const char *fontDir) {
  if (s_ok)
    return 1;
  static const char *const kFile[2] = {"din1451alt.ttf", "notosans-regular.ttf"};
  if (!s_ft && FT_Init_FreeType(&s_ft))
    return 0;
  for (int i = 0; i < 2; i++) {
    if (s_face[i])
      continue;
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", fontDir, kFile[i]);
    if (FT_New_Face(s_ft, path, 0, &s_face[i])) {
      s_face[i] = NULL;
      return 0;
    }
  }
  s_ok = 1;
  return 1;
}

static inline void blend(uint32_t *d, UiCol c, unsigned a) {
  if (!a)
    return;
  if (a >= 255) {
    *d = c.r | ((uint32_t)c.g << 8) | ((uint32_t)c.b << 16) | 0xff000000u;
    return;
  }
  const uint32_t v = *d;
  const unsigned ia = 255 - a;
  const unsigned r = (c.r * a + (v & 0xff) * ia) / 255;
  const unsigned g = (c.g * a + ((v >> 8) & 0xff) * ia) / 255;
  const unsigned b = (c.b * a + ((v >> 16) & 0xff) * ia) / 255;
  *d = r | (g << 8) | (b << 16) | 0xff000000u;
}

static int clip(const UiCanvas *c, int *x, int *y, int *w, int *h) {
  if (*x < 0) {
    *w += *x;
    *x = 0;
  }
  if (*y < 0) {
    *h += *y;
    *y = 0;
  }
  if (*x + *w > c->w)
    *w = c->w - *x;
  if (*y + *h > c->h)
    *h = c->h - *y;
  return *w > 0 && *h > 0;
}

void Ui_Fill(UiCanvas *c, UiCol col) {
  const uint32_t v = col.r | ((uint32_t)col.g << 8) | ((uint32_t)col.b << 16) | 0xff000000u;
  const size_t n = (size_t)c->w * (size_t)c->h;
  for (size_t i = 0; i < n; i++)
    c->px[i] = v;
}

void Ui_Rect(UiCanvas *c, int x, int y, int w, int h, UiCol col) {
  if (!col.a || !clip(c, &x, &y, &w, &h))
    return;
  for (int row = 0; row < h; row++) {
    uint32_t *d = c->px + (size_t)(y + row) * (size_t)c->w + x;
    for (int i = 0; i < w; i++)
      blend(d + i, col, col.a);
  }
}

void Ui_FadeV(UiCanvas *c, int x, int y, int w, int h, UiCol col, int a0, int a1) {
  const int y0 = y, h0 = h;
  if (h0 <= 0 || !clip(c, &x, &y, &w, &h))
    return;
  for (int row = 0; row < h; row++) {
    const unsigned a = (unsigned)(a0 + (a1 - a0) * (y + row - y0) / h0);
    uint32_t *d = c->px + (size_t)(y + row) * (size_t)c->w + x;
    for (int i = 0; i < w; i++)
      blend(d + i, col, a);
  }
}

void Ui_FadeH(UiCanvas *c, int x, int y, int w, int h, UiCol col, int a0, int a1) {
  const int x0 = x, w0 = w;
  if (w0 <= 0 || !clip(c, &x, &y, &w, &h))
    return;
  for (int row = 0; row < h; row++) {
    uint32_t *d = c->px + (size_t)(y + row) * (size_t)c->w + x;
    for (int i = 0; i < w; i++)
      blend(d + i, col, (unsigned)(a0 + (a1 - a0) * (x + i - x0) / w0));
  }
}

int Ui_Shrink(const UiCanvas *src, UiCanvas *small) {
  enum { kF = 8 };
  const int w = src->w / kF, h = src->h / kF;
  if (w < 3 || h < 3)
    return 0;
  if (!small->px || small->w != w || small->h != h) {
    free(small->px);
    small->px = (uint32_t *)malloc((size_t)w * (size_t)h * 4);
    small->w = w;
    small->h = h;
    if (!small->px)
      return 0;
  }
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) {
      unsigned r = 0, g = 0, b = 0;
      for (int dy = 0; dy < kF; dy++) {
        const uint32_t *s = src->px + (size_t)(y * kF + dy) * (size_t)src->w + x * kF;
        for (int dx = 0; dx < kF; dx++) {
          r += s[dx] & 0xff;
          g += (s[dx] >> 8) & 0xff;
          b += (s[dx] >> 16) & 0xff;
        }
      }
      small->px[(size_t)y * (size_t)w + x] = (r / 64) | ((g / 64) << 8) | ((b / 64) << 16) | 0xff000000u;
    }
  /* three box passes each way, radius 2: close to a gaussian a few dozen full-size pixels wide */
  uint32_t *tmp = (uint32_t *)malloc((size_t)(w > h ? w : h) * 4);
  if (!tmp)
    return 1;
  for (int pass = 0; pass < 3; pass++)
    for (int axis = 0; axis < 2; axis++) {
      const int n = axis ? h : w, lines = axis ? w : h;
      const size_t step = axis ? (size_t)w : 1, stride = axis ? 1 : (size_t)w;
      for (int l = 0; l < lines; l++) {
        uint32_t *p = small->px + (size_t)l * stride;
        for (int i = 0; i < n; i++) {
          unsigned r = 0, g = 0, b = 0;
          for (int k = -2; k <= 2; k++) {
            const int j = i + k < 0 ? 0 : i + k >= n ? n - 1 : i + k;
            const uint32_t v = p[(size_t)j * step];
            r += v & 0xff;
            g += (v >> 8) & 0xff;
            b += (v >> 16) & 0xff;
          }
          tmp[i] = (r / 5) | ((g / 5) << 8) | ((b / 5) << 16) | 0xff000000u;
        }
        for (int i = 0; i < n; i++)
          p[(size_t)i * step] = tmp[i];
      }
    }
  free(tmp);
  return 1;
}

void Ui_Stretch(UiCanvas *c, const UiCanvas *s) {
  for (int y = 0; y < c->h; y++) {
    const int fy = (int)(((long long)y * 2 + 1) * s->h * 128 / (2 * c->h)) - 64; /* 1/128ths, at pixel centres */
    const int y0 = fy < 0 ? 0 : fy >> 7, y1 = y0 + 1 < s->h ? y0 + 1 : s->h - 1;
    const unsigned wy = fy < 0 ? 0 : (unsigned)(fy & 127);
    const uint32_t *r0 = s->px + (size_t)y0 * (size_t)s->w, *r1 = s->px + (size_t)y1 * (size_t)s->w;
    uint32_t *d = c->px + (size_t)y * (size_t)c->w;
    for (int x = 0; x < c->w; x++) {
      const int fx = (int)(((long long)x * 2 + 1) * s->w * 128 / (2 * c->w)) - 64;
      const int x0 = fx < 0 ? 0 : fx >> 7, x1 = x0 + 1 < s->w ? x0 + 1 : s->w - 1;
      const unsigned wx = fx < 0 ? 0 : (unsigned)(fx & 127);
      uint32_t out = 0xff000000u;
      for (int sh = 0; sh < 24; sh += 8) {
        const unsigned a = (r0[x0] >> sh) & 0xff, b = (r0[x1] >> sh) & 0xff;
        const unsigned cc = (r1[x0] >> sh) & 0xff, dd = (r1[x1] >> sh) & 0xff;
        const unsigned top = a * (128 - wx) + b * wx, bot = cc * (128 - wx) + dd * wx;
        out |= ((top * (128 - wy) + bot * wy) >> 14) << sh;
      }
      d[x] = out;
    }
  }
}

/* glyphs, rendered once per font, size and code point */
struct Glyph {
  uint32_t key;
  short w, h, left, top, adv;
  unsigned char *bm;
};
enum { kCache = 4096 };
static Glyph s_cache[kCache];

/* never 0, the empty slot */
static uint32_t gkey(UiFont f, int size, uint32_t cp) {
  return ((uint32_t)f << 31) | ((uint32_t)(size & 0x3ff) << 21) | ((cp + 1) & 0x1fffff);
}

/* a vgui font's "tall" is its line, ascender to descender (on GamepadUI's own screens the DIN capitals of a 44 tall
 * title are about half of it), not the em */
static void set_size(UiFont f, int size) {
  if (s_faceSize[f] != size) {
    FT_Size_RequestRec req = {FT_SIZE_REQUEST_TYPE_REAL_DIM, 0, (FT_Long)size << 6, 0, 0};
    FT_Request_Size(s_face[f], &req);
    s_faceSize[f] = size;
  }
}

static const Glyph *glyph(UiFont f, int size, uint32_t cp) {
  const uint32_t key = gkey(f, size, cp);
  uint32_t i = (key * 2654435761u) % kCache;
  for (int probe = 0; probe < 64; probe++, i = (i + 1) % kCache) {
    if (s_cache[i].key == key)
      return &s_cache[i];
    if (!s_cache[i].key)
      break;
  }
  if (s_cache[i].key) /* full around here: reuse the slot */
    free(s_cache[i].bm);
  Glyph &g = s_cache[i];
  memset(&g, 0, sizeof(g));
  set_size(f, size);
  if (FT_Load_Char(s_face[f], cp, FT_LOAD_RENDER)) {
    g.key = key;
    return &g;
  }
  const FT_GlyphSlot s = s_face[f]->glyph;
  g.key = key;
  g.w = (short)s->bitmap.width;
  g.h = (short)s->bitmap.rows;
  g.left = (short)s->bitmap_left;
  g.top = (short)s->bitmap_top;
  g.adv = (short)((s->advance.x + 32) >> 6);
  if (g.w > 0 && g.h > 0) {
    g.bm = (unsigned char *)malloc((size_t)g.w * (size_t)g.h);
    if (g.bm)
      for (int r = 0; r < g.h; r++)
        memcpy(g.bm + (size_t)r * (size_t)g.w, s->bitmap.buffer + (ptrdiff_t)r * s->bitmap.pitch, (size_t)g.w);
  }
  return &g;
}

static void metrics(UiFont f, int size, int *asc, int *lineH) {
  if (!s_ok) {
    const int sc = size / 8 > 1 ? size / 8 : 1;
    *asc = 8 * sc;
    *lineH = 8 * sc;
    return;
  }
  set_size(f, size);
  const FT_Size_Metrics &m = s_face[f]->size->metrics;
  *asc = (int)((m.ascender + 32) >> 6);
  *lineH = (int)((m.ascender - m.descender + 32) >> 6);
}

int Ui_LineH(UiFont f, int size) {
  int asc, lh;
  metrics(f, size, &asc, &lh);
  return lh;
}

static uint32_t utf8(const char **s) {
  const unsigned char *p = (const unsigned char *)*s;
  uint32_t cp = *p++;
  int extra = cp >= 0xf0 ? 3 : cp >= 0xe0 ? 2 : cp >= 0xc0 ? 1 : 0;
  if (extra)
    cp &= 0x3f >> extra;
  for (; extra && (*p & 0xc0) == 0x80; extra--)
    cp = (cp << 6) | (*p++ & 0x3f);
  *s = (const char *)p;
  return cp;
}

static int icon_id(const char *s, int *len) {
  if (*s != '{')
    return -1;
  const char *e = strchr(s, '}');
  if (!e)
    return -1;
  for (int i = 0; i < (int)(sizeof(kDs4Icon) / sizeof(kDs4Icon[0])); i++)
    if (strlen(kDs4Icon[i].name) == (size_t)(e - s - 1) && !memcmp(kDs4Icon[i].name, s + 1, (size_t)(e - s - 1))) {
      *len = (int)(e - s + 1);
      return i;
    }
  return -1;
}

static void icon(UiCanvas *c, int x, int y, int size, int id, unsigned alpha, const UiCol *tint = NULL) {
  const unsigned rgb = kDs4Icon[id].rgb;
  const UiCol col = tint ? *tint : UiCol{(unsigned char)(rgb >> 16), (unsigned char)(rgb >> 8), (unsigned char)rgb, 255};
  const unsigned char *m = kDs4IconA[id];
  for (int dy = 0; dy < size; dy++) {
    const int py = y + dy;
    if (py < 0 || py >= c->h)
      continue;
    const int sy0 = dy * DS4_ICON_N / size, sy1 = (dy + 1) * DS4_ICON_N / size;
    for (int dx = 0; dx < size; dx++) {
      const int pxx = x + dx;
      if (pxx < 0 || pxx >= c->w)
        continue;
      const int sx0 = dx * DS4_ICON_N / size, sx1 = (dx + 1) * DS4_ICON_N / size;
      unsigned sum = 0, n = 0;
      for (int sy = sy0; sy < (sy1 > sy0 ? sy1 : sy0 + 1); sy++)
        for (int sx = sx0; sx < (sx1 > sx0 ? sx1 : sx0 + 1); sx++, n++)
          sum += m[sy * DS4_ICON_N + sx];
      blend(c->px + (size_t)py * (size_t)c->w + pxx, col, sum / n * alpha / 255);
    }
  }
}

void Ui_Icon(UiCanvas *c, int x, int y, int size, const char *name, unsigned alpha) {
  char tok[32];
  int len;
  snprintf(tok, sizeof(tok), "{%s}", name);
  const int id = icon_id(tok, &len);
  if (id >= 0)
    icon(c, x, y, size, id, alpha);
}

/* an icon in text: the line box high, with a little air on both sides */
static int icon_size(int lineH) { return lineH * 9 / 10; }
static int icon_adv(int lineH) { return icon_size(lineH) + lineH / 8; }

static void bitmap8(UiCanvas *c, int x, int y, int sc, uint32_t cp, UiCol col) {
  const unsigned char *g = font8x8_basic[cp < 128 ? cp : '?'];
  for (int row = 0; row < 8; row++)
    for (int bit = 0; bit < 8; bit++)
      if (g[row] & (1u << bit))
        Ui_Rect(c, x + bit * sc, y + row * sc, sc, sc, col);
}

static int run(UiCanvas *c, UiFont f, int size, int x, int y, const char *s, UiCol col, int n) {
  int asc, lh;
  metrics(f, size, &asc, &lh);
  const int sc = size / 8 > 1 ? size / 8 : 1;
  const int x0 = x;
  const char *end = s + n;
  while (s < end && *s) {
    int len, id = icon_id(s, &len);
    if (id >= 0) {
      /* the icons' own colours are light: on dark text (a focused white row) they take the text's colour;
       * on light text they stay opaque unless the text is greyed out */
      const int dark = col.r + col.g + col.b < 200;
      if (c)
        icon(c, x + lh / 16, y + (lh - icon_size(lh)) / 2, icon_size(lh), id, dark || col.a < 128 ? col.a : 255,
             dark ? &col : NULL);
      x += icon_adv(lh);
      s += len;
      continue;
    }
    const uint32_t cp = utf8(&s);
    if (!s_ok) {
      if (c)
        bitmap8(c, x, y, sc, cp, col);
      x += 8 * sc;
      continue;
    }
    const Glyph *g = glyph(f, size, cp);
    if (c && g->bm) {
      const int gx = x + g->left, gy = y + asc - g->top;
      for (int r = 0; r < g->h; r++) {
        const int py = gy + r;
        if (py < 0 || py >= c->h)
          continue;
        uint32_t *d = c->px + (size_t)py * (size_t)c->w;
        const unsigned char *src = g->bm + (size_t)r * (size_t)g->w;
        for (int k = 0; k < g->w; k++) {
          const int pxx = gx + k;
          if (pxx >= 0 && pxx < c->w && src[k])
            blend(d + pxx, col, src[k] * col.a / 255);
        }
      }
    }
    x += g->adv;
  }
  return x - x0;
}

int Ui_TextW(UiFont f, int size, const char *s) { return s ? run(NULL, f, size, 0, 0, s, UiCol{0, 0, 0, 0}, 1 << 30) : 0; }

int Ui_Text(UiCanvas *c, UiFont f, int size, int x, int y, const char *s, UiCol col) {
  return s ? run(c, f, size, x, y, s, col, 1 << 30) : 0;
}

int Ui_Wrap(UiFont f, int size, const char *s, int maxW, char (*out)[160], int maxLines) {
  int n = 0;
  while (s && *s && n < maxLines) {
    const int len = (int)strlen(s);
    int cut = len;
    if (run(NULL, f, size, 0, 0, s, UiCol{0, 0, 0, 0}, len) > maxW) {
      cut = 0;
      for (int i = 1; i < len; i++)
        if (s[i] == ' ' && run(NULL, f, size, 0, 0, s, UiCol{0, 0, 0, 0}, i) <= maxW)
          cut = i;
      if (!cut)
        cut = len;
    }
    if (cut > 159)
      cut = 159;
    memcpy(out[n], s, (size_t)cut);
    out[n][cut] = 0;
    n++;
    s += cut;
    while (*s == ' ')
      s++;
  }
  return n;
}
