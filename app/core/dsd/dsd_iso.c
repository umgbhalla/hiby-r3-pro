/* dsd_iso.c - SACD images. Not built: no reader with a permissive licence was found, and
 * there is no disc image here to test one of our own against. Owner: core/dsd. */
#include "dsd.h"

int dsd_iso_tracks(const dec_io *io, dsd_iso_track *out, int max, char album[CORE_TEXT])
{
    if (album) album[0] = '\0';
    if (!io || max < 0 || (max && !out)) return CORE_ERR_ARG;
    return CORE_ERR_UNSUPP;
}
