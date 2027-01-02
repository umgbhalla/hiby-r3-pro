#!/bin/sh
# Host tests for core/decode_lossless. Needs clang, zig, ffmpeg, flac; afconvert on a Mac.
# usage: run.sh OUTDIR [fuzz rounds]
# MAC=/path/to/mac (Monkey's Audio console encoder, built from the SDK) adds the APE tests.
set -u
here=$(cd "$(dirname "$0")" && pwd)
out=${1:?usage: run.sh OUTDIR [rounds]}
rounds=${2:-3000}
sh "$here/build.sh" "$out" || exit 1
T=$out/dectest
F=$out/files
rm -rf "$F"; mkdir -p "$F"
fail=0
pass=0
bad() { echo "FAIL: $*"; fail=$((fail + 1)); }
ff() { ffmpeg -v error -nostdin -y "$@" || bad "ffmpeg $*"; }

# 9.5 s stereo: tone, noise bursts, a stretch of silence and a stretch of identical channels.
src="aevalsrc=exprs='if(between(t,3,3.4),0,0.6*sin(2*PI*(200+40*t)*t)+0.05*(random(0)-0.5))|if(between(t,3,3.4),0,if(between(t,5,6),0.6*sin(2*PI*(200+40*t)*t),0.5*sin(2*PI*331*t)+0.3*(random(1)-0.5)*between(t,1,2)))':s=44100:d=9.5"
ff -f lavfi -i "$src" -c:a pcm_s16le "$F/s16.wav"
ff -f lavfi -i "$src" -c:a pcm_s24le "$F/s24.wav"
ff -f lavfi -i "$src" -c:a pcm_s32le "$F/s32.wav"
ff -f lavfi -i "$src" -c:a pcm_u8 "$F/u8.wav"
ff -f lavfi -i "$src" -c:a pcm_f32le "$F/f32.wav"
ff -f lavfi -i "$src" -c:a pcm_f64le "$F/f64.wav"
ff -f lavfi -i "$src" -c:a pcm_alaw "$F/alaw.wav"
ff -f lavfi -i "$src" -c:a pcm_mulaw "$F/ulaw.wav"
ff -i "$F/s24.wav" -c:a pcm_s24le -rf64 always "$F/rf64.wav"
ff -i "$F/s24.wav" -c:a pcm_s24le -f w64 "$F/s24.w64"
ff -i "$F/s16.wav" -ac 1 -c:a pcm_s16le "$F/mono.wav"
ff -i "$F/s16.wav" -ac 6 -c:a pcm_s24le "$F/six.wav"
ff -i "$F/s16.wav" -c:a pcm_s16be "$F/s16.aiff"
ff -i "$F/s24.wav" -c:a pcm_s24be "$F/s24.aiff"
ff -i "$F/s24.wav" -c:a pcm_s32be "$F/s32.aiff"
ff -i "$F/s24.wav" -c:a pcm_s8 "$F/s8.aiff"
ff -i "$F/s24.wav" -c:a pcm_f32be -f aiff "$F/f32.aifc"
ff -i "$F/s16.wav" -c:a pcm_s16le -f aiff "$F/sowt.aifc"
ff -i "$F/s16.wav" -c:a flac "$F/s16.flac"
ff -i "$F/s24.wav" -c:a flac -strict -2 "$F/s24.flac"
ff -i "$F/six.wav" -c:a flac "$F/six.flac"
ff -i "$F/s24.wav" -ar 192000 -sample_fmt s32 -bits_per_raw_sample 24 -c:a flac -strict -2 "$F/s24_192.flac"
ff -i "$F/s16.wav" -c:a flac -f ogg "$F/s16.oga"
ff -i "$F/s24.wav" -c:a flac -strict -2 -f ogg "$F/s24.oga"
flac -s -f --no-seektable -o "$F/noseek.flac" "$F/s16.wav" || bad "flac"
flac -s -f -8 -o "$F/flac8.flac" "$F/s24.wav" || bad "flac"
ff -i "$F/s16.wav" -c:a alac "$F/s16.m4a"
ff -i "$F/s24.wav" -c:a alac "$F/s24.m4a"
ff -i "$F/mono.wav" -c:a alac "$F/mono.m4a"
ff -i "$F/six.wav" -c:a alac "$F/six.m4a"
ff -i "$F/s24.wav" -ar 96000 -c:a alac -movflags +faststart "$F/s24_96.m4a"
if command -v afconvert >/dev/null; then
    afconvert -f m4af -d alac "$F/s16.wav" "$F/apple16.m4a" || bad afconvert
    afconvert -f m4af -d alac "$F/s24.wav" "$F/apple24.m4a" || bad afconvert
    afconvert -f m4af -d alac "$F/s32.wav" "$F/apple32.m4a" || bad afconvert
fi
ff -i "$F/s16.wav" -c:a wavpack "$F/s16.wv"
ff -i "$F/s24.wav" -c:a wavpack "$F/s24.wv"
ff -i "$F/s32.wav" -c:a wavpack "$F/s32.wv"
ff -i "$F/mono.wav" -c:a wavpack "$F/mono.wv"
if [ -n "${MAC:-}" ]; then
    ff -i "$F/s16.wav" -ar 8000 -c:a pcm_u8 "$F/u8src.wav"
    for c in 1000 2000 3000 4000 5000; do "$MAC" "$F/s16.wav" "$F/c$c.ape" -c$c >/dev/null 2>&1 || bad "mac $c"; done
    "$MAC" "$F/s24.wav" "$F/s24.ape" -c2000 >/dev/null 2>&1 || bad mac
    "$MAC" "$F/s24.wav" "$F/s24x.ape" -c4000 >/dev/null 2>&1 || bad mac
    "$MAC" "$F/mono.wav" "$F/mono.ape" -c3000 >/dev/null 2>&1 || bad mac
    "$MAC" "$F/u8src.wav" "$F/u8.ape" -c2000 >/dev/null 2>&1 || bad mac
fi

# 1. every file decodes to exactly what ffmpeg makes of it, and random seeks agree
for f in "$F"/*.wav "$F"/*.w64 "$F"/*.aiff "$F"/*.aifc "$F"/*.flac "$F"/*.oga "$F"/*.m4a "$F"/*.wv "$F"/*.ape; do
    [ -f "$f" ] || continue
    n=$(basename "$f")
    [ "$n" = u8src.wav ] && continue
    ffmpeg -v error -nostdin -y -i "$f" -f s32le -c:a pcm_s32le "$out/ref.raw" || { bad "ref $n"; continue; }
    info=$("$T" dump "$f" "$out/got.raw" 2>&1) || { bad "dump $n: $info"; continue; }
    # float files: ffmpeg rounds through another path, so allow one step of 2^-31
    case $n in f32.*) same="$T near" ;; *) same="cmp -s" ;; esac
    if $same "$out/ref.raw" "$out/got.raw"; then pass=$((pass + 1)); else bad "samples differ $n: $info"; fi
    seeks=200
    [ "$n" = c5000.ape ] && seeks=8 # 1280-tap filters are very slow under ASan
    s=$("$T" seek "$f" $seeks 2>&1) || { bad "seek $n: $s"; continue; }
    pass=$((pass + 1))
    printf '%-12s %s | %s\n' "$n" "$info" "$s"
    case $n in *.flac|*.oga)               # the same samples from a server that cannot jump
        s=$("$T" stream "$f" "$out/got.raw" 2>&1) && cmp -s "$out/ref.raw" "$out/got.raw" && pass=$((pass + 1)) || bad "stream $n: $s" ;;
    esac
done

# 2. gapless: two halves decoded one after the other are the whole, for the formats with packets
ff -i "$F/s16.wav" -af atrim=end_sample=200001 -c:a alac "$F/g1.m4a"
ff -i "$F/s16.wav" -af atrim=start_sample=200001 -c:a alac "$F/g2.m4a"
"$T" dump "$F/s16.wav" "$out/ref.raw" >/dev/null
"$T" dump "$F/g1.m4a" "$out/g1.raw" >/dev/null && "$T" dump "$F/g2.m4a" "$out/g2.raw" >/dev/null &&
    cat "$out/g1.raw" "$out/g2.raw" | cmp -s - "$out/ref.raw" && pass=$((pass + 1)) || bad "gapless join"

# 3. M4A trimming: an edit list (ffmpeg stream copy) and an iTunSMPB tag (added by hand)
ff -ss 1.01 -i "$F/s16.m4a" -c copy "$F/elst.m4a"
ffmpeg -v error -nostdin -y -i "$F/elst.m4a" -f s32le -c:a pcm_s32le "$out/ref.raw"
"$T" dump "$F/elst.m4a" "$out/got.raw" >"$out/elst.log" && cmp -s "$out/ref.raw" "$out/got.raw" &&
    "$T" seek "$F/elst.m4a" >/dev/null && pass=$((pass + 1)) || bad "edit list: $(cat "$out/elst.log")"
python3 -I - "$F/s16.m4a" "$F/smpb.m4a" <<'EOF' || bad "make smpb"
import struct, sys
d = bytearray(open(sys.argv[1], 'rb').read())
def box(t, body): return struct.pack('>I4s', 8 + len(body), t) + body
text = b' 00000000 00000840 000001CA 0000000000030000 00000000 00000000'
item = box(b'----', box(b'mean', bytes(4) + b'com.apple.iTunes') + box(b'name', bytes(4) + b'iTunSMPB')
           + box(b'data', struct.pack('>II', 1, 0) + text))
udta = box(b'udta', box(b'meta', bytes(4) + box(b'ilst', item)))
at = d.find(b'moov') - 4
size = struct.unpack('>I', d[at:at + 4])[0]
assert at + size == len(d), 'moov must be last'
# replace any udta ffmpeg wrote
u = d.find(b'udta', at)
if u >= 0:
    d[u:u + 4] = b'free'
d[at:at + 4] = struct.pack('>I', size + len(udta))
open(sys.argv[2], 'wb').write(d + udta)
EOF
"$T" dump "$F/s16.wav" "$out/ref.raw" >/dev/null
"$T" dump "$F/smpb.m4a" "$out/got.raw" >/dev/null
# 0x840 = 2112 frames of delay, 0x30000 = 196608 frames long, 8 bytes a frame
dd if="$out/ref.raw" bs=8 skip=2112 count=196608 2>/dev/null | cmp -s - "$out/got.raw" &&
    "$T" seek "$F/smpb.m4a" >/dev/null && pass=$((pass + 1)) || bad "iTunSMPB trim"

# 4. damaged and random input under ASan and UBSan, on short files so that many rounds fit
S=$F/small; mkdir -p "$S"
ff -i "$F/s16.wav" -af atrim=start_sample=40000:end_sample=61000,asetpts=PTS-STARTPTS -c:a pcm_s16le "$S/a.wav"
ff -i "$F/s24.wav" -af atrim=start_sample=40000:end_sample=61000,asetpts=PTS-STARTPTS -c:a pcm_s24le "$S/b.wav"
ff -i "$S/b.wav" -c:a pcm_s24le -rf64 always "$S/rf64.wav"
ff -i "$S/b.wav" -c:a pcm_s24le -f w64 "$S/a.w64"
ff -i "$S/b.wav" -c:a pcm_s24be "$S/a.aiff"
ff -i "$S/b.wav" -c:a pcm_f32be -f aiff "$S/a.aifc"
ff -i "$S/a.wav" -c:a flac "$S/a.flac"
ff -i "$S/b.wav" -c:a flac -strict -2 "$S/b.flac"
ff -i "$S/a.wav" -c:a flac -f ogg "$S/a.oga"
ff -i "$S/a.wav" -c:a alac "$S/a.m4a"
ff -i "$S/b.wav" -c:a alac -movflags +faststart "$S/b.m4a"
ff -i "$F/six.wav" -af atrim=end_sample=9000 -c:a alac "$S/six.m4a"
ff -i "$S/a.wav" -c:a wavpack "$S/a.wv"
ff -i "$S/b.wav" -c:a wavpack "$S/b.wv"
if [ -n "${MAC:-}" ]; then
    for c in 1000 2000 3000 4000 5000; do "$MAC" "$S/a.wav" "$S/c$c.ape" -c$c >/dev/null 2>&1 || bad "mac $c"; done
    "$MAC" "$S/b.wav" "$S/b.ape" -c2000 >/dev/null 2>&1 || bad mac
fi
for f in "$S"/*; do
    n=$(basename "$f")
    r=$rounds
    [ "$n" = c5000.ape ] && r=$((rounds / 20 + 1))
    if ASAN_OPTIONS=allocator_may_return_null=1 "$T" fuzz "$f" "$r" 7 >"$out/fuzz.log" 2>&1; then
        pass=$((pass + 1)); printf '%-12s %s\n' "$n" "$(tail -1 "$out/fuzz.log")"
    else
        cp "$out/fuzz.log" "$out/fuzz-$n.log"; bad "fuzz $n (see $out/fuzz-$n.log)"
    fi
done
dd if=/dev/urandom of="$F/rand.bin" bs=1k count=64 2>/dev/null
# random bytes behind every magic number
for m in 'RIFF....WAVEfmt ' 'FORM....AIFFCOMM' 'fLaC' 'OggS' '....ftypM4A ' 'MAC ' 'wvpk'; do
    { printf '%s' "$m"; cat "$F/rand.bin"; } >"$F/magic.bin"
    "$T" fuzz "$F/magic.bin" 500 11 >"$out/fuzz.log" 2>&1 && pass=$((pass + 1)) || bad "fuzz magic $m"
done

# 5. optional: real APE files (APE_SAMPLES=dir), against the SDK's own decoder. The
# "interim" files of FFmpeg's test set are left out: see docs/design/core/decode-lossless.md.
if [ -n "${APE_SAMPLES:-}" ] && [ -n "${MAC:-}" ]; then
    for f in "$APE_SAMPLES"/*.ape; do
        case $f in *interim*) continue ;; esac
        rm -f "$out/sdk.wav"
        "$MAC" "$f" "$out/sdk.wav" -d >/dev/null 2>&1 || continue # the SDK rejects it too
        "$T" info "$f" >/dev/null 2>&1 || { echo "not supported: $(basename "$f")"; continue; }
        ff -i "$out/sdk.wav" -f s32le -c:a pcm_s32le "$out/ref.raw"
        "$T" dump "$f" "$out/got.raw" >/dev/null && cmp -s "$out/ref.raw" "$out/got.raw" &&
            pass=$((pass + 1)) || bad "sample $(basename "$f")"
    done
fi

echo "passed $pass, failed $fail"
[ "$fail" = 0 ]
