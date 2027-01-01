// Preferences.h — PROPOSAL (unbuilt, static analysis only: halo-shim item 6)
// File-backed Linux/musl replacement for PopkaStudio studio/engine/shim/Preferences.h.
//
// Same call surface as the ESP32/Arduino Preferences class used by the sketch (begin, end, clear,
// remove, isKey, get/put typed, bytes; plus getString/putString which the browser shim omitted).
// Unlike the browser shim (an in-memory std::map for the life of the page), data is persisted to
// ONE file, default /data/hibyui/halo.prefs (override: env HALO_PREFS, or -DHALO_PREFS_PATH=...).
// This is deliberately NOT /data/user.ini or /data/eq.ini (stock HiBy binary settings; p38).
//
// File format (little-endian, self-contained, CRC32):
//   magic "HPRF" (4) | u16 version=1 | u16 reserved=0 | u32 count
//   count * { u16 key_len, u32 val_len, key bytes (UTF-8 "namespace/key"), val bytes }
//   u32 crc32 of all preceding bytes
// Every mutation rewrites the whole (small) file via temp + fsync + rename, like ARCHITECTURE S8.
// A missing or corrupt file yields an empty store (no crash). read_only=true makes writes/clear/
// remove fail without touching the file. Single process, single UI thread assumed.
#pragma once

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <map>
#include <string>
#include <vector>

#include "Arduino.h"  // String

#ifndef HALO_PREFS_PATH
#define HALO_PREFS_PATH "/data/hibyui/halo.prefs"
#endif

class Preferences {
 public:
  bool begin(const char *name, bool read_only = false, const char * = nullptr) {
    ns_ = name ? name : "";
    ro_ = read_only;
    ensure_loaded();
    return true;
  }
  void end() {}

  bool clear() {
    if (ro_) return false;
    Store &s = store();
    const std::string prefix = ns_ + "/";
    const size_t before = s.size();
    for (auto it = s.begin(); it != s.end();) {
      if (it->first.compare(0, prefix.size(), prefix) == 0)
        it = s.erase(it);
      else
        ++it;
    }
    if (s.size() != before) save();
    return true;
  }

  bool remove(const char *key) {
    if (ro_) return false;
    const bool erased = store().erase(k(key)) > 0;
    if (erased) save();
    return erased;
  }

  bool isKey(const char *key) { return store().count(k(key)) > 0; }

  size_t putBytes(const char *key, const void *v, size_t n) {
    if (ro_ || (n && !v) || n > MAX_VALUE) return 0;
    Store &s = store();
    std::vector<uint8_t> &d = s[k(key)];
    if (n)
      d.assign((const uint8_t *)v, (const uint8_t *)v + n);
    else
      d.clear();
    save();
    return n;
  }
  size_t getBytesLength(const char *key) {
    Store &s = store();
    const auto it = s.find(k(key));
    return it == s.end() ? 0 : it->second.size();
  }
  size_t getBytes(const char *key, void *buf, size_t max) {
    Store &s = store();
    const auto it = s.find(k(key));
    if (it == s.end() || !buf) return 0;
    const size_t n = it->second.size() < max ? it->second.size() : max;
    if (n) memcpy(buf, it->second.data(), n);
    return n;
  }

  size_t putString(const char *key, const String &v) { return putBytes(key, v.c_str(), v.length()); }
  size_t putString(const char *key, const char *v) { return putBytes(key, v ? v : "", v ? strlen(v) : 0); }
  String getString(const char *key, const String &d = String()) {
    Store &s = store();
    const auto it = s.find(k(key));
    if (it == s.end()) return d;
    return String(std::string((const char *)it->second.data(), it->second.size()));
  }

  size_t putUChar(const char *key, uint8_t v) { return put(key, v); }
  uint8_t getUChar(const char *key, uint8_t d = 0) { return get(key, d); }
  size_t putChar(const char *key, int8_t v) { return put(key, v); }
  int8_t getChar(const char *key, int8_t d = 0) { return get(key, d); }
  size_t putBool(const char *key, bool v) { return put<uint8_t>(key, v ? 1 : 0); }
  bool getBool(const char *key, bool d = false) { return get<uint8_t>(key, d ? 1 : 0) != 0; }
  size_t putShort(const char *key, int16_t v) { return put(key, v); }
  int16_t getShort(const char *key, int16_t d = 0) { return get(key, d); }
  size_t putUShort(const char *key, uint16_t v) { return put(key, v); }
  uint16_t getUShort(const char *key, uint16_t d = 0) { return get(key, d); }
  size_t putInt(const char *key, int32_t v) { return put(key, v); }
  int32_t getInt(const char *key, int32_t d = 0) { return get(key, d); }
  size_t putUInt(const char *key, uint32_t v) { return put(key, v); }
  uint32_t getUInt(const char *key, uint32_t d = 0) { return get(key, d); }
  size_t putFloat(const char *key, float v) { return put(key, v); }
  float getFloat(const char *key, float d = 0) { return get(key, d); }

 private:
  using Store = std::map<std::string, std::vector<uint8_t>>;
  static constexpr size_t MAX_FILE = 512 * 1024;
  static constexpr size_t MAX_VALUE = 256 * 1024;
  static constexpr uint32_t MAX_ENTRIES = 4096;

  std::string ns_;
  bool ro_ = false;

  static Store &store() {
    static Store s;
    return s;
  }

  static const char *path() {
    const char *e = getenv("HALO_PREFS");
    return (e && *e) ? e : HALO_PREFS_PATH;
  }

  static void warn_once(const char *what) {
    static bool warned = false;
    if (warned) return;
    warned = true;
    fprintf(stderr, "halo prefs: %s (%s)\n", what, path());
  }

  static void make_parent_dir(const char *p) {
    char dir[256];
    snprintf(dir, sizeof(dir), "%s", p);
    char *slash = strrchr(dir, '/');
    if (!slash || slash == dir) return;
    *slash = 0;
    // Best effort; /data/hibyui is expected to exist from the supervisor/package.
    if (mkdir(dir, 0755) != 0 && errno != EEXIST) {
      // try one level deeper? no: keep it simple and let fopen report the real error
    }
  }

  static uint32_t crc32(const uint8_t *p, size_t n) {
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) {
      c ^= p[i];
      for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (uint32_t)-(int32_t)(c & 1));
    }
    return ~c;
  }
  static void put16(std::vector<uint8_t> &o, uint16_t v) {
    o.push_back((uint8_t)(v & 0xFF));
    o.push_back((uint8_t)(v >> 8));
  }
  static void put32(std::vector<uint8_t> &o, uint32_t v) {
    for (int i = 0; i < 4; i++) o.push_back((uint8_t)((v >> (8 * i)) & 0xFF));
  }
  static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
  static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
  }

  static bool parse_file(const char *p) {
    FILE *f = fopen(p, "rb");
    if (!f) return true;  // absent: empty store
    if (fseek(f, 0, SEEK_END) != 0) {
      fclose(f);
      return true;
    }
    const long sz = ftell(f);
    if (sz < 14 || (size_t)sz > MAX_FILE) {
      fclose(f);
      warn_once("ignoring bad prefs file size");
      return true;
    }
    std::vector<uint8_t> buf((size_t)sz);
    rewind(f);
    const size_t got = fread(buf.data(), 1, buf.size(), f);
    fclose(f);
    if (got != buf.size()) {
      warn_once("short read of prefs file");
      return true;
    }
    if (memcmp(buf.data(), "HPRF", 4) != 0 || rd16(buf.data() + 4) != 1) {
      warn_once("ignoring unknown prefs file");
      return true;
    }
    const uint32_t count = rd32(buf.data() + 8);
    if (count > MAX_ENTRIES) {
      warn_once("ignoring prefs file with too many entries");
      return true;
    }
    const uint32_t want_crc = rd32(buf.data() + buf.size() - 4);
    if (crc32(buf.data(), buf.size() - 4) != want_crc) {
      warn_once("prefs file CRC mismatch; starting empty");
      return true;
    }
    size_t pos = 12;
    const size_t end = buf.size() - 4;
    Store loaded;
    for (uint32_t i = 0; i < count; i++) {
      if (pos + 6 > end) return (warn_once("truncated prefs"), true);
      const size_t klen = rd16(buf.data() + pos);
      const size_t vlen = rd32(buf.data() + pos + 2);
      pos += 6;
      if (klen > 512 || vlen > MAX_VALUE || pos + klen + vlen > end) return (warn_once("bad prefs entry"), true);
      std::string key((const char *)buf.data() + pos, klen);
      pos += klen;
      std::vector<uint8_t> val(buf.data() + pos, buf.data() + pos + vlen);
      pos += vlen;
      loaded[key] = std::move(val);
    }
    if (pos != end) {
      warn_once("trailing bytes in prefs file");
      return true;
    }
    store() = std::move(loaded);
    return true;
  }

  static void ensure_loaded() {
    static bool loaded = false;
    if (loaded) return;
    loaded = true;
    parse_file(path());
  }

  static bool save() {
    const char *p = path();
    char tmp[320];
    if (snprintf(tmp, sizeof(tmp), "%s.tmp.%ld", p, (long)getpid()) >= (int)sizeof(tmp)) return false;
    make_parent_dir(p);
    Store &s = store();
    std::vector<uint8_t> out;
    out.reserve(64 + s.size() * 32);
    out.push_back('H');
    out.push_back('P');
    out.push_back('R');
    out.push_back('F');
    put16(out, 1);
    put16(out, 0);
    put32(out, (uint32_t)s.size());
    for (const auto &kv : s) {
      if (kv.first.size() > 512 || kv.second.size() > MAX_VALUE) continue;
      put16(out, (uint16_t)kv.first.size());
      put32(out, (uint32_t)kv.second.size());
      out.insert(out.end(), kv.first.begin(), kv.first.end());
      out.insert(out.end(), kv.second.begin(), kv.second.end());
    }
    put32(out, crc32(out.data(), out.size()));
    if (out.size() > MAX_FILE) {
      warn_once("prefs file would exceed limit");
      return false;
    }
    FILE *f = fopen(tmp, "wb");
    if (!f) {
      warn_once("cannot write prefs file");
      return false;
    }
    bool ok = fwrite(out.data(), 1, out.size(), f) == out.size() && fflush(f) == 0;
    const int fd = fileno(f);
    if (ok && fd >= 0) ok = fsync(fd) == 0;
    if (fclose(f) != 0) ok = false;
    if (ok) ok = rename(tmp, p) == 0;
    if (!ok) {
      unlink(tmp);
      warn_once("failed to save prefs file");
    }
    return ok;
  }

  std::string k(const char *key) const { return ns_ + "/" + (key ? key : ""); }

  template <class T>
  size_t put(const char *key, T v) {
    return putBytes(key, &v, sizeof(v));
  }
  template <class T>
  T get(const char *key, T d) {
    T v;
    return getBytes(key, &v, sizeof(v)) == sizeof(v) ? v : d;
  }
};
