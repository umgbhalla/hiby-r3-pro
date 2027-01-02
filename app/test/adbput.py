#!/usr/bin/env python3
"""Copy a file to the player over adb without getting stuck.

  uv run --with pyusb --with libusb-package app/test/adbput.py LOCAL REMOTE [--mode 755]

The player's USB driver sometimes freezes on a transfer, repeatably for the same bytes: one piece of
65536 bytes froze 4 times out of 4 while its first 65535 bytes went through. adb then hangs until the
cable is pulled. This sends pieces of 48 kB, and after a freeze resets the USB device from here and
sends that piece as two halves. REMOTE is replaced only after the whole file's md5 matches.
Large files travel compressed (xz, unpacked on the player with a 1 MiB window) through /tmp, which is RAM.
"""
import argparse, hashlib, lzma, os, subprocess, sys, tempfile, time

ADB = os.environ.get("ADB", os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                         "../../third_party/platform-tools-dl/platform-tools/adb"))
PIECE, TMP = 48 * 1024, "/tmp/.adbput"
resets = 0


def adb(*a, t=10):
    try:
        r = subprocess.run([ADB, *a], capture_output=True, text=True, timeout=t)
        return r.returncode, r.stdout.replace("\r", "").strip()
    except subprocess.TimeoutExpired:
        return 124, ""


def reset():
    global resets
    resets += 1
    adb("kill-server", t=5)
    import usb.core, libusb_package
    d = usb.core.find(idVendor=0x18D1, idProduct=0xD002, backend=libusb_package.get_libusb1_backend())
    if d is None:
        sys.exit("player not on USB")
    d.reset()
    time.sleep(3)
    adb("start-server")
    for _ in range(10):
        if adb("shell", "echo up", t=4)[1] == "up":
            return
        time.sleep(1)
    sys.exit("player did not come back after a USB reset")


def q(s):
    return "'" + s.replace("'", "'\\''") + "'"


def send(data, done, part):
    """Appends data to part, which holds done bytes."""
    with tempfile.NamedTemporaryFile() as f:
        f.write(data)
        f.flush()
        if adb("push", f.name, TMP, t=6 + len(data) // 20000)[0] == 0:
            size = adb("shell", f"[ $(wc -c < {TMP}) = {len(data)} ] && [ $(wc -c < {q(part)}) = {done} ] && "
                                f"cat {TMP} >> {q(part)}; wc -c < {q(part)}")[1]
            if size == str(done + len(data)):
                return
    reset()
    size = adb("shell", f"wc -c < {q(part)}")[1]
    if size == str(done + len(data)):
        return                                      # it had arrived after all
    if size != str(done):
        sys.exit(f"{part}: expected {done} bytes, found {size}")
    if len(data) < 2:
        sys.exit("gave up")
    h = len(data) // 2
    send(data[:h], done, part)
    send(data[h:], done + h, part)


def main():
    p = argparse.ArgumentParser()
    p.add_argument("local"), p.add_argument("remote"), p.add_argument("--mode", default="644")
    a = p.parse_args()
    data, part = open(a.local, "rb").read(), a.remote + ".part"
    want, full, final = hashlib.md5(data).hexdigest(), len(data), part
    if full > 200000:
        packed = lzma.compress(data, check=lzma.CHECK_CRC32, filters=[{"id": lzma.FILTER_LZMA2, "preset": 9, "dict_size": 1 << 20}])
        if len(packed) < full * 0.9:
            data, part = packed, "/tmp/.adbput.xz"
    if adb("shell", "echo up", t=5)[1] != "up":
        reset()
    adb("shell", f"mkdir -p {q(os.path.dirname(a.remote))}; : > {q(part)}")
    for i in range(0, len(data), PIECE):
        send(data[i:i + PIECE], i, part)
    if part != final:
        adb("shell", f"rm -f {TMP}; xz -dc {part} > {q(final)}; rm -f {part}", t=120)
        part = final
    got = adb("shell", f"rm -f {TMP}; md5sum < {q(part)} | cut -c1-32", t=60)[1]
    if got != want:
        sys.exit(f"md5 differs: {got} {want}")
    if adb("shell", f"chmod {a.mode} {q(part)} && mv {q(part)} {q(a.remote)} && sync && echo ok", t=60)[1] != "ok":
        sys.exit("could not put the file in place")
    print(f"{a.remote}: {full} bytes ({len(data)} sent), {resets} USB resets")


main()
