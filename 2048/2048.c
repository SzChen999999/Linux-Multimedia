/*************************************************************************
  > 完整实现了2048游戏的功能，并且添加了开机动画
 ************************************************************************/

#include <time.h> 
#include <stdio.h> 
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdbool.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/ioctl.h>
#include <sys/types.h>
#include <stdint.h>
#include <linux/fb.h>
#include <linux/input.h>

static void *g_fb_mem = NULL;
static struct fb_var_screeninfo g_vinfo;
static int g_line_length;
static int g_ts_xmin, g_ts_xmax, g_ts_ymin, g_ts_ymax;

int g_lcd_width;
int g_lcd_high;
int g_lcd_bpp;

//游戏结束标志
bool game_over = false;

#define MOVE_LEFT 1
#define MOVE_RIGHT 2
#define MOVE_UP 3
#define MOVE_DOWN 4
#define MOVE_QUIT 9

#define BACK_BTN_X 5
#define BACK_BTN_Y 5
#define BACK_BTN_W 60
#define BACK_BTN_H 60

#define BOARDSIZE  4    // 整个棋盘的大小BORADSIZE * BOARDSIZE

struct header
{
	int16_t type;
	int32_t size;
	int16_t reserved1;
	int16_t reserved2;
	int32_t offbytes;
}__attribute__((packed));

struct info
{
	int32_t size;
	int32_t width;
	int32_t height;
	int16_t planes;

	int16_t bit_count;
	int32_t compression;
	int32_t size_img;
	int32_t xpel;
	int32_t ypel;
	int32_t clrused;
	int32_t partant;
}__attribute__((packed));

//将所有的图片名保存到一个数组中
const char * bmpfiles[] =	
{
	"res/2.bmp", 
	"res/4.bmp",
	"res/8.bmp",
	"res/16.bmp",
	"res/32.bmp",
	"res/64.bmp",
	"res/128.bmp",
	"res/256.bmp",
	"res/512.bmp",
	"res/1024.bmp",
	"res/2048.bmp",
	"res/4096.bmp",
	"res/8192.bmp",
	"res/16384.bmp",
	"res/32768.bmp",
	"res/65536.bmp",
};

/* 棋盘矩阵 */
int matrix[BOARDSIZE][BOARDSIZE] = {
	{ 0, 0, 0, 0 },
	{ 0, 0, 0, 0 },
	{ 0, 0, 0, 0 },
	{ 0, 0, 0, 0 },
};

/*
get_bmpfiles_index:根据你要显示的数字(2,4,8,16,...)
	返回你对应的文件名的下标
返回值:
	返回 x对应的文件名在数组bmpfiles的下标
*/
int get_bmpfiles_index(int x)
{
	int exp;
	for(exp=0; x!=0; x >>= 1, exp++);

	return exp-2;
}

/*
	get_zero_num:求棋盘矩阵里面有多少个0
	返回值:
		返回棋盘矩阵中0的个数
*/
int get_zero_num(void)
{
	int z = 0;//棋盘矩阵中元素为0的个数
	int i, j;

	//BOARDSIZE = 4,整个棋盘大小为BOARDSIZE*BOARDSIZE
	for (i = 0; i < BOARDSIZE; i++)
	{
		for (j = 0; j < BOARDSIZE; j++)
		{
			if (matrix[i][j] == 0)
			{
				z++;
			}
		}
	}

	return z;
}

/*
	set_matrix:给棋盘矩阵第z个0的位置，填充一个
		值s
*/
void set_matrix(int z,  int s)
{
	int i, j;
	int k = 0 ;//0的个数

	for (i = 0; i < BOARDSIZE ;i++)
	{
		for (j = 0; j < BOARDSIZE; j++)
		{
			if (matrix[i][j] == 0)
			{
				k++;
				if (k == z)
				{
					matrix[i][j] = s;
					return ;
				}
			}
			
		}
	}
}

static uint32_t pack_rgb32_fb(uint8_t r, uint8_t g, uint8_t b)
{
	struct fb_var_screeninfo *v = &g_vinfo;

	if (v->red.length && v->green.length && v->blue.length) {
		uint32_t px = 0;
		px |= ((uint32_t)(r >> (8 - v->red.length)) & ((1u << v->red.length) - 1))
		       << v->red.offset;
		px |= ((uint32_t)(g >> (8 - v->green.length)) & ((1u << v->green.length) - 1))
		       << v->green.offset;
		px |= ((uint32_t)(b >> (8 - v->blue.length)) & ((1u << v->blue.length) - 1))
		       << v->blue.offset;
		if (v->transp.length)
			px |= (((1u << v->transp.length) - 1u)) << v->transp.offset;
		return px;
	}
	return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

static uint16_t rgb565_fb(uint8_t r, uint8_t g, uint8_t b)
{
	return (uint16_t)(((r & 0xF8u) << 8) | ((g & 0xFCu) << 3) | (b >> 3));
}

void lcd_draw_point(int x, int y, int color)
{
	uint8_t *row;
	uint8_t r, g, b;

	if (x < 0 || x >= g_lcd_width || y < 0 || y >= g_lcd_high || !g_fb_mem)
		return;

	r = (uint8_t)((color >> 16) & 0xff);
	g = (uint8_t)((color >> 8) & 0xff);
	b = (uint8_t)(color & 0xff);

	row = (uint8_t *)g_fb_mem + (size_t)y * (size_t)g_line_length;

	if (g_lcd_bpp == 32) {
		uint32_t px = pack_rgb32_fb(r, g, b);
		memcpy(row + (size_t)x * 4u, &px, 4);
	} else if (g_lcd_bpp == 16) {
		uint16_t px = rgb565_fb(r, g, b);
		memcpy(row + (size_t)x * 2u, &px, 2);
	}
}

/*
 * @：画一个矩形
 * x0:代表矩形的起始点X轴坐标
 * y0:代表矩形的起始点y轴坐标
 * w: 屏幕的宽度
 * h: 屏幕的高度
 * color: 矩形填充的颜色
*/
void lcd_draw_rect(int x0, int y0, int w, int h, int color)
{
    if (x0 < 0 || y0 < 0 || w < 0 || h <0)
    {
        printf("draw_rect: param error!\n");
        return;
    }

    if ((x0+w > g_lcd_width) || (y0+h > g_lcd_high))
    {
        printf("draw_rect: param error!\n");
        return;
    }

    // 画一个矩形
    for (int y = y0; y < y0+h; y++) // 行 --> 屏幕的高
    {
        for (int x = x0; x < x0+w; x++) // 列 --> 屏幕的宽
        {
            // 画一个像素点
            lcd_draw_point(x, y, color);
        }
    }
}

/*
 * 加载一张bmp图片
 * bmpfile: 待加载图片的文件名
 * x0: X轴坐标
 * y0：Y轴坐标
*/
void draw_bmp(const char* bmpfile, int x0, int y0)
{
    // 打开bmp文件
    int fd = open(bmpfile, O_RDONLY);
    if (fd == -1)
    {
        perror("open bmpfile error");
        return;
    }

    // 获取文件属性,并偏移bmp图片的文件格式的54个字节
    struct header head;
    struct info in;
    read(fd, &head, sizeof(head));
    read(fd, &in, sizeof(in));

    // 动态开辟内存，用于保存取出出来的像素点
    char* bmpdata = calloc(1, head.size-head.offbytes);

    // 从bmp图片中读取所有的像素点信息
    read(fd, bmpdata, in.width*in.height*in.bit_count/8);

    // 像素点信息已经读取完成，文件就可以关闭了
    close(fd);

    int i = 0;
    for (int y = 0; y < in.height; y++)
    {
        unsigned char r, g, b;
        int color;
        for(int x = 0; x < in.width; x++)
        {
            // bmp图片中像素点读取的顺序是 bgr， lcd屏幕写入时需要按照rgb顺序来写
            b = bmpdata[i++];
            g = bmpdata[i++];
            r = bmpdata[i++];

            // bmp图片一个像素点占3个字节，即 RGB
            // 屏幕一个像素点占4个字节，即 ARGB
            color = (r << 16) | (g << 8) | b;

            lcd_draw_point(x0+x, y0+(in.height-1-y), color);
        }
    }
}

static void draw_back_button(void)
{
	/* 半透明黑色背景 */
	lcd_draw_rect(BACK_BTN_X, BACK_BTN_Y, BACK_BTN_W, BACK_BTN_H, 0xAA000000);

	/* 白色边框 */
	lcd_draw_rect(BACK_BTN_X, BACK_BTN_Y, BACK_BTN_W, 2, 0xFFFFFFFF);
	lcd_draw_rect(BACK_BTN_X, BACK_BTN_Y, 2, BACK_BTN_H, 0xFFFFFFFF);
	lcd_draw_rect(BACK_BTN_X, BACK_BTN_Y + BACK_BTN_H - 2, BACK_BTN_W, 2, 0xFFFFFFFF);
	lcd_draw_rect(BACK_BTN_X + BACK_BTN_W - 2, BACK_BTN_Y, 2, BACK_BTN_H, 0xFFFFFFFF);

	/* 画左箭头 - 与相册一致 */
	int cx = BACK_BTN_X + BACK_BTN_W / 2 + 5;
	int cy = BACK_BTN_Y + BACK_BTN_H / 2;

	/* 箭头横线 */
	lcd_draw_rect(cx - 12, cy - 4, 12, 8, 0xFFFFFFFF);

	/* 箭头三角形部分 */
	for (int i = 0; i < 12; i++) {
		for (int j = 0; j < 12 - i; j++) {
			lcd_draw_rect(cx - 12 - i, cy - 6 + j, 1, 1, 0xFFFFFFFF);
		}
	}
}

void draw_matrix(void)
{
	int i, j;

	for (i = 0; i < 4; i++) {
		for (j = 0; j < 4; j++) {
			int x0 = 185, y0 = 25;

			if (matrix[i][j] == 0)
				lcd_draw_rect(x0 + j * 110, y0 + i * 110, 100, 100, 0xb4eeb4);
			else {
				int f_index = get_bmpfiles_index(matrix[i][j]);

				draw_bmp(bmpfiles[f_index], x0 + j * 110, y0 + i * 110);
			}
		}
	}
	draw_back_button();
}

/*
	init_matrix:初始化棋盘矩阵
			在任意x个位置，填充x个数字(2,4,8)
*/
void init_matrix(void)
{
	//规则x >= 1,x <= 3
	int x = (random() % 3) + 1;

	int i;

	/*
		step1:随机产生x个数字，并填充到棋盘矩阵中去
	*/
	for(i = 0; i < x; i++)
	{
		int pos = (random() % get_zero_num()) + 1;

		int s[] = {2, 4, 8, 2};
		int s_i = (random() % 3);

		set_matrix(pos, s[s_i]);
	}

	/*
		step 2: 绘制棋盘矩阵
	*/
	draw_matrix();
}

/*
	rand1_matrix:移动之后随机产生一个数字填充到
	任意一个0的位置上
*/
void rand_matrix()
{
	int pos = (random() % get_zero_num()) + 1;

	int s[] = {2, 4, 8, 2};
	int s_i = (random() % 4);

	set_matrix(pos, s[s_i]);
	draw_matrix();
}

/*
	判断是否还能移动
*/
bool is_game_over(void)
{
	int i, j;
	if(get_zero_num() != 0)
	{
		return false;
	}

	for(i = 0; i < BOARDSIZE; i++)
	{
		for(j = 0; j < BOARDSIZE ; j++)
		{
			if (j != BOARDSIZE -1)
			{
				if (matrix[i][j] == matrix[i][j+1])
				{
					return false;
				}
			}

			if (i != BOARDSIZE - 1)
			{
				if (matrix[i][j] == matrix[i+1][j])
				{
					return false;
				}
			}
		}
	}
	
	return true;
}

static int scale_touch_x(int raw)
{
	int denom = g_ts_xmax - g_ts_xmin;

	if (denom <= 0)
		denom = 1;
	{
		long v = (long)(raw - g_ts_xmin) * g_lcd_width / denom;

		if (v < 0)
			v = 0;
		if (v >= g_lcd_width)
			v = g_lcd_width - 1;
		return (int)v;
	}
}

static int scale_touch_y(int raw)
{
	int denom = g_ts_ymax - g_ts_ymin;

	if (denom <= 0)
		denom = 1;
	{
		long v = (long)(raw - g_ts_ymin) * g_lcd_high / denom;

		if (v < 0)
			v = 0;
		if (v >= g_lcd_high)
			v = g_lcd_high - 1;
		return (int)v;
	}
}

static void setup_touch_calibration(int fd)
{
	struct input_absinfo ab;

	g_ts_xmin = 0;
	g_ts_xmax = 1023;
	g_ts_ymin = 0;
	g_ts_ymax = 599;

	if (ioctl(fd, EVIOCGABS(ABS_X), &ab) == 0 && ab.maximum > ab.minimum) {
		g_ts_xmin = ab.minimum;
		g_ts_xmax = ab.maximum;
	}
	if (ioctl(fd, EVIOCGABS(ABS_Y), &ab) == 0 && ab.maximum > ab.minimum) {
		g_ts_ymin = ab.minimum;
		g_ts_ymax = ab.maximum;
	}
}

/*
 * 使用已打开的 ts_fd；弹起时判断滑动方向，或左上角「返回」区域内点击。
 */
int get_figer_direction(int ts_fd)
{
	struct input_event ev;
	int x1 = -1;
	int y1 = -1;
	int x2 = 0;
	int y2 = 0;

	if (ts_fd < 0)
		return -1;

	while (1) {
		if (read(ts_fd, &ev, sizeof(ev)) != (ssize_t)sizeof(ev))
			continue;

		if (ev.type == EV_KEY && ev.code == BTN_TOUCH && ev.value == 1) {
			x1 = -1;
			y1 = -1;
		}

		if (ev.type == EV_ABS && ev.code == ABS_X) {
			x2 = scale_touch_x(ev.value);
			if (x1 < 0)
				x1 = x2;
		}

		if (ev.type == EV_ABS && ev.code == ABS_Y) {
			y2 = scale_touch_y(ev.value);
			if (y1 < 0)
				y1 = y2;
		}

		if (ev.type == EV_KEY && ev.code == BTN_TOUCH && ev.value == 0) {
			int x_cz, y_cz, abs_x, abs_y;

			if (x1 < 0 || y1 < 0)
				continue;

			x_cz = x2 - x1;
			y_cz = y2 - y1;
			abs_x = abs(x_cz);
			abs_y = abs(y_cz);

			/* 如果点击在退出按钮区域内，点击就退出 */
			if (x2 >= BACK_BTN_X && x2 < BACK_BTN_X + BACK_BTN_W &&
			    y2 >= BACK_BTN_Y && y2 < BACK_BTN_Y + BACK_BTN_H) {
				printf("2048: Exit button pressed!\n");
				return MOVE_QUIT;
			}

			/* 滑动操作判断 */
			if ((x_cz > 30) && (abs_x > 2 * abs_y))
				return MOVE_RIGHT;
			if ((x_cz < -30) && (abs_x > 2 * abs_y))
				return MOVE_LEFT;
			if ((y_cz > 30) && (abs_y > 2 * abs_x))
				return MOVE_DOWN;
			if ((y_cz < -30) && (abs_y > 2 * abs_x))
				return MOVE_UP;
		}
	}
}

// 手指左滑
void fin_left()
{
	int i, j;//i为矩阵行下标，j为矩阵列下标
	int value, save_zero;
	for(i = 0; i < BOARDSIZE; i++)
	{
		value = 0;
		save_zero= 0;
		for(j = 0; j < BOARDSIZE ; j++)
		{
			if (matrix[i][j] == 0)
            {
				continue;
            }
			
			if (value == 0)
            {
				value = matrix[i][j];
            }
			else
			{
				if (value == matrix[i][j])
				{
					matrix[i][save_zero++] = value * 2;
					value = 0;
				} 
                else 
                {
					matrix[i][save_zero++] = value;
					value = matrix[i][j];
				}
			}
			matrix[i][j] = 0;
		}

		if (value != 0)
        {
			matrix[i][save_zero] = value;
        }
	}	
}

// 手指右滑
void fin_right()
{
	int i, j;//i为矩阵行下标，j为矩阵列下标
	int value;
	int save_zero;
	for (i = 0; i < BOARDSIZE; i++)
	{
		value = 0;
		save_zero = BOARDSIZE -1;
		for (j = BOARDSIZE - 1; j >= 0 ; j--)
		{
			if(matrix[i][j] == 0)
			{
				continue;
			}
            
			if(value == 0)
			{
				value = matrix[i][j];
			}
			else
			{
				if(value == matrix[i][j])
				{
					matrix[i][save_zero--] = 2 * value;
					value = 0;
				}
				else
				{
					matrix[i][save_zero--] = value;
					value = matrix[i][j];
				}
			}
			matrix[i][j] = 0;
		}
        
		if(value != 0)
		{
			matrix[i][save_zero] = value;
		}
	}
}

// 手指上滑
void fin_up()
{
	int i, j;//i为矩阵行下标，j为矩阵列下标
	int value;
	int save_zero;

	for(j = 0; j < BOARDSIZE; j++)
	{
		value = 0;
		save_zero= 0;
		for(i = 0; i < BOARDSIZE ; i++)
		{
			if(matrix[i][j] == 0)
			{
				continue;
			}
            
			if(value == 0)
			{
				value = matrix[i][j];
			}
			else
			{
				if(value == matrix[i][j])
				{
					matrix[save_zero++][j] =2 * value;
					value = 0;
				}
				else
				{
					matrix[save_zero++][j] = value;
					value = matrix[i][j];
				}
			}
			matrix[i][j] = 0;
		}
        
		if(value != 0)
		{
			matrix[save_zero][j] = value;
		}
	}
}

// 手指下滑
void fin_down()
{
	int i, j;//i为矩阵行下标，j为矩阵列下标
	int value;
	int save_zero;
	
	for(j = 0; j < BOARDSIZE; j++)
	{
		value = 0;
		save_zero = BOARDSIZE - 1;
		for(i = BOARDSIZE - 1; i >= 0 ; i--)
		{
			if(matrix[i][j] == 0)
			{
				continue;
			}
            
			if(value == 0)
			{
				value = matrix[i][j];
			}
			else
			{
				if(value == matrix[i][j])
				{
					matrix[save_zero--][j] = 2 * value;
					value = 0;
				}
				else
				{
					matrix[save_zero--][j] = value;
					value = matrix[i][j];
				}
			}
			matrix[i][j] = 0;
		}
        
		if(value != 0)
		{
			matrix[save_zero][j] = value;
		}
	}
}

/* 返回 false 表示用户点「返回」退出游戏 */
static bool change_matrix(int ts_fd)
{
	int dir = get_figer_direction(ts_fd);

	if (dir == MOVE_QUIT)
		return false;
	if (dir < 0)
		return true;

	if (dir == MOVE_LEFT)
		fin_left();
	else if (dir == MOVE_RIGHT)
		fin_right();
	else if (dir == MOVE_UP)
		fin_up();
	else if (dir == MOVE_DOWN)
		fin_down();
	return true;
}

void show_gif(void)
{
	int i;
	char buf[32] = {0};

	if (access("./gif_bmp/Frame0.bmp", R_OK) != 0)
		return;

	for (i = 0; i < 35; i++) {
		sprintf(buf, "./gif_bmp/Frame%d.bmp", i);
		draw_bmp(buf, 0, 0);
	}
}

static void try_chdir_game_res(void)
{
	if (access("res/2.bmp", R_OK) == 0)
		return;
	if (access("2048/res/2.bmp", R_OK) == 0)
		(void)chdir("2048");
}

int main(int argc, char *argv[])
{
	int lcd = open("/dev/fb0", O_RDWR);
	struct fb_var_screeninfo vinfo;
	struct fb_fix_screeninfo finfo;
	size_t mapsize;
	int ts_fd;

	if (lcd < 0) {
		perror("open /dev/fb0");
		return 1;
	}

	try_chdir_game_res();

	if (ioctl(lcd, FBIOGET_VSCREENINFO, &vinfo) < 0) {
		perror("FBIOGET_VSCREENINFO");
		close(lcd);
		return 1;
	}
	if (ioctl(lcd, FBIOGET_FSCREENINFO, &finfo) < 0) {
		perror("FBIOGET_FSCREENINFO");
		close(lcd);
		return 1;
	}

	g_lcd_width = (int)vinfo.xres;
	g_lcd_high = (int)vinfo.yres;
	g_lcd_bpp = (int)vinfo.bits_per_pixel;
	g_vinfo = vinfo;
	g_line_length = (int)finfo.line_length;

	if (g_lcd_bpp != 16 && g_lcd_bpp != 32) {
		fprintf(stderr, "2048: 仅支持 16 或 32 位 fb，当前 bpp=%d\n", g_lcd_bpp);
		close(lcd);
		return 1;
	}

	mapsize = finfo.smem_len;
	if (mapsize < (size_t)vinfo.yres_virtual * (size_t)finfo.line_length)
		mapsize = (size_t)vinfo.yres_virtual * (size_t)finfo.line_length;

	g_fb_mem = mmap(NULL, mapsize, PROT_READ | PROT_WRITE, MAP_SHARED, lcd, 0);
	if (g_fb_mem == MAP_FAILED) {
		perror("mmap fb");
		close(lcd);
		return 1;
	}

	ts_fd = open("/dev/input/event0", O_RDONLY);
	if (ts_fd < 0)
		perror("open touch (游戏将无法滑动退出)");
	else
		setup_touch_calibration(ts_fd);

	show_gif();
	lcd_draw_rect(0, 0, g_lcd_width, g_lcd_high, 0xffffff);

	srandom((unsigned int)time(NULL));
	init_matrix();

	while (!game_over) {
		if (ts_fd < 0)
			break;
		int matrix_v1[BOARDSIZE][BOARDSIZE];
		int i, j, flag = 0;

		for (i = 0; i < BOARDSIZE; ++i) {
			for (j = 0; j < BOARDSIZE; ++j)
				matrix_v1[i][j] = matrix[i][j];
		}

		if (!change_matrix(ts_fd))
			break;

		for (i = 0; i < BOARDSIZE; ++i) {
			for (j = 0; j < BOARDSIZE; ++j) {
				if (matrix_v1[i][j] != matrix[i][j]) {
					flag = 1;
					i = j = BOARDSIZE;
				}
			}
		}

		if (flag)
			rand_matrix();
		else
			draw_matrix();

		game_over = is_game_over();
	}

	if (game_over) {
		lcd_draw_rect(0, 0, g_lcd_width, g_lcd_high, 0xffffff);
		draw_bmp("res/game_over.bmp", 250, 165);
	}

	if (ts_fd >= 0)
		close(ts_fd);
	munmap(g_fb_mem, mapsize);
	close(lcd);
	return 0;
}
