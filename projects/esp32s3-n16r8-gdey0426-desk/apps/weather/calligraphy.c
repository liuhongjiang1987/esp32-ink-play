/*
 * 模块：兰亭序单字轮播。字库在 ltx 分区，点阵按游程压缩。
 * 7:00 到 20:00 的每个整点换下一个字，缺号不在目录里所以会跳过。
 * 序号和上次整点写在 NVS。窗口之外不改序号。换字由调用方全刷。
 */
#include "calligraphy.h"

#include "ltx_rle.h"
#include "ltx_sched.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "nvs.h"
#include "nvs_flash.h"

static const char *TAG = "ltx";

#define LTX_PIX (800 * 800 / 8)
#define LTX_BIN (12 + LTX_PIX)

static const uint8_t k_hdr[12] = {
    'C', '1', 'B', '1', 0x20, 0x03, 0x20, 0x03, 0x00, 0x01, 0x00, 0x00,
};

static const uint8_t *s_map;
static size_t s_map_bytes;
static esp_partition_mmap_handle_t s_mmap;
static uint16_t s_count;
static uint16_t s_index;
static uint32_t s_slot;
static bool s_have;
static bool s_ok;
static uint8_t *s_bin;

typedef struct __attribute__((packed)) {
    uint16_t number;
    uint16_t reserved;
    uint32_t offset;
    uint32_t length;
} ltx_ent_t;

static void nvs_ensure(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
}

static void nvs_load(void)
{
    nvs_ensure();
    nvs_handle_t handle;
    s_have = false;
    s_index = 0;
    s_slot = 0;
    if (nvs_open("desk", NVS_READONLY, &handle) != ESP_OK) {
        return;
    }
    uint16_t index = 0;
    if (nvs_get_u16(handle, "ltx_i", &index) == ESP_OK) {
        s_have = true;
        s_index = index;
        uint32_t slot = 0;
        if (nvs_get_u32(handle, "ltx_s", &slot) == ESP_OK) {
            s_slot = slot;
        }
    }
    nvs_close(handle);
}

static void nvs_save(void)
{
    nvs_handle_t handle;
    if (nvs_open("desk", NVS_READWRITE, &handle) != ESP_OK) {
        ESP_LOGW(TAG, "字序没写进 NVS");
        return;
    }
    nvs_set_u16(handle, "ltx_i", s_index);
    nvs_set_u32(handle, "ltx_s", s_slot);
    nvs_commit(handle);
    nvs_close(handle);
}

static bool map_pack(void)
{
    if (s_map) {
        return s_count > 0;
    }
    const esp_partition_t *part = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "ltx");
    if (!part) {
        ESP_LOGE(TAG, "没有 ltx 分区");
        return false;
    }
    if (esp_partition_mmap(part, 0, part->size, ESP_PARTITION_MMAP_DATA,
                           (const void **)&s_map, &s_mmap) != ESP_OK) {
        ESP_LOGE(TAG, "字库映射失败");
        s_map = NULL;
        return false;
    }
    s_map_bytes = part->size;
    if (s_map_bytes < 8 || memcmp(s_map, "LTXR", 4) != 0) {
        ESP_LOGE(TAG, "字库头不是 LTXR");
        return false;
    }
    memcpy(&s_count, s_map + 4, sizeof(s_count));
    if (s_count == 0 || 8u + 12u * (size_t)s_count > s_map_bytes) {
        ESP_LOGE(TAG, "字库目录坏了");
        s_count = 0;
        return false;
    }
    return true;
}

static bool entry_at(uint16_t index, ltx_ent_t *ent)
{
    if (index >= s_count) {
        return false;
    }
    memcpy(ent, s_map + 8 + 12u * (size_t)index, sizeof(*ent));
    if ((size_t)ent->offset + ent->length > s_map_bytes || ent->length == 0) {
        return false;
    }
    return true;
}

static bool decode_current(void)
{
    if (s_count == 0) {
        return false;
    }
    if (s_index >= s_count) {
        s_index = 0;
    }
    ltx_ent_t ent;
    if (!entry_at(s_index, &ent)) {
        ESP_LOGE(TAG, "目录项 %u 越界", s_index);
        return false;
    }
    if (!s_bin) {
        s_bin = heap_caps_malloc(LTX_BIN, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!s_bin) {
            s_bin = heap_caps_malloc(LTX_BIN, MALLOC_CAP_8BIT);
        }
        if (!s_bin) {
            ESP_LOGE(TAG, "字库缓冲分配失败");
            return false;
        }
    }
    memcpy(s_bin, k_hdr, sizeof(k_hdr));
    if (!ltx_rle_decode(s_map + ent.offset, ent.length, s_bin + 12, LTX_PIX)) {
        s_ok = false;
        ESP_LOGE(TAG, "解码 LTX_%03u 失败", ent.number);
        return false;
    }
    s_ok = true;
    ESP_LOGI(TAG, "当前字 LTX_%03u（%u/%u）", ent.number,
             (unsigned)s_index + 1u, s_count);
    return true;
}

static uint32_t slot_now(void)
{
    time_t now = 0;
    struct tm local = {0};
    time(&now);
    localtime_r(&now, &local);
    if (local.tm_year + 1900 < 2024) {
        return 0;
    }
    return ltx_slot(local.tm_year + 1900, local.tm_mon + 1, local.tm_mday, local.tm_hour);
}

/* 字序变了返回 true。时钟还没对上，或还在窗口外，返回 false。 */
static bool apply_due(void)
{
    uint32_t now = slot_now();
    if (now == 0) {
        if (!s_have) {
            s_index = 0;
            s_slot = 0;
            s_have = true;
            nvs_save();
            ESP_LOGI(TAG, "窗口外开机，先显示第一个字，进入 7 点再换");
        }
        return false;
    }
    if (!s_have) {
        s_index = 0;
        s_slot = now;
        s_have = true;
        nvs_save();
        ESP_LOGI(TAG, "第一次进入换字时段，这个整点不跳字");
        return false;
    }
    if (s_index >= s_count && s_count > 0) {
        s_index = 0;
    }
    int steps = 0;
    if (s_slot == 0) {
        steps = 1;
    } else if (now > s_slot) {
        steps = ltx_steps(s_slot, now);
        if (steps == 0) {
            steps = 1;
        }
    } else if (now < s_slot) {
        s_slot = now;
        nvs_save();
        return false;
    }
    if (steps <= 0 || s_count == 0) {
        return false;
    }
    s_index = (uint16_t)((s_index + (uint32_t)steps) % s_count);
    s_slot = now;
    nvs_save();
    ESP_LOGI(TAG, "换字，前进 %d 步", steps);
    return true;
}

void calligraphy_prepare(void)
{
    if (!map_pack()) {
        return;
    }
    nvs_load();
    apply_due();
    decode_current();
}

const uint8_t *calligraphy_bits(void)
{
    return s_ok ? s_bin : NULL;
}

unsigned calligraphy_len(void)
{
    return s_ok ? LTX_BIN : 0;
}

bool calligraphy_poll(void)
{
    if (!s_map || s_count == 0) {
        return false;
    }
    if (!apply_due()) {
        return false;
    }
    return decode_current();
}
