// png.h - tiny dependency-free 360x480 RGB565 -> PNG writer for the host test harness.
// Uses PNG RGB8 with stored (uncompressed) DEFLATE blocks; ~520 KB per screenshot.
// No external libraries (no zlib, no libpng). Owned by halo-hosttest.
#pragma once

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <vector>

static uint32_t png_crc_table[256];
static bool png_crc_ready = false;

static void png_crc_init(void) {
  if (png_crc_ready) return;
  for (uint32_t n = 0; n < 256; n++) {
    uint32_t c = n;
    for (int k = 0; k < 8; k++) c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
    png_crc_table[n] = c;
  }
  png_crc_ready = true;
}

static uint32_t png_crc32(const uint8_t *p, size_t n) {
  png_crc_init();
  uint32_t c = 0xFFFFFFFFu;
  for (size_t i = 0; i < n; i++) c = png_crc_table[(c ^ p[i]) & 0xFF] ^ (c >> 8);
  return c ^ 0xFFFFFFFFu;
}

static uint32_t png_adler32(const uint8_t *p, size_t n) {
  uint32_t a = 1, b = 0;
  for (size_t i = 0; i < n; i++) {
    a += p[i];
    if (a >= 65521u) a -= 65521u;
    b += a;
    if (b >= 65521u) b -= 65521u;
  }
  return (b << 16) | a;
}

static void png_put_be32(FILE *f, uint32_t v) {
  fputc((int)((v >> 24) & 255), f);
  fputc((int)((v >> 16) & 255), f);
  fputc((int)((v >> 8) & 255), f);
  fputc((int)(v & 255), f);
}

static void png_chunk(FILE *f, const char type[4], const uint8_t *data, size_t len) {
  png_put_be32(f, (uint32_t)len);
  fwrite(type, 1, 4, f);
  if (len) fwrite(data, 1, len, f);
  std::vector<uint8_t> buf(4 + len);
  memcpy(buf.data(), type, 4);
  if (len) memcpy(buf.data() + 4, data, len);
  png_put_be32(f, png_crc32(buf.data(), buf.size()));
}

static inline void png_565_rgb(uint16_t c, uint8_t *r, uint8_t *g, uint8_t *b) {
  const unsigned r5 = (c >> 11) & 31, g6 = (c >> 5) & 63, b5 = c & 31;
  *r = (uint8_t)((r5 << 3) | (r5 >> 2));
  *g = (uint8_t)((g6 << 2) | (g6 >> 4));
  *b = (uint8_t)((b5 << 3) | (b5 >> 2));
}

static bool write_png_rgb565(const char *path, const uint16_t *fb, int w, int h) {
  if (!path || !fb || w <= 0 || h <= 0) return false;
  std::vector<uint8_t> raw((size_t)h * (1 + (size_t)w * 3));
  size_t off = 0;
  for (int y = 0; y < h; y++) {
    raw[off++] = 0;  // filter type 0 (None)
    const uint16_t *row = fb + (size_t)y * w;
    for (int x = 0; x < w; x++) {
      uint8_t r, g, b;
      png_565_rgb(row[x], &r, &g, &b);
      raw[off++] = r;
      raw[off++] = g;
      raw[off++] = b;
    }
  }

  FILE *f = fopen(path, "wb");
  if (!f) return false;
  static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
  fwrite(sig, 1, 8, f);

  uint8_t ihdr[13];
  ihdr[0] = (uint8_t)((w >> 24) & 255);
  ihdr[1] = (uint8_t)((w >> 16) & 255);
  ihdr[2] = (uint8_t)((w >> 8) & 255);
  ihdr[3] = (uint8_t)(w & 255);
  ihdr[4] = (uint8_t)((h >> 24) & 255);
  ihdr[5] = (uint8_t)((h >> 16) & 255);
  ihdr[6] = (uint8_t)((h >> 8) & 255);
  ihdr[7] = (uint8_t)(h & 255);
  ihdr[8] = 8;  // bit depth
  ihdr[9] = 2;  // colour type RGB
  ihdr[10] = 0; // compression
  ihdr[11] = 0; // filter
  ihdr[12] = 0; // interlace
  png_chunk(f, "IHDR", ihdr, sizeof ihdr);

  // zlib stream with stored DEFLATE blocks: 0x78 0x01 header, blocks, Adler32.
  std::vector<uint8_t> z;
  z.reserve(raw.size() + raw.size() / 65535 * 5 + 16);
  z.push_back(0x78);
  z.push_back(0x01);
  size_t pos = 0;
  while (pos < raw.size()) {
    size_t chunk = raw.size() - pos;
    if (chunk > 65535) chunk = 65535;
    const bool last = (pos + chunk == raw.size());
    z.push_back(last ? 0x01 : 0x00);  // BFINAL=last, BTYPE=00 stored
    const uint16_t len = (uint16_t)chunk;
    const uint16_t nlen = (uint16_t)~len;
    z.push_back((uint8_t)(len & 255));
    z.push_back((uint8_t)(len >> 8));
    z.push_back((uint8_t)(nlen & 255));
    z.push_back((uint8_t)(nlen >> 8));
    z.insert(z.end(), raw.begin() + (long)pos, raw.begin() + (long)(pos + chunk));
    pos += chunk;
  }
  const uint32_t ad = png_adler32(raw.data(), raw.size());
  z.push_back((uint8_t)((ad >> 24) & 255));
  z.push_back((uint8_t)((ad >> 16) & 255));
  z.push_back((uint8_t)((ad >> 8) & 255));
  z.push_back((uint8_t)(ad & 255));
  png_chunk(f, "IDAT", z.data(), z.size());
  png_chunk(f, "IEND", nullptr, 0);
  fclose(f);
  return true;
}
