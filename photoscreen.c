#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/mman.h>
#include <sys/ioctl.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdint.h>
#include <linux/fb.h>
#include <linux/input.h>

#include "fb_bmp.h"

#define LCD_W 800
#define LCD_H 480
#define TS_MAX_X 1024
#define TS_MAX_Y 600

/* 退出按钮区域 - 小尺寸 */
#define EXIT_BTN_X 5
#define EXIT_BTN_Y 5
#define EXIT_BTN_W 60
#define EXIT_BTN_H 60

static int g_lcd_fd = -1;
static void *g_fb_mem = NULL;
static struct fb_var_screeninfo g_vinfo;
static struct fb_fix_screeninfo g_finfo;

/* 初始化帧缓冲 */
static int init_framebuffer(void)
{
    if (ioctl(g_lcd_fd, FBIOGET_VSCREENINFO, &g_vinfo) < 0)
        return -1;
    if (ioctl(g_lcd_fd, FBIOGET_FSCREENINFO, &g_finfo) < 0)
        return -1;

    size_t mapsize = g_finfo.smem_len;
    if (mapsize < (size_t)g_vinfo.yres_virtual * (size_t)g_finfo.line_length)
        mapsize = (size_t)g_vinfo.yres_virtual * (size_t)g_finfo.line_length;

    g_fb_mem = mmap(NULL, mapsize, PROT_READ | PROT_WRITE, MAP_SHARED, g_lcd_fd, 0);
    if (g_fb_mem == MAP_FAILED)
        return -1;

    return 0;
}

/* 画一个像素点 */
static void draw_pixel(int x, int y, uint32_t color)
{
    if (x < 0 || x >= LCD_W || y < 0 || y >= LCD_H)
        return;

    if (g_vinfo.bits_per_pixel == 32) {
        uint32_t *pixel = (uint32_t *)((uint8_t *)g_fb_mem +
                                       y * g_finfo.line_length + x * 4);
        *pixel = color;
    } else if (g_vinfo.bits_per_pixel == 16) {
        uint16_t r = (color >> 16) & 0xFF;
        uint16_t g = (color >> 8) & 0xFF;
        uint16_t b = color & 0xFF;
        uint16_t pixel = ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
        uint16_t *p = (uint16_t *)((uint8_t *)g_fb_mem +
                                   y * g_finfo.line_length + x * 2);
        *p = pixel;
    }
}

/* 画填充矩形 */
static void draw_rect(int x, int y, int w, int h, uint32_t color)
{
    for (int dy = 0; dy < h; dy++) {
        for (int dx = 0; dx < w; dx++) {
            draw_pixel(x + dx, y + dy, color);
        }
    }
}

/* 画左箭头（用于退出/返回） */
static void draw_exit_arrow(int cx, int cy, int size, uint32_t color)
{
    /* 画三角形箭头部分 */
    for (int i = 0; i < size; i++) {
        for (int j = 0; j < size - i; j++) {
            draw_pixel(cx - size + i, cy - (size - i) + j, color);
        }
    }

    /* 画箭头尾部（横线） */
    for (int i = 0; i < size; i++) {
        draw_pixel(cx + i, cy, color);
    }
}

/* 在LCD上显示退出按钮图标 */
static void show_exit_button(void)
{
    /* 半透明黑色背景 */
    draw_rect(EXIT_BTN_X, EXIT_BTN_Y, EXIT_BTN_W, EXIT_BTN_H, 0xAA000000);

    /* 白色边框 */
    draw_rect(EXIT_BTN_X, EXIT_BTN_Y, EXIT_BTN_W, 2, 0xFFFFFFFF);
    draw_rect(EXIT_BTN_X, EXIT_BTN_Y, 2, EXIT_BTN_H, 0xFFFFFFFF);
    draw_rect(EXIT_BTN_X, EXIT_BTN_Y + EXIT_BTN_H - 2, EXIT_BTN_W, 2, 0xFFFFFFFF);
    draw_rect(EXIT_BTN_X + EXIT_BTN_W - 2, EXIT_BTN_Y, 2, EXIT_BTN_H, 0xFFFFFFFF);

    /* 画左箭头 - 与游戏一致 */
    int cx = EXIT_BTN_X + EXIT_BTN_W / 2 + 5;
    int cy = EXIT_BTN_Y + EXIT_BTN_H / 2;

    /* 箭头横线 */
    for (int i = 0; i < 12; i++)
        draw_rect(cx - 12 + i, cy - 4, 1, 8, 0xFFFFFFFF);

    /* 箭头三角形部分 */
    for (int i = 0; i < 12; i++) {
        for (int j = 0; j < 12 - i; j++) {
            draw_pixel(cx - 12 - i, cy - 6 + j, 0xFFFFFFFF);
        }
    }
}

/* 尝试加载退出图标BMP，如果没有则画图标 */
static int show_exit_icon(void)
{
    /* 先尝试加载BMP图标 */
    if (access("res/exit.bmp", R_OK) == 0) {
        return fb_draw_bmp(g_lcd_fd, "res/exit.bmp");
    }
    if (access("exit.bmp", R_OK) == 0) {
        return fb_draw_bmp(g_lcd_fd, "exit.bmp");
    }
    /* 没有BMP则画图标 */
    show_exit_button();
    return 0;
}

static int show_bmp_on_lcd(const char *bmp_name)
{
    int ret = fb_draw_bmp(g_lcd_fd, bmp_name);
    if (ret == 0) {
        /* 显示背景图片后，再画退出按钮 */
        show_exit_button();
    }
    return ret;
}

static int read_touch_xy(int ts_fd, int *x, int *y)
{
    struct input_event ev;
    int raw_x = -1;
    int raw_y = -1;

    while (1)
    {
        if (read(ts_fd, &ev, sizeof(ev)) != sizeof(ev))
        {
            continue;
        }

        if (ev.type == EV_ABS && ev.code == ABS_X)
        {
            raw_x = ev.value;
        }
        else if (ev.type == EV_ABS && ev.code == ABS_Y)
        {
            raw_y = ev.value;
        }
        else if (ev.type == EV_KEY && ev.code == BTN_TOUCH && ev.value == 0)
        {
            if (raw_x < 0 || raw_y < 0)
            {
                continue;
            }

            *x = raw_x * LCD_W / TS_MAX_X;
            *y = raw_y * LCD_H / TS_MAX_Y;

            if (*x < 0)
                *x = 0;
            if (*x >= LCD_W)
                *x = LCD_W - 1;
            if (*y < 0)
                *y = 0;
            if (*y >= LCD_H)
                *y = LCD_H - 1;

            return 0;
        }
    }
}

int main(void)
{
    int x, y;
    int idx = 0;
    int ts_fd;
    /* 图片放在 res 目录 */
    char photos[7][32] = {
        "res/1.bmp", "res/02.bmp", "res/3.bmp", "res/04.bmp",
        "res/5.bmp", "res/6.bmp", "res/7.bmp"};

    g_lcd_fd = open("/dev/fb0", O_RDWR);
    if (g_lcd_fd == -1)
    {
        perror("open lcd failed");
        return -1;
    }

    if (init_framebuffer() < 0)
    {
        perror("framebuffer init failed");
        close(g_lcd_fd);
        return -1;
    }

    ts_fd = open("/dev/input/event0", O_RDONLY);
    if (ts_fd == -1)
    {
        perror("open touch failed");
        close(g_lcd_fd);
        return -1;
    }

    if (show_bmp_on_lcd(photos[idx]) == -1)
    {
        close(ts_fd);
        close(g_lcd_fd);
        return -1;
    }

    while (1)
    {
        read_touch_xy(ts_fd, &x, &y);
        printf("touch x=%d y=%d\n", x, y);

        /* 左上角退出按钮区域 */
        if (x >= EXIT_BTN_X && x < EXIT_BTN_X + EXIT_BTN_W &&
            y >= EXIT_BTN_Y && y < EXIT_BTN_Y + EXIT_BTN_H) {
            printf("Exit button pressed\n");
            break;
        }

        if (y < LCD_H / 2)
        {
            idx = (idx - 1 + 7) % 7;
        }
        else
        {
            idx = (idx + 1) % 7;
        }

        if (show_bmp_on_lcd(photos[idx]) == -1)
        {
            break;
        }
    }

    close(ts_fd);
    close(g_lcd_fd);
    return 0;
}
