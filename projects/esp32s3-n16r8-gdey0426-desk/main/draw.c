/*
 * 模块：把字模、图标和书法点阵画进 800×480 缓冲区。
 * 字模是 lv_font_conv 的 1-bit 格式，这里自己查表，不调用 LVGL。
 */
#include "draw.h"

#include <string.h>

bool lv_font_get_glyph_dsc_fmt_txt(const lv_font_t *font, lv_font_glyph_dsc_t *dsc_out,
                                   uint32_t unicode, uint32_t unicode_next)
{
    (void)font;
    (void)dsc_out;
    (void)unicode;
    (void)unicode_next;
    return false;
}

const uint8_t *lv_font_get_bitmap_fmt_txt(const lv_font_t *font, uint32_t unicode_letter)
{
    (void)font;
    (void)unicode_letter;
    return NULL;
}

static const uint8_t k_bayer[8][8] = {
    {0, 32, 8, 40, 2, 34, 10, 42},
    {48, 16, 56, 24, 50, 18, 58, 26},
    {12, 44, 4, 36, 14, 46, 6, 38},
    {60, 28, 52, 20, 62, 30, 54, 22},
    {3, 35, 11, 43, 1, 33, 9, 41},
    {51, 19, 59, 27, 49, 17, 57, 25},
    {15, 47, 7, 39, 13, 45, 5, 37},
    {63, 31, 55, 23, 61, 29, 53, 21},
};

void fb_clear(uint8_t *fb)
{
    memset(fb, 0xFF, FB_BYTES);
}

static void set_black(uint8_t *fb, int x, int y)
{
    if ((unsigned)x >= FB_W || (unsigned)y >= FB_H) {
        return;
    }
    fb[y * FB_STRIDE + (x >> 3)] &= (uint8_t)~(0x80u >> (x & 7));
}

static void set_white(uint8_t *fb, int x, int y)
{
    if ((unsigned)x >= FB_W || (unsigned)y >= FB_H) {
        return;
    }
    fb[y * FB_STRIDE + (x >> 3)] |= (uint8_t)(0x80u >> (x & 7));
}

static uint32_t utf8_next(const char **ps)
{
    const uint8_t *p = (const uint8_t *)*ps;
    if (*p == 0) {
        return 0;
    }
    if (*p < 0x80) {
        *ps += 1;
        return *p;
    }
    if ((*p & 0xE0) == 0xC0 && p[1]) {
        uint32_t cp = ((uint32_t)(*p & 0x1F) << 6) | (p[1] & 0x3F);
        *ps += 2;
        return cp;
    }
    if ((*p & 0xF0) == 0xE0 && p[1] && p[2]) {
        uint32_t cp = ((uint32_t)(*p & 0x0F) << 12) | ((uint32_t)(p[1] & 0x3F) << 6) | (p[2] & 0x3F);
        *ps += 3;
        return cp;
    }
    *ps += 1;
    return 0;
}

/* 字模表：稀疏表按相对码点二分；连续表用偏移数组，0 号字形是空位。 */
static uint32_t glyph_id(const lv_font_t *font, uint32_t cp)
{
    const lv_font_fmt_txt_dsc_t *dsc = font->dsc;
    for (uint16_t i = 0; i < dsc->cmap_num; i++) {
        const lv_font_fmt_txt_cmap_t *cm = &dsc->cmaps[i];
        if (cp < cm->range_start) {
            continue;
        }
        uint32_t rcp = cp - cm->range_start;
        if (rcp >= cm->range_length) {
            continue;
        }
        if (cm->type == LV_FONT_FMT_TXT_CMAP_FORMAT0_TINY) {
            return cm->glyph_id_start + rcp;
        }
        if (cm->type == LV_FONT_FMT_TXT_CMAP_FORMAT0_FULL) {
            const uint8_t *ofs = cm->glyph_id_ofs_list;
            return cm->glyph_id_start + ofs[rcp];
        }
        if (cm->type == LV_FONT_FMT_TXT_CMAP_SPARSE_TINY && cm->unicode_list) {
            int lo = 0;
            int hi = (int)cm->list_length - 1;
            while (lo <= hi) {
                int mid = (lo + hi) >> 1;
                uint16_t got = cm->unicode_list[mid];
                if (got == rcp) {
                    return cm->glyph_id_start + (uint32_t)mid;
                }
                if (got < rcp) {
                    lo = mid + 1;
                } else {
                    hi = mid - 1;
                }
            }
        }
    }
    return 0;
}

static int glyph_advance(const lv_font_fmt_txt_glyph_dsc_t *gd)
{
    return (int)((gd->adv_w + 8) >> 4);
}

static void blit_glyph(uint8_t *fb, const lv_font_fmt_txt_dsc_t *dsc,
                       const lv_font_fmt_txt_glyph_dsc_t *gd, int pen_x, int baseline, int white)
{
    if (gd->box_w == 0 || gd->box_h == 0) {
        return;
    }
    /* 字模按点连续打包，一行的宽度不是补齐到整字节。 */
    int origin_x = pen_x + gd->ofs_x;
    int origin_y = baseline - (int)gd->box_h - gd->ofs_y;
    const uint8_t *bmp = dsc->glyph_bitmap + gd->bitmap_index;
    for (int gy = 0; gy < gd->box_h; gy++) {
        for (int gx = 0; gx < gd->box_w; gx++) {
            uint32_t bit_pos = (uint32_t)gy * gd->box_w + (uint32_t)gx;
            if (bmp[bit_pos >> 3] & (uint8_t)(0x80u >> (bit_pos & 7))) {
                if (white) {
                    set_white(fb, origin_x + gx, origin_y + gy);
                } else {
                    set_black(fb, origin_x + gx, origin_y + gy);
                }
            }
        }
    }
}

int fb_text_ink(uint8_t *fb, const lv_font_t *font, int x, int y_top, const char *utf8, int white)
{
    const lv_font_fmt_txt_dsc_t *dsc = font->dsc;
    int baseline = y_top + (int)font->line_height - (int)font->base_line;
    const char *p = utf8;
    while (*p) {
        uint32_t cp = utf8_next(&p);
        uint32_t id = glyph_id(font, cp);
        if (id == 0) {
            x += (int)font->line_height / 2;
            continue;
        }
        const lv_font_fmt_txt_glyph_dsc_t *gd = &dsc->glyph_dsc[id];
        blit_glyph(fb, dsc, gd, x, baseline, white);
        x += glyph_advance(gd);
    }
    return x;
}

int fb_text(uint8_t *fb, const lv_font_t *font, int x, int y_top, const char *utf8)
{
    return fb_text_ink(fb, font, x, y_top, utf8, 0);
}

int fb_text_width(const lv_font_t *font, const char *utf8)
{
    const lv_font_fmt_txt_dsc_t *dsc = font->dsc;
    int w = 0;
    const char *p = utf8;
    while (*p) {
        uint32_t cp = utf8_next(&p);
        uint32_t id = glyph_id(font, cp);
        if (id == 0) {
            w += (int)font->line_height / 2;
            continue;
        }
        w += glyph_advance(&dsc->glyph_dsc[id]);
    }
    return w;
}

void fb_fill(uint8_t *fb, int x, int y, int w, int h, int black)
{
    for (int yy = 0; yy < h; yy++) {
        for (int xx = 0; xx < w; xx++) {
            if (black) {
                set_black(fb, x + xx, y + yy);
            } else {
                set_white(fb, x + xx, y + yy);
            }
        }
    }
}

void fb_invert_rect(uint8_t *fb, int x, int y, int w, int h)
{
    if (w <= 0 || h <= 0) {
        return;
    }
    for (int yy = 0; yy < h; yy++) {
        for (int xx = 0; xx < w; xx++) {
            int px = x + xx;
            int py = y + yy;
            if ((unsigned)px >= FB_W || (unsigned)py >= FB_H) {
                continue;
            }
            fb[py * FB_STRIDE + (px >> 3)] ^= (uint8_t)(0x80u >> (px & 7));
        }
    }
}

void fb_rect(uint8_t *fb, int x, int y, int w, int h)
{
    if (w <= 0 || h <= 0) {
        return;
    }
    for (int xx = 0; xx < w; xx++) {
        set_black(fb, x + xx, y);
        set_black(fb, x + xx, y + h - 1);
    }
    for (int yy = 0; yy < h; yy++) {
        set_black(fb, x, y + yy);
        set_black(fb, x + w - 1, y + yy);
    }
}

void fb_disc(uint8_t *fb, int cx, int cy, int r)
{
    if (r < 1) {
        return;
    }
    int r2 = r * r;
    for (int dy = -r; dy <= r; dy++) {
        for (int dx = -r; dx <= r; dx++) {
            if (dx * dx + dy * dy <= r2) {
                set_black(fb, cx + dx, cy + dy);
            }
        }
    }
}

/* 空心圆。直径按外缘算，笔画向内收。 */
void fb_ring(uint8_t *fb, int x, int y, int diameter, int stroke)
{
    if (diameter < 3 || stroke < 1) {
        return;
    }
    int r_out = diameter / 2;
    int r_in = r_out - stroke;
    if (r_in < 1) {
        r_in = 1;
    }
    int cx = x + r_out;
    int cy = y + r_out;
    int outer = r_out * r_out;
    int inner = r_in * r_in;
    for (int dy = -r_out; dy <= r_out; dy++) {
        for (int dx = -r_out; dx <= r_out; dx++) {
            int dist = dx * dx + dy * dy;
            if (dist <= outer && dist >= inner) {
                set_black(fb, cx + dx, cy + dy);
            }
        }
    }
}

void fb_icon(uint8_t *fb, int x, int y, int side, const uint8_t *bits24)
{
    if (!bits24 || side <= 0) {
        return;
    }
    for (int dy = 0; dy < side; dy++) {
        int sy = dy * 24 / side;
        for (int dx = 0; dx < side; dx++) {
            int sx = dx * 24 / side;
            const uint8_t byte = bits24[sy * 3 + (sx >> 3)];
            if ((byte & (uint8_t)(0x80u >> (sx & 7))) == 0) {
                set_black(fb, x + dx, y + dy);
            }
        }
    }
}

static int in_pill(int x, int y, int w, int h)
{
    int r = h / 2;
    if (x < 0 || y < 0 || x >= w || y >= h) {
        return 0;
    }
    int cx = x;
    int cy = y;
    if (x < r && y < r) {
        cx = r;
        cy = r;
    } else if (x >= w - r && y < r) {
        cx = w - r - 1;
        cy = r;
    } else if (x < r && y >= h - r) {
        cx = r;
        cy = h - r - 1;
    } else if (x >= w - r && y >= h - r) {
        cx = w - r - 1;
        cy = h - r - 1;
    } else {
        return 1;
    }
    int dx = x - cx;
    int dy = y - cy;
    return dx * dx + dy * dy <= r * r;
}

void fb_pill(uint8_t *fb, int x, int y, int w, int h, int solid, int thresh)
{
    if (w <= 0 || h <= 0) {
        return;
    }
    for (int yy = 0; yy < h; yy++) {
        for (int xx = 0; xx < w; xx++) {
            if (!in_pill(xx, yy, w, h)) {
                continue;
            }
            if (solid || k_bayer[(y + yy) & 7][(x + xx) & 7] < thresh) {
                set_black(fb, x + xx, y + yy);
            }
        }
    }
}

static int c1b1_size(const uint8_t *bin, unsigned len, int *src_w, int *src_h)
{
    if (!bin || len < 12 || bin[0] != 'C' || bin[1] != '1' || bin[2] != 'B' || bin[3] != '1') {
        return 0;
    }
    *src_w = (int)bin[4] | ((int)bin[5] << 8);
    *src_h = (int)bin[6] | ((int)bin[7] << 8);
    if (*src_w <= 0 || *src_h <= 0 || (*src_w & 7) != 0) {
        return 0;
    }
    if (len < 12u + (unsigned)(*src_w / 8) * (unsigned)*src_h) {
        return 0;
    }
    return 1;
}

/* 一块目标点盖住好几颗原点。过半是墨就铺实黑，避免缩小后黑块发灰。 */
static void c1b1_scale(uint8_t *fb, const uint8_t *bin, int src_w, int src_h, int ox, int oy, int dw, int dh)
{
    const uint8_t *px = bin + 12;
    int stride = src_w / 8;
    for (int dy = 0; dy < dh; dy++) {
        int sy0 = dy * src_h / dh;
        int sy1 = (dy + 1) * src_h / dh;
        if (sy1 <= sy0) {
            sy1 = sy0 + 1;
        }
        for (int dx = 0; dx < dw; dx++) {
            int sx0 = dx * src_w / dw;
            int sx1 = (dx + 1) * src_w / dw;
            if (sx1 <= sx0) {
                sx1 = sx0 + 1;
            }
            int ink = 0;
            int n = 0;
            for (int sy = sy0; sy < sy1 && sy < src_h; sy++) {
                for (int sx = sx0; sx < sx1 && sx < src_w; sx++) {
                    const uint8_t byte = px[sy * stride + (sx >> 3)];
                    n++;
                    if ((byte & (uint8_t)(0x80u >> (sx & 7))) == 0) {
                        ink++;
                    }
                }
            }
            if (n > 0 && ink * 2 >= n) {
                set_black(fb, ox + dx, oy + dy);
            }
        }
    }
}

/* 任意尺寸的 C1B1。头里的宽高是原图，0 为墨、1 为纸。整幅缩进矩形。 */
void fb_c1b1_fit(uint8_t *fb, const uint8_t *bin, unsigned len, int x, int y, int w, int h)
{
    int src_w;
    int src_h;
    int dw;
    int dh;
    if (w <= 0 || h <= 0 || !c1b1_size(bin, len, &src_w, &src_h)) {
        return;
    }
    if (w * src_h <= h * src_w) {
        dw = w;
        dh = w * src_h / src_w;
    } else {
        dh = h;
        dw = h * src_w / src_h;
    }
    if (dw < 1 || dh < 1) {
        return;
    }
    c1b1_scale(fb, bin, src_w, src_h, x + (w - dw) / 2, y + (h - dh) / 2, dw, dh);
}

void fb_c1b1_fill(uint8_t *fb, const uint8_t *bin, unsigned len, int x, int y, int w, int h)
{
    int src_w;
    int src_h;
    if (w <= 0 || h <= 0 || !c1b1_size(bin, len, &src_w, &src_h)) {
        return;
    }
    c1b1_scale(fb, bin, src_w, src_h, x, y, w, h);
}

/*
 * C1B1：12 字节头，后面 800×800，0 为墨、1 为纸。
 * 中心仍在 (654,276)，边长收到原来的八分之七。墨按 32% 的疏密点铺，纸不覆盖底下的白。
 */
void fb_calligraphy(uint8_t *fb, const uint8_t *bin, unsigned len)
{
    if (!bin || len < 12 + 800 * 800 / 8) {
        return;
    }
    if (bin[0] != 'C' || bin[1] != '1' || bin[2] != 'B' || bin[3] != '1') {
        return;
    }
    const uint8_t *px = bin + 12;
    const int dst_x = 282;
    const int dst_y = -101;
    const int dst_w = 743;
    const int dst_h = 754;
    for (int y = 0; y < FB_H; y++) {
        int sy = (y - dst_y) * 800 / dst_h;
        if (sy < 0 || sy >= 800) {
            continue;
        }
        for (int x = dst_x; x < FB_W; x++) {
            int sx = (x - dst_x) * 800 / dst_w;
            if (sx < 0 || sx >= 800) {
                continue;
            }
            const uint8_t byte = px[sy * 100 + (sx >> 3)];
            if ((byte & (uint8_t)(0x80u >> (sx & 7))) != 0) {
                continue;
            }
            if (k_bayer[y & 7][x & 7] < 20) {
                set_black(fb, x, y);
            }
        }
    }
}
