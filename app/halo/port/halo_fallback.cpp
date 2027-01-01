// See halo_fallback.h. UI thread only.
#include "halo_fallback.h"

#include <Halo.h>

#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#include "third_party/stb_truetype/stb_truetype.h"
#pragma GCC diagnostic pop

extern const unsigned char halo_inter_regular[], halo_inter_bold[];   // halo_fallback_inter.cpp

namespace {
constexpr int kSide = 32;      // largest letter in pixels; fonts above kMaxSize have only digits and capitals anyway
constexpr int kMaxSize = 28;
constexpr int kSlots = 768;    // about 7 full screens of text, 450 KB at most and only when used

struct Face { const char *file; float stem; bool tried, ok; stbtt_fontinfo info; };  // stem: stroke width / size; 0: our own font
enum { INTER, INTER_BOLD, CHINESE, KOREAN, THAI, SIGNS, FACES };
Face g_face[FACES] = {{"regular", 0, false, false, {}},         // Latin, Greek, Cyrillic, Vietnamese: built in
                      {"bold", 0, false, false, {}},
                      {"default.otf", 0.070f, false, false, {}},  // Chinese, Japanese
                      {"Korean.ttf", 0.115f, false, false, {}},
                      {"Thai.ttf", 0.080f, false, false, {}},
                      {"msyh.ttf", 0.075f, false, false, {}}};    // has most signs; its letters are spaced far apart

struct Slot {
  const HaloFont *font; uint32_t code, used;
  HaloMask mask;
  uint8_t bits[kSide / 2 * kSide], ext[kSide * 2];
};
Slot *g_slot[kSlots];
int16_t g_next[kSlots], g_head[256];   // hash chains
int g_used;
uint32_t g_clock;
unsigned g_drawn;

bool open_face(Face &f) {
  if (f.tried) return f.ok;
  f.tried = true;
  if (!f.stem) {
    const unsigned char *d = &f == &g_face[INTER] ? halo_inter_regular : halo_inter_bold;
    return f.ok = stbtt_InitFont(&f.info, d, 0);
  }
  const char *dir = getenv("HIBY_FONT_DIR");
  char path[300];
  snprintf(path, sizeof path, "%s/%s", dir && *dir ? dir : "/usr/resource/fonts", f.file);
  const int fd = open(path, O_RDONLY | O_CLOEXEC);
  struct stat st;
  if (fd < 0) return false;
  void *m = fstat(fd, &st) == 0 && st.st_size > 1000 ? mmap(nullptr, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, fd, 0) : MAP_FAILED;
  close(fd);
  if (m == MAP_FAILED) return false;
  const unsigned char *d = (const unsigned char *)m;      // stays mapped: the kernel drops and rereads its pages as it likes
  const int off = stbtt_GetFontOffsetForIndex(d, 0);
  f.ok = off >= 0 && stbtt_InitFont(&f.info, d, off);
  return f.ok;
}

// Stroke width of a baked font, from its letter l: bold fonts get bolder fallback letters
float stem_of(const HaloFont &f) {
  static const HaloFont *last; static float stem;
  if (last == &f) return stem;
  last = &f, stem = 0.09f * f.size;
  for (int i = 0; i < f.count && f.codes[i] <= 'l'; i++) {
    const HaloMask &m = f.glyphs[i];
    if (f.codes[i] != 'l' || m.h < 4) continue;
    int sum = 0;
    for (int x = 0; x < m.w; x++) { const uint8_t b = m.bits[m.h / 2 * ((m.w + 1) / 2) + x / 2]; sum += x & 1 ? b & 15 : b >> 4; }
    stem = sum / 15.0f;
  }
  return stem;
}

Face *face_for(const HaloFont &f, uint32_t c, int &glyph) {
  const int inter = stem_of(f) > 0.115f * f.size ? INTER_BOLD : INTER;
  const bool korean = (c >= 0xAC00 && c < 0xD7B0) || (c >= 0x1100 && c < 0x1200) || (c >= 0x3130 && c < 0x3190);
  const int first = c >= 0xE00 && c < 0xE80 ? THAI : korean ? KOREAN : c >= 0x2E80 ? CHINESE : inter;
  const int order[] = {first, inter, SIGNS, CHINESE, KOREAN};
  for (int i : order)
    if (open_face(g_face[i]) && (glyph = stbtt_FindGlyphIndex(&g_face[i].info, (int)c)) != 0) return &g_face[i];
  return nullptr;
}

void pack(Slot &s, const uint8_t *px, int w, int h) {
  const int stride = (w + 1) / 2;
  s.mask.w = (int16_t)w, s.mask.h = (int16_t)h, s.mask.bits = s.bits, s.mask.ext = s.ext;
  memset(s.bits, 0, (size_t)(stride * h));
  for (int y = 0; y < h; y++) {
    int a = -1, b = 0;
    for (int x = 0; x < w; x++) {
      const int v = (px[y * w + x] * 15 + 127) / 255;
      if (!v) continue;
      if (a < 0) a = x;
      b = x;
      s.bits[y * stride + x / 2] |= (uint8_t)(x & 1 ? v : v << 4);
    }
    s.ext[2 * y] = (uint8_t)(a < 0 ? 1 : a), s.ext[2 * y + 1] = (uint8_t)b;
  }
}

void box(Slot &s, const HaloFont &f) {   // a letter no font has
  const int h = min(kSide, max(6, f.size * 7 / 10)), w = max(5, h * 2 / 3);
  uint8_t px[kSide * kSide];
  for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) px[y * w + x] = !x || !y || x == w - 1 || y == h - 1 ? 150 : 0;
  pack(s, px, w, h);
  s.mask.ox = 1, s.mask.oy = (int16_t)(f.ascent - h), s.mask.adv = (int16_t)(w + 2);
}

void draw(Slot &s, const HaloFont &f) {
  int g = 0;
  Face *face = face_for(f, s.code, g);
  if (!face) { box(s, f); return; }
  float k = stbtt_ScaleForMappingEmToPixels(&face->info, f.size);
  int x0, y0, x1, y1, adv, lsb;
  stbtt_GetGlyphBitmapBox(&face->info, g, k, k, &x0, &y0, &x1, &y1);
  const int big = max(x1 - x0 + 2, y1 - y0);
  if (big > kSide) k *= (float)(kSide - 2) / big, stbtt_GetGlyphBitmapBox(&face->info, g, k, k, &x0, &y0, &x1, &y1);
  stbtt_GetGlyphHMetrics(&face->info, g, &adv, &lsb);
  const int w = min(kSide, max(1, x1 - x0) + 2), h = min(kSide, max(1, y1 - y0));
  uint8_t px[kSide * kSide];
  memset(px, 0, sizeof px);
  if (x1 > x0 && y1 > y0) stbtt_MakeGlyphBitmap(&face->info, px, w - 2, h, w, k, k, g);
  const float more = !face->stem ? 0 : fminf(1.5f, stem_of(f) - face->stem * f.size);   // widen the strokes to the weight of this font
  const int e1 = (int)(256 * fminf(1, fmaxf(0, more))), e2 = (int)(256 * fmaxf(0, more - 1));
  if (e1 > 20)
    for (int y = 0; y < h; y++)
      for (int x = w - 1; x > 0; x--) {
        const int v = px[y * w + x] + (px[y * w + x - 1] * e1 >> 8) + (x > 1 ? px[y * w + x - 2] * e2 >> 8 : 0);
        px[y * w + x] = (uint8_t)min(255, v);
      }
  pack(s, px, w, h);
  s.mask.ox = (int16_t)x0, s.mask.oy = (int16_t)(f.ascent + y0), s.mask.adv = (int16_t)(adv * k + 0.5f);
  g_drawn++;
}

bool ignored(uint32_t c) {   // controls, joiners, marks that need shaping, emoji variants: as before, nothing
  return c < 0x20 || (c >= 0x7F && c < 0xA0) || c == 0xAD || (c >= 0x300 && c < 0x370) || (c >= 0x200B && c < 0x2010) ||
         (c >= 0x2028 && c < 0x202F) || (c >= 0x2060 && c < 0x2070) || (c >= 0xFE00 && c < 0xFE10) || c == 0xFEFF;
}

const HaloMask *fallback(const HaloFont &f, uint32_t code) {
  if (ignored(code) || f.size > kMaxSize || f.size < 6) return nullptr;
  const int h = (int)((code * 31 + (uint32_t)((uintptr_t)&f >> 3)) & 255);
  for (int i = g_head[h]; i >= 0; i = g_next[i])
    if (g_slot[i]->code == code && g_slot[i]->font == &f) { g_slot[i]->used = ++g_clock; return &g_slot[i]->mask; }
  int i = g_used;
  if (i < kSlots && (g_slot[i] = (Slot *)malloc(sizeof(Slot)))) g_used++;
  else {                     // full: reuse the one not used for longest. One text call holds at most 64, far fewer than the cache
    if (g_used < 128) return nullptr;
    i = 0;
    for (int j = 1; j < g_used; j++) if (g_clock - g_slot[j]->used > g_clock - g_slot[i]->used) i = j;
    const int o = (int)((g_slot[i]->code * 31 + (uint32_t)((uintptr_t)g_slot[i]->font >> 3)) & 255);
    int16_t *p = &g_head[o];
    while (*p != i) p = &g_next[*p];
    *p = g_next[i];
  }
  Slot &s = *g_slot[i];
  s.font = &f, s.code = code, s.used = ++g_clock;
  draw(s, f);
  g_next[i] = g_head[h], g_head[h] = (int16_t)i;
  return &s.mask;
}
}  // namespace

void halo_fallback_init(void) {
  if (halo_glyph_fallback) return;
  for (int16_t &h : g_head) h = -1;
  halo_glyph_fallback = fallback;
}
unsigned halo_fallback_drawn(void) { return g_drawn; }
