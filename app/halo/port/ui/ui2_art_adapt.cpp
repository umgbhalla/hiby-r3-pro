// ui2_art_adapt.cpp — converts halo-ui2-assets Ui2Sprite spans into runtime Ui2Pic
// (see ui2_art_adapt.h / ui2_draw.h). No edits to ui2_art.h/.cpp.
#include "ui2_art_adapt.h"

static inline uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | ((uint16_t)p[1] << 8)); }

void ui2_art_pic_sizes(const Ui2Sprite &s, uint32_t *runs, uint32_t *px, uint32_t *alpha) {
  uint32_t nr = s.span_count, np = 0, na = 0;
  const bool mono = (s.flags & UI2_SPRITE_MONO) != 0;
  for (uint32_t i = 0; i < s.span_count; i++) {
    const Ui2Span &sp = ui2_art_spans[s.span_off + i];
    if (sp.y >= s.h || sp.x + sp.len > s.w || sp.len == 0) continue;
    np += sp.len;
    if (sp.kind == UI2_SPAN_ALPHA_RAW) na += sp.len;
    else if (sp.kind == UI2_SPAN_ALPHA_CONST && sp.aux != 255) na += sp.len;
    (void)mono;
  }
  if (runs) *runs = nr;
  if (px) *px = np;
  if (alpha) *alpha = na;
}

bool ui2_pic_from_art(const Ui2Sprite &s, Ui2Pic &out, Ui2Arena &ar) {
  out = Ui2Pic{};
  if (s.w == 0 || s.h == 0) return false;
  if (!ar.row_off || ar.nrow + (int)s.h + 1 > ar.row_cap) return false;
  uint32_t need_runs = 0, need_px = 0, need_a = 0;
  ui2_art_pic_sizes(s, &need_runs, &need_px, &need_a);
  if (ar.nrun + (int)need_runs > ar.run_cap) return false;
  if (need_px && (!ar.px || ar.npx + (int)need_px > ar.px_cap)) return false;
  if (need_a && (!ar.alpha || ar.na + (int)need_a > ar.a_cap)) return false;
  const bool mono = (s.flags & UI2_SPRITE_MONO) != 0;
  uint32_t *row_off = ar.row_off + ar.nrow;
  Ui2Run *runs = ar.runs + ar.nrun;
  uint16_t *px = ar.px + ar.npx;
  uint8_t *al = ar.alpha ? ar.alpha + ar.na : nullptr;
  // Row offsets: spans are sorted by (y, x).
  uint32_t si = 0;
  int ri = 0;
  row_off[0] = 0;
  for (int y = 0; y < s.h; y++) {
    while (si < s.span_count) {
      const Ui2Span &sp = ui2_art_spans[s.span_off + si];
      if (sp.y != (uint16_t)y) break;
      si++;
      if (sp.x + sp.len <= s.w && sp.len > 0) ri++;
    }
    row_off[y + 1] = (uint32_t)ri;
  }
  if ((uint32_t)ri != need_runs) return false;
  // Emit runs in the same (y, x) order.
  int r = 0, pi = 0, ai = 0;
  bool any_alpha = false;
  for (uint32_t i = 0; i < s.span_count; i++) {
    const Ui2Span &sp = ui2_art_spans[s.span_off + i];
    if (sp.y >= s.h || sp.x + sp.len > s.w || sp.len == 0) continue;
    Ui2Run &ru = runs[r++];
    ru.x = sp.x;
    ru.len = sp.len;
    ru.px = (uint32_t)pi;
    const uint8_t *payload = ui2_art_data;
    switch (sp.kind) {
      case UI2_SPAN_OPAQUE_SOLID: {
        ru.a = UI2_A_OPAQUE;
        const uint16_t c = mono ? 0 : (uint16_t)(sp.data & 0xFFFF);
        for (int k = 0; k < sp.len; k++) px[pi++] = c;
        break;
      }
      case UI2_SPAN_OPAQUE_RAW:
      case UI2_SPAN_OPAQUE_WORD: {
        ru.a = UI2_A_OPAQUE;
        for (int k = 0; k < sp.len; k++) px[pi++] = mono ? 0 : rd16(payload + sp.data + 2 * k);
        break;
      }
      case UI2_SPAN_ALPHA_RAW: {
        any_alpha = true;
        ru.a = (uint32_t)ai;
        if (mono) {
          for (int k = 0; k < sp.len; k++) {
            px[pi++] = 0;
            al[ai++] = payload[sp.data + k];
          }
        } else {
          const uint32_t aoff = sp.data + (((uint32_t)sp.len * 2 + 3) & ~3u);
          for (int k = 0; k < sp.len; k++) {
            px[pi++] = rd16(payload + sp.data + 2 * k);
            al[ai++] = payload[aoff + k];
          }
        }
        break;
      }
      case UI2_SPAN_ALPHA_CONST: {
        const uint8_t a = sp.aux;
        if (a == 255) {
          ru.a = UI2_A_OPAQUE;
          for (int k = 0; k < sp.len; k++) {
            const uint16_t c = mono ? 0 : rd16(payload + sp.data + 2 * k);
            px[pi++] = c;
          }
        } else {
          any_alpha = true;
          ru.a = (uint32_t)ai;
          for (int k = 0; k < sp.len; k++) {
            const uint16_t c = mono ? 0 : rd16(payload + sp.data + 2 * k);
            px[pi++] = c;
            al[ai++] = a;
          }
        }
        break;
      }
      default:
        return false;
    }
  }
  out.w = (int16_t)s.w;
  out.h = (int16_t)s.h;
  out.row_off = row_off;
  out.runs = runs;
  out.px = px;
  out.alpha = any_alpha ? al : nullptr;
  out.opaque = any_alpha ? 0 : 1;
  ar.nrow += (int)s.h + 1;
  ar.nrun += (int)need_runs;
  ar.npx += (int)need_px;
  ar.na += (int)need_a;
  return true;
}
