/*
 * 模块：锁屏深睡。
 * 睡前等按键松开，避免刚睡又被低电平叫醒。
 * GPIO4/5/6 是 RTC 脚，EXT1 任一脚为低即可唤醒。
 */
#include "power_sleep.h"

#include "clock.h"
#include "driver/gpio.h"
#include "esp_attr.h"
#include "esp_bit_defs.h"
#include "esp_log.h"
#include "esp_sleep.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "power";

#define PIN_CLK GPIO_NUM_4
#define PIN_DT GPIO_NUM_5
#define PIN_SW GPIO_NUM_6
#define LOCK_MAGIC 0x51de51de

RTC_DATA_ATTR static uint32_t s_magic;
RTC_DATA_ATTR static int s_armed;
RTC_DATA_ATTR static int s_card_id;

static void encoder_pins_listen(void)
{
    gpio_config_t in = {
        .pin_bit_mask = (1ULL << PIN_CLK) | (1ULL << PIN_DT) | (1ULL << PIN_SW),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&in);
}

static void wait_encoder_idle(void)
{
    int guard = 0;
    encoder_pins_listen();
    /* 按下未松开时不能睡，否则会马上醒。最多等约 3 秒。 */
    while (guard < 300) {
        if (gpio_get_level(PIN_SW) != 0 && gpio_get_level(PIN_CLK) != 0 &&
            gpio_get_level(PIN_DT) != 0) {
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
        guard++;
    }
    vTaskDelay(pdMS_TO_TICKS(30));
}

void power_lock_mark(int card_id)
{
    s_magic = LOCK_MAGIC;
    s_armed = 1;
    s_card_id = card_id;
}

void power_lock_clear(void)
{
    s_armed = 0;
}

int power_lock_armed(void)
{
    return s_magic == LOCK_MAGIC && s_armed;
}

int power_lock_card_id(void)
{
    if (s_magic != LOCK_MAGIC) {
        return 0;
    }
    return s_card_id;
}

int power_woke_timer(void)
{
    uint32_t causes = esp_sleep_get_wakeup_causes();
    return (causes & BIT(ESP_SLEEP_WAKEUP_TIMER)) != 0 &&
           (causes & BIT(ESP_SLEEP_WAKEUP_EXT1)) == 0;
}

int power_woke_encoder(void)
{
    uint32_t causes = esp_sleep_get_wakeup_causes();
    return (causes & BIT(ESP_SLEEP_WAKEUP_EXT1)) != 0;
}

void power_lock_sleep(uint64_t sleep_us)
{
    int clk;
    int dt;
    int sw;
    uint64_t mask = 0;

    clock_radio_stop();
    wait_encoder_idle();
    /* 深睡期间内部上拉要先打开，睡下去后由保持功能留住。 */
    gpio_pullup_en(PIN_CLK);
    gpio_pullup_en(PIN_DT);
    gpio_pullup_en(PIN_SW);
    gpio_pulldown_dis(PIN_CLK);
    gpio_pulldown_dis(PIN_DT);
    gpio_pulldown_dis(PIN_SW);
    clk = gpio_get_level(PIN_CLK);
    dt = gpio_get_level(PIN_DT);
    sw = gpio_get_level(PIN_SW);
    ESP_LOGI(TAG, "睡前电平 CLK=%d DT=%d SW=%d", clk, dt, sw);

    /* 只把此刻仍为高的脚加入任一脚拉低唤醒，避免空闲已是低电平的脚立刻叫醒。 */
    if (clk) {
        mask |= 1ULL << PIN_CLK;
    }
    if (dt) {
        mask |= 1ULL << PIN_DT;
    }
    if (sw) {
        mask |= 1ULL << PIN_SW;
    }
    if (mask != 0) {
        ESP_ERROR_CHECK(esp_sleep_enable_ext1_wakeup_io(mask, ESP_EXT1_WAKEUP_ANY_LOW));
    } else {
        ESP_LOGW(TAG, "编码器脚都是低，这次只靠定时醒来");
    }

    if (sleep_us < 1000000ULL) {
        sleep_us = 1000000ULL;
    }
    ESP_ERROR_CHECK(esp_sleep_enable_timer_wakeup(sleep_us));
    ESP_LOGI(TAG, "锁屏深睡 %llu 秒", (unsigned long long)(sleep_us / 1000000ULL));
    esp_deep_sleep_start();
}
