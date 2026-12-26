/*
 * 模块：深睡 —— 关 EPD、保持 VBAT，BOOT(ext0) + 可选定时唤醒
 * 对齐 calligraphy-album/main/power_sleep.c（本工程无 PWR/EC11）
 */
#include "power_sleep.h"

#include "board_config.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_sleep.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "power_sleep";

static void wait_boot_idle(void)
{
    int guard = 0;
    while (gpio_get_level(BOOT_PIN) == 0 && guard < 300) {
        vTaskDelay(pdMS_TO_TICKS(10));
        guard++;
    }
    vTaskDelay(pdMS_TO_TICKS(30));
}

static void board_hold_rails(void)
{
    gpio_hold_en(VBAT_PIN_PWR);
    gpio_hold_en(EPD_PIN_PWR);
    gpio_hold_en(AUDIO_PIN_PWR);
    gpio_deep_sleep_hold_en();
}

void power_sleep_enter_deep(uint64_t sleep_us)
{
    gpio_set_level(EPD_PIN_PWR, 1);   /* 关 EPD */
    gpio_set_level(AUDIO_PIN_PWR, 1); /* 关 Audio */
    gpio_set_level(VBAT_PIN_PWR, 1);  /* 保持电池锁存 */

    wait_boot_idle();
    ESP_ERROR_CHECK(esp_sleep_enable_ext0_wakeup(BOOT_PIN, 0));

    if (sleep_us > 0) {
        const uint64_t max_us = 7ULL * 24ULL * 3600ULL * 1000000ULL;
        if (sleep_us > max_us) {
            sleep_us = max_us;
        }
        ESP_ERROR_CHECK(esp_sleep_enable_timer_wakeup(sleep_us));
        ESP_LOGI(TAG, "深睡：BOOT + 定时 %llu 秒",
                 (unsigned long long)(sleep_us / 1000000ULL));
    } else {
        ESP_LOGI(TAG, "深睡：仅 BOOT（无定时）");
    }

    board_hold_rails();
    esp_deep_sleep_start();
}
