/* svc_os.h - everything core/services asks of the system, in one table.
 * svc_os_posix.c is the real one. test/fake_os.c keeps the same things in memory.
 * Calls marked [slow] can wait: only the worker thread makes them.
 * Results: >= 0 is good, < 0 is a CORE_ERR_ code. */
#ifndef SVC_OS_H
#define SVC_OS_H

#include "core_types.h"

typedef struct svc_os {
    void *ctx;
    int64_t (*now)(void *ctx);                    /* ms, goes on during suspend, never back */
    void (*pause)(void *ctx, int ms);             /* [slow] */
    /* Whole small file into buf, always ended with NUL. Returns the length. */
    int (*read)(void *ctx, const char *path, char *buf, size_t cap);
    int (*node)(void *ctx, const char *path, const char *text);  /* one write to a node that exists */
    int (*exists)(void *ctx, const char *path);   /* 1 or 0 */
    int (*remove)(void *ctx, const char *path);
    /* [slow] Runs argv[0] without a shell. Exit status 0..255, or CORE_ERR_TIMEOUT (and it is killed). */
    int (*run)(void *ctx, const char *const argv[], int timeout_ms);
    /* [slow] One message to a stock UNIX stream socket. reply may be NULL. */
    int (*ask)(void *ctx, const char *sock, const char *msg, char *reply, size_t cap, int timeout_ms);
    /* [slow] One command to wpa_supplicant on wlan0. */
    int (*wpa)(void *ctx, const char *cmd, char *reply, size_t cap);
    /* [slow] FAT or exFAT. Back when it is mounted or failed, never "later": svc_usb.c depends on it. */
    int (*mount)(void *ctx, const char *dev, const char *dir);
    int (*umount)(void *ctx, const char *dir, int lazy);         /* [slow] CORE_ERR_BUSY when in use */
    int (*space)(void *ctx, const char *dir, uint64_t *free_bytes, uint64_t *size);  /* [slow] */
    void (*sync)(void *ctx);                      /* [slow] */
    /* Last resort: does not return on the device. sync 0: at once, for when a sync would hang. */
    void (*halt)(void *ctx, int reboot, int sync);
    int (*set_clock)(void *ctx, int64_t unix_seconds);
    int (*flush_settings)(void *ctx);             /* [slow] cfg_flush(1) */
    /* USB DAC gadget, /dev/uac_sa. format: 1 PCM, 2 DSD, and it clears the "changed" flag. */
    int (*uac_open)(void *ctx);                   /* handle >= 0 */
    void (*uac_close)(void *ctx, int h);
    int (*uac_format)(void *ctx, int h, uint32_t *format, uint32_t *rate);
    int (*uac_read)(void *ctx, int h, void *dst, size_t n);  /* n, 0 not enough yet, < 0 stopped or changed */
} svc_os;

/* The device. root is put before every path: "" on the device, a directory in tests. */
const svc_os *svc_os_posix(const char *root);

#endif
