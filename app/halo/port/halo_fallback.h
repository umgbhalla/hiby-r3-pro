// Letters our baked fonts do not have: Chinese, Japanese, Korean, Thai, Greek, Cyrillic and more. They are drawn from the fonts
// that the stock firmware leaves in /usr/resource/fonts, kept in a small cache, and work in every halo_text call.
#pragma once
#ifdef __cplusplus
extern "C" {
#endif
void halo_fallback_init(void);          // call once before the first frame. HIBY_FONT_DIR overrides the folder (tests)
unsigned halo_fallback_drawn(void);     // letters rasterised so far (diagnostics, tests)
#ifdef __cplusplus
}
#endif
