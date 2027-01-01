// verify_ui2_art.cpp - host-side structural/pixel check for the generated UI2 art.
// Lives under app/halo/port/tools/ so app/halo/port/build.sh never links it.
//
// Checks:
//   - struct sizes/layout, sprite/span/data counters, total art bytes < 2 MB
//   - span bounds, ordering, non-overlap, payload alignment/ranges per kind
//   - independent decode of every sprite -> FNV-1a matches Ui2Sprite.hash
//   - mono sprites have RGB 0, no clear pixels covered, opaque/alpha semantics
//
// Build/run:
//   c++ -std=gnu++17 -O2 -Wall -Wextra -Werror -I app/halo/port/ui \
//       app/halo/port/tools/verify_ui2_art.cpp app/halo/port/ui/ui2_art.cpp \
//       -o /tmp/verify_ui2_art && /tmp/verify_ui2_art
#include "ui2_art.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

static int g_fails = 0;
#define CHECK(cond, ...) do { \
  if (!(cond)) { \
    g_fails++; \
    std::printf("FAIL: "); std::printf(__VA_ARGS__); std::printf("\n"); \
  } \
} while (0)

static uint32_t fnv1a(const uint8_t *p, size_t n) {
  uint32_t h = 0x811C9DC5u;
  for (size_t i = 0; i < n; i++) {
    h ^= p[i];
    h = h * 0x01000193u;
  }
  return h;
}

static void expand565(uint16_t c, uint8_t &r, uint8_t &g, uint8_t &b) {
  uint8_t r5 = (uint8_t)((c >> 11) & 31),
          g6 = (uint8_t)((c >> 5) & 63),
          b5 = (uint8_t)(c & 31);
  r = (uint8_t)((r5 << 3) | (r5 >> 2));
  g = (uint8_t)((g6 << 2) | (g6 >> 4));
  b = (uint8_t)((b5 << 3) | (b5 >> 2));
}

int main() {
  CHECK(sizeof(Ui2Sprite) == 28, "sizeof(Ui2Sprite)=%zu want 28", sizeof(Ui2Sprite));
  CHECK(sizeof(Ui2Span) == 12, "sizeof(Ui2Span)=%zu want 12", sizeof(Ui2Span));

  const uint32_t nspr = ui2_art_sprite_count;
  const uint32_t nspan = ui2_art_span_count;
  const uint32_t dsize = ui2_art_data_size;
  CHECK(nspr == UI2_SPR_COUNT, "sprite count %u != %d", nspr, (int)UI2_SPR_COUNT);
  const uint32_t computed =
      (uint32_t)(sizeof(ui2_art_sprites) + sizeof(ui2_art_spans) + sizeof(ui2_art_data));
  CHECK(ui2_art_budget == UI2_ART_BUDGET, "budget const");
  CHECK(ui2_art_total_bytes == computed, "total_bytes %u != computed %u", ui2_art_total_bytes, computed);
  CHECK(computed == nspr * 28u + nspan * 12u + dsize, "size breakdown %u vs %u+%u+%u",
        computed, nspr * 28u, nspan * 12u, dsize);
  CHECK(computed < UI2_ART_BUDGET, "total art %u bytes is NOT under budget %u", computed, UI2_ART_BUDGET);
  CHECK(sizeof(ui2_art_data) == dsize, "data size");
  CHECK(sizeof(ui2_art_spans) / sizeof(ui2_art_spans[0]) == nspan, "span count");

  uint64_t total_pixels = 0;
  uint32_t total_opaque = 0, total_alpha = 0, total_solid = 0, total_word = 0;
  for (uint32_t si = 0; si < nspr; si++) {
    const Ui2Sprite &s = ui2_art_sprites[si];
    CHECK(s.w > 0 && s.h > 0 && s.w <= 4096 && s.h <= 4096, "sprite %u size", si);
    CHECK(s.reserved == 0, "sprite %u reserved", si);
    CHECK((s.flags & ~1u) == 0, "sprite %u flags 0x%x", si, s.flags);
    CHECK(s.span_off + s.span_count <= nspan, "sprite %u span range", si);
    CHECK(s.data_off <= dsize && s.data_off + s.data_len <= dsize, "sprite %u data range", si);
    const bool mono = (s.flags & UI2_SPRITE_MONO) != 0;
    std::vector<uint8_t> px((size_t)s.w * s.h * 4, 0);
    std::vector<int> row_end(s.h, 0);  // exclusive end of covered pixels per row
    bool row_after = false;
    int last_y = -1, last_x = -1;
    for (uint32_t k = 0; k < s.span_count; k++) {
      const Ui2Span &sp = ui2_art_spans[s.span_off + k];
      CHECK(sp.y < s.h, "sprite %u span %u y", si, k);
      CHECK(sp.len >= 1 && (uint32_t)sp.x + sp.len <= s.w, "sprite %u span %u x/len", si, k);
      CHECK(sp.y > last_y || (sp.y == last_y && sp.x >= last_x), "sprite %u span %u order", si, k);
      if (sp.y != last_y) {
        last_y = sp.y;
      }
      last_x = sp.x;
      // Non-overlap: within a row spans must be separated (but may have clear gaps).
      if (sp.y == last_y) {
        // tracked below via row_end
      }
      if (sp.x < row_end[sp.y]) {
        CHECK(false, "sprite %u span %u overlaps previous at y=%u x=%u", si, k, sp.y, sp.x);
      }
      row_end[sp.y] = sp.x + sp.len;
      (void)row_after;
      CHECK(sp.kind >= UI2_SPAN_OPAQUE_SOLID && sp.kind <= UI2_SPAN_ALPHA_CONST,
            "sprite %u span %u kind %u", si, k, sp.kind);
      CHECK((sp.data & 3u) == 0 || sp.kind == UI2_SPAN_OPAQUE_SOLID || (mono && sp.kind == UI2_SPAN_ALPHA_CONST),
            "sprite %u span %u data alignment", si, k);
      if (sp.kind == UI2_SPAN_OPAQUE_SOLID) {
        CHECK(sp.aux == 0, "solid aux");
        total_solid++;
      } else if (sp.kind == UI2_SPAN_OPAQUE_RAW || sp.kind == UI2_SPAN_OPAQUE_WORD) {
        CHECK(!mono, "mono sprite %u has opaque raw", si);
        CHECK(sp.data >= s.data_off && sp.data + 2u * sp.len <= s.data_off + s.data_len,
              "sprite %u span %u opaque data range", si, k);
        if (sp.kind == UI2_SPAN_OPAQUE_WORD) {
          CHECK((sp.x & 1) == 0 && (sp.len & 1) == 0 && (sp.data & 3u) == 0,
                "sprite %u span %u word hint x=%u len=%u data=%u", si, k, sp.x, sp.len, sp.data);
          total_word++;
        }
      } else if (sp.kind == UI2_SPAN_ALPHA_RAW) {
        if (mono) {
          CHECK(sp.data >= s.data_off && sp.data + sp.len <= s.data_off + s.data_len,
                "sprite %u span %u mono alpha range", si, k);
        } else {
          uint32_t aoff = sp.data + ((2u * sp.len + 3u) & ~3u);
          CHECK(sp.data >= s.data_off && aoff + sp.len <= s.data_off + s.data_len,
                "sprite %u span %u alpha range", si, k);
        }
      } else if (sp.kind == UI2_SPAN_ALPHA_CONST) {
        CHECK(sp.aux >= 1 && sp.aux <= 254, "alpha const aux %u", sp.aux);
        if (!mono) {
          CHECK(sp.data >= s.data_off && sp.data + 2u * sp.len <= s.data_off + s.data_len,
                "sprite %u span %u alpha const range", si, k);
        } else {
          CHECK(sp.data == 0, "mono alpha const data");
        }
      }
      // Decode into RGBA (straight; 565 expanded).
      for (uint32_t j = 0; j < sp.len; j++) {
        uint32_t o = ((uint32_t)sp.y * s.w + sp.x + j) * 4;
        uint8_t r = 0, g = 0, b = 0, a = 0;
        if (sp.kind == UI2_SPAN_OPAQUE_SOLID) {
          uint16_t c = (uint16_t)(sp.data & 0xFFFFu);
          if (!mono) expand565(c, r, g, b);
          a = 255;
        } else if (sp.kind == UI2_SPAN_OPAQUE_RAW || sp.kind == UI2_SPAN_OPAQUE_WORD) {
          uint16_t c = (uint16_t)(ui2_art_data[sp.data + 2u * j] |
                                  (ui2_art_data[sp.data + 2u * j + 1] << 8));
          expand565(c, r, g, b);
          a = 255;
        } else if (sp.kind == UI2_SPAN_ALPHA_RAW) {
          uint32_t aoff = sp.data + ((2u * sp.len + 3u) & ~3u);
          if (mono) {
            a = ui2_art_data[sp.data + j];
          } else {
            uint16_t c = (uint16_t)(ui2_art_data[sp.data + 2u * j] |
                                    (ui2_art_data[sp.data + 2u * j + 1] << 8));
            expand565(c, r, g, b);
            a = ui2_art_data[aoff + j];
          }
        } else {  // ALPHA_CONST
          if (mono) {
            a = sp.aux;
          } else {
            uint16_t c = (uint16_t)(ui2_art_data[sp.data + 2u * j] |
                                    (ui2_art_data[sp.data + 2u * j + 1] << 8));
            expand565(c, r, g, b);
            a = sp.aux;
          }
        }
        px[o] = r;
        px[o + 1] = g;
        px[o + 2] = b;
        px[o + 3] = a;
        if (a == 255) total_opaque++;
        else total_alpha++;
        if (mono) {
          CHECK(r == 0 && g == 0 && b == 0, "mono rgb non-zero");
        }
      }
    }
    uint32_t h = fnv1a(px.data(), px.size());
    CHECK(h == s.hash, "sprite %u (%ux%u) hash %08x != stored %08x", si, s.w, s.h, h, s.hash);
    total_pixels += (uint64_t)s.w * s.h;
  }

  std::printf("verify_ui2_art: sprites=%u spans=%u data=%u B sprites_tbl=%zu B spans_tbl=%zu B total=%u B (budget %u B, headroom %u B)\n",
              nspr, nspan, dsize, sizeof(ui2_art_sprites), sizeof(ui2_art_spans),
              computed, ui2_art_budget, ui2_art_budget - computed);
  std::printf("verify_ui2_art: pixels=%llu opaque_px=%u alpha_px=%u solid_spans=%u word_spans=%u\n",
              (unsigned long long)total_pixels, total_opaque, total_alpha, total_solid, total_word);
  std::printf("RESULT: %s\n", g_fails ? "FAIL" : "PASS");
  return g_fails ? 1 : 0;
}
