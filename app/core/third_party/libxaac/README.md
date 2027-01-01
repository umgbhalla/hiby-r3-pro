# libxaac

- Source: https://github.com/ittiam-systems/libxaac
- Commit: 2fbadd57bca46693b7a077bcf1513131106d960c
- Licence: Apache 2.0 (LICENSE, NOTICE)
- Used by: app/core/decode_lossy

Copied: common/, decoder/ (with drc_src/), decoder/generic/ixheaacd_qmf_dec_generic.c and decoder/x86/ixheaacd_function_selector_x86.c. The x86 selector is plain C; the generic one of this commit has function pointers that do not match their functions.

Not copied: MPEG Surround (ixheaacd_mps_*, ld_mps), USAC (acelp, arith_dec, avq, lpc, lpc_dec, tcx, fwd_alias, usac_ec) and the eSBR transposer (hbe). No upstream file is edited.

Added: decoder/hiby_stubs.c (ours), which stands in for the symbols of the files left out. aac.c refuses every object type other than AAC Main, LC, LTP and HE-AAC v1/v2.

build.flags:
- -Dmemset=dec_xmemset (in decode_lossy/aac.c): large clears skip pages that are already zero.
- -fno-sanitize=shift: the fixed-point code shifts into and past the sign bit.
- -U__ARM_NEON__: otherwise the generic QMF file compiles to nothing on an Arm host.
