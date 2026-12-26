/*
 * 模块：6×3 菜单。头像缩进格子，名字只写在能进入的应用下面。
 * 先按白底黑图标画完，选中格再整格反白。
 * 整页画完后向右移 2 像素，左边补白，用来贴合外壳视窗。
 */
#include "menu.h"

#include <stddef.h>

#include "draw.h"

#define COLS 6
#define ROWS 3

extern const uint8_t face_01[];
extern const uint8_t face_02[];
extern const uint8_t face_03[];
extern const uint8_t face_04[];
extern const uint8_t face_05[];
extern const uint8_t face_06[];
extern const uint8_t face_07[];
extern const uint8_t face_08[];
extern const uint8_t face_09[];
extern const uint8_t face_10[];
extern const uint8_t face_11[];
extern const uint8_t face_12[];
extern const uint8_t face_13[];
extern const uint8_t face_14[];
extern const uint8_t face_15[];
extern const uint8_t face_16[];
extern const uint8_t face_17[];
extern const uint8_t face_18[];

static const uint8_t *k_face[] = {
    face_01, face_02, face_03, face_04, face_05, face_06,
    face_07, face_08, face_09, face_10, face_11, face_12,
    face_13, face_14, face_15, face_16, face_17, face_18,
};
/* 每张都是 120×120 的 C1B1，含 12 字节头。 */
#define FACE_LEN 1812
/* 和 k_face 对齐。空名字的格子只是图标。 */
static const char *k_name[] = {
    "番茄", "天气", NULL, NULL, NULL, NULL,
    NULL, NULL, NULL, NULL, NULL, NULL,
    NULL, NULL, NULL, NULL, NULL, NULL,
};
static const int k_app[] = {
    1, 2, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0,
};

/* 首页相对外壳略偏左，画完再整体右移。 */
#define MENU_SHIFT_X 2

static void cell_box(int index, int *x, int *y, int *w, int *h)
{
    int col = index % COLS;
    int row = index / COLS;
    int x0 = col * FB_W / COLS;
    int x1 = (col + 1) * FB_W / COLS;
    int y0 = row * FB_H / ROWS;
    int y1 = (row + 1) * FB_H / ROWS;
    *x = x0;
    *y = y0;
    *w = x1 - x0;
    *h = y1 - y0;
}

static int fb_pixel_white(const uint8_t *fb, int x, int y)
{
    return (fb[y * FB_STRIDE + (x >> 3)] >> (7 - (x & 7))) & 1;
}

static void fb_set_pixel(uint8_t *fb, int x, int y, int white)
{
    uint8_t mask = (uint8_t)(0x80u >> (x & 7));
    uint8_t *p = &fb[y * FB_STRIDE + (x >> 3)];
    if (white) {
        *p |= mask;
    } else {
        *p &= (uint8_t)~mask;
    }
}

/* 从右往左抄像素，避免覆盖尚未搬走的源点。右边超出屏宽的列丢掉。 */
static void shift_menu_right(uint8_t *fb, int dx)
{
    if (dx <= 0) {
        return;
    }
    for (int y = 0; y < FB_H; y++) {
        for (int x = FB_W - 1; x >= dx; x--) {
            fb_set_pixel(fb, x, y, fb_pixel_white(fb, x - dx, y));
        }
        for (int x = 0; x < dx; x++) {
            fb_set_pixel(fb, x, y, 1);
        }
    }
}

int menu_app_at(int index)
{
    if (index < 0 || index >= MENU_N) {
        return 0;
    }
    return k_app[index];
}

void menu_draw(uint8_t *fb, int selected)
{
    fb_clear(fb);
    for (int i = 0; i < MENU_N; i++) {
        int x;
        int y;
        int w;
        int h;
        cell_box(i, &x, &y, &w, &h);
        int icon_x = x + 8;
        int icon_y = y + 8;
        int icon_w = w - 16;
        int icon_h = h - 16 - 34;
        fb_c1b1_fit(fb, k_face[i], FACE_LEN, icon_x, icon_y, icon_w, icon_h);
        if (k_name[i]) {
            int tw = fb_text_width(&fz_xiaobiaosong_28, k_name[i]);
            int tx = x + (w - tw) / 2;
            int ty = y + h - 32;
            fb_text(fb, &fz_xiaobiaosong_28, tx, ty, k_name[i]);
        }
        if (i == selected) {
            fb_invert_rect(fb, x, y, w, h);
        }
    }
    shift_menu_right(fb, MENU_SHIFT_X);
}
