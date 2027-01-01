// esp_partition.h — PROPOSAL (unbuilt, static analysis only: halo-shim item 6)
// Linux/musl replacement for PopkaStudio studio/engine/shim/esp_partition.h.
//
// Fixes a real compile gap: the browser shim omitted ESP_PARTITION_SUBTYPE_DATA_SPIFFS, yet
// music.h:84 uses it whenever !__EMSCRIPTEN__ (which is true on Linux). There is no ESP
// flash partition table on the HiBy, and we must never touch NAND/MTD (ARCHITECTURE S6).
//
// Default behaviour is the web shim's: find_first returns nullptr -> music.h reports no tracks
// and carries on. Optional file backing for the HWM1 demo image:
//   HALO_PART_FFAT=/path/file    (label "ffat" / subtype FAT)
//   HALO_PART_SPIFFS=/path/file  (label "spiffs" / subtype SPIFFS)
//   HALO_PART_FILE=/path/file    (fallback for any label)
// The file is an ordinary host file (e.g. on /data or the SD card), read-only, never a
// block device or /dev/mtd*.
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

typedef enum { ESP_PARTITION_TYPE_APP = 0, ESP_PARTITION_TYPE_DATA = 1 } esp_partition_type_t;
typedef enum {
  ESP_PARTITION_SUBTYPE_DATA_FAT = 0x81,
  ESP_PARTITION_SUBTYPE_DATA_SPIFFS = 0x82,
  ESP_PARTITION_SUBTYPE_ANY = 0xff
} esp_partition_subtype_t;
typedef enum { ESP_PARTITION_MMAP_DATA = 0, ESP_PARTITION_MMAP_INST } esp_partition_mmap_memory_t;
typedef uint32_t esp_partition_mmap_handle_t;

typedef struct {
  uint32_t address, size;
  char label[17];
} esp_partition_t;

inline void *halo_shim_last_part_map = nullptr;

static inline const char *halo_shim_part_path(const char *label) {
  const char *p = nullptr;
  if (label && strcmp(label, "ffat") == 0)
    p = getenv("HALO_PART_FFAT");
  else if (label && strcmp(label, "spiffs") == 0)
    p = getenv("HALO_PART_SPIFFS");
  if (!p || !*p) p = getenv("HALO_PART_FILE");
  return (p && *p) ? p : nullptr;
}

static inline const esp_partition_t *esp_partition_find_first(esp_partition_type_t type,
                                                               esp_partition_subtype_t subtype,
                                                               const char *label) {
  if (type != ESP_PARTITION_TYPE_DATA) return nullptr;
  const char *want = label;
  if (!want) want = subtype == ESP_PARTITION_SUBTYPE_DATA_SPIFFS ? "spiffs" : "ffat";
  // Only map the labels music.h actually asks for; unknown labels return none.
  if (strcmp(want, "ffat") != 0 && strcmp(want, "spiffs") != 0) return nullptr;
  const char *path = halo_shim_part_path(want);
  if (!path) return nullptr;
  struct stat st;
  if (stat(path, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size <= 0) return nullptr;
  static esp_partition_t part;
  part.address = 0;
  part.size = (uint32_t)st.st_size;
  memset(part.label, 0, sizeof(part.label));
  strncpy(part.label, want, sizeof(part.label) - 1);
  return &part;
}

static inline int esp_partition_read(const esp_partition_t *part, size_t offset, void *dst, size_t size) {
  if (!part || !dst) return -1;
  const char *path = halo_shim_part_path(part->label);
  if (!path) return -1;
  FILE *f = fopen(path, "rb");
  if (!f) return -1;
  int rc = -1;
  if (fseek(f, (long)offset, SEEK_SET) == 0) {
    const size_t got = fread(dst, 1, size, f);
    if (got == size) rc = 0;
  }
  fclose(f);
  return rc;  // ESP_OK == 0
}

static inline int esp_partition_mmap(const esp_partition_t *part, size_t offset, size_t size,
                                     esp_partition_mmap_memory_t, const void **out,
                                     esp_partition_mmap_handle_t *handle) {
  if (!part || !out || !size) return -1;
  void *p = malloc(size);
  if (!p) return -1;
  if (esp_partition_read(part, offset, p, size) != 0) {
    free(p);
    return -1;
  }
  if (halo_shim_last_part_map) free(halo_shim_last_part_map);
  halo_shim_last_part_map = p;
  *out = p;
  if (handle) *handle = 1;  // music.h holds at most one mapping at a time
  return 0;
}

static inline void esp_partition_munmap(esp_partition_mmap_handle_t) {
  if (halo_shim_last_part_map) free(halo_shim_last_part_map);
  halo_shim_last_part_map = nullptr;
}
