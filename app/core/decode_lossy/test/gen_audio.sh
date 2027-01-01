#!/bin/sh
# Test files for decode_lossy. Needs ffmpeg (with libmp3lame, libopus), lame and, for
# HE-AAC and Apple's gapless data, afconvert (macOS). usage: gen_audio.sh OUTDIR
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$1"
cd "$1"
F="ffmpeg -nostdin -hide_banner -loglevel error -y"
# 5 s: a different sweep per channel with a little noise, so that any time shift shows
$F -f lavfi -i "aevalsrc='0.4*sin(2*PI*(200*t+300*t*t))+0.03*(random(0)-0.5)|0.4*sin(2*PI*(3000*t-250*t*t))+0.03*(random(1)-0.5)':s=44100:d=5" -c:a pcm_s16le ref.wav
$F -i ref.wav -ar 48000 ref48.wav
$F -i ref.wav -ac 1 ref_mono.wav
$F -i ref.wav -ar 22050 ref22.wav

lame --quiet -b 192 ref.wav cbr.mp3
lame --quiet -V 4 ref.wav vbr.mp3
lame --quiet -V 4 -t ref.wav vbr_noinfo.mp3
lame --quiet -b 128 -t ref.wav cbr_noinfo.mp3
lame --quiet -b 32 -m m --resample 44.1 ref_mono.wav mono32.mp3
lame --quiet -b 64 ref22.wav mpeg2.mp3
$F -i ref.wav -c:a mp2 -b:a 192k layer2.mp2
$F -i ref.wav -c:a libmp3lame -b:a 160k -metadata title=x -id3v2_version 3 -write_id3v1 1 id3.mp3

# ffmpeg without libvorbis: our own small encoder program first. ffmpeg's experimental one rounds the length up
P=${VORBIS_PREFIX:-/opt/homebrew}
$F -i ref.wav -c:a libvorbis -q:a 5 v.ogg 2>/dev/null ||
{ cc -std=c11 -O2 -w -I"$P/include" "$HERE/../../test/tkvorbis.c" -L"$P/lib" -lvorbisenc -lvorbis -logg -o tkvorbis 2>/dev/null && ./tkvorbis ref.wav v.ogg; } ||
$F -i ref.wav -c:a vorbis -strict -2 -q:a 5 v.ogg
$F -i ref_mono.wav -c:a libvorbis -q:a 2 v_mono.ogg 2>/dev/null || rm -f v_mono.ogg
$F -i ref48.wav -c:a libopus -b:a 128k o.opus
$F -i ref48.wav -ac 1 -c:a libopus -b:a 24k o_voice.opus
# aac_pns 0: with it parts of the sound are "noise here", each decoder makes its own, and samples cannot be compared
$F -i ref.wav -c:a aac -aac_pns 0 -b:a 160k ff.m4a
$F -i ref.wav -c:a aac -aac_pns 0 -b:a 160k -f adts ff.aac
$F -i ref_mono.wav -c:a aac -aac_pns 0 -b:a 96k mono.m4a
if command -v afconvert >/dev/null; then
  afconvert -f m4af -d aac -b 160000 ref.wav lc.m4a
  afconvert -f m4af -d aach -b 64000 ref.wav he.m4a
  afconvert -f m4af -d aacp -b 32000 ref.wav hev2.m4a
  afconvert -f adts -d aach -b 64000 ref.wav he.aac
fi
# a comment header far larger than the decoder's heap, as embedded cover art makes it
{ printf ';FFMETADATA1\ncomment='; head -c 2000000 /dev/zero | tr '\0' A; printf '\n'; } > big.meta
$F -i v.ogg -i big.meta -map 0:a -map_metadata:s:a 1 -c:a copy art.ogg
$F -i o.opus -i big.meta -map 0:a -map_metadata:s:a 1 -c:a copy art.opus
rm -f big.meta
# references decoded by ffmpeg, as 32-bit raw
for f in *.mp3 *.mp2 *.m4a *.aac; do
  $F -i "$f" -f s32le -c:a pcm_s32le "$f.s32"
done
for f in *.opus; do # ffmpeg's own Opus decoder resamples voice modes differently
  $F -c:a libopus -i "$f" -f s32le -c:a pcm_s32le "$f.s32"
done
for f in ref*.wav; do $F -i "$f" -f s32le -c:a pcm_s32le "$f.s32"; done
