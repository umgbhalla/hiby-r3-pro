#!/usr/bin/env python3
"""Makes the library's test files in <out>. Hand-made bytes for the corner cases; ffmpeg and
cjpeg, when present, write independent real files. Usage: python3 -I gen_files.py <out>"""
import base64, os, shutil, struct, subprocess, sys, zlib

OUT = sys.argv[1]
shutil.rmtree(OUT, ignore_errors=True)
M = os.path.join(OUT, "music")

def put(rel, data):
    p = os.path.join(M, rel)
    os.makedirs(os.path.dirname(p), exist_ok=True)
    with open(p, "wb") as f:
        f.write(data)
    return p

def be32(v): return struct.pack(">I", v)
def le32(v): return struct.pack("<I", v)
def syncsafe(v): return bytes([(v >> 21) & 127, (v >> 14) & 127, (v >> 7) & 127, v & 127])

# ---- pictures: left half red, right half blue, 16:12 so the crop is visible ----
def pixels(w, h):
    return [[(255, 0, 0) if x < w // 2 else (0, 0, 255) for x in range(w)] for y in range(h)]

def png(w, h):
    raw = b"".join(b"\x00" + bytes(c for px in row for c in px) for row in pixels(w, h))
    def chunk(t, d): return be32(len(d)) + t + d + be32(zlib.crc32(t + d))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b""))

def bmp(w, h):
    stride = (w * 3 + 3) & ~3
    body = b""
    for row in reversed(pixels(w, h)):
        line = b"".join(bytes((b, g, r)) for r, g, b in row)
        body += line + bytes(stride - len(line))
    return b"BM" + struct.pack("<IHHI", 54 + len(body), 0, 0, 54) + struct.pack("<IiiHHIIiiII", 40, w, h, 1, 24, 0, len(body), 0, 0, 0, 0) + body

def put_root(name, data):
    p = os.path.join(OUT, name)
    os.makedirs(OUT, exist_ok=True)
    with open(p, "wb") as f:
        f.write(data)
    return p

put_root("pic.png", png(640, 480))
put_root("pic.bmp", bmp(320, 240))
ppm = put_root("pic.ppm", b"P6\n640 480\n255\n" + bytes(c for row in pixels(640, 480) for px in row for c in px))
big = put_root("big.ppm", b"P6\n2048 1536\n255\n" + bytes(c for row in pixels(2048, 1536) for px in row for c in px))
cj = shutil.which("cjpeg")
if cj:
    for name, args, src in (("base.jpg", ["-baseline"], ppm), ("prog.jpg", ["-progressive"], ppm),
                            ("progbig.jpg", ["-progressive"], big), ("big444.jpg", ["-baseline", "-sample", "1x2,1x2,1x2"], big),
                            ("big420.jpg", ["-baseline", "-sample", "2x2,1x2,1x2"], big), ("gray.jpg", ["-grayscale"], ppm),
                            # as ffmpeg writes 4:4:4 and 4:2:2: legal, but tjpgd refuses chroma that is not 1x1
                            ("j444.jpg", ["-baseline", "-sample", "1x2,1x2,1x2"], ppm),
                            ("j422.jpg", ["-baseline", "-sample", "2x2,1x2,1x2"], ppm)):
        subprocess.run([cj, "-quality", "90", *args, "-outfile", os.path.join(OUT, name), src], check=True)

# ---- MP3: MPEG1 layer III 128 kbit/s 44.1 kHz frames of zeros, 417 bytes each ----
FRAME = b"\xff\xfb\x90\x00" + bytes(413)
AUDIO = FRAME * 100

def id3_frame(fid, body, ver=3):
    return fid + (syncsafe(len(body)) if ver == 4 else be32(len(body))) + b"\x00\x00" + body

def id3(frames, ver=3, flags=0):
    body = b"".join(frames)
    return b"ID3" + bytes([ver, 0, flags]) + syncsafe(len(body)) + body

def latin(fid, text, codec): return id3_frame(fid, b"\x00" + text.encode(codec))

def id3v1(title, artist, album, track, genre, codec):
    f = lambda s, n: s.encode(codec)[:n].ljust(n, b"\x00")
    return b"TAG" + f(title, 30) + f(artist, 30) + f(album, 30) + b"1999" + bytes(28) + b"\x00" + bytes([track, genre])

for d, codec, title, artist, album in (
        ("Legacy/GBK", "gbk", "月亮代表我的心", "邓丽君", "经典歌曲"),
        ("Legacy/SJIS", "cp932", "さくらのうた", "テスト楽団", "春の歌"),
        ("Legacy/CP1251", "cp1251", "Группа крови", "Кино", "Звезда по имени Солнце"),
        ("Legacy/Latin", "latin-1", "Für Élise", "Björk", "Señor Café")):
    put(d + "/song.mp3", id3([latin(b"TIT2", title, codec), latin(b"TPE1", artist, codec), latin(b"TALB", album, codec)]) + AUDIO)
    put(d + "/v1only.mp3", AUDIO + id3v1(title, artist, album, 7, 17, codec))

apic = b"\x00image/png\x00\x03cover\x00" + png(64, 48)
put("Tagged/v23.mp3", id3([
    id3_frame(b"TIT2", b"\x01" + "Twenty Three \u00e9".encode("utf-16")),
    id3_frame(b"TPE1", b"\x03The Testers"), id3_frame(b"TALB", b"\x03Art Album"),
    id3_frame(b"TPE2", b"\x03The Testers"), id3_frame(b"TCON", b"\x00(17)"),
    id3_frame(b"TRCK", b"\x003/12"), id3_frame(b"TPOS", b"\x001/2"), id3_frame(b"TYER", b"\x002001"),
    id3_frame(b"TXXX", b"\x00replaygain_track_gain\x00-6.50 dB"),
    id3_frame(b"TXXX", b"\x00replaygain_track_peak\x000.5"),
    id3_frame(b"USLT", b"\x03eng\x00[00:02.00]second\n[00:01.00]first"),
    id3_frame(b"APIC", apic)]) + AUDIO)
put("Tagged/v24.mp3", id3([id3_frame(b"TIT2", b"\x03Twenty Four", 4), id3_frame(b"TPE1", b"\x03The Testers", 4),
                           id3_frame(b"TALB", b"\x03Art Album", 4), id3_frame(b"TRCK", b"\x034", 4),
                           id3_frame(b"TDRC", b"\x032004-05-06", 4), id3_frame(b"APIC", apic, 4)], ver=4) + AUDIO)
# albums in the order of their artists: one folder for test_by_artist alone
for i, (artist, album, year, who) in enumerate((
        ("Beta Band", "Zoo", "1999", ""), ("Beta Band", "Alpha", "2005", ""), ("Beta Band", "Mid", "", ""),
        ("amber", "One", "2010", ""), ("2 Tone", "Ska", "1980", ""), ("Кино", "Ночь", "1986", ""), ("", "Lost", "1970", ""),
        ("Zora", "Mix", "2001", "Various"), ("Abel", "Mix", "1990", "Various"), ("Various", "New", "1995", ""))):
    put("../sorted/%02d.mp3" % i, id3([id3_frame(k, b"\x03" + v.encode(), 4) for k, v in (
        (b"TIT2", "S%d" % i), (b"TPE1", artist), (b"TALB", album), (b"TDRC", year), (b"TPE2", who)) if v], ver=4) + AUDIO)
put("../sorted/card.m3u8", "00.mp3\n01.mp3\n".encode())
# one artist, spelled in three ways, and two whose numbers only look alike
for i, (artist, album, year) in enumerate((("Motorhead", "Zulu", "1970"), ("Motörhead", "Alpha", "1985"), ("MOTORHEAD", "Mike", "2000"),
                                           ("Unit 7", "Late", "1999"), ("Unit 07", "Later", "2001"), ("UNIT 7", "Early", "1990"))):
    put("../spelled/%02d.mp3" % i, id3([id3_frame(k, b"\x03" + v.encode(), 4) for k, v in (
        (b"TIT2", "S%d" % i), (b"TPE1", artist), (b"TALB", album), (b"TDRC", year))], ver=4) + AUDIO)

# whole-tag unsynchronisation (2.3): every ff 00.. pair gets a stuffed zero
pic = png(32, 32)
body = id3_frame(b"TIT2", b"\x00Unsynced") + id3_frame(b"APIC", b"\x00image/bmp\x00\x03\x00" + bmp(32, 24))
stuffed = body.replace(b"\xff\x00", b"\xff\x00\x00").replace(b"\xff\xe0", b"\xff\x00\xe0").replace(b"\xff\xff", b"\xff\x00\xff\x00")
put("Tagged/unsync.mp3", b"ID3\x03\x00\x80" + syncsafe(len(stuffed)) + stuffed + AUDIO)

# ---- APE with APEv2, DSF, DFF, RIFF INFO ----
def apev2(items, art=None):
    body = b""
    for k, v in items:
        body += le32(len(v.encode())) + le32(0) + k.encode() + b"\x00" + v.encode()
    n = len(items)
    if art:
        val = b"cover.png\x00" + art
        body += le32(len(val)) + le32(2) + b"Cover Art (Front)\x00" + val
        n += 1
    return body + b"APETAGEX" + le32(2000) + le32(len(body) + 32) + le32(n) + le32(0) + bytes(8)

desc = b"MAC " + struct.pack("<HHIIIIIII", 3990, 0, 52, 24, 0, 0, 0, 0, 0) + bytes(16)
hdr = struct.pack("<HHIIIHHI", 2000, 0, 73728 * 4, 44100, 2, 16, 2, 44100)
put("Formats/monkey.ape", desc + hdr + bytes(4000) + apev2([("Title", "Monkey"), ("Artist", "Apes"), ("Album", "Jungle"), ("Track", "2")], png(48, 48)))

id3dsf = id3([id3_frame(b"TIT2", b"\x03DSF Title"), id3_frame(b"TPE1", b"\x03One Bit")])
data = bytes([0x69]) * 8192
fmt = b"fmt " + struct.pack("<QIIIIIIQII", 52, 1, 0, 2, 2, 2822400, 1, 2822400 * 2, 4096, 0)
chunk = b"data" + struct.pack("<Q", 12 + len(data)) + data
meta = 28 + len(fmt) + len(chunk)
put("Formats/one.dsf", b"DSD " + struct.pack("<QQQ", 28, meta + len(id3dsf), meta) + fmt + chunk + id3dsf)

def dch(t, d): return t + struct.pack(">Q", len(d)) + d + (b"\x00" if len(d) & 1 else b"")
prop = dch(b"PROP", b"SND " + dch(b"FS  ", be32(2822400)) + dch(b"CHNL", struct.pack(">H", 2) + b"SLFTSRGT"))
diin = dch(b"DIIN", dch(b"DIAR", be32(6) + b"DFFman") + dch(b"DITI", be32(8) + b"DFF song"))
put("Formats/two.dff", dch(b"FRM8", b"DSD " + prop + dch(b"DSD ", bytes([0x69]) * 70560) + diin))

def wav(frames, extra=b""):
    body = b"WAVEfmt " + le32(16) + struct.pack("<HHIIHH", 1, 2, 44100, 176400, 4, 16) + b"data" + le32(frames * 4) + bytes(frames * 4) + extra
    return b"RIFF" + le32(len(body)) + body

def info(fields):
    body = b"INFO"
    for k, v in fields:
        d = v + b"\x00"
        body += k + le32(len(d)) + d + (b"\x00" if len(d) & 1 else b"")
    return b"LIST" + le32(len(body)) + body

put("Formats/info.wav", wav(44100, info([(b"INAM", "Riff Song".encode()), (b"IART", "Кино".encode("cp1251")),
                                        (b"IPRD", b"Riff Album"), (b"ITRK", b"5")])))

# ---- CUE with one big WAV, GBK text, and an embedded-art folder ----
put("Cue/Album/CDImage.wav", wav(44100 * 30))
put("Cue/Album/CDImage.cue", ('PERFORMER "刘德华"\r\nTITLE "忘情水"\r\nREM DATE 1994\r\nFILE "CDImage.flac" WAVE\r\n'
    '  TRACK 01 AUDIO\r\n    TITLE "第一首歌"\r\n    INDEX 01 00:00:00\r\n'
    '  TRACK 02 AUDIO\r\n    TITLE "第二首歌"\r\n    INDEX 00 00:09:00\r\n    INDEX 01 00:10:00\r\n'
    '  TRACK 03 AUDIO\r\n    TITLE "第三首歌"\r\n    INDEX 01 00:20:37\r\n').encode("gbk"))
put("Cue/Album/folder.bmp", bmp(100, 100))
put("Cue/Album/cover.png", png(200, 200))

# ---- lengths that are easy to get wrong ----
# no Xing header, and the first five seconds are 32 kbit/s, as silence is in a file with a variable bit rate: 52.2 s
put("Lengths/vbr.mp3", (b"\xff\xfb\x10\x00" + bytes(100)) * 200 + (b"\xff\xfb\xb0\x00" + bytes(622)) * 1800)
# a recorder that was switched off: the size in the data chunk is 0. 2 s
put("Lengths/cut.wav", wav(0) + bytes(88200 * 4))

def atom(t, *d): return be32(8 + sum(map(len, d))) + t + b"".join(d)
def trak(handler, scale, dur, entry):
    return atom(b"trak", atom(b"mdia", atom(b"mdhd", bytes(12) + be32(scale) + be32(dur) + bytes(4)),
                              atom(b"hdlr", bytes(8) + handler + bytes(13)),
                              atom(b"minf", atom(b"stbl", atom(b"stsd", bytes(4) + be32(1) + entry)))))
alac = atom(b"alac", bytes(4) + be32(4096) + bytes([0, 16, 40, 10, 14, 2, 0, 255]) + bytes(8) + be32(44100))
sound = atom(b"alac", bytes(6) + b"\x00\x01" + bytes(8) + struct.pack(">HHHHI", 2, 16, 0, 0, 44100 << 16), alac)
# the sound is 10 s. The chapter names beside it have a clock of their own, and say 100 s
put("Lengths/chapters.m4a", atom(b"ftyp", b"M4A " + bytes(4)) + atom(b"moov", atom(b"mvhd", bytes(12) + be32(1000) + be32(100000) + bytes(80)),
    trak(b"soun", 44100, 441000, sound), trak(b"text", 1000, 100000, atom(b"text", bytes(40)))) + atom(b"mdat", bytes(100)))

# ---- names and ids ----
# "omar jackson" and "tina thornby" have the same 32-bit hash
for who in ("Omar Jackson", "Tina Thornby"):
    put("Twins/%s.mp3" % who, id3([id3_frame(b"TIT2", b"\x03Song of " + who.encode()), id3_frame(b"TPE1", b"\x03" + who.encode())]) + AUDIO)
put("Hash/#1 hit.wav", wav(441))
put("Hash/ lead.wav", wav(441))
put("Cue/Twice/twice.wav", wav(44100 * 4))      # two tracks that begin at the same place
put("Cue/Twice/twice.cue", b'TITLE "Twice"\r\nFILE "twice.wav" WAVE\r\n  TRACK 01 AUDIO\r\n    TITLE "Same A"\r\n    INDEX 01 00:00:00\r\n'
    b'  TRACK 02 AUDIO\r\n    TITLE "Same B"\r\n    INDEX 01 00:02:00\r\n  TRACK 03 AUDIO\r\n    TITLE "Same C"\r\n    INDEX 01 00:02:00\r\n')

# ---- natural order, playlists, lyrics, junk ----
for i in (1, 2, 10):
    put("Natural/Track %d.wav" % i, wav(4410))
put("Natural/Track 2.lrc", b"[ar:x]\n[offset:+500]\n[00:10.00][00:20.00]twice\n[00:15.5]once\n")
put("Natural/list.m3u", "#EXTM3U\r\n#EXTINF:1,x\r\nTrack 10.wav\r\n..\\Natural\\Track 1.wav\r\nmissing.wav\r\n".encode())
put("Junk/empty.mp3", b"")
put("Junk/random.flac", os.urandom(5000))
put("Junk/trunc.m4a", be32(32) + b"ftypM4A " + bytes(20) + be32(1000000) + b"moov")
put("Junk/notes.txt", b"not music")
put("Junk/.hidden.mp3", AUDIO)
put("System Volume Information/x.mp3", AUDIO)
put("Deep/1/2/3/4/5/6/7/8/9/ten.wav", wav(100))
put("Deep/1/2/3/4/5/6/7/8/9/10/eleven.wav", wav(100))

# ---- real files from ffmpeg ----
ff = shutil.which("ffmpeg")
if ff:
    real = os.path.join(M, "Real")
    os.makedirs(real, exist_ok=True)
    for name, codec in (("a.flac", "flac"), ("b.ogg", "vorbis"), ("c.opus", "libopus"), ("d.m4a", "aac"),
                        ("e.m4a", "alac"), ("f.mp3", "libmp3lame"), ("g.aiff", "pcm_s16be"), ("h.wv", "wavpack")):
        cmd = [ff, "-nostdin", "-v", "error", "-f", "lavfi", "-i", "sine=duration=3:sample_rate=48000"]
        art = name in ("a.flac", "d.m4a", "f.mp3")
        if art:
            cmd += ["-i", os.path.join(OUT, "pic.png"), "-map", "0:a", "-map", "1:v", "-c:v", "copy", "-disposition:v", "attached_pic"]
        cmd += ["-c:a", codec, "-ac", "2"] + (["-strict", "-2"] if codec == "vorbis" else [])
        for k, v in (("title", "Real " + name), ("artist", "FFmpeg"), ("album", "Generated"), ("track", "4"),
                     ("genre", "Jazz"), ("composer", "Nobody")):
            cmd += ["-metadata", "%s=%s" % (k, v)]
        r = subprocess.run(cmd + [os.path.join(real, name)], capture_output=True)
        if r.returncode:
            print("ffmpeg cannot write", name, file=sys.stderr)
            if os.path.exists(os.path.join(real, name)):
                os.remove(os.path.join(real, name))

# an Ogg Vorbis picture is a base64 FLAC picture block in a comment
def ogg_page(serial, seq, packets, flags, granule):
    segs, body = [], b""
    for p in packets:
        n = len(p)
        segs += [255] * (n // 255) + [n % 255]
        body += p
    assert len(segs) <= 255
    return b"OggS\x00" + bytes([flags]) + struct.pack("<qIII", granule, serial, seq, 0) + bytes([len(segs)]) + bytes(segs) + body

p = png(40, 40)
block = be32(3) + be32(9) + b"image/png" + be32(0) + be32(40) + be32(40) + be32(24) + be32(0) + be32(len(p)) + p
comments = [b"TITLE=Ogg Picture", b"ARTIST=Xiph", b"METADATA_BLOCK_PICTURE=" + base64.b64encode(block)]
vc = b"\x03vorbis" + le32(4) + b"test" + le32(len(comments)) + b"".join(le32(len(c)) + c for c in comments) + b"\x01"
ident = b"\x01vorbis" + le32(0) + b"\x02" + le32(44100) + bytes(12) + b"\xb8\x01"
put("Formats/pic.ogg", ogg_page(7, 0, [ident], 2, 0) + ogg_page(7, 1, [vc], 0, 0) + ogg_page(7, 2, [bytes(100)], 4, 88200))
