/*
 * 模块：相框图库 —— 本地顺序帧 photoframe/<album>/0000.bin …
 *
 * 翻页只靠 NVS：当前专辑 + 页码；打开对应序号文件即可。
 * 同步时按 NAS manifest 顺序写成 0000、0001…；切专辑才读 albums.lst。
 */
#pragma once

#include "esp_err.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PF_ALBUM_ID_MAX     16
#define PF_ALBUM_TITLE_MAX  24
#define PF_MAX_ALBUMS       8
#define PF_MAX_FRAMES       384

esp_err_t gallery_mount(void);
bool gallery_is_mounted(void);

/**
 * 挂载 TF，恢复 NVS 当前专辑与帧数（不扫目录、不解析 JSON）。
 * 切专辑或同步后若需刷新专辑表，传 force_album_list=true。
 */
esp_err_t gallery_prepare(bool force_album_list);

int gallery_album_count(void);
const char *gallery_album_id_at(int index);
const char *gallery_album_title_at(int index);

esp_err_t gallery_select_album(const char *album_id);
const char *gallery_current_album_id(void);
const char *gallery_current_album_title(void);

int gallery_frame_count(void);
/** 直接打开 photoframe/<album>/<index:04u>.bin */
esp_err_t gallery_load_frame(int index, uint8_t *dst);

void gallery_nvs_load_album(char *out, size_t out_len);
void gallery_nvs_save_album(const char *album_id);

uint16_t gallery_nvs_load_index_for(const char *album_id, unsigned count);
void gallery_nvs_save_index_for(const char *album_id, uint16_t idx);
uint16_t gallery_nvs_load_index(unsigned count);
void gallery_nvs_save_index(uint16_t idx);

/** 手动清空各专辑翻页进度（同步流程不再自动调用） */
void gallery_nvs_reset_indices(void);

/** 同步写入某专辑帧数（NVS + count 文件） */
void gallery_set_album_count(const char *album_id, uint16_t count);
uint16_t gallery_get_album_count(const char *album_id);

/** @deprecated 同 gallery_prepare(false) */
static inline esp_err_t gallery_reload(void)
{
    return gallery_prepare(true);
}
