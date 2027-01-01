/* svc_util.h - small helpers of core/services: hashes, text checks, the list reader.
 * Nothing here allocates or touches the system. */
#ifndef SVC_UTIL_H
#define SVC_UTIL_H

#include "core_types.h"

uint32_t svc_crc32(uint32_t crc, const void *data, size_t n);   /* start with 0 */

typedef struct svc_md5 { uint32_t h[4]; uint64_t len; uint8_t buf[64]; } svc_md5;
void svc_md5_init(svc_md5 *m);
void svc_md5_add(svc_md5 *m, const void *data, size_t n);
void svc_md5_end(svc_md5 *m, uint8_t out[16]);

/* The WPA key: PBKDF2-HMAC-SHA1, 4096 rounds, 32 bytes. About 16400 SHA-1 blocks. */
void svc_wpa_psk(const char *password, const void *ssid, size_t ssid_len, uint8_t out[32]);
void svc_wipe(void *p, size_t n);                    /* not removed by the optimizer */

void svc_hex(char *out, const void *data, size_t n); /* lower case, 2n + 1 bytes */
int  svc_unhex(void *out, size_t n, const char *hex);/* exactly 2n digits; 0 or CORE_ERR_ARG */

/* Copies and always ends the string. Never cuts inside a UTF-8 character. */
void svc_copy(char *dst, size_t cap, const char *src);
/* Same, and control characters become spaces, broken UTF-8 becomes '?'. For names from outside. */
void svc_clean(char *dst, size_t cap, const char *src);
int  svc_starts(const char *s, const char *prefix);

/* AA:BB:CC:DD:EE:FF, exactly. */
int svc_is_mac(const char *s);
/* Finds a MAC in text, with ':' or '_' between the pairs. Writes upper case with ':'. 1 found. */
int svc_find_mac(const char *text, char out[18]);

/* First integer in text (base 10), or def when there is none or it does not fit. */
long svc_num(const char *text, long def);
/* Value of "key=value" in a text of lines. 1 found. */
int svc_line_value(const char *text, const char *key, char *out, size_t cap);

/* wpa_supplicant prints an SSID with \\, \", \xHH and so on. Returns the length, or -1 when it
 * holds a NUL or is too long for 32 bytes. */
int svc_ssid_decode(const char *in, size_t n, char out[33]);

/* The Bluetooth lists sys_server writes. JSON of any shape, or "Name (MAC)" lines.
 * Hostile names are expected. Returns how many devices were added to out. */
int svc_bt_list_parse(const char *text, size_t n, svc_bt_device *out, int max);

#endif
