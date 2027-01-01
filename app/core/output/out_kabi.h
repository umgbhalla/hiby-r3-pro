/* out_kabi.h - the parts of the ALSA kernel interface we use, for a 32-bit MIPS kernel 3.10.
 *
 * Written from the ioctl numbers and field offsets seen in the stock player and kernel
 * (docs/re/p36, k05, k07), not copied from a kernel header. Every field has a fixed width, so the
 * layout is the same on the host, where the tests run against a mock. No libc type that holds a
 * time is used: musl's time_t is 64-bit, this kernel's is 32-bit. */
#ifndef OUT_KABI_H
#define OUT_KABI_H

#include <stddef.h>
#include <stdint.h>

/* MIPS puts the direction in the top three bits: none 1, read 2, write 4. */
#define K_CTL_CARD_INFO   0x41785501u
#define K_CTL_ELEM_INFO   0xc1105511u
#define K_CTL_ELEM_WRITE  0xc2c85513u

#define K_PCM_TTSTAMP     0x80044103u
#define K_PCM_HW_REFINE   0xc25c4110u
#define K_PCM_HW_PARAMS   0xc25c4111u
#define K_PCM_SW_PARAMS   0xc0684113u
#define K_PCM_STATUS      0x406c4120u
#define K_PCM_PREPARE     0x20004140u
#define K_PCM_DROP        0x20004143u
#define K_PCM_WRITEI      0x800c4150u

enum { K_ACCESS = 0, K_FORMAT, K_SUBFORMAT, K_MASKS };
enum {  /* index into iv[]; the kernel's parameter number is this plus 8 */
    K_SAMPLE_BITS = 0, K_FRAME_BITS, K_CHANNELS, K_RATE, K_PERIOD_TIME, K_PERIOD_SIZE,
    K_PERIOD_BYTES, K_PERIODS, K_BUFFER_TIME, K_BUFFER_SIZE, K_BUFFER_BYTES, K_TICK_TIME, K_INTERVALS
};
#define K_ACCESS_RW_INTERLEAVED 3
enum { K_S16_LE = 2, K_S24_LE = 6, K_S32_LE = 10, K_S24_3LE = 32, K_DSD_VENDOR = 53 };
enum { K_ST_OPEN = 0, K_ST_SETUP, K_ST_PREPARED, K_ST_RUNNING, K_ST_XRUN, K_ST_DRAINING,
       K_ST_PAUSED, K_ST_SUSPENDED, K_ST_DISCONNECTED };

#define K_IV_INTEGER 4u
typedef struct { uint32_t min, max, flags; } k_interval;

typedef struct {
    uint32_t   flags;
    uint32_t   mask[K_MASKS][8];
    uint32_t   mres[5][8];
    k_interval iv[K_INTERVALS];
    k_interval ires[9];
    uint32_t   rmask, cmask, info, msbits, rate_num, rate_den, fifo_size;
    uint8_t    reserved[64];
} k_hw_params;

typedef struct {
    int32_t  tstamp_mode;
    uint32_t period_step, sleep_min, avail_min, xfer_align;
    uint32_t start_threshold, stop_threshold, silence_threshold, silence_size, boundary;
    uint8_t  reserved[64];
} k_sw_params;

typedef struct { int32_t sec, nsec; } k_time;

typedef struct {
    int32_t  state;
    k_time   trigger, tstamp;
    uint32_t appl_ptr, hw_ptr;
    int32_t  delay;
    uint32_t avail, avail_max, overrange;
    int32_t  suspended_state;
    uint8_t  reserved[60];
} k_status;

typedef struct { int32_t result; uint32_t buf; uint32_t frames; } k_xferi;

typedef struct {
    uint32_t numid;
    int32_t  iface;
    uint32_t device, subdevice;
    char     name[44];
    uint32_t index;
} k_ctl_id;
#define K_IFACE_MIXER 2
#define K_ELEM_BOOLEAN 1
#define K_ELEM_INTEGER 2

typedef struct {
    k_ctl_id id;
    int32_t  type;
    uint32_t access, count;
    int32_t  owner;
    int32_t  min, max, step;        /* integer.min, .max, .step */
    uint8_t  rest[128 - 12 + 64];
} k_ctl_info;

typedef struct {
    k_ctl_id id;
    uint32_t indirect, pad;
    int32_t  value[128];            /* integer.value: "long" is 32 bits on the device */
    uint8_t  rest[128];
} k_ctl_value;

typedef struct {
    int32_t card, pad;
    char    id[16], driver[16], name[32], longname[80], reserved[16], mixername[80], components[128];
} k_card_info;

/* Sizes are encoded in the ioctl numbers; the offsets are the ones the kernel code reads. */
_Static_assert(sizeof(k_hw_params) == 0x25c, "hw_params");
_Static_assert(offsetof(k_hw_params, mask) + 32 == 0x24, "format mask, k05");
_Static_assert(offsetof(k_hw_params, iv) + K_CHANNELS * 12 == 0x11c, "channels, k10");
_Static_assert(offsetof(k_hw_params, iv) + K_RATE * 12 == 0x128, "rate, k05");
_Static_assert(sizeof(k_sw_params) == 0x68, "sw_params");
_Static_assert(sizeof(k_status) == 0x6c, "status");
_Static_assert(sizeof(k_xferi) == 12, "xferi");
_Static_assert(sizeof(k_ctl_id) == 64, "elem_id");
_Static_assert(sizeof(k_ctl_info) == 0x110, "elem_info");
_Static_assert(sizeof(k_ctl_value) == 0x2c8, "elem_value");
_Static_assert(offsetof(k_ctl_value, value) == 0x48, "value, k09");
_Static_assert(sizeof(k_card_info) == 0x178, "card_info");

#endif
