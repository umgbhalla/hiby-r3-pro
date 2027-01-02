/* lib_meta.c - one file to facts, and the public tag reader. Owner: core/library. */
#include "lib_int.h"

void lib_col_finish(lib_col *c);

int lib_meta_read(const char *path, lib_meta *m, int flags)
{
    memset(m, 0, sizeof *m);
    m->tags.rg.track_cdb = m->tags.rg.album_cdb = CORE_GAIN_NONE;
    lib_file f;
    int err = lib_fopen(&f, path);
    if (err != CORE_OK) return err;
    lib_col c = { .m = m, .file = &f, .flags = flags };
    lib_read_failed = false;
    lib_parse_formats(&c, lib_ext(path));
    lib_col_finish(&c);
    if (m->art_kind == ART_RAW || m->art_kind == ART_UNSYNC) {
        if ((int64_t)m->art_off > f.size || (int64_t)m->art_len > f.size - (int64_t)m->art_off) m->art_kind = ART_NONE;
    }
    /* only bytes as they are can be described in core_tags */
    if (m->art_kind == ART_RAW) { m->tags.art_offset = m->art_off; m->tags.art_size = m->art_len; }
    lib_fclose(&f);
    m->read_failed = lib_read_failed;
    return m->codec != CODEC_NONE ? CORE_OK : m->read_failed ? CORE_ERR_IO : CORE_ERR_UNSUPP;
}

void lib_meta_free(lib_meta *m)
{
    free(m->lyrics);
    free(m->cuesheet);
    m->lyrics = m->cuesheet = NULL;
}

int lib_read_tags(const char *path, core_tags *out)
{
    if (!path || !out) return CORE_ERR_ARG;
    lib_meta m;
    int err = lib_meta_read(path, &m, 0);
    *out = m.tags;
    lib_meta_free(&m);
    return err;
}
