/* Ours: builds stb_image for progressive JPEG only, every allocation capped by core/library. */
#include <stddef.h>

void *lib_img_alloc(size_t n);
void *lib_img_realloc(void *p, size_t n);
void  lib_img_free(void *p);

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STBI_NO_SIMD
#define STBI_MAX_DIMENSIONS 4096
#define STBI_MALLOC(n)     lib_img_alloc(n)
#define STBI_REALLOC(p, n) lib_img_realloc(p, n)
#define STBI_FREE(p)       lib_img_free(p)
#include "stb_image.h"

unsigned char *lib_stbi_jpeg(const unsigned char *buf, int len, int *w, int *h)
{
    int n = 0;
    return stbi_load_from_memory(buf, len, w, h, &n, 3);
}
