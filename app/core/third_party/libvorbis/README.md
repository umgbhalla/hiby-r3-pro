# libvorbis

- Source: https://github.com/xiph/vorbis
- Commit: 0657aee69dec8508a0011f47f3b69d7538e9d262 (v1.3.7)
- Licence: BSD 3-clause (COPYING)
- Used by: app/core/decode_lossy

Copied: vorbis/codec.h and the parts of lib/ a decoder links against, with their headers and tables. No vorbisfile, no vorbisenc. Unchanged.

build.flags turns off the UBSan "shift-base" check: sharedbook.c shifts into the sign bit.
