// Letters our baked fonts do not have: ui-heros for Latin/Vietnamese, cut ui-arimo for Greek/Cyrillic/signs,
// and the player's own fonts in /usr/resource/fonts for Chinese, Japanese, Korean and Thai. Kept in a small cache;
// works in every halo_text call.
#pragma once
#ifdef __cplusplus
extern "C" {
#endif
void halo_fallback_init(void);          // call once before the first frame. HIBY_FONT_DIR overrides the folder (tests)
unsigned halo_fallback_drawn(void);     // letters rasterised so far (diagnostics, tests)
#ifdef __cplusplus
}
#endif
