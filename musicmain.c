/*
 * 音乐播放器主程序
 * 界面: res/musicmain.bmp (800x480)
 * 功能: 播放001.mp3~003.mp3，显示歌曲名，退出按钮返回主菜单
 * 编译: arm-linux-gcc -o musicmain musicmain.c fb_bmp.c
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <linux/input.h>

#include "fb_bmp.h"

#define LCD_W       800
#define LCD_H       480
/* GEC6818 触摸屏分辨率与 LCD 相同，直接使用 800x480 */
#define TS_MAX_X    800
#define TS_MAX_Y    480

/* 文字显示区域（根据界面背景图调整） */
#define TEXT_AREA_X 280
#define TEXT_AREA_Y 200
#define TEXT_AREA_W 240
#define TEXT_AREA_H 50

/* 音乐文件 */
#define MUSIC_COUNT     3
const char *music_files[MUSIC_COUNT] = {
    "res/001.mp3",
    "res/002.mp3",
    "res/003.mp3"
};

/* 歌曲名称（显示在屏幕上） */
const char *music_titles[MUSIC_COUNT] = {
    "001 - 歌曲一",
    "002 - 歌曲二",
    "003 - 歌曲三"
};

/* 按钮区域定义（根据图片布局调整） */
typedef struct {
    int x1, y1, x2, y2;
    char name[32];
} button_t;

/* 按钮区域 - 根据musicmain.bmp布局定义 */
static button_t buttons[] = {
    /* 退出按钮 - 根据实际触摸坐标 (150-210, 95-105) 调整 */
    { 140, 85, 220, 115, "exit" },
    /* 上一首按钮 - 下方区域 y≈380 */
    { 300, 350, 400, 400, "prev" },
    /* 播放按钮 */
    { 420, 350, 520, 400, "play" },
    /* 暂停按钮 */
    { 540, 350, 640, 400, "pause" },
    /* 下一首按钮 */
    { 660, 350, 760, 400, "next" },
};

#define BUTTON_COUNT (sizeof(buttons) / sizeof(buttons[0]))

/* 全局变量 */
static volatile pid_t g_player_pid = -1;
static volatile int g_current_song = 0;
static volatile int g_is_playing = 0;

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

            /* 坐标转换 */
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

/* 播放指定歌曲 */
static void play_song(int index)
{
    stop_player();

    g_current_song = index;
    if (g_current_song < 0)
        g_current_song = MUSIC_COUNT - 1;
    if (g_current_song >= MUSIC_COUNT)
        g_current_song = 0;

    g_player_pid = fork();
    if (g_player_pid == 0) {
        /* 子进程：播放音乐 */
        /* 尝试使用不同的播放器 */
        execlp("madplay", "madplay", "-q", music_files[g_current_song], (char *)NULL);
        execlp("mpg123", "mpg123", "-q", music_files[g_current_song], (char *)NULL);
        execlp("mplayer", "mplayer", "-really-quiet", "-nolirc",
                "-ao", "null", music_files[g_current_song], (char *)NULL);
        perror("No audio player found");
        _exit(127);
    }

    if (g_player_pid > 0) {
        g_is_playing = 1;
        printf("Playing: %s\n", music_titles[g_current_song]);
    }
}

/* 暂停/恢复播放 */
static void toggle_pause(void)
{
    if (g_player_pid > 0) {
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
}

/* 上一首 */
static void prev_song(void)
{
    int new_index = g_current_song - 1;
    if (new_index < 0) new_index = MUSIC_COUNT - 1;
    play_song(new_index);
}

/* 下一首 */
static void next_song(void)
{
    int new_index = g_current_song + 1;
    if (new_index >= MUSIC_COUNT) new_index = 0;
    play_song(new_index);
}

/* 显示背景图片 */
static int show_background(int lcd_fd)
{
    const char *bmp_path;

    /* 查找背景图片 */
    if (access("res/musicmain.bmp", R_OK) == 0)
        bmp_path = "res/musicmain.bmp";
    else if (access("picture/musicmain.bmp", R_OK) == 0)
        bmp_path = "picture/musicmain.bmp";
    else if (access("musicmain.bmp", R_OK) == 0)
        bmp_path = "musicmain.bmp";
    else
        bmp_path = "res/musicmain.bmp";

    return fb_draw_bmp(lcd_fd, bmp_path);
}

/* 显示当前状态文字 */
static void show_status(int lcd_fd)
{
    /* 先清除文字区域（白色背景） */
    fb_clear_area(lcd_fd, TEXT_AREA_X, TEXT_AREA_Y, TEXT_AREA_W, TEXT_AREA_H, 0xFFFFFF);

    char status_text[32];
    int song_num = g_current_song + 1;  /* 第几首，从1开始 */

    if (g_is_playing) {
        snprintf(status_text, sizeof(status_text), "%02d Music is  playing", song_num);
    } else {
        snprintf(status_text, sizeof(status_text), "%02d is Paused ", song_num);
    }

    /* 黑色文字 */
    fb_draw_text(lcd_fd, TEXT_AREA_X + 10, TEXT_AREA_Y + 15, status_text, 0x000000);
}

/* 信号处理 - 子进程退出时通知父进程 */
static void sigchld_handler(int sig)
{
    int status;
    pid_t pid;
    while ((pid = waitpid(-1, &status, WNOHANG)) > 0) {
        if (pid == g_player_pid) {
            g_player_pid = -1;
            g_is_playing = 0;
        }
    }
}

int main(void)
{
    int lcd_fd, ts_fd;
    int x, y;
    const char *btn;

    printf("Music Player starting...\n");

    /* 打开LCD设备 */
    lcd_fd = open("/dev/fb0", O_RDWR);
    if (lcd_fd == -1) {
        perror("open /dev/fb0");
        return -1;
    }

    /* 打开触摸屏设备 */
    ts_fd = open("/dev/input/event0", O_RDONLY);
    if (ts_fd == -1) {
        perror("open /dev/input/event0");
        close(lcd_fd);
        return -1;
    }

    /* 设置信号处理 - 捕获子进程退出 */
    signal(SIGCHLD, sigchld_handler);

    /* 显示背景图片 */
    if (show_background(lcd_fd) != 0) {
        fprintf(stderr, "请放置 res/musicmain.bmp 图片（800x480, 24位BMP）\n");
        sleep(2);
    }

    /* 初始显示歌曲状态 */
    show_status(lcd_fd);

    /* 显示当前歌曲信息 */
    printf("Current: %s\n", music_titles[g_current_song]);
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
            printf("Not a button area, ignoring\n");
            continue;
        }

        printf("Button: %s\n", btn);

        if (strcmp(btn, "exit") == 0) {
            /* 退出按钮 */
            printf("Exit button pressed, quitting...\n");
            stop_player();
            break;
        } else if (strcmp(btn, "prev") == 0) {
            /* 上一首 */
            prev_song();
            show_status(lcd_fd);
        } else if (strcmp(btn, "play") == 0) {
            /* 播放按钮 - 如果没在播放则播放当前歌曲 */
            if (!g_is_playing && g_player_pid <= 0) {
                play_song(g_current_song);
            } else {
                toggle_pause();
            }
            show_status(lcd_fd);
        } else if (strcmp(btn, "pause") == 0) {
            /* 暂停按钮 */
            toggle_pause();
            show_status(lcd_fd);
        } else if (strcmp(btn, "next") == 0) {
            /* 下一首 */
            next_song();
            show_status(lcd_fd);
        }
    }

    /* 清理退出 */
    stop_player();
    close(ts_fd);
    close(lcd_fd);

    printf("Music Player exit.\n");
    return 0;
}
