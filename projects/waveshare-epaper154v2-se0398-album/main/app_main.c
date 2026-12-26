/*
 * 模块：epd398-photo-frame — SE0398 A0 四色相框相册
 *
 * 硬件：微雪 ESP32-S3-ePaper-1.54 V2 + 华为 3.98" 裸 FPC（转接 24pin）
 * 协议：A0；色码 0黑 1白 2黄 3红；2bpp
 *
 * 当前行为（书法相册电源模型）：
 *   1) Flash 仅嵌「缺电」「SD卡异常」；照片在 TF /sdcard/epd/NN.bin
 *   2) 冷启动：显示当前页 → 交互窗 → 深睡 30 分钟
 *   3) 定时唤醒：自动下一张 → 深睡
 *   4) BOOT 深睡唤醒：叫醒短按不刷屏；再短按翻页 / 双击上一张 / 长按切专辑 → 交互窗 → 深睡
 *   5) 临界低电 → 刷缺电图 → 断 VBAT 深睡
 * 规划：NAS WiFi 拉 published（nas_sync），见 tools/nas/SYNC.md
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "bat_adc.h"
#include "board_config.h"
#include "btn_boot.h"
#include "day_schedule.h"
#include "nas_sync.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_sleep.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "gallery_store.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "power_sleep.h"

#define EPD_READY_TIMEOUT_US    (5 * 1000 * 1000LL)
#define EPD_REFRESH_TIMEOUT_US  (180 * 1000 * 1000LL)
#define EPD_TX_CHUNK            4092
#define NVS_NS                  "gallery"
#define NVS_KEY_SINCE_CLEAR     "clr"   /* 距上次全白清屏已刷几张 */
/* 每 N 张相册图做一次全白清屏（1=每张都清）；状态帧始终清 */
#define CLEAR_EVERY_N           3
/* 诊断全白：临时改为 1；日常保持 0 */
#define DIAG_WHITE_TEST         0

static const char *TAG = "epd398";

static spi_device_handle_t s_spi;
static uint8_t *s_frame;
DMA_ATTR static uint8_t s_tx[EPD_TX_CHUNK];

extern const uint8_t status_low_battery_bin_start[] asm("_binary_status_low_battery_bin_start");
extern const uint8_t status_low_battery_bin_end[] asm("_binary_status_low_battery_bin_end");
extern const uint8_t status_sd_error_bin_start[] asm("_binary_status_sd_error_bin_start");
extern const uint8_t status_sd_error_bin_end[] asm("_binary_status_sd_error_bin_end");

typedef struct {
    const uint8_t *start;
    const uint8_t *end;
} embed_frame_t;

static const embed_frame_t s_status_bat = {
    status_low_battery_bin_start, status_low_battery_bin_end,
};
static const embed_frame_t s_status_sd = {
    status_sd_error_bin_start, status_sd_error_bin_end,
};

/* ---------- 板级电源 ---------- */

static void board_power_release_hold(void)
{
    gpio_hold_dis(VBAT_PIN_PWR);
    gpio_hold_dis(EPD_PIN_PWR);
    gpio_hold_dis(AUDIO_PIN_PWR);
    gpio_deep_sleep_hold_dis();
}

static void board_power_init(void)
{
    gpio_config_t conf = {
        .intr_type = GPIO_INTR_DISABLE,
        .mode = GPIO_MODE_OUTPUT,
        .pin_bit_mask = (1ULL << EPD_PIN_PWR) | (1ULL << VBAT_PIN_PWR) | (1ULL << AUDIO_PIN_PWR),
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .pull_up_en = GPIO_PULLUP_DISABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&conf));
    gpio_set_level(AUDIO_PIN_PWR, 1);
    gpio_set_level(VBAT_PIN_PWR, 1);
    gpio_set_level(EPD_PIN_PWR, 1);
    board_power_release_hold();
}

static void board_epd_power_on(void)
{
    gpio_set_level(EPD_PIN_PWR, 0);
    vTaskDelay(pdMS_TO_TICKS(80));
}

static void board_epd_power_off(void)
{
    gpio_set_level(EPD_PIN_PWR, 1);
}

static void board_vbat_off(void)
{
    board_power_release_hold();
    gpio_set_level(VBAT_PIN_PWR, 0);
    ESP_LOGI(TAG, "VBAT 已切断");
}

/* ---------- SPI / EPD ---------- */

static void epd_write(bool data_mode, const uint8_t *bytes, size_t size)
{
    spi_transaction_t t = {
        .length = size * 8,
        .tx_buffer = bytes,
    };
    gpio_set_level(EPD_PIN_DC, data_mode ? 1 : 0);
    gpio_set_level(EPD_PIN_CS, 0);
    ESP_ERROR_CHECK(spi_device_transmit(s_spi, &t));
    gpio_set_level(EPD_PIN_CS, 1);
}

static void epd_cmd(uint8_t c)
{
    epd_write(false, &c, 1);
}

static void epd_data(const uint8_t *d, size_t n)
{
    epd_write(true, d, n);
}

static void epd_cmd_data(uint8_t c, const uint8_t *d, size_t n)
{
    epd_cmd(c);
    epd_data(d, n);
}

static esp_err_t epd_wait_idle(int64_t timeout_us, const char *what)
{
    const int64_t deadline = esp_timer_get_time() + timeout_us;
    while (gpio_get_level(EPD_PIN_BUSY) == 0) {
        if (esp_timer_get_time() >= deadline) {
            ESP_LOGE(TAG, "%s：BUSY 超时", what);
            return ESP_ERR_TIMEOUT;
        }
        /* 刷屏期间不记按键：刷完再听，按几下只算下次一次，避免连翻 */
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    return ESP_OK;
}

static void epd_reset(void)
{
    gpio_set_level(EPD_PIN_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(20));
    gpio_set_level(EPD_PIN_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(40));
    gpio_set_level(EPD_PIN_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(50));
}

static void epd_set_window_y(uint16_t y0, uint16_t y1)
{
    const uint16_t x1 = EPD_WIDTH - 1;
    const uint8_t window[] = {
        0x00, 0x00, (uint8_t)(x1 >> 8), (uint8_t)(x1 & 0xff),
        (uint8_t)(y0 >> 8), (uint8_t)(y0 & 0xff),
        (uint8_t)(y1 >> 8), (uint8_t)(y1 & 0xff),
        0x01,
    };
    epd_cmd_data(0x83, window, sizeof(window));
}

static esp_err_t epd_hw_init(void)
{
    static const uint8_t resolution[] = {
        (uint8_t)(EPD_WIDTH >> 8), (uint8_t)(EPD_WIDTH & 0xff),
        (uint8_t)(EPD_HEIGHT >> 8), (uint8_t)(EPD_HEIGHT & 0xff),
    };
    const uint8_t panel_setting = 0x0b;

    epd_reset();
    if (epd_wait_idle(EPD_READY_TIMEOUT_US, "硬复位") != ESP_OK) {
        return ESP_ERR_TIMEOUT;
    }
    vTaskDelay(pdMS_TO_TICKS(30));
    epd_cmd_data(0x00, &panel_setting, 1);
    epd_cmd_data(0x61, resolution, sizeof(resolution));
    epd_cmd(0x04);
    vTaskDelay(1);
    return epd_wait_idle(EPD_READY_TIMEOUT_US, "Power On");
}

static esp_err_t epd_send_frame(const uint8_t *frame)
{
    epd_cmd(0x04);
    vTaskDelay(1);
    if (epd_wait_idle(EPD_READY_TIMEOUT_US, "写帧前 Power On") != ESP_OK) {
        return ESP_ERR_TIMEOUT;
    }

    for (uint16_t source_y = 0; source_y < EPD_HEIGHT; ++source_y) {
        const uint16_t scan_y = (uint16_t)(EPD_HEIGHT - 1 - source_y);
        const uint16_t panel_y = (scan_y < EPD_HEIGHT / 2)
                                     ? (uint16_t)(scan_y * 2)
                                     : (uint16_t)(2 * (EPD_HEIGHT - scan_y) - 1);
        epd_set_window_y(panel_y, panel_y);
        epd_cmd(0x10);

        const uint8_t *row = frame + (size_t)source_y * EPD_ROW_BYTES;
        for (size_t i = 0; i < EPD_ROW_BYTES; ++i) {
            const uint8_t src = row[EPD_ROW_BYTES - 1 - i];
            s_tx[i] = (uint8_t)(((src & 0x03) << 6) | ((src & 0x0c) << 2) |
                                ((src & 0x30) >> 2) | ((src & 0xc0) >> 6));
        }
        epd_data(s_tx, EPD_ROW_BYTES);
        if ((source_y & 0x1f) == 0) {
            taskYIELD();
        }
    }
    epd_set_window_y(0, EPD_HEIGHT - 1);
    return ESP_OK;
}

static esp_err_t epd_refresh(void)
{
    epd_cmd(0x12);
    const uint8_t refresh = 0x00;
    epd_data(&refresh, 1);
    vTaskDelay(1);
    if (epd_wait_idle(EPD_REFRESH_TIMEOUT_US, "全刷") != ESP_OK) {
        return ESP_ERR_TIMEOUT;
    }
    vTaskDelay(pdMS_TO_TICKS(500));

    epd_cmd(0x02);
    const uint8_t power_off = 0x00;
    epd_data(&power_off, 1);
    vTaskDelay(1);
    return epd_wait_idle(EPD_READY_TIMEOUT_US, "Power Off");
}

static void epd_bus_init(void)
{
    gpio_config_t outputs = {
        .pin_bit_mask = (1ULL << EPD_PIN_RST) | (1ULL << EPD_PIN_DC) | (1ULL << EPD_PIN_CS),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config_t input = {
        .pin_bit_mask = 1ULL << EPD_PIN_BUSY,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    spi_bus_config_t bus = {
        .mosi_io_num = EPD_PIN_MOSI,
        .miso_io_num = GPIO_NUM_NC,
        .sclk_io_num = EPD_PIN_SCK,
        .quadwp_io_num = GPIO_NUM_NC,
        .quadhd_io_num = GPIO_NUM_NC,
        .max_transfer_sz = EPD_TX_CHUNK,
    };
    spi_device_interface_config_t dev = {
        .clock_speed_hz = EPD_SPI_HZ,
        .mode = 0,
        .spics_io_num = GPIO_NUM_NC,
        .queue_size = 1,
    };

    ESP_ERROR_CHECK(gpio_config(&outputs));
    ESP_ERROR_CHECK(gpio_config(&input));
    gpio_set_level(EPD_PIN_CS, 1);
    gpio_set_level(EPD_PIN_DC, 0);
    gpio_set_level(EPD_PIN_RST, 1);
    ESP_ERROR_CHECK(spi_bus_initialize(EPD_SPI_HOST, &bus, SPI_DMA_CH_AUTO));
    ESP_ERROR_CHECK(spi_bus_add_device(EPD_SPI_HOST, &dev, &s_spi));
}

/* ---------- 帧 / NVS / SD ---------- */

static uint32_t frame_checksum(const uint8_t *frame)
{
    uint32_t sum = 0;
    for (size_t i = 0; i < (size_t)EPD_FRAME_BYTES; ++i) {
        sum += frame[i];
    }
    return sum;
}

static void frame_color_hist(const uint8_t *frame, unsigned out[4])
{
    out[0] = out[1] = out[2] = out[3] = 0;
    for (size_t i = 0; i < (size_t)EPD_FRAME_BYTES; ++i) {
        const uint8_t b = frame[i];
        out[(b >> 6) & 3]++;
        out[(b >> 4) & 3]++;
        out[(b >> 2) & 3]++;
        out[b & 3]++;
    }
}

static esp_err_t load_embed(const embed_frame_t *e, uint8_t *dst)
{
    const size_t len = (size_t)(e->end - e->start);
    if (len != (size_t)EPD_FRAME_BYTES) {
        ESP_LOGE(TAG, "嵌入帧长度 %u != %d", (unsigned)len, EPD_FRAME_BYTES);
        return ESP_ERR_INVALID_SIZE;
    }
    memcpy(dst, e->start, EPD_FRAME_BYTES);
    return ESP_OK;
}

/* 全白帧：2bpp 色码 1=白，每字节 0b01_01_01_01 = 0x55 */
static void frame_fill_white(uint8_t *frame)
{
    memset(frame, 0x55, EPD_FRAME_BYTES);
}

static esp_err_t epd_paint_and_refresh(uint8_t *frame, const char *tag)
{
    unsigned hist[4];
    frame_color_hist(frame, hist);
    ESP_LOGI(TAG, "%s… sum=%lu 黑白黄红=%u/%u/%u/%u",
             tag, (unsigned long)frame_checksum(frame),
             hist[0], hist[1], hist[2], hist[3]);
    if (epd_send_frame(frame) != ESP_OK || epd_refresh() != ESP_OK) {
        return ESP_FAIL;
    }
    return ESP_OK;
}

static esp_err_t show_frame(uint8_t *frame, bool clear_first)
{
    board_epd_power_on();
    vTaskDelay(pdMS_TO_TICKS(100));
    if (epd_hw_init() != ESP_OK) {
        return ESP_FAIL;
    }

    if (clear_first) {
        uint8_t *keep = heap_caps_malloc(EPD_FRAME_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!keep) {
            keep = heap_caps_malloc(EPD_FRAME_BYTES, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        }
        if (!keep) {
            return ESP_ERR_NO_MEM;
        }
        memcpy(keep, frame, EPD_FRAME_BYTES);
        ESP_LOGI(TAG, "先全白清屏…");
        frame_fill_white(s_frame);
        if (epd_paint_and_refresh(s_frame, "清屏全刷") != ESP_OK) {
            free(keep);
            return ESP_FAIL;
        }
        memcpy(frame, keep, EPD_FRAME_BYTES);
        free(keep);
        if (epd_hw_init() != ESP_OK) {
            return ESP_FAIL;
        }
    }

    if (epd_paint_and_refresh(frame, "全刷中") != ESP_OK) {
        return ESP_FAIL;
    }
    board_epd_power_off();
    return ESP_OK;
}

#if DIAG_WHITE_TEST
/* 诊断：清屏两次 → 全白测试图，停住便于观察中缝竖线 */
static esp_err_t diag_clear_twice_then_white(void)
{
    board_epd_power_on();
    vTaskDelay(pdMS_TO_TICKS(100));
    if (epd_hw_init() != ESP_OK) {
        return ESP_FAIL;
    }

    for (int i = 1; i <= 2; ++i) {
        ESP_LOGI(TAG, "诊断清屏 #%d/2", i);
        frame_fill_white(s_frame);
        if (epd_paint_and_refresh(s_frame, "诊断清屏") != ESP_OK) {
            return ESP_FAIL;
        }
        if (epd_hw_init() != ESP_OK) {
            return ESP_FAIL;
        }
    }

    ESP_LOGI(TAG, "诊断：刷全白测试图");
    frame_fill_white(s_frame);
    if (epd_paint_and_refresh(s_frame, "全白测试") != ESP_OK) {
        return ESP_FAIL;
    }
    board_epd_power_off();
    ESP_LOGI(TAG, "诊断完成：请观察全白画面中缝是否仍有两道竖线");
    return ESP_OK;
}
#endif

static esp_err_t show_status(const embed_frame_t *status)
{
    if (load_embed(status, s_frame) != ESP_OK) {
        return ESP_FAIL;
    }
    /* 状态帧始终先清，避免残影盖住告警 */
    return show_frame(s_frame, true);
}

/* 距上次清屏已显示张数；深睡后仍从 NVS 续计 */
static uint8_t gallery_load_since_clear(void)
{
    nvs_handle_t h;
    uint8_t n = 0;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) {
        return 0;
    }
    if (nvs_get_u8(h, NVS_KEY_SINCE_CLEAR, &n) != ESP_OK) {
        n = 0;
    }
    nvs_close(h);
    return n;
}

static void gallery_save_since_clear(uint8_t n)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    nvs_set_u8(h, NVS_KEY_SINCE_CLEAR, n);
    nvs_commit(h);
    nvs_close(h);
}

/**
 * 是否该在本张前垫全白（不改 NVS；刷成功后再 commit）。
 * since = 自上次垫白后已显示张数；达到 CLEAR_EVERY_N 才再垫白。
 * 注意：不要把 since==0 当成「必须清」——缺省/复位时从 0 起计，前 N 张直接出图。
 */
static bool gallery_should_clear(uint8_t *out_next_since)
{
#if CLEAR_EVERY_N <= 1
    if (out_next_since) {
        *out_next_since = 1;
    }
    return true;
#else
    const uint8_t since = gallery_load_since_clear();
    const bool need = (since >= (uint8_t)CLEAR_EVERY_N);
    if (out_next_since) {
        *out_next_since = need ? 1 : (uint8_t)(since + 1);
    }
    ESP_LOGI(TAG, "清屏策略：since=%u → %s清 (每 %d 张)",
             since, need ? "" : "不", CLEAR_EVERY_N);
    return need;
#endif
}

static uint16_t clamp_index(int idx, unsigned count)
{
    if (count == 0) {
        return 0;
    }
    while (idx < 0) {
        idx += (int)count;
    }
    return (uint16_t)(idx % (int)count);
}

/** 挂载 + NVS 恢复专辑/帧数；翻页不扫目录 */
static bool prepare_gallery(void)
{
    return gallery_prepare(false) == ESP_OK;
}

/**
 * delta：相对当前页偏移。
 * 翻页（delta!=0）计入「每 CLEAR_EVERY_N 张垫一次全白」；
 * 仅重显（delta==0）默认不垫白；若计数已被置到阈值（如切专辑）则仍垫白。
 */
static esp_err_t show_gallery_delta(int delta)
{
    if (!prepare_gallery()) {
        return ESP_ERR_NOT_FOUND;
    }
    const unsigned count = (unsigned)gallery_frame_count();
    uint16_t idx = clamp_index((int)gallery_nvs_load_index(count) + delta, count);
    ESP_LOGI(TAG, "显示 %s #%u / %u (delta=%d)",
             gallery_current_album_id() ? gallery_current_album_id() : "?",
             idx, count, delta);
    if (gallery_load_frame((int)idx, s_frame) != ESP_OK) {
        return ESP_FAIL;
    }

    uint8_t next_since = gallery_load_since_clear();
    bool clear_first = false;
    if (delta != 0) {
        clear_first = gallery_should_clear(&next_since);
    } else if (next_since >= (uint8_t)CLEAR_EVERY_N) {
        clear_first = true;
        next_since = 1;
    }

    if (show_frame(s_frame, clear_first) != ESP_OK) {
        return ESP_FAIL;
    }
    if (delta != 0 || clear_first) {
        gallery_save_since_clear(next_since);
    }
    gallery_nvs_save_index(idx);
    return ESP_OK;
}

/** 长按：切到下一专辑并续播该专辑进度 */
static esp_err_t show_next_album(void)
{
    if (!prepare_gallery()) {
        return ESP_ERR_NOT_FOUND;
    }
    (void)gallery_prepare(true); /* 切专辑才读 albums.lst */
    const int n = gallery_album_count();
    if (n <= 0) {
        return ESP_ERR_NOT_FOUND;
    }
    int cur = 0;
    const char *id = gallery_current_album_id();
    if (id) {
        for (int i = 0; i < n; ++i) {
            if (strcmp(gallery_album_id_at(i), id) == 0) {
                cur = i;
                break;
            }
        }
    }
    const int next = (cur + 1) % n;
    const char *nid = gallery_album_id_at(next);
    if (!nid || gallery_select_album(nid) != ESP_OK) {
        return ESP_FAIL;
    }
    gallery_nvs_save_album(nid);
    /* 切专辑：把计数拉满，重显时强制垫一次白 */
    gallery_save_since_clear((uint8_t)CLEAR_EVERY_N);
    ESP_LOGI(TAG, "切换专辑 %d→%d %s（续播该专辑进度）", cur, next, nid);
    return show_gallery_delta(0);
}

/* ---------- 低电 ---------- */

static void enter_low_battery_shutdown(void)
{
    ESP_LOGW(TAG, "临界低电 → 刷缺电图后关断");
    if (!bat_adc_low_icon_shown()) {
        if (show_status(&s_status_bat) != ESP_OK) {
            ESP_LOGE(TAG, "缺电帧刷新失败");
        }
        bat_adc_set_low_icon_shown(true);
    }
    board_epd_power_off();
    gpio_set_level(AUDIO_PIN_PWR, 1);
    vTaskDelay(pdMS_TO_TICKS(200));
    board_vbat_off();
    vTaskDelay(pdMS_TO_TICKS(100));
    power_sleep_enter_deep(0);
}

static bool check_battery_or_shutdown(void)
{
    int vbat_mv = 0;
    if (bat_adc_read_mv(&vbat_mv) != ESP_OK) {
        ESP_LOGW(TAG, "电池电压读取失败，跳过低电检查");
        return false;
    }
    if (bat_adc_is_critical(vbat_mv)) {
        enter_low_battery_shutdown();
        return true;
    }
    if (bat_adc_low_icon_shown() && vbat_mv >= BAT_RECOVER_MV) {
        ESP_LOGI(TAG, "电压已恢复 %dmV，清除低电标志", vbat_mv);
        bat_adc_set_low_icon_shown(false);
    }
    return false;
}

/* ---------- 交互 / 主流程（书法相册模型） ---------- */

/** 冷启动强制同步；定时唤醒约每 6 小时再拉一次 */
#define NAS_SYNC_INTERVAL_SEC (6u * 3600u)

static void try_nas_sync(bool force)
{
    if (!force && !nas_sync_due(NAS_SYNC_INTERVAL_SEC)) {
        ESP_LOGI(TAG, "NAS 同步未到期，跳过");
        return;
    }
    esp_err_t err = nas_sync_run();
    if (err == ESP_ERR_INVALID_STATE) {
        ESP_LOGW(TAG, "NAS 同步被 BOOT 中止");
        return;
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "NAS 同步未成功：%s（沿用卡上已有图）", esp_err_to_name(err));
        return;
    }
}

static void handle_boot_gesture(btn_gesture_t g)
{
    if (g == BTN_GESTURE_DOUBLE_PREV) {
        if (show_gallery_delta(-1) != ESP_OK) {
            ESP_LOGW(TAG, "上一张失败");
        }
    } else if (g == BTN_GESTURE_SHORT_NEXT) {
        if (show_gallery_delta(1) != ESP_OK) {
            ESP_LOGW(TAG, "下一张失败");
        }
    } else if (g == BTN_GESTURE_LONG_NEXT_ALBUM) {
        if (show_next_album() != ESP_OK) {
            ESP_LOGW(TAG, "切换专辑失败");
        }
    }
}

static void run_interactive_session(void)
{
    int64_t idle_deadline = esp_timer_get_time() + (int64_t)GALLERY_INTERACTIVE_MS * 1000LL;
    ESP_LOGI(TAG, "交互清醒窗 %d ms", GALLERY_INTERACTIVE_MS);

    while (esp_timer_get_time() < idle_deadline) {
        if (check_battery_or_shutdown()) {
            return;
        }
        int64_t now = esp_timer_get_time();
        int64_t remain_ms = (idle_deadline - now) / 1000;
        if (remain_ms <= 0) {
            break;
        }
        int slice = BTN_LISTEN_MS;
        if (remain_ms < slice) {
            slice = (int)remain_ms;
        }
        if (slice < (BTN_DOUBLE_MS + 150)) {
            break;
        }

        btn_gesture_t g = btn_boot_listen(slice, BTN_WAKE_NONE);
        if (g == BTN_GESTURE_NONE) {
            continue;
        }
        handle_boot_gesture(g);
        idle_deadline = esp_timer_get_time() + (int64_t)GALLERY_INTERACTIVE_MS * 1000LL;
        ESP_LOGI(TAG, "手势 g=%d，交互窗重置", (int)g);
    }
    ESP_LOGI(TAG, "交互窗结束 → 准备深睡");
}

static void enter_auto_deep_sleep(void)
{
    const uint32_t sleep_sec = day_schedule_sleep_sec();
    const uint64_t sleep_us = (uint64_t)sleep_sec * 1000000ULL;
    ESP_LOGI(TAG, "即将深睡 %u 秒（白天自动翻 / 夜间睡到 9:00 / BOOT）", (unsigned)sleep_sec);
    vTaskDelay(pdMS_TO_TICKS(200));
    power_sleep_enter_deep(sleep_us);
}

static void handle_sd_error_then_sleep(void)
{
    ESP_LOGW(TAG, "SD 异常 → 刷状态帧，BOOT 唤醒重试");
    if (show_status(&s_status_sd) != ESP_OK) {
        ESP_LOGE(TAG, "SD 异常帧刷新失败");
    }
    vTaskDelay(pdMS_TO_TICKS(200));
    power_sleep_enter_deep(0); /* 仅 BOOT */
}

void app_main(void)
{
    const esp_sleep_wakeup_cause_t wake = esp_sleep_get_wakeup_cause();
    ESP_LOGI(TAG, "SE0398 A0 图库启动 wake=%d（书法相册电源模型）", (int)wake);

    esp_err_t nvs_err = nvs_flash_init();
    if (nvs_err == ESP_ERR_NVS_NO_FREE_PAGES || nvs_err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        nvs_err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(nvs_err);

    s_frame = heap_caps_malloc(EPD_FRAME_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_frame) {
        s_frame = heap_caps_malloc(EPD_FRAME_BYTES, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    }
    if (!s_frame) {
        ESP_LOGE(TAG, "无法分配帧缓冲");
        return;
    }

    board_power_init();
    epd_bus_init();

#if DIAG_WHITE_TEST
    (void)wake;
    ESP_LOGI(TAG, "DIAG_WHITE_TEST：清屏×2 → 全白");
    if (diag_clear_twice_then_white() != ESP_OK) {
        ESP_LOGE(TAG, "诊断刷白失败");
    }
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
#else

    if (bat_adc_init() != ESP_OK) {
        ESP_LOGW(TAG, "BAT_ADC 初始化失败，低电保护不可用");
    } else if (check_battery_or_shutdown()) {
        return;
    }

    if (wake == ESP_SLEEP_WAKEUP_TIMER) {
        if (day_schedule_auto_flip_allowed()) {
            ESP_LOGI(TAG, "定时唤醒（白天）→ 自动下一张");
            if (show_gallery_delta(1) != ESP_OK) {
                handle_sd_error_then_sleep();
                return;
            }
            try_nas_sync(false);
        } else {
            ESP_LOGI(TAG, "定时唤醒（非白天）→ 不翻页，继续睡到排程点");
            /* 顺带若到期仍可同步，不刷图 */
            try_nas_sync(false);
        }
        enter_auto_deep_sleep();
        return;
    }

    if (wake == ESP_SLEEP_WAKEUP_EXT0) {
        /*
         * 叫醒那一次短按不刷屏、不翻页；listen 内若紧接着再按才翻页/切专辑。
         * 无新手势则直接进交互窗（墨水屏保持深睡前画面）。
         */
        btn_gesture_t g = btn_boot_listen(BTN_LISTEN_MS, BTN_WAKE_BOOT);
        ESP_LOGI(TAG, "BOOT 唤醒后手势 g=%d（无手势则不刷屏）", (int)g);
        if (g != BTN_GESTURE_NONE) {
            handle_boot_gesture(g);
        }
        run_interactive_session();
        if (check_battery_or_shutdown()) {
            return;
        }
        enter_auto_deep_sleep();
        return;
    }

    /* 冷启动：先出图再同步，避免 BOOT 被 Wi-Fi/下载堵住 */
    ESP_LOGI(TAG, "冷启动 → 续看当前页 → NAS 同步");
    if (show_gallery_delta(0) != ESP_OK) {
        handle_sd_error_then_sleep();
        return;
    }
    try_nas_sync(true);
    run_interactive_session();
    if (check_battery_or_shutdown()) {
        return;
    }
    enter_auto_deep_sleep();
#endif /* DIAG_WHITE_TEST */
}
