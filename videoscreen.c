/*
 * 视频播放器主程序
 * 功能: 播放视频文件，显示按钮界面，退出按钮返回主菜单
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/input.h>

#include "fb_bmp.h"

#define LCD_W       800
#define LCD_H       480
#define TS_MAX_X    1024
#define TS_MAX_Y    600

/* FIFO管道路径 */
#define FIFO_CTRL_PATH "/tmp/video_ctrl_fifo"
#define FIFO_SLAVE_PATH "/tmp/video_slave_fifo"

/* 视频文件 */
#define VIDEO_COUNT     3
const char *video_files[VIDEO_COUNT] = {
    "mp4/001.avi",
    "mp4/002.avi",
    "mp4/003.avi"
};

/* 视频名称 */
const char *video_titles[VIDEO_COUNT] = {
    "001 - Video 1",
    "002 - Video 2",
    "003 - Video 3"
};

/* 按钮区域定义 */
typedef struct {
    int x1, y1, x2, y2;
    char name[32];
} button_t;

/* 按钮区域 */
static button_t buttons[] = {
    { 10, 10, 100, 60, "exit" },
    { 100, 350, 220, 430, "prev" },
    { 260, 350, 380, 430, "play" },
    { 420, 350, 540, 430, "pause" },
    { 580, 350, 700, 430, "next" },
};

#define BUTTON_COUNT (sizeof(buttons) / sizeof(buttons[0]))

/* 全局变量 */
static volatile pid_t g_player_pid = -1;
static volatile int g_current_video = 0;
static volatile int g_is_playing = 0;

static int g_lcd_fd = -1;
static void *g_fb_mem = NULL;
static struct fb_var_screeninfo g_vinfo;
static struct fb_fix_screeninfo g_finfo;

/* 绘制像素点 */
static void draw_pixel(int x, int y, uint32_t color)
{
    if (x < 0 || x >= LCD_W || y < 0 || y >= LCD_H || !g_fb_mem)
        return;

    uint8_t r = (color >> 16) & 0xFF;
    uint8_t g = (color >> 8) & 0xFF;
    uint8_t b = color & 0xFF;

    if (g_vinfo.bits_per_pixel == 32) {
        uint32_t px = 0;
        if (g_vinfo.red.length && g_vinfo.green.length && g_vinfo.blue.length) {
            px |= ((uint32_t)(r >> (8 - g_vinfo.red.length)) & ((1u << g_vinfo.red.length) - 1)) << g_vinfo.red.offset;
            px |= ((uint32_t)(g >> (8 - g_vinfo.green.length)) & ((1u << g_vinfo.green.length) - 1)) << g_vinfo.green.offset;
            px |= ((uint32_t)(b >> (8 - g_vinfo.blue.length)) & ((1u << g_vinfo.blue.length) - 1)) << g_vinfo.blue.offset;
        } else {
            px = ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
        }
        uint32_t *pixel = (uint32_t *)((uint8_t *)g_fb_mem + y * g_finfo.line_length + x * 4);
        *pixel = px;
    } else if (g_vinfo.bits_per_pixel == 16) {
        uint16_t px = ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
        uint16_t *pixel = (uint16_t *)((uint8_t *)g_fb_mem + y * g_finfo.line_length + x * 2);
        *pixel = px;
    }
}

/* 绘制填充矩形 */
static void draw_rect(int x, int y, int w, int h, uint32_t color)
{
    for (int dy = 0; dy < h; dy++) {
        for (int dx = 0; dx < w; dx++) {
            draw_pixel(x + dx, y + dy, color);
        }
    }
}

/* 绘制完整的视频播放器UI */
static void draw_video_ui(void)
{
    /* 黑色背景 */
    draw_rect(0, 0, LCD_W, LCD_H, 0x000000);

    /* 顶部深蓝色标题栏 */
    draw_rect(0, 0, LCD_W, 70, 0x1A237E);

    /* 底部深蓝色控制区 */
    draw_rect(0, 310, LCD_W, 170, 0x283593);

    /* 绘制退出按钮 - 左上角 */
    draw_rect(10, 10, 90, 50, 0xC62828);
    fb_draw_text(g_lcd_fd, 25, 28, "EXIT", 0xFFFFFF);

    /* 标题文字 */
    fb_draw_text(g_lcd_fd, LCD_W/2 - 100, 20, "VIDEO PLAYER", 0xFFFFFF);

    /* 视频播放区域边框 */
    draw_rect(50, 90, LCD_W - 100, 200, 0x424242);

    /* 显示当前视频信息 */
    draw_rect(200, 100, 400, 80, 0x263238);
    char info[64];
    snprintf(info, sizeof(info), "Video %02d / %02d", g_current_video + 1, VIDEO_COUNT);
    fb_draw_text(g_lcd_fd, 220, 120, info, 0xFFFFFF);

    /* 显示视频文件名 */
    fb_draw_text(g_lcd_fd, 220, 145, video_titles[g_current_video], 0x90CAF9);

    /* 播放状态 */
    if (g_is_playing) {
        fb_draw_text(g_lcd_fd, 350, 145, "[PLAYING]", 0x00E676);
    } else {
        fb_draw_text(g_lcd_fd, 350, 145, "[STOPPED]", 0xFFB300);
    }

    /* PREV 按钮 */
    draw_rect(100, 350, 120, 80, 0x00695C);
    fb_draw_text(g_lcd_fd, 125, 375, "PREV", 0xFFFFFF);

    /* PLAY 按钮 */
    draw_rect(260, 350, 120, 80, 0x1565C0);
    fb_draw_text(g_lcd_fd, 285, 375, "PLAY", 0xFFFFFF);

    /* PAUSE 按钮 */
    draw_rect(420, 350, 120, 80, 0xEF6C00);
    fb_draw_text(g_lcd_fd, 440, 375, "PAUSE", 0xFFFFFF);

    /* NEXT 按钮 */
    draw_rect(580, 350, 120, 80, 0x00695C);
    fb_draw_text(g_lcd_fd, 605, 375, "NEXT", 0xFFFFFF);

    /* 底部提示 */
    fb_draw_text(g_lcd_fd, 200, 440, "Touch buttons to control", 0x90CAF9);

    /* 提示: 触摸屏幕任意位置开始播放 */
    if (!g_is_playing) {
        fb_draw_text(g_lcd_fd, 280, 260, "Press PLAY to start", 0xFFFFFF);
    }
}

/* 初始化帧缓冲 */
static int init_framebuffer(void)
{
    if (ioctl(g_lcd_fd, FBIOGET_VSCREENINFO, &g_vinfo) < 0) {
        perror("FBIOGET_VSCREENINFO");
        return -1;
    }
    if (ioctl(g_lcd_fd, FBIOGET_FSCREENINFO, &g_finfo) < 0) {
        perror("FBIOGET_FSCREENINFO");
        return -1;
    }

    size_t mapsize = g_finfo.smem_len;
    if (mapsize < (size_t)g_vinfo.yres_virtual * (size_t)g_finfo.line_length)
        mapsize = (size_t)g_vinfo.yres_virtual * (size_t)g_finfo.line_length;

    g_fb_mem = mmap(NULL, mapsize, PROT_READ | PROT_WRITE, MAP_SHARED, g_lcd_fd, 0);
    if (g_fb_mem == MAP_FAILED) {
        perror("mmap fb");
        return -1;
    }

    return 0;
}

/* 创建命名管道 */
static int create_fifo(const char *fifo_path)
{
    unlink(fifo_path);
    if (mkfifo(fifo_path, 0666) < 0) {
        perror("mkfifo failed");
        return -1;
    }
    return 0;
}

/* 初始化FIFO */
static int init_fifos(void)
{
    if (access(FIFO_CTRL_PATH, F_OK) != 0) {
        return create_fifo(FIFO_CTRL_PATH);
    }
    return 0;
}

/* 停止播放器 */
static void stop_player(void)
{
    if (g_player_pid > 0) {
        kill(g_player_pid, SIGTERM);
        waitpid(g_player_pid, NULL, 0);
        g_player_pid = -1;
    }
    g_is_playing = 0;
}

/* 播放指定视频 */
static void play_video(int index)
{
    stop_player();

    g_current_video = index;
    if (g_current_video < 0)
        g_current_video = VIDEO_COUNT - 1;
    if (g_current_video >= VIDEO_COUNT)
        g_current_video = 0;

    /* 检查视频文件是否存在 */
    if (access(video_files[g_current_video], R_OK) != 0) {
        fprintf(stderr, "Video file not found: %s\n", video_files[g_current_video]);
        return;
    }

    /* 创建 slave FIFO 用于向 mplayer 发送命令 */
    unlink(FIFO_SLAVE_PATH);
    if (mkfifo(FIFO_SLAVE_PATH, 0666) < 0) {
        perror("mkfifo slave failed");
    }

    g_player_pid = fork();
    if (g_player_pid == 0) {
        /* 子进程：播放视频 - 使用 slave 模式 */
        /* mplayer -slave -input file=/tmp/video_slave_fifo */
        execlp("mplayer", "mplayer", "-slave", "-quiet", "-nolirc",
               "-input", (char *)"file=/tmp/video_slave_fifo",
               "-vo", "fbdev2", "-vf", "scale=800:480",
               video_files[g_current_video], (char *)NULL);

        execlp("ffplay", "ffplay", "-autoexit", "-fs", "-noborder",
               "-window_title", "Video Player",
               video_files[g_current_video], (char *)NULL);

        perror("mplayer/ffplay");
        _exit(127);
    }

    if (g_player_pid > 0) {
        g_is_playing = 1;
        printf("Playing: %s\n", video_titles[g_current_video]);
        /* 更新UI */
        draw_video_ui();
    }
}

/* 暂停/恢复 - 通过FIFO发送命令 */
static void toggle_pause(void)
{
    if (g_player_pid > 0) {
        /* 向 slave FIFO 发送暂停/恢复命令 */
        int fd = open(FIFO_SLAVE_PATH, O_WRONLY | O_NONBLOCK);
        if (fd >= 0) {
            if (g_is_playing) {
                write(fd, "pause\n", 6);
                g_is_playing = 0;
                printf("Paused\n");
            } else {
                write(fd, "pause\n", 6);
                g_is_playing = 1;
                printf("Resumed\n");
            }
            close(fd);
        } else {
            /* FIFO不可用，使用信号暂停 */
            if (g_is_playing) {
                kill(g_player_pid, SIGSTOP);
                g_is_playing = 0;
                printf("Paused\n");
            } else {
                kill(g_player_pid, SIGCONT);
                g_is_playing = 1;
                printf("Resumed\n");
            }
        }
        draw_video_ui();
    }
}

/* 上一视频 */
static void prev_video(void)
{
    int new_index = g_current_video - 1;
    if (new_index < 0) new_index = VIDEO_COUNT - 1;
    play_video(new_index);
}

/* 下一视频 */
static void next_video(void)
{
    int new_index = g_current_video + 1;
    if (new_index >= VIDEO_COUNT) new_index = 0;
    play_video(new_index);
}

/* 读取触摸屏坐标 */
static int read_touch_xy(int ts_fd, int *x, int *y)
{
    struct input_event ev;
    int raw_x = -1;
    int raw_y = -1;

    while (1) {
        if (read(ts_fd, &ev, sizeof(ev)) != sizeof(ev))
            continue;

        if (ev.type == EV_ABS && ev.code == ABS_X) {
            raw_x = ev.value;
        } else if (ev.type == EV_ABS && ev.code == ABS_Y) {
            raw_y = ev.value;
        } else if (ev.type == EV_KEY && ev.code == BTN_TOUCH && ev.value == 0) {
            if (raw_x < 0 || raw_y < 0)
                continue;

            *x = raw_x * LCD_W / TS_MAX_X;
            *y = raw_y * LCD_H / TS_MAX_Y;

            if (*x < 0) *x = 0;
            if (*x >= LCD_W) *x = LCD_W - 1;
            if (*y < 0) *y = 0;
            if (*y >= LCD_H) *y = LCD_H - 1;

            return 0;
        }
    }
}

/* 检测触摸位置对应的按钮 */
static const char* hit_test(int x, int y)
{
    int i;
    for (i = 0; i < BUTTON_COUNT; i++) {
        if (x >= buttons[i].x1 && x <= buttons[i].x2 &&
            y >= buttons[i].y1 && y <= buttons[i].y2) {
            return buttons[i].name;
        }
    }
    return NULL;
}

/* 信号处理 */
static void sigchld_handler(int sig)
{
    int status;
    pid_t pid;
    (void)sig;

    while ((pid = waitpid(-1, &status, WNOHANG)) > 0) {
        if (pid == g_player_pid) {
            g_player_pid = -1;
            g_is_playing = 0;
            /* 视频播放结束，更新UI */
            if (g_lcd_fd >= 0) {
                draw_video_ui();
            }
        }
    }
}

int main(void)
{
    int ts_fd;
    int x, y;
    const char *btn;

    printf("Video Player starting...\n");

    /* 初始化FIFO */
    init_fifos();

    /* 打开LCD设备 */
    g_lcd_fd = open("/dev/fb0", O_RDWR);
    if (g_lcd_fd == -1) {
        perror("open /dev/fb0");
        return -1;
    }

    /* 初始化帧缓冲 */
    if (init_framebuffer() < 0) {
        close(g_lcd_fd);
        return -1;
    }

    /* 打开触摸屏设备 */
    ts_fd = open("/dev/input/event0", O_RDONLY);
    if (ts_fd == -1) {
        perror("open /dev/input/event0");
        close(g_lcd_fd);
        return -1;
    }

    /* 设置信号处理 */
    signal(SIGCHLD, sigchld_handler);

    /* 绘制视频播放器UI */
    draw_video_ui();

    printf("Current: %s\n", video_titles[g_current_video]);
    fflush(stdout);

    /* 主循环 */
    while (1) {
        /* 读取触摸坐标 */
        if (read_touch_xy(ts_fd, &x, &y) != 0)
            continue;

        printf("Touch: x=%d, y=%d\n", x, y);

        /* 检测按钮 */
        btn = hit_test(x, y);
        printf("Button hit: %s\n", btn ? btn : "none");

        if (btn == NULL) {
            /* 空白区域点击，尝试播放 */
            if (!g_is_playing) {
                play_video(g_current_video);
            }
            continue;
        }

        if (strcmp(btn, "exit") == 0) {
            printf("Exit button pressed, quitting...\n");
            stop_player();
            break;
        } else if (strcmp(btn, "prev") == 0) {
            prev_video();
        } else if (strcmp(btn, "play") == 0) {
            if (!g_is_playing) {
                play_video(g_current_video);
            } else {
                toggle_pause();
            }
        } else if (strcmp(btn, "pause") == 0) {
            toggle_pause();
        } else if (strcmp(btn, "next") == 0) {
            next_video();
        }
    }

    /* 清理退出 */
    stop_player();
    unlink(FIFO_CTRL_PATH);
    unlink(FIFO_SLAVE_PATH);

    close(ts_fd);
    if (g_fb_mem != MAP_FAILED)
        munmap(g_fb_mem, g_finfo.smem_len);
    close(g_lcd_fd);

    printf("Video Player exit.\n");
    return 0;
}
