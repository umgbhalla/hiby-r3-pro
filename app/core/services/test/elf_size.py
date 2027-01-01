# Adds up code, constants, data and zeroed memory of MIPS object files. Usage: elf_size.py *.o
import struct
import sys

total = [0, 0, 0]
for path in sys.argv[1:]:
    b = open(path, "rb").read()
    shoff, = struct.unpack_from("<I", b, 32)
    size, count, _ = struct.unpack_from("<HHH", b, 46)
    t = [0, 0, 0]
    for i in range(count):
        _, kind, flags, _, _, n = struct.unpack_from("<6I", b, shoff + i * size)
        if flags & 2:                                   # takes memory
            t[2 if kind == 8 else 1 if flags & 1 else 0] += n
    total = [x + y for x, y in zip(total, t)]
    print("%-18s %7d %6d %6d" % (path.split("/")[-1].replace(".c.o", ""), *t))
print("%-18s %7d %6d %6d" % ("all", *total))
