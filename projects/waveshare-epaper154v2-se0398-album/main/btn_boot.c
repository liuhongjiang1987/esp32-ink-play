/*
 * 模块：BOOT 手势 —— 短按/双击在「松开」时判定；长按按住够久即触发
 *
 * 深睡 EXT0 在按下沿唤醒。唤醒那一次短按只负责「叫醒」，不翻页不刷屏；
 * 若按住够长仍可切专辑。叫醒后继续在 listen 窗内听下一次按键。
 */
#include "btn_boot.h"

#include "board_config.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "btn_boot";

#define BTN_POLL_MS   10
#define BTN_STABLE_MS 30

static void ensure_boot_gpio(void)
{
    gpio_config_t conf = {
        .pin_bit_mask = 1ULL << BOOT_PIN,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&conf);
}

static int boot_level(void)
{
    return gpio_get_level(BOOT_PIN);
}

btn_gesture_t btn_boot_listen_ex(int listen_ms, btn_wake_src_t wake, btn_listen_mode_t mode)
{
    ensure_boot_gpio();

    bool pressed = false;
    int press_t0 = 0;
    int clicks = 0;
    int last_rel = -1;
    int elapsed = 0;
    const bool wait_double = (mode == BTN_LISTEN_WAIT_DOUBLE);

    if (wait_double && listen_ms < BTN_DOUBLE_MS + 150) {
        listen_ms = BTN_DOUBLE_MS + 150;
    }

    /*
     * 深睡唤醒：消化「叫醒」那一次按键。
     * - 短按/很快松开 → 不产生翻页手势，继续听下一次
     * - 长按 → 切专辑
     * - 进来时已松开 → 叫醒已完成，直接听新按键
     */
    if (wake == BTN_WAKE_BOOT) {
        if (boot_level() == 0) {
            ESP_LOGI(TAG, "BOOT 唤醒：消化叫醒键（短按不翻页）");
            press_t0 = 0;
            while (boot_level() == 0) {
                vTaskDelay(pdMS_TO_TICKS(BTN_POLL_MS));
                elapsed += BTN_POLL_MS;
                if (elapsed >= BTN_LONG_MS) {
                    ESP_LOGI(TAG, "BOOT 长按 → 下一专辑");
                    while (boot_level() == 0) {
                        vTaskDelay(pdMS_TO_TICKS(BTN_POLL_MS));
                    }
                    return BTN_GESTURE_LONG_NEXT_ALBUM;
                }
            }
            ESP_LOGI(TAG, "BOOT 叫醒短按已吞掉，听下一次");
            elapsed = 0;
            pressed = false;
            clicks = 0;
            last_rel = -1;
        } else {
            ESP_LOGI(TAG, "BOOT 唤醒：叫醒键已松开，听下一次按键");
        }
    } else if (boot_level() == 0) {
        /* 交互窗：若进来时已按下，先等松开，避免把残留按下当新手势 */
        ESP_LOGI(TAG, "等待 BOOT 松开…");
        while (boot_level() == 0 && elapsed < BTN_LONG_MS + 500) {
            vTaskDelay(pdMS_TO_TICKS(BTN_POLL_MS));
            elapsed += BTN_POLL_MS;
            if (elapsed >= BTN_LONG_MS) {
                ESP_LOGI(TAG, "BOOT 长按 → 下一专辑");
                while (boot_level() == 0) {
                    vTaskDelay(pdMS_TO_TICKS(BTN_POLL_MS));
                }
                return BTN_GESTURE_LONG_NEXT_ALBUM;
            }
        }
        elapsed = 0;
        pressed = false;
    }

    const int hard_limit = listen_ms + (wait_double ? BTN_DOUBLE_MS : 0) + BTN_LONG_MS + 500;

    while (elapsed < hard_limit) {
        const int bl = boot_level();

        if (!pressed && bl == 0) {
            pressed = true;
            press_t0 = elapsed;
        } else if (pressed && bl == 0 && (elapsed - press_t0) >= BTN_LONG_MS) {
            ESP_LOGI(TAG, "BOOT 长按 → 下一专辑");
            while (boot_level() == 0) {
                vTaskDelay(pdMS_TO_TICKS(BTN_POLL_MS));
            }
            return BTN_GESTURE_LONG_NEXT_ALBUM;
        } else if (pressed && bl != 0) {
            const int dur = elapsed - press_t0;
            pressed = false;
            if (dur >= BTN_LONG_MS) {
                ESP_LOGI(TAG, "BOOT 长按(松开) → 下一专辑");
                return BTN_GESTURE_LONG_NEXT_ALBUM;
            }
            if (dur >= BTN_STABLE_MS) {
                clicks++;
                last_rel = elapsed;
                if (clicks >= 2) {
                    ESP_LOGI(TAG, "BOOT 双击 → 上一张");
                    return BTN_GESTURE_DOUBLE_PREV;
                }
                if (!wait_double) {
                    ESP_LOGI(TAG, "BOOT 短按(松开即) → 下一张");
                    return BTN_GESTURE_SHORT_NEXT;
                }
            }
        }

        if (wait_double && clicks == 1 && !pressed && last_rel >= 0 &&
            (elapsed - last_rel) >= BTN_DOUBLE_MS) {
            ESP_LOGI(TAG, "BOOT 短按(松开) → 下一张");
            return BTN_GESTURE_SHORT_NEXT;
        }

        const bool waiting_dbl =
            (wait_double && clicks == 1 && !pressed && last_rel >= 0 &&
             (elapsed - last_rel) < BTN_DOUBLE_MS);
        const bool idle = (!pressed && clicks == 0 && elapsed >= listen_ms);
        if (idle && !waiting_dbl) {
            return BTN_GESTURE_NONE;
        }

        vTaskDelay(pdMS_TO_TICKS(BTN_POLL_MS));
        elapsed += BTN_POLL_MS;
    }

    if (clicks >= 2) {
        return BTN_GESTURE_DOUBLE_PREV;
    }
    if (clicks == 1) {
        return BTN_GESTURE_SHORT_NEXT;
    }
    return BTN_GESTURE_NONE;
}

btn_gesture_t btn_boot_listen(int listen_ms, btn_wake_src_t wake)
{
    return btn_boot_listen_ex(listen_ms, wake, BTN_LISTEN_WAIT_DOUBLE);
}
