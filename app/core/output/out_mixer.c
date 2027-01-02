/* out_mixer.c - the DAC's knobs, through the control device of card 0.
 *
 * Facts used (docs/re/k07, k09, p36): volume 0 is loudest; a write always reports success and a
 * read returns the driver's own memory, so reading back proves nothing. The family is known from
 * the controls the driver registered: only the ES9218/ES9219 driver has DOP_EN and a filter
 * control up to 7. The CS43131 driver has a filter up to 3 and no DOP_EN. */
#include "out_internal.h"
#include "out_kabi.h"
#include "out_kern.h"

#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

typedef struct es_mixer {
    int fd;
    k_ctl_id left, right, port, filter;
} es_mixer;

/* Prepared for the signal handler: complete requests that need no thinking. */
static atomic_int  emerg_fd = -1;
static k_ctl_value emerg_left, emerg_right;

void out_mixer_emergency(void)
{
    int fd = atomic_load(&emerg_fd);
    if (fd < 0) return;
    emerg_left.value[0] = OUT_ATT_QUIET;
    emerg_right.value[0] = OUT_ATT_QUIET;
    (void)out_kern_cur->ioctl(fd, K_CTL_ELEM_WRITE, &emerg_left);
    (void)out_kern_cur->ioctl(fd, K_CTL_ELEM_WRITE, &emerg_right);
}

/* Finds a control and checks its range. want_max is the highest value it must have. */
static int find(int fd, const char *name, int want_max, k_ctl_id *out)
{
    k_ctl_info in;
    int r;
    memset(&in, 0, sizeof in);
    in.id.iface = K_IFACE_MIXER;
    strncpy(in.id.name, name, sizeof in.id.name - 1);
    r = out_kern_cur->ioctl(fd, K_CTL_ELEM_INFO, &in);
    if (r < 0) return CORE_ERR_UNSAFE;
    if ((in.type != K_ELEM_INTEGER && in.type != K_ELEM_BOOLEAN) || in.count != 1 ||
        in.min != 0 || in.max != want_max)
        return CORE_ERR_UNSAFE;
    *out = in.id;
    return CORE_OK;
}

/* Not CORE_ERR_IO: output.c reads that one as an underrun, and would let the caller start again. */
static int put(int fd, const k_ctl_id *id, int value)
{
    k_ctl_value v;
    memset(&v, 0, sizeof v);
    v.id = *id;
    v.value[0] = value;
    return out_kern_cur->ioctl(fd, K_CTL_ELEM_WRITE, &v) < 0 ? CORE_ERR_NOENT : CORE_OK;
}

static int es_open(void **st)
{
    es_mixer *m;
    k_ctl_id dop;
    int fd;

    *st = NULL;
    fd = out_kern_cur->open("/dev/snd/controlC0");
    if (fd < 0) return CORE_ERR_UNSAFE;
    m = calloc(1, sizeof *m);
    if (!m) { out_kern_cur->close(fd); return CORE_ERR_NOMEM; }
    m->fd = fd;
    if (find(fd, "Left Playback Volume", 255, &m->left) < 0 ||
        find(fd, "Right Playback Volume", 255, &m->right) < 0 ||
        find(fd, "Digital Filter", 7, &m->filter) < 0 ||
        find(fd, "DOP_EN", 1, &dop) < 0 ||
        find(fd, "Output Port Switch", 6, &m->port) < 0) {
        out_kern_cur->close(fd);
        free(m);
        return CORE_ERR_UNSAFE;
    }
    memset(&emerg_left, 0, sizeof emerg_left);
    memset(&emerg_right, 0, sizeof emerg_right);
    emerg_left.id = m->left;
    emerg_right.id = m->right;
    atomic_store(&emerg_fd, fd);
    *st = m;
    return CORE_OK;
}

static int es_set_att(void *st, int left, int right)
{
    es_mixer *m = st;
    int a, b;
    if (left < 0 || left > 255) left = OUT_ATT_QUIET;
    if (right < 0 || right > 255) right = OUT_ATT_QUIET;
    a = put(m->fd, &m->left, left);          /* try both, whatever happens to the first */
    b = put(m->fd, &m->right, right);
    return a < 0 ? a : b;
}

static int es_set_port(void *st, core_port port)
{
    es_mixer *m = st;
    int v;
    switch (port) {
    case PORT_SPDIF:     v = 0; break;
    case PORT_LINEOUT:   v = 1; break;
    case PORT_HEADPHONE: v = 2; break;
    case PORT_BALANCED:  v = 3; break;
    default:             v = 5; break;      /* the only value that also cuts the DAC's supplies */
    }
    return put(m->fd, &m->port, v);
}

static int es_set_filter(void *st, int choice)
{
    es_mixer *m = st;
    if (choice < 0 || choice > 7) return CORE_ERR_ARG;
    return put(m->fd, &m->filter, choice);  /* goes to register 7 bits 7:5 as it is (k07) */
}

static void es_close(void *st)
{
    es_mixer *m = st;
    if (!m) return;
    atomic_store(&emerg_fd, -1);
    out_kern_cur->close(m->fd);
    free(m);
}

const out_mixer_ops out_mixer_es9218 = { es_open, es_set_att, es_set_port, es_set_filter, es_close };

/* ---- no hardware -------------------------------------------------------- */
static int  nm_open(void **st) { *st = NULL; return CORE_OK; }
static int  nm_att(void *st, int l, int r) { (void)st; (void)l; (void)r; return CORE_OK; }
static int  nm_port(void *st, core_port p) { (void)st; (void)p; return CORE_OK; }
static int  nm_filter(void *st, int c) { (void)st; return c < 0 || c > 7 ? CORE_ERR_ARG : CORE_OK; }
static void nm_close(void *st) { (void)st; }

const out_mixer_ops out_mixer_null = { nm_open, nm_att, nm_port, nm_filter, nm_close };
