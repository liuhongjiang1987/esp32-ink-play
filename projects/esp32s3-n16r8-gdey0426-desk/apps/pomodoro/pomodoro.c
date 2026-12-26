/*
 * 模块：番茄钟画面。猫和番茄贴在左侧，整幅缩进，不裁切。
 * 计时在右上。三档竖排，用方正小标宋的完整名称。
 * 获焦的一档铺实心笔触，笔触比字宽、也比字高。其余两档只有黑字。
 * 每位数字占固定格子。大字没有冒号，圆点按字号画。
 */
#include "pomodoro.h"

#include "draw.h"

extern const uint8_t cat_art[];
extern const unsigned cat_art_len;
extern const uint8_t brush_art[];
extern const unsigned brush_art_len;

#define DIGIT_CELL 85
#define MARGIN_R 28
/* 时间离上沿、离选项都要留出一块，不能贴在右上角。 */
#define TIME_TOP 72
#define TIME_BELOW 66
#define OPTION_GAP 6

static const char *k_name[] = {"番茄工作法", "短暂休息", "长时间休息"};

typedef struct {
    int brush_x;
    int brush_y[3];
    int brush_w;
    int brush_h;
    int text_x[3];
    int text_y[3];
    int text_w[3];
    int time_x;
    int time_y;
    int time_w;
    int time_h;
    int art_w;
} layout_t;

static int colon_w(void)
{
    return (int)oppo_light_144.line_height * 32 / 95;
}

static int time_w(void)
{
    return DIGIT_CELL * 4 + colon_w();
}

static void layout_of(layout_t *L)
{
    const lv_font_t *font = &fz_xiaobiaosong_28;
    int text_h = (int)font->line_height;
    int max_tw = 0;
    for (int i = 0; i < 3; i++) {
        L->text_w[i] = fb_text_width(font, k_name[i]);
        if (L->text_w[i] > max_tw) {
            max_tw = L->text_w[i];
        }
    }
    /* 笔触沿字的方向加长，上下只留一圈，不跟着拉高。 */
    L->brush_w = max_tw + 168;
    L->brush_h = text_h + 18;
    L->time_h = (int)oppo_light_144.line_height;
    L->time_w = time_w();
    L->time_x = FB_W - MARGIN_R - L->time_w;
    L->time_y = TIME_TOP;
    int cx = L->time_x + L->time_w / 2;
    L->brush_x = cx - L->brush_w / 2;
    if (L->brush_x + L->brush_w > FB_W - 8) {
        L->brush_x = FB_W - 8 - L->brush_w;
    }
    int gap = OPTION_GAP;
    int y0 = L->time_y + L->time_h + TIME_BELOW;
    int stack = L->brush_h * 3 + gap * 2;
    if (y0 + stack > FB_H - 16) {
        int room = FB_H - 16 - y0;
        gap = (room - L->brush_h * 3) / 2;
        if (gap < 2) {
            gap = 2;
        }
    }
    for (int i = 0; i < 3; i++) {
        L->brush_y[i] = y0 + i * (L->brush_h + gap);
        L->text_x[i] = L->brush_x + (L->brush_w - L->text_w[i]) / 2;
        L->text_y[i] = L->brush_y[i] + (L->brush_h - text_h) / 2;
    }
    int ui_x = L->time_x;
    if (L->brush_x < ui_x) {
        ui_x = L->brush_x;
    }
    L->art_w = ui_x - 16;
    if (L->art_w < 80) {
        L->art_w = 80;
    }
}

static void draw_digit(uint8_t *fb, int cell_x, int y, int digit)
{
    char buf[2];
    buf[0] = (char)('0' + digit);
    buf[1] = 0;
    int tw = fb_text_width(&oppo_light_144, buf);
    fb_text(fb, &oppo_light_144, cell_x + (DIGIT_CELL - tw) / 2, y, buf);
}

static void draw_mmss(uint8_t *fb, int x, int y, int minutes, int seconds)
{
    int gap = colon_w();
    int lh = (int)oppo_light_144.line_height;
    int radius = lh / 22;
    if (radius < 3) {
        radius = 3;
    }
    draw_digit(fb, x, y, minutes / 10);
    draw_digit(fb, x + DIGIT_CELL, y, minutes % 10);
    int colon_x = x + DIGIT_CELL * 2;
    fb_disc(fb, colon_x + gap / 2, y + lh * 34 / 100, radius);
    fb_disc(fb, colon_x + gap / 2, y + lh * 68 / 100, radius);
    int sec_x = colon_x + gap;
    draw_digit(fb, sec_x, y, seconds / 10);
    draw_digit(fb, sec_x + DIGIT_CELL, y, seconds % 10);
}

static void draw_modes(uint8_t *fb, const layout_t *L, int mode)
{
    if (mode < 0 || mode > 2) {
        mode = 0;
    }
    for (int i = 0; i < 3; i++) {
        if (i == mode) {
            fb_c1b1_fill(fb, brush_art, brush_art_len, L->brush_x, L->brush_y[i], L->brush_w, L->brush_h);
            fb_text_ink(fb, &fz_xiaobiaosong_28, L->text_x[i], L->text_y[i], k_name[i], 1);
        } else {
            fb_text(fb, &fz_xiaobiaosong_28, L->text_x[i], L->text_y[i], k_name[i]);
        }
    }
}

void pomodoro_time_bounds(int *x, int *y, int *w, int *h)
{
    layout_t L;
    layout_of(&L);
    *x = L.time_x;
    *y = L.time_y;
    *w = L.time_w;
    *h = L.time_h;
}

void pomodoro_ui_bounds(int *x, int *y, int *w, int *h)
{
    layout_t L;
    layout_of(&L);
    int x0 = L.brush_x;
    int x1 = L.brush_x + L.brush_w;
    if (L.time_x < x0) {
        x0 = L.time_x;
    }
    if (L.time_x + L.time_w > x1) {
        x1 = L.time_x + L.time_w;
    }
    int y1 = L.brush_y[2] + L.brush_h;
    int time_bottom = L.time_y + L.time_h;
    if (time_bottom > y1) {
        y1 = time_bottom;
    }
    *x = x0;
    *y = L.time_y;
    *w = x1 - x0;
    *h = y1 - L.time_y;
}

void pomodoro_draw(uint8_t *fb, int mode, int seconds)
{
    layout_t L;
    if (seconds < 0) {
        seconds = 0;
    }
    fb_clear(fb);
    layout_of(&L);
    /* 点阵左右各留了 8 像素白边。略放大后把白边推出屏幕，墨线贴齐左沿。 */
    int src_w = (int)cat_art[4] | ((int)cat_art[5] << 8);
    int src_h = (int)cat_art[6] | ((int)cat_art[7] << 8);
    int limit_r = L.time_x - 10;
    int dw = limit_r * src_w / (src_w - 16);
    int dh = dw * src_h / src_w;
    int ox = -(8 * dw / src_w);
    int oy = FB_H - dh;
    fb_c1b1_fill(fb, cat_art, cat_art_len, ox, oy, dw, dh);
    draw_modes(fb, &L, mode);
    draw_mmss(fb, L.time_x, L.time_y, seconds / 60, seconds % 60);
}
