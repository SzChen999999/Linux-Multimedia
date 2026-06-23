/*
 * 主界面 800x480：显示 main.bmp，五个触摸区对应
 * 相册 / 关机 / 游戏(2048) / 音乐 / 视频
 *
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <sys/select.h>
#include <sys/time.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <linux/input.h>

#include "fb_bmp.h"

#define LCD_W 800
#define LCD_H 480
#define TS_MAX_X 1024
#define TS_MAX_Y 600

#ifndef MAIN_BMP_PATH
#define MAIN_BMP_PATH "res/main.bmp"
#endif
#ifndef MUSIC_FILE
#define MUSIC_FILE "res/music.mp3"
#endif
#ifndef VIDEO_FILE
#define VIDEO_FILE "res/demo.mp4"
#endif
#ifndef PHOTOSCREEN_BIN
#define PHOTOSCREEN_BIN "./photoscreen"
#endif
#ifndef GAME2048_BIN
#define GAME2048_BIN "./game2048"
#endif
#ifndef MUSICMAIN_BIN
#define MUSICMAIN_BIN "./musicmain"
#endif
#ifndef VIDEOSCREEN_BIN
#define VIDEOSCREEN_BIN "./videoscreen"
#endif

enum menu_item {
	MENU_ALBUM = 0,
	MENU_POWEROFF,
	MENU_GAME,
	MENU_MUSIC,
	MENU_VIDEO,
	MENU_MUSICMAIN,
	MENU_NONE
};

static int read_touch_xy(int ts_fd, int *x, int *y)
{
	struct input_event ev;
	int raw_x = -1;
	int raw_y = -1;

	/* 先等待触摸被释放，避免读到上次残留事件 */
	while (1) {
		if (read(ts_fd, &ev, sizeof(ev)) != sizeof(ev))
			break;
		/* 等待触摸键被释放 */
		if (ev.type == EV_KEY && ev.code == BTN_TOUCH && ev.value == 0)
			break;
	}

	/* 然后开始读取新的触摸事件 */
	while (1) {
		if (read(ts_fd, &ev, sizeof(ev)) != sizeof(ev))
			continue;

		if (ev.type == EV_ABS && ev.code == ABS_X)
			raw_x = ev.value;
		else if (ev.type == EV_ABS && ev.code == ABS_Y)
			raw_y = ev.value;
		else if (ev.type == EV_KEY && ev.code == BTN_TOUCH && ev.value == 0) {
			if (raw_x < 0 || raw_y < 0)
				continue;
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

/* 主界面五个图标大致均分宽度；纵向取中间区域，减少点到装饰条的概率 */
static enum menu_item hit_test(int x, int y)
{
	const int col_w = LCD_W / 5;
	const int y0 = 80;
	const int y1 = 400;

	if (y < y0 || y > y1)
		return MENU_NONE;
	if (x < 0 || x >= LCD_W)
		return MENU_NONE;
	return (enum menu_item)(x / col_w);
}

/* 等待子进程退出并清理残留的触摸事件 */
static void wait_child(pid_t pid)
{
	if (pid > 0)
		waitpid(pid, NULL, 0);

	/* 清理触摸屏缓冲区中的残留事件，等待触摸完全释放 */
	usleep(200000);  /* 等待200ms让触摸事件稳定 */
	struct input_event ev;
	int ts_fd = open("/dev/input/event0", O_RDWR | O_NONBLOCK);
	if (ts_fd >= 0) {
		/* 读取并丢弃所有残留的触摸事件，等待触摸键释放 */
		int touch_released = 0;
		while (read(ts_fd, &ev, sizeof(ev)) == sizeof(ev)) {
			/* 等待触摸键被释放 (BTN_TOUCH = 0) */
			if (ev.type == EV_KEY && ev.code == BTN_TOUCH && ev.value == 0) {
				touch_released = 1;
			}
		}
		/* 如果还没读到释放事件，再等待一下 */
		if (!touch_released) {
			usleep(100000);
			while (read(ts_fd, &ev, sizeof(ev)) == sizeof(ev)) {
				if (ev.type == EV_KEY && ev.code == BTN_TOUCH && ev.value == 0) {
					touch_released = 1;
				}
			}
		}
		close(ts_fd);
	}
}

static void run_musicmain(void)
{
	pid_t p = fork();
	if (p == 0) {
		execl(MUSICMAIN_BIN, "musicmain", (char *)NULL);
		perror(MUSICMAIN_BIN);
		_exit(127);
	}
	wait_child(p);
}

static void run_photoscreen(void)
{
	pid_t p = fork();
	if (p == 0) {
		execl(PHOTOSCREEN_BIN, "photoscreen", (char *)NULL);
		perror(PHOTOSCREEN_BIN);
		_exit(127);
	}
	wait_child(p);
}

static void run_game2048(void)
{
	pid_t p = fork();
	if (p == 0) {
		execl(GAME2048_BIN, "game2048", (char *)NULL);
		perror(GAME2048_BIN);
		_exit(127);
	}
	wait_child(p);
}

/* 任意触摸结束播放并回到主菜单 */
static void run_music_player(int ts_fd, const char *path)
{
	pid_t p = fork();
	if (p == 0) {
		/* 先试 mplayer，再试 mpg123 */
		execlp("mplayer", "mplayer", "-really-quiet", "-nolirc", path, (char *)NULL);
		execlp("mpg123", "mpg123", "-q", path, (char *)NULL);
		perror("mplayer/mpg123");
		_exit(127);
	}

	if (p < 0)
		return;

	while (1) {
		int x, y;
		fd_set rfds;
		struct timeval tv;
		int maxfd = (ts_fd > p ? ts_fd : p) + 1;

		FD_ZERO(&rfds);
		FD_SET(ts_fd, &rfds);
		FD_SET(p, &rfds);
		tv.tv_sec = 0;
		tv.tv_usec = 200000;

		if (select(maxfd, &rfds, NULL, NULL, &tv) < 0)
			continue;

		if (FD_ISSET(p, &rfds)) {
			waitpid(p, NULL, 0);
			return;
		}
		if (FD_ISSET(ts_fd, &rfds)) {
			read_touch_xy(ts_fd, &x, &y);
			kill(p, SIGTERM);
			waitpid(p, NULL, 0);
			return;
		}
	}
}

static void run_video_player(int ts_fd, const char *path)
{
	(void)ts_fd;
	(void)path;

	pid_t p = fork();
	if (p == 0) {
		execl(VIDEOSCREEN_BIN, "videoscreen", (char *)NULL);
		perror(VIDEOSCREEN_BIN);
		_exit(127);
	}

	if (p < 0)
		return;

	int status;
	waitpid(p, &status, 0);
}

static void do_poweroff(void)
{
	sync();
	sync();

	/* 尝试多种关机命令 */
	const char *cmds[] = {
		"/sbin/poweroff",
		"/sbin/shutdown -h now",
		"poweroff -f",
		"halt -f",
		"reboot -p",
		"poweroff",
		"shutdown -h now",
		"halt",
		NULL
	};

	for (int i = 0; cmds[i]; i++) {
		printf("Trying: %s\n", cmds[i]);
		if (system(cmds[i]) == 0) {
			/* 成功则等待关机 */
			while (1) sleep(60);
		}
	}

	/* 如果所有命令都失败，尝试通过文件触发 */
	FILE *f = fopen("/tmp/poweroff.trigger", "w");
	if (f) {
		fprintf(f, "1");
		fclose(f);
	}

	fprintf(stderr, "关机命令失败，请手动关闭设备\n");
}

static const char *resolve_main_bmp(void)
{
	if (access("res/main.bmp", R_OK) == 0)
		return "res/main.bmp";
	if (access("picture/main.bmp", R_OK) == 0)
		return "picture/main.bmp";
	if (access("main.bmp", R_OK) == 0)
		return "main.bmp";
	return MAIN_BMP_PATH;
}

int main(void)
{
	int lcd_fd = open("/dev/fb0", O_RDWR);
	if (lcd_fd == -1) {
		perror("open /dev/fb0");
		return -1;
	}

	int ts_fd = open("/dev/input/event0", O_RDONLY);
	if (ts_fd == -1) {
		perror("open touch");
		close(lcd_fd);
		return -1;
	}

	for (;;) {
		const char *main_bmp = resolve_main_bmp();
		if (fb_draw_bmp(lcd_fd, main_bmp) != 0) {
			fprintf(stderr, "请放置 res/main.bmp / picture/main.bmp（与屏同分辨率 24/32 位 BMP）\n");
			sleep(2);
			continue;
		}

		int x, y;
		read_touch_xy(ts_fd, &x, &y);
		enum menu_item m = hit_test(x, y);
		printf("touch (%d,%d) -> item %d\n", x, y, (int)m);

		switch (m) {
		case MENU_ALBUM:
			run_photoscreen();
			break;
		case MENU_POWEROFF:
			close(ts_fd);
			close(lcd_fd);
			do_poweroff();
			return 0;
		case MENU_GAME:
			run_game2048();
			break;
		case MENU_MUSIC:
		case MENU_MUSICMAIN:
			run_musicmain();
			break;
		case MENU_VIDEO:
			run_video_player(ts_fd, VIDEO_FILE);
			break;
		default:
			break;
		}
	}
}
