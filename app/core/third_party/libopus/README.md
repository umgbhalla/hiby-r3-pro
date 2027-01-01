# libopus

- Source: https://github.com/xiph/opus
- Commit: 22244de5a79bd1d6d623c32e72bf1954b56235be (v1.6.1)
- Licence: BSD 3-clause (COPYING)
- Used by: app/core/decode_lossy

Copied: public headers (moved from include/ to this directory), celt/, the decoder files of silk/, src/opus.c, src/opus_decoder.c, src/extensions.c and the src headers. No DNN code, no multistream. Sources unchanged.

Built fixed point with 24-bit output. build.flags has -U__mips: the MIPS assembly of this release uses a register constraint that clang rejects, so the C code is used.
