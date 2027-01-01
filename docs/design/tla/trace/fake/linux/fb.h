/* Only what hiby_display.c asks for, so that the trace programs build on a Mac too. */
#pragma once
#include <stdint.h>
#define FBIOGET_VSCREENINFO 0x4600
#define FBIOGET_FSCREENINFO 0x4602
struct fb_var_screeninfo { uint32_t xres, yres, bits_per_pixel; };
struct fb_fix_screeninfo { uint32_t smem_len, line_length; };
