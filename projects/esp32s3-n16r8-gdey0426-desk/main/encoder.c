/*
 * 模块：EC11 旋转编码器。
 * 转动只在回到停稳的那一档、并且确实离开过时记一格。
 * 按下只有一种结果：单击确认、双击取消，或长按回菜单。
 * 长按在按住满 0.7 秒时记下，松手不再算短按。
 * 松开时必须忘掉这一下的起点，否则下一次按下会拿旧时间去算长按。
 */
#include "encoder.h"

#include "driver/gpio.h"
#include "driver/rtc_io.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define PIN_CLK GPIO_NUM_4
#define PIN_DT GPIO_NUM_5
#define PIN_SW GPIO_NUM_6

static const int8_t k_qdec[16] = {
    0, -1, +1, 0,
    +1, 0, 0, -1,
    -1, 0, 0, +1,
    0, +1, -1, 0,
};

static int s_delta;
static int s_clicks;
static int s_taps;
static int s_doubles;
static int s_longs;
static int s_cancel;
static volatile uint8_t s_prev_ab;
static volatile uint8_t s_detent;
static volatile int s_sub;
static volatile int s_dir;
static volatile int64_t s_emit_us;
/* 两次短按的间隔。记在这颗任务里，刷屏卡住时也不会把间隔拉长。 */
#define DOUBLE_US 1500000
/* 落到格子上之后的接触抖动，这段时间内不再记第二格。 */
#define DETENT_GAP_US 10000

static void on_rotate(void *arg)
{
    (void)arg;
    uint8_t ab = (uint8_t)((gpio_get_level(PIN_CLK) << 1) | gpio_get_level(PIN_DT));
    uint8_t prev = s_prev_ab;
    if (ab == prev) {
        return;
    }
    int step = k_qdec[(prev << 2) | ab];
    s_prev_ab = ab;
    if (step == 0) {
        if (s_dir == 0) {
            return;
        }
        step = s_dir * 2;
    } else {
        s_dir = step > 0 ? 1 : -1;
    }
    int sub = s_sub;
    if ((sub > 0 && step < 0) || (sub < 0 && step > 0)) {
        sub = step;
    } else {
        sub += step;
    }
    if (ab == s_detent) {
        int64_t now = esp_timer_get_time();
        if ((sub >= 2 || sub <= -2) && now - s_emit_us > DETENT_GAP_US) {
            __atomic_fetch_add(&s_delta, sub > 0 ? 1 : -1, __ATOMIC_RELAXED);
            s_emit_us = now;
        }
        sub = 0;
        s_dir = 0;
    }
    s_sub = sub;
}

static void encoder_task(void *arg)
{
    (void)arg;
    int last_sw = gpio_get_level(PIN_SW);
    int64_t sw_us = 0;
    int64_t down_us = 0;
    int pending = 0;
    int64_t pending_us = 0;
    int long_sent = 0;

    for (;;) {
        int64_t now = esp_timer_get_time();
        int sw = gpio_get_level(PIN_SW);
        /* 先认边沿，再判长按。新的一下要从这一刻重计，不能沿用上一回的起点。 */
        if (sw != last_sw && now - sw_us > 30000) {
            sw_us = now;
            if (sw == 0) {
                down_us = now;
                long_sent = 0;
            } else if (last_sw == 0) {
                int64_t held_for = down_us != 0 ? now - down_us : 0;
                down_us = 0;
                if (!long_sent && held_for > 0 && held_for < 700000) {
                    __atomic_fetch_add(&s_taps, 1, __ATOMIC_RELAXED);
                    if (pending && now - pending_us < DOUBLE_US) {
                        pending = 0;
                        __atomic_fetch_add(&s_doubles, 1, __ATOMIC_RELAXED);
                    } else {
                        pending = 1;
                        pending_us = now;
                    }
                }
                long_sent = 0;
            }
            last_sw = sw;
        }
        if (sw == 0 && down_us != 0 && !long_sent && now - down_us >= 700000) {
            long_sent = 1;
            pending = 0;
            __atomic_fetch_add(&s_longs, 1, __ATOMIC_RELAXED);
        }
        if (__atomic_exchange_n(&s_cancel, 0, __ATOMIC_RELAXED)) {
            pending = 0;
        }
        if (pending && now - pending_us >= DOUBLE_US) {
            pending = 0;
            __atomic_fetch_add(&s_clicks, 1, __ATOMIC_RELAXED);
        }
        vTaskDelay(1);
    }
}

void encoder_start(void)
{
    /* 深睡 EXT1 会把这些脚改成 RTC IO。醒来后先交回数字 GPIO，再当编码器用。 */
    rtc_gpio_deinit(PIN_CLK);
    rtc_gpio_deinit(PIN_DT);
    rtc_gpio_deinit(PIN_SW);
    gpio_config_t in = {
        .pin_bit_mask = (1ULL << PIN_CLK) | (1ULL << PIN_DT) | (1ULL << PIN_SW),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&in));
    vTaskDelay(pdMS_TO_TICKS(2));
    s_prev_ab = (uint8_t)((gpio_get_level(PIN_CLK) << 1) | gpio_get_level(PIN_DT));
    s_detent = s_prev_ab;
    esp_err_t isr = gpio_install_isr_service(0);
    if (isr != ESP_OK && isr != ESP_ERR_INVALID_STATE) {
        ESP_ERROR_CHECK(isr);
    }
    ESP_ERROR_CHECK(gpio_set_intr_type(PIN_CLK, GPIO_INTR_ANYEDGE));
    ESP_ERROR_CHECK(gpio_set_intr_type(PIN_DT, GPIO_INTR_ANYEDGE));
    ESP_ERROR_CHECK(gpio_isr_handler_add(PIN_CLK, on_rotate, NULL));
    ESP_ERROR_CHECK(gpio_isr_handler_add(PIN_DT, on_rotate, NULL));
    xTaskCreate(encoder_task, "ec11", 3072, NULL, 6, NULL);
}

int encoder_take_delta(void)
{
    return __atomic_exchange_n(&s_delta, 0, __ATOMIC_RELAXED);
}

int encoder_take_click(void)
{
    return __atomic_exchange_n(&s_clicks, 0, __ATOMIC_RELAXED);
}

int encoder_take_tap(void)
{
    return __atomic_exchange_n(&s_taps, 0, __ATOMIC_RELAXED);
}

int encoder_take_double(void)
{
    return __atomic_exchange_n(&s_doubles, 0, __ATOMIC_RELAXED);
}

int encoder_take_long(void)
{
    return __atomic_exchange_n(&s_longs, 0, __ATOMIC_RELAXED);
}

void encoder_cancel_pending(void)
{
    __atomic_store_n(&s_cancel, 1, __ATOMIC_RELAXED);
}
