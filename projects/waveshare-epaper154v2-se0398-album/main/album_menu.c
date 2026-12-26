/*
 * 模块：专辑选择菜单
 * 竖拿构图（与照片 rotate270 / 逆时针 90° 同向），再映射进 768×552 面板缓冲。
 */
#include "album_menu.h"

#include <stdio.h>
#include <string.h>

#include "board_config.h"
#include "btn_boot.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "gallery_store.h"
#include "ui_text.h"

static const char *TAG = "album_menu";

/* 竖拿逻辑画布：与照片观感一致（552 宽 × 768 高） */
#define VIEW_W          552
#define VIEW_H          768

#define TITLE_SCALE     5
#define ROW_SCALE       4
#define HINT_SCALE      2
#define MENU_VISIBLE    7
#define MARGIN_X        36
#define CARD_PAD        14

/**
 * 竖拿 (vx,vy) → 面板 (px,py)：逆时针 90°
 * panel 768×552；px=vy, py=VIEW_W-1-vx
 */
static void view_set_pixel(uint8_t *panel, int vx, int vy, uint8_t color)
{
    if (vx < 0 || vy < 0 || vx >= VIEW_W || vy >= VIEW_H) {
        return;
    }
    const int px = vy;
    const int py = VIEW_W - 1 - vx;
    ui_fb_set_pixel(panel, px, py, color);
}

static void view_fill_rect(uint8_t *panel, int x, int y, int w, int h, uint8_t color)
{
    for (int yy = y; yy < y + h; ++yy) {
        for (int xx = x; xx < x + w; ++xx) {
            view_set_pixel(panel, xx, yy, color);
        }
    }
}

static void view_hline(uint8_t *panel, int x, int y, int w, uint8_t color)
{
    view_fill_rect(panel, x, y, w, 1, color);
}

#include "font8x8.inc"

static void view_draw_glyph(uint8_t *panel, int x, int y, char c, int scale, uint8_t color)
{
    if (c < 0x20 || c > 0x7E) {
        c = '?';
    }
    const uint8_t *g = FONT8X8[c - 0x20];
    for (int row = 0; row < 8; row++) {
        const uint8_t bits = g[row];
        for (int col = 0; col < 8; col++) {
            if (bits & (0x80 >> col)) {
                for (int sy = 0; sy < scale; sy++) {
                    for (int sx = 0; sx < scale; sx++) {
                        view_set_pixel(panel, x + col * scale + sx, y + row * scale + sy, color);
                    }
                }
            }
        }
    }
}

static int view_draw_text(uint8_t *panel, int x, int y, const char *text, int scale, uint8_t color)
{
    if (!text) {
        return x;
    }
    if (scale < 1) {
        scale = 1;
    }
    int cx = x;
    const int advance = 8 * scale;
    for (const char *p = text; *p; ++p) {
        if (*p == '\n') {
            cx = x;
            y += 8 * scale + scale;
            continue;
        }
        view_draw_glyph(panel, cx, y, *p, scale, color);
        cx += advance;
    }
    return cx;
}

static int clamp_scroll(int cursor, int scroll, int album_n)
{
    if (cursor < scroll) {
        scroll = cursor;
    }
    if (cursor >= scroll + MENU_VISIBLE) {
        scroll = cursor - MENU_VISIBLE + 1;
    }
    if (scroll < 0) {
        scroll = 0;
    }
    if (album_n > MENU_VISIBLE && scroll > album_n - MENU_VISIBLE) {
        scroll = album_n - MENU_VISIBLE;
    }
    return scroll;
}

static void render_menu(uint8_t *panel, int cursor, int scroll, int album_n)
{
    ui_fb_clear_white(panel, EPD_FRAME_BYTES);

    /* 顶栏：朱红条 + 黑字标题 */
    view_fill_rect(panel, 0, 0, VIEW_W, 88, EPD_RED);
    view_draw_text(panel, MARGIN_X, 28, "ALBUM", TITLE_SCALE, EPD_WHITE);

    /* 顶栏下细线 */
    view_hline(panel, MARGIN_X, 100, VIEW_W - 2 * MARGIN_X, EPD_BLACK);

    const int row_h = 8 * ROW_SCALE + 28;
    const int list_top = 120;
    const int card_w = VIEW_W - 2 * MARGIN_X;

    for (int row = 0; row < MENU_VISIBLE; ++row) {
        const int i = scroll + row;
        if (i >= album_n) {
            break;
        }
        const int y = list_top + row * row_h;
        const char *title = gallery_album_title_at(i);
        char line[40];
        snprintf(line, sizeof(line), "%02d  %s", i + 1, title ? title : "?");

        if (i == cursor) {
            /* 选中：黑底白字 + 左侧黄强调条 */
            view_fill_rect(panel, MARGIN_X, y, card_w, row_h - 10, EPD_BLACK);
            view_fill_rect(panel, MARGIN_X, y, 8, row_h - 10, EPD_YELLOW);
            view_draw_text(panel, MARGIN_X + CARD_PAD + 4, y + 10, line, ROW_SCALE, EPD_WHITE);
        } else {
            view_hline(panel, MARGIN_X, y + row_h - 12, card_w, EPD_YELLOW);
            view_draw_text(panel, MARGIN_X + CARD_PAD, y + 10, line, ROW_SCALE, EPD_BLACK);
        }
    }

    /* 底栏提示 */
    view_hline(panel, MARGIN_X, VIEW_H - 72, VIEW_W - 2 * MARGIN_X, EPD_BLACK);
    view_draw_text(panel, MARGIN_X, VIEW_H - 52, "short down   x2 up", HINT_SCALE, EPD_BLACK);
    view_draw_text(panel, MARGIN_X, VIEW_H - 28, "long OK", HINT_SCALE, EPD_RED);
}

album_menu_result_t album_menu_run(uint8_t *frame, album_menu_paint_fn paint)
{
    if (!frame || !paint) {
        return ALBUM_MENU_CANCEL;
    }
    if (gallery_reload() != ESP_OK) {
        ESP_LOGW(TAG, "无专辑可显示");
        return ALBUM_MENU_CANCEL;
    }
    const int album_n = gallery_album_count();
    if (album_n <= 0) {
        return ALBUM_MENU_CANCEL;
    }

    int cursor = 0;
    const char *cur = gallery_current_album_id();
    if (cur) {
        for (int i = 0; i < album_n; ++i) {
            if (strcmp(gallery_album_id_at(i), cur) == 0) {
                cursor = i;
                break;
            }
        }
    }

    int scroll = clamp_scroll(cursor, 0, album_n);
    ESP_LOGI(TAG, "进入专辑菜单 n=%d cursor=%d", album_n, cursor);
    render_menu(frame, cursor, scroll, album_n);
    if (paint(frame) != ESP_OK) {
        return ALBUM_MENU_CANCEL;
    }

    int64_t idle_deadline =
        esp_timer_get_time() + (int64_t)GALLERY_INTERACTIVE_MS * 1000LL;

    while (esp_timer_get_time() < idle_deadline) {
        int64_t remain_ms = (idle_deadline - esp_timer_get_time()) / 1000;
        if (remain_ms < (BTN_DOUBLE_MS + 150)) {
            break;
        }
        int slice = BTN_LISTEN_MS;
        if (remain_ms < slice) {
            slice = (int)remain_ms;
        }

        btn_gesture_t g = btn_boot_listen(slice, BTN_WAKE_NONE);
        if (g == BTN_GESTURE_NONE) {
            continue;
        }
        idle_deadline =
            esp_timer_get_time() + (int64_t)GALLERY_INTERACTIVE_MS * 1000LL;

        if (g == BTN_GESTURE_SHORT_NEXT) {
            cursor = (cursor + 1) % album_n;
        } else if (g == BTN_GESTURE_DOUBLE_PREV) {
            cursor = (cursor - 1 + album_n) % album_n;
        } else if (g == BTN_GESTURE_LONG_MENU) {
            const char *id = gallery_album_id_at(cursor);
            if (!id || gallery_select_album(id) != ESP_OK) {
                return ALBUM_MENU_CANCEL;
            }
            gallery_nvs_save_album(id);
            ESP_LOGI(TAG, "选中专辑 %s（保留该专辑进度）", id);
            return ALBUM_MENU_SWITCHED;
        } else {
            continue;
        }

        scroll = clamp_scroll(cursor, scroll, album_n);
        render_menu(frame, cursor, scroll, album_n);
        if (paint(frame) != ESP_OK) {
            return ALBUM_MENU_CANCEL;
        }
    }

    ESP_LOGI(TAG, "菜单超时取消");
    return ALBUM_MENU_CANCEL;
}
