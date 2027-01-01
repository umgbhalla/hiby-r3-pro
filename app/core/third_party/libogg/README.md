# libogg

- Source: https://github.com/xiph/ogg
- Commit: be05b13e98b048f0b5a0f5fa8ce514d56db5f822 (v1.3.6)
- Licence: BSD 3-clause (COPYING)
- Used by: app/core/decode_lossy

Copied: src/framing.c, src/bitwise.c, src/crctable.h, include/ogg/ogg.h, include/ogg/os_types.h.

Changes:
- ogg/os_types.h: _ogg_malloc, _ogg_calloc, _ogg_realloc and _ogg_free point to decode_lossy/heap.c. libogg and libvorbis therefore only run inside an Ogg decoder.
- ogg/config_types.h: written for this project (upstream generates it).
