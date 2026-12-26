/*
 * 模块：BOOT 专辑菜单（全刷列表；短按下、双击上、长按确认）
 */
#pragma once

#include "esp_err.h"
#include <stdbool.h>
#include <stdint.h>

typedef enum {
    ALBUM_MENU_CANCEL = 0,
    ALBUM_MENU_SWITCHED,
} album_menu_result_t;

/**
 * 显示专辑列表并交互。
 * paint：由调用方提供「画帧并全刷」；返回 ESP_OK 表示屏幕已更新。
 * 选中后会 gallery_select_album + NVS 保存专辑，index 置 0。
 */
typedef esp_err_t (*album_menu_paint_fn)(uint8_t *frame);

album_menu_result_t album_menu_run(uint8_t *frame, album_menu_paint_fn paint);
