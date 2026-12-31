/* chiakiPs4's screens (src/menu.cpp over src/ui/) on the Mac with sample data: make -C tools/menu_preview
 * -> list.png, link.png, busy.png, add.png. The painter is the HL2 port's (SourceEngine ps4/tools/menu_preview). */
#include "menu.h"
#include "ui/orbis_menu_ui.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

extern "C" void logf_(const char *fmt, ...) { va_list ap; va_start(ap, fmt); vprintf(fmt, ap); va_end(ap); printf("\n"); }

static void put32(unsigned char *p, uint32_t v) {
  p[0] = (unsigned char)(v >> 24);
  p[1] = (unsigned char)(v >> 16);
  p[2] = (unsigned char)(v >> 8);
  p[3] = (unsigned char)v;
}

static void chunk(FILE *f, const char *type, const unsigned char *data, uint32_t n) {
  unsigned char hdr[8];
  put32(hdr, n);
  memcpy(hdr + 4, type, 4);
  fwrite(hdr, 1, 8, f);
  fwrite(data, 1, n, f);
  uLong crc = crc32(0, (const Bytef *)type, 4);
  if (n) /* crc32(crc, NULL, 0) is zlib's "initial value" query */
    crc = crc32(crc, data, n);
  unsigned char c[4];
  put32(c, (uint32_t)crc);
  fwrite(c, 1, 4, f);
}

static void png(const char *path, const UiCanvas *c) {
  const size_t raw = (size_t)c->h * (size_t)(c->w * 3 + 1);
  unsigned char *buf = (unsigned char *)malloc(raw);
  for (int y = 0; y < c->h; y++) {
    unsigned char *row = buf + (size_t)y * (size_t)(c->w * 3 + 1);
    row[0] = 0;
    for (int x = 0; x < c->w; x++) {
      const uint32_t v = c->px[(size_t)y * (size_t)c->w + x];
      row[1 + x * 3] = (unsigned char)v;
      row[2 + x * 3] = (unsigned char)(v >> 8);
      row[3 + x * 3] = (unsigned char)(v >> 16);
    }
  }
  uLongf zn = compressBound(raw);
  unsigned char *z = (unsigned char *)malloc(zn);
  compress2(z, &zn, buf, raw, 6);
  FILE *f = fopen(path, "wb");
  fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
  unsigned char ihdr[13];
  put32(ihdr, (uint32_t)c->w);
  put32(ihdr + 4, (uint32_t)c->h);
  ihdr[8] = 8, ihdr[9] = 2, ihdr[10] = ihdr[11] = ihdr[12] = 0;
  chunk(f, "IHDR", ihdr, 13);
  chunk(f, "IDAT", z, (uint32_t)zn);
  chunk(f, "IEND", NULL, 0);
  fclose(f);
  free(z);
  free(buf);
}

static void shot(const char *path, const MenuModel *m) {
  int w, h;
  bool dirty;
  const uint32_t *px = menu_paint(m, &w, &h, &dirty);
  UiCanvas c = {(uint32_t *)px, w, h};
  png(path, &c);
  printf("%s\n", path);
}

int main() {
  menu_init("../../assets/fonts");
  MenuModel m;
  memset(&m, 0, sizeof(m));
  m.screen = MENU_LIST;
  m.n = 2;
  m.sel = 0;
  snprintf(m.console[0].name, 64, "PS5-373");
  snprintf(m.console[0].line, 96, "PS5  /  On  /  Linked  /  192.168.1.60");
  snprintf(m.console[1].name, 64, "Living room PS5");
  snprintf(m.console[1].line, 96, "PS5  /  Rest mode  /  Not linked  /  192.168.1.61");
  m.nmissing = 1;
  snprintf(m.missing[0].name, 64, "PS5-OFFICE");
  snprintf(m.missing[0].line, 96, "linked, does not answer (10.0.0.8)");
  snprintf(m.cross, 32, "Wake up and connect");
  snprintf(m.psn, 32, "Set up internet play");
  snprintf(m.quality, 32, "1080p 60 fps");
  snprintf(m.notice_head, 64, "Disconnected from PS5-373");
  snprintf(m.notice_line, 128, "Remote has disconnected from Stream Connection");
  shot("list.png", &m);

  memset(&m, 0, sizeof(m));
  m.screen = MENU_LINK;
  snprintf(m.title, 64, "Link Living room PS5");
  snprintf(m.url, 64, "http://192.168.1.100:8899/");
  snprintf(m.lines[0], 160, "1. Scan the code with your phone (same Wi-Fi as this PS4).");
  snprintf(m.lines[1], 160, "2. On the page: sign in to PSN with the account that owns the PS5.");
  snprintf(m.lines[2], 160, "3. On the PS5: Settings > System > Remote Play > Link Device.");
  snprintf(m.lines[3], 160, "4. Type its PIN on the page and press Link.");
  shot("link.png", &m);

  memset(&m, 0, sizeof(m));
  m.screen = MENU_BUSY;
  snprintf(m.title, 64, "PS5-373");
  snprintf(m.lines[0], 160, "Waking up the console...");
  snprintf(m.lines[1], 160, "This takes up to a minute.");
  shot("busy.png", &m);

  memset(&m, 0, sizeof(m));
  m.screen = MENU_ADD;
  snprintf(m.title, 64, "192.168.0[0]1.060");
  snprintf(m.lines[0], 160, "Add a console: the IP address of the PS5 or PS4. It can be on another network.");
  snprintf(m.lines[1], 160, "{left}{right} choose a digit, {up}{down} change it.");
  snprintf(m.lines[2], 160, " ");
  snprintf(m.lines[3], 160, "This is not the address of a console.");
  snprintf(m.lines[4], 160, "Saved: 192.168.1.60, 10.0.0.8");
  shot("add.png", &m);
  return 0;
}
