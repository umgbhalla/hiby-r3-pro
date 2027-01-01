#!/usr/bin/env bash
# gen_audio.sh AUDIO_DIR WORK_DIR - makes every test input. Needs ffmpeg and a host cc.
# manifest.tsv: file, class, reference. Classes:
#   exact  bit-exact against the s32le reference      float  within a few LSB
#   lossy  length and level close to the reference    dsd    bytes equal the reference
#   opt    no decoder with an allowed licence may exist: UNSUPP is acceptable
#   bad    must not crash, any result
set -eu
D=$1; W=$2
command -v ffmpeg >/dev/null || { echo "gen_audio: ffmpeg is not installed" >&2; exit 1; }
HERE=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$D" "$W"
rm -rf "$D"/* 
mkdir -p "$D/a" "$D/bad" "$D/lib" "$D/ref"
cc -std=c11 -O2 -Wall -Wextra -Werror "$HERE/tkgen.c" -o "$W/tkgen" -lm
G=$W/tkgen
M=$D/manifest.tsv
: >"$M"

ff() { ffmpeg -nostdin -hide_banner -loglevel error -y "$@"; }
row() { printf '%s\t%s\t%s\n' "$1" "$2" "$3" >>"$M"; }
ref() { ff -i "$D/$1" -f s32le -c:a pcm_s32le "$D/$2"; }
add() { # file class: reference is what ffmpeg decodes
    local r=ref/$(basename "$1").s32
    ref "a/$1" "$r"; row "a/$1" "$2" "$r"
}
tone() { # rate channels seconds
    local n=$2 e="" i
    for ((i = 0; i < n; i++)); do e="$e${e:+|}0.4*sin(2*PI*t*$((440 + 110 * i)))"; done
    echo "aevalsrc=exprs=$e:s=$1:d=$3"
}
try() { "$@" 2>/dev/null || echo "gen_audio: skipped: $*" | tail -c 200 >>"$W/skipped"; }
: >"$W/skipped"

# ---- known samples, and the lossless formats made from them ----
$G samples "$D/a"
for f in ramp16 edge16 edge24 edge32 one two_mono empty tiny; do add $f.wav exact; done
for f in ramp16 edge16 tiny; do
    ff -i "$D/a/$f.wav" -c:a flac "$D/a/$f.flac"; add $f.flac exact
done
ff -i "$D/a/edge24.wav" -c:a flac -sample_fmt s32 -strict -2 "$D/a/edge24.flac"; add edge24.flac exact
for l in 0 12; do ff -i "$D/a/edge16.wav" -c:a flac -compression_level $l "$D/a/level$l.flac"; add level$l.flac exact; done
ff -i "$D/a/edge16.wav" -c:a flac -f ogg "$D/a/edge16.oga"; add edge16.oga exact
ff -i "$D/a/edge16.wav" -c:a alac "$D/a/edge16.m4a"; add edge16.m4a exact
ff -i "$D/a/edge24.wav" -c:a alac -sample_fmt s32p "$D/a/edge24.m4a"; add edge24.m4a exact
ff -i "$D/a/ramp16.wav" -c:a pcm_s16be "$D/a/ramp16.aiff"; add ramp16.aiff exact
ff -i "$D/a/edge24.wav" -c:a pcm_s24be "$D/a/edge24.aif"; add edge24.aif exact
ff -i "$D/a/edge16.wav" -c:a wavpack "$D/a/edge16.wv"; add edge16.wv exact
ff -i "$D/a/edge24.wav" -c:a wavpack "$D/a/edge24.wv"; add edge24.wv exact
ff -i "$D/a/edge16.wav" -c:a pcm_u8 "$D/a/u8.wav"; add u8.wav exact
ff -i "$D/a/edge24.wav" -c:a pcm_f32le "$D/a/f32.wav"; add f32.wav float
ff -i "$D/a/edge24.wav" -c:a pcm_f64le "$D/a/f64.wav"; add f64.wav float
ff -i "$D/a/edge16.wav" -c:a pcm_alaw "$D/a/alaw.wav"; add alaw.wav opt

# ---- every rate, mono, stereo, 6 channels, silence ----
for r in 8000 11025 12000 16000 22050 24000 32000 44100 48000 64000 88200 96000 176400 192000 352800 384000; do
    ff -f lavfi -i "$(tone $r 2 0.1)" -c:a pcm_s16le "$D/a/r$r.wav"; add r$r.wav exact
done
for r in 11025 44100 96000 192000; do
    ff -i "$D/a/r$r.wav" -c:a flac "$D/a/r$r.flac"; add r$r.flac exact
done
ff -f lavfi -i "$(tone 44100 1 0.3)" -c:a flac "$D/a/mono.flac"; add mono.flac exact
ff -f lavfi -i "$(tone 48000 6 0.2)" -c:a flac "$D/a/six.flac"; add six.flac exact
ff -f lavfi -i "anullsrc=r=44100:cl=stereo" -t 0.5 -c:a flac "$D/a/silence.flac"; add silence.flac exact
ff -f lavfi -i "$(tone 44100 2 4)" -c:a flac "$D/a/long.flac"; add long.flac exact

# ---- lossy ----
ff -f lavfi -i "$(tone 44100 2 1.5)" -c:a pcm_s16le "$W/src.wav"
ff -f lavfi -i "$(tone 48000 2 1.5)" -c:a pcm_s16le "$W/src48.wav"
try ff -i "$W/src.wav" -c:a libmp3lame -b:a 192k "$D/a/cbr.mp3"
try ff -i "$W/src.wav" -c:a libmp3lame -q:a 4 "$D/a/vbr.mp3"
try ff -i "$W/src.wav" -ac 1 -ar 22050 -c:a libmp3lame -b:a 64k "$D/a/mono22.mp3"
try ff -i "$W/src.wav" -c:a mp2 -b:a 192k "$D/a/layer2.mp2"
try ff -i "$W/src.wav" -c:a libopus -b:a 128k "$D/a/tone.opus"
# libvorbis if the host has it (Homebrew or pkg-config paths); ffmpeg's own encoder is experimental
P=${VORBIS_PREFIX:-/opt/homebrew}
if cc -std=c11 -O2 -w -I"$P/include" "$HERE/tkvorbis.c" -L"$P/lib" -lvorbisenc -lvorbis -logg -o "$W/tkvorbis" 2>/dev/null; then
    "$W/tkvorbis" "$W/src.wav" "$D/a/tone.ogg"
else
    echo "gen_audio: no libvorbisenc, Vorbis test file comes from ffmpeg's experimental encoder" >>"$W/skipped"
    try ff -i "$W/src.wav" -c:a vorbis -strict -2 -b:a 160k "$D/a/tone.ogg"
fi
try ff -i "$W/src.wav" -c:a aac -b:a 160k "$D/a/aac.m4a"
try ff -i "$W/src.wav" -c:a aac -b:a 160k "$D/a/adts.aac"
try ff -i "$W/src.wav" -c:a wmav2 -b:a 160k "$D/a/tone.wma"
for f in cbr.mp3 vbr.mp3 mono22.mp3 layer2.mp2 tone.ogg; do [ -s "$D/a/$f" ] && add $f lossy; done
# Opus always decodes at 48 kHz
[ -s "$D/a/tone.opus" ] && add tone.opus lossy
for f in aac.m4a adts.aac tone.wma; do [ -s "$D/a/$f" ] && add $f opt; done

# ---- DSD ----
$G dsd "$D/a"
mv "$D/a/tone.dsdref" "$D/ref/tone.dsd"
row a/tone.dsf dsd ref/tone.dsd
row a/tone.dff dsd ref/tone.dsd

# ---- damaged files ----
i=0
for f in "$D"/a/edge16.* "$D"/a/edge24.flac "$D"/a/edge24.m4a "$D"/a/cbr.mp3 "$D"/a/vbr.mp3 "$D"/a/tone.* "$D"/a/aac.m4a "$D"/a/mono.flac; do
    [ -s "$f" ] || continue
    b=$(basename "$f"); n=${b%.*}; e=${b##*.}
    for p in 0 1 3 30 500 900 999; do $G trunc "$f" "$D/bad/$n-t$p.$e" $p; row "bad/$n-t$p.$e" bad -; done
    for s in 1 2 3; do
        i=$((i + 1))
        $G corrupt "$f" "$D/bad/$n-c$s.$e" $i 8; row "bad/$n-c$s.$e" bad -
        $G corrupt "$f" "$D/bad/$n-d$s.$e" $i 64 128; row "bad/$n-d$s.$e" bad -
    done
done
# sizes that lie
python3 - "$D" <<'EOF' 2>/dev/null || true
import sys, struct
d = sys.argv[1]
def patch(src, dst, at, val):
    b = bytearray(open(d + '/a/' + src, 'rb').read()); b[at:at+len(val)] = val
    open(d + '/bad/' + dst, 'wb').write(b)
patch('edge16.wav', 'huge-data.wav', 40, struct.pack('<I', 0xffffffff))
patch('edge16.wav', 'zero-rate.wav', 24, struct.pack('<I', 0))
patch('edge16.wav', 'huge-rate.wav', 24, struct.pack('<I', 0xffffffff))
patch('edge16.wav', 'zero-ch.wav', 22, struct.pack('<H', 0))
patch('edge16.wav', 'many-ch.wav', 22, struct.pack('<H', 65535))
patch('edge16.wav', 'huge-fmt.wav', 16, struct.pack('<I', 0x7fffffff))
patch('edge16.flac', 'huge-total.flac', 22, b'\xff\xff\xff\xff')
patch('tone.dsf', 'huge-block.dsf', 72, struct.pack('<I', 0x7fffffff))
patch('tone.dsf', 'huge-count.dsf', 64, struct.pack('<Q', 2**62))
EOF
for f in "$D"/bad/huge-* "$D"/bad/zero-* "$D"/bad/many-*; do [ -s "$f" ] && row "bad/$(basename "$f")" bad -; done
head -c 4096 /dev/urandom >"$D/bad/random.bin"
for e in flac mp3 wav m4a ogg opus dsf dff ape wv aiff; do cp "$D/bad/random.bin" "$D/bad/random.$e"; row "bad/random.$e" bad -; : >"$D/bad/none.$e"; row "bad/none.$e" bad -; done

# ---- a small music tree for the library ----
L=$D/lib
A1="$L/Artist A/Album One"; A2="$L/Bjork/Zweites Album"; CUE="$L/Live/Concert"; MIX="$L/mixed"
mkdir -p "$A1" "$A2" "$CUE" "$MIX"
meta() { # out artist album title track genre year extra...
    local o=$1; shift
    local a=$1 al=$2 t=$3 n=$4 g=$5 y=$6; shift 6
    ff -f lavfi -i "$(tone 44100 2 1)" -metadata artist="$a" -metadata album="$al" -metadata title="$t" \
       -metadata track="$n" -metadata genre="$g" -metadata date="$y" "$@" "$o"
}
meta "$A1/01 one.flac" "Artist A" "Album One" "First Song" 1 Rock 2001 -metadata album_artist="Artist A" -metadata composer="Composer C" -metadata REPLAYGAIN_TRACK_GAIN="-6.50 dB" -metadata REPLAYGAIN_TRACK_PEAK="0.5"
meta "$A1/02 two.flac" "Artist A" "Album One" "Second Song" 2 Rock 2001 -metadata album_artist="Artist A"
meta "$A1/03 three.flac" "Artist A" "Album One" "Third Blue Song" 3 Rock 2001 -metadata album_artist="Artist A"
ff -f lavfi -i "color=c=red:s=300x200" -frames:v 1 "$A1/cover.jpg"
printf '[ti:First Song]\n[00:00.00]first line\n[00:00.50]second line\n[00:00.90]third line\n' >"$A1/01 one.lrc"
try meta "$A2/01 eins.mp3" "Björk" "Zweites Album" "Über den Wolken" 1 Pop 1999 -c:a libmp3lame
try meta "$A2/02 zwei.m4a" "Björk" "Zweites Album" "Überall" 2 Pop 1999 -c:a alac
try meta "$A2/03 drei.ogg" "Björk" "Zweites Album" "日本語の曲" 3 Pop 1999 -c:a vorbis -strict -2
ff -f lavfi -i "color=c=blue:s=400x400" -frames:v 1 "$W/art.png"
try ff -f lavfi -i "$(tone 44100 2 1)" -i "$W/art.png" -map 0:a -map 1:v -c:v copy -disposition:v attached_pic \
    -metadata artist="Art Artist" -metadata album="Art Album" -metadata title="With Picture" -c:a libmp3lame "$MIX/picture.mp3"
try ff -i "$W/src.wav" -i "$W/art.png" -map 0:a -map 1:v -c:v copy -disposition:v attached_pic \
    -metadata artist="Art Artist" -metadata album="Art Album" -metadata title="With Picture Too" -c:a flac "$MIX/picture.flac"
cp "$D/a/edge16.wav" "$MIX/untagged.wav"
cp "$D/a/tone.dsf" "$MIX/dsd tone.dsf"
cp "$D/bad/random.flac" "$MIX/broken.flac"
cp "$D/a/edge16.flac" "$MIX/.hidden.flac"
printf 'not music\n' >"$MIX/readme.txt"
ff -f lavfi -i "$(tone 44100 2 6)" -c:a flac "$CUE/concert.flac"
cat >"$CUE/concert.cue" <<'EOF'
REM GENRE "Live"
PERFORMER "The Players"
TITLE "The Concert"
FILE "concert.flac" WAVE
  TRACK 01 AUDIO
    TITLE "Opening"
    INDEX 01 00:00:00
  TRACK 02 AUDIO
    TITLE "Middle"
    INDEX 01 00:02:00
  TRACK 03 AUDIO
    TITLE "Closing"
    INDEX 01 00:04:00
EOF
printf '#EXTM3U\n#EXTINF:1,First Song\nArtist A/Album One/01 one.flac\nArtist A/Album One/03 three.flac\n../../../../etc/passwd\nmissing.flac\n' >"$L/mine.m3u8"

mkdir -p "$D/fuzzseed"
ff -f lavfi -i "testsrc2=s=64x48" -frames:v 1 "$D/fuzzseed/p.png"
ff -f lavfi -i "testsrc2=s=64x48" -frames:v 1 "$D/fuzzseed/b.bmp"
ff -f lavfi -i "testsrc2=s=64x48" -frames:v 1 "$D/fuzzseed/j.jpg"
cp "$CUE/concert.cue" "$D/fuzzseed/c.cue"

echo "test audio: $(grep -c . "$M") manifest rows in $D"
if [ -s "$W/skipped" ]; then cat "$W/skipped"; fi
