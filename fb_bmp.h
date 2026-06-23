#ifndef FB_BMP_H
#define FB_BMP_H

#include <stdint.h>

/* 按屏的 bpp/stride 把 24/32 位 BMP 画到 /dev/fb0（mmap），避免 write 花屏 */
int fb_draw_bmp(int fb_fd, const char *path);

/* 在LCD上显示文字（使用内置8x16点阵字体） */
int fb_draw_text(int fb_fd, int x, int y, const char *text, uint32_t color);

/* 清除屏幕指定区域 */
void fb_clear_area(int fb_fd, int x, int y, int w, int h, uint32_t color);

#endif
