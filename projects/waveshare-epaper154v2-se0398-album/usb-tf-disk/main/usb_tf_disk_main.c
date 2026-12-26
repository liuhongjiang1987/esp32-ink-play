/*
 * 模块：USB MSC 磁盘模式 —— 把板载 TF 卡挂成电脑 U 盘
 *
 * 硬件：微雪 ESP32-S3-ePaper-1.54 V2（SDMMC 1-bit：CLK39/CMD41/D0 40）
 * 用法：临时烧录本工程 → 访达出现磁盘 → 拷 photoframe/ → 安全推出
 *       → 再烧回 epd398-photo-frame（勿 erase_flash）
 *
 * 注意：本模式占用 USB-OTG，串口监视器不可用；进下载按住 BOOT 上电。
 */
#include <stdlib.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/sdmmc_host.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdmmc_cmd.h"
#include "tinyusb.h"
#include "tinyusb_default_config.h"
#include "tinyusb_msc.h"

static const char *TAG = "usb_tf_disk";

/* 与 epd398-photo-frame/board_config.h 一致 */
#define SD_PIN_CLK   GPIO_NUM_39
#define SD_PIN_CMD   GPIO_NUM_41
#define SD_PIN_D0    GPIO_NUM_40

#define TUSB_DESC_TOTAL_LEN (TUD_CONFIG_DESC_LEN + TUD_MSC_DESC_LEN)

enum {
    ITF_NUM_MSC = 0,
    ITF_NUM_TOTAL
};

enum {
    EDPT_CTRL_OUT = 0x00,
    EDPT_CTRL_IN = 0x80,
    EDPT_MSC_OUT = 0x01,
    EDPT_MSC_IN = 0x81,
};

static tusb_desc_device_t descriptor_config = {
    .bLength = sizeof(descriptor_config),
    .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB = 0x0200,
    .bDeviceClass = TUSB_CLASS_MISC,
    .bDeviceSubClass = MISC_SUBCLASS_COMMON,
    .bDeviceProtocol = MISC_PROTOCOL_IAD,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor = 0x303A,
    .idProduct = 0x4003,
    .bcdDevice = 0x100,
    .iManufacturer = 0x01,
    .iProduct = 0x02,
    .iSerialNumber = 0x03,
    .bNumConfigurations = 0x01
};

static uint8_t const msc_fs_configuration_desc[] = {
    TUD_CONFIG_DESCRIPTOR(1, ITF_NUM_TOTAL, 0, TUSB_DESC_TOTAL_LEN, TUSB_DESC_CONFIG_ATT_REMOTE_WAKEUP, 100),
    TUD_MSC_DESCRIPTOR(ITF_NUM_MSC, 0, EDPT_MSC_OUT, EDPT_MSC_IN, 64),
};

static char const *string_desc_arr[] = {
    (const char[]){0x09, 0x04},
    "Waveshare",
    "EPD398 TF Card",
    "0001",
    "TF Photoframe",
};

static tinyusb_msc_storage_handle_t storage_hdl;

/** 初始化板载 TF（1-bit SDMMC），不挂 VFS——交给 MSC */
static esp_err_t storage_init_sdmmc(sdmmc_card_t **out_card)
{
    esp_err_t ret = ESP_OK;
    bool host_init = false;
    sdmmc_card_t *sd_card = NULL;

    ESP_LOGI(TAG, "初始化 TF（CLK=%d CMD=%d D0=%d）", (int)SD_PIN_CLK, (int)SD_PIN_CMD, (int)SD_PIN_D0);

    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.max_freq_khz = SDMMC_FREQ_DEFAULT;

    sdmmc_slot_config_t slot_config = SDMMC_SLOT_CONFIG_DEFAULT();
    slot_config.width = 1;
    slot_config.clk = SD_PIN_CLK;
    slot_config.cmd = SD_PIN_CMD;
    slot_config.d0 = SD_PIN_D0;
    slot_config.cd = SDMMC_SLOT_NO_CD;
    slot_config.wp = SDMMC_SLOT_NO_WP;
    slot_config.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;

    sd_card = (sdmmc_card_t *)malloc(sizeof(sdmmc_card_t));
    ESP_GOTO_ON_FALSE(sd_card, ESP_ERR_NO_MEM, clean, TAG, "分配 sdmmc_card_t 失败");

    ESP_GOTO_ON_ERROR((*host.init)(), clean, TAG, "SDMMC host init 失败");
    host_init = true;

    ESP_GOTO_ON_ERROR(sdmmc_host_init_slot(host.slot, &slot_config), clean, TAG, "SDMMC slot init 失败");

    while (sdmmc_card_init(&host, sd_card) != ESP_OK) {
        ESP_LOGE(TAG, "未检测到 TF，3 秒后重试…");
        vTaskDelay(pdMS_TO_TICKS(3000));
    }

    sdmmc_card_print_info(stdout, sd_card);
    *out_card = sd_card;
    return ESP_OK;

clean:
    if (host_init) {
        if (host.flags & SDMMC_HOST_FLAG_DEINIT_ARG) {
            host.deinit_p(host.slot);
        } else {
            (*host.deinit)();
        }
    }
    free(sd_card);
    return ret;
}

void app_main(void)
{
    ESP_LOGI(TAG, "USB TF 磁盘模式（无读卡器拷贝 photoframe）");

    static sdmmc_card_t *card = NULL;
    ESP_ERROR_CHECK(storage_init_sdmmc(&card));

    tinyusb_msc_storage_config_t storage_cfg = {
        .mount_point = TINYUSB_MSC_STORAGE_MOUNT_USB,
        .fat_fs = {
            .base_path = NULL,
            .config.max_files = 8,
            .format_flags = 0,
        },
        .medium.card = card,
    };
    ESP_ERROR_CHECK(tinyusb_msc_new_storage_sdmmc(&storage_cfg, &storage_hdl));

    tinyusb_config_t tusb_cfg = TINYUSB_DEFAULT_CONFIG();
    tusb_cfg.descriptor.device = &descriptor_config;
    tusb_cfg.descriptor.full_speed_config = msc_fs_configuration_desc;
    tusb_cfg.descriptor.string = string_desc_arr;
    tusb_cfg.descriptor.string_count = sizeof(string_desc_arr) / sizeof(string_desc_arr[0]);
    ESP_ERROR_CHECK(tinyusb_driver_install(&tusb_cfg));

    ESP_LOGI(TAG, "已枚举为 U 盘：请拷入 photoframe/（manifest.json + frames/），然后烧回相框固件");
    while (true) {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
