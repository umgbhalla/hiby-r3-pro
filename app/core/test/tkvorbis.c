/* tkvorbis.c IN.wav OUT.ogg - 16-bit stereo WAV to Ogg Vorbis with the host's libvorbisenc (BSD).
 * A test tool only; ffmpeg's own Vorbis encoder is experimental. Owner: core-testkit. */
#include <stdio.h>
#include <vorbis/vorbisenc.h>

static int flush(ogg_stream_state *os, FILE *out, int all)
{
    ogg_page pg;
    while (all ? ogg_stream_flush(os, &pg) : ogg_stream_pageout(os, &pg))
        if (fwrite(pg.header, 1, (size_t)pg.header_len, out) != (size_t)pg.header_len
            || fwrite(pg.body, 1, (size_t)pg.body_len, out) != (size_t)pg.body_len) return -1;
    return 0;
}

int main(int argc, char **argv)
{
    if (argc != 3) return 2;
    FILE *in = fopen(argv[1], "rb"), *out = fopen(argv[2], "wb");
    unsigned char h[78];
    if (!in || !out) return 1;
    /* ffmpeg writes a 44-byte header, or 78 with a LIST chunk: find "data" */
    size_t n = fread(h, 1, sizeof h, in), at = 12;
    while (at + 8 <= n && !(h[at] == 'd' && h[at + 1] == 'a' && h[at + 2] == 't' && h[at + 3] == 'a'))
        at += 8 + (h[at + 4] | (size_t)h[at + 5] << 8);
    if (at + 8 > n || fseek(in, (long)(at + 8), SEEK_SET)) return 1;
    long rate = h[24] | h[25] << 8 | (long)h[26] << 16;

    vorbis_info vi; vorbis_comment vc; vorbis_dsp_state vd; vorbis_block vb;
    ogg_stream_state os; ogg_packet op, hc, hb;
    vorbis_info_init(&vi);
    if (vorbis_encode_init_vbr(&vi, 2, rate, 0.5f)) return 1;
    vorbis_comment_init(&vc);
    vorbis_analysis_init(&vd, &vi);
    vorbis_block_init(&vd, &vb);
    ogg_stream_init(&os, 1);
    vorbis_analysis_headerout(&vd, &vc, &op, &hc, &hb);
    ogg_stream_packetin(&os, &op);
    ogg_stream_packetin(&os, &hc);
    ogg_stream_packetin(&os, &hb);
    if (flush(&os, out, 1)) return 1;
    for (int end = 0; !end;) {
        unsigned char buf[4096];
        size_t got = fread(buf, 4, 1024, in);
        if (got) {
            float **p = vorbis_analysis_buffer(&vd, (int)got);
            for (size_t i = 0; i < got; i++)
                for (int c = 0; c < 2; c++)
                    p[c][i] = (float)(short)(buf[4 * i + 2 * c] | buf[4 * i + 2 * c + 1] << 8) / 32768.f;
        } else end = 1;
        vorbis_analysis_wrote(&vd, (int)got);
        while (vorbis_analysis_blockout(&vd, &vb) == 1) {
            vorbis_analysis(&vb, NULL);
            vorbis_bitrate_addblock(&vb);
            while (vorbis_bitrate_flushpacket(&vd, &op)) {
                ogg_stream_packetin(&os, &op);
                if (flush(&os, out, 0)) return 1;
            }
        }
    }
    if (flush(&os, out, 1)) return 1;
    ogg_stream_clear(&os); vorbis_block_clear(&vb); vorbis_dsp_clear(&vd);
    vorbis_comment_clear(&vc); vorbis_info_clear(&vi);
    fclose(in);
    return fclose(out) != 0;
}
