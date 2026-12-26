/*
 * 模块：桌面墨水屏的壳。开机停在菜单。
 * 单击确认，双击取消，长按回菜单。一次按下只算其中一种。
 * 番茄钟里单击开始时做底图，换档只局刷右侧，倒计时只局刷数字。
 * 天气一点就进入。对时和农历在后台进行；天气等进页后再读服务，到了再补一次画面。时钟每 30 秒改一次。
 * 菜单停满 1 分钟没人动，就进入锁屏。
 * 天气、未在走的番茄钟，闲置同样回到锁屏。
 * 锁屏画完后主控深睡。白天定时醒来换一次画面，夜里睡到 9 点。编码器醒来回到菜单。
 */
#include <string.h>
#include <time.h>

#include "calligraphy.h"
#include "clock.h"
#include "draw.h"
#include "encoder.h"
#include "epd.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "menu.h"
#include "pomodoro.h"
#include "power_sleep.h"
#include "slide.h"
#include "weather.h"

static const char *TAG = "desk";

enum {
    SCREEN_MENU = 0,
    SCREEN_POMO = 1,
    SCREEN_WEATHER = 2,
    SCREEN_SLIDE = 3,
};

static const int k_sec[] = {25 * 60, 5 * 60, 15 * 60};
static const char *k_name[] = {"番茄工作法", "短暂休息", "长时间休息"};

static uint8_t s_fb[FB_BYTES];
static uint8_t s_prev[FB_BYTES];
static int s_screen = SCREEN_MENU;
static int s_pick;
static int s_pick_shown = -1;
static int s_mode;
static int s_running;
static int s_done;
static int64_t s_end_us;
static int s_shown_sec = -1;
static int s_shown_mode = -1;
static int64_t s_turn_us;
static int64_t s_quiet_us;
static int64_t s_clock_us;
static int64_t s_fetch_us;
/* 按下开始后，先做底图，再让倒计时走动。全刷的几秒不计入时长。 */
static int s_arm_timer;
static int s_weather_follow;
static int64_t s_menu_idle_us;
static int64_t s_slide_us;
/* 锁屏停在夜里或还没对时。到了白天要先换一张，再按 10 分钟继续。 */
static int s_slide_night;
static char s_date_shown[40];
static char s_hm_shown[16];
/* 连续拧时先攒着，停一下再刷，避免一格一刷把中间档淹没。 */
#define TURN_SETTLE_US 120000
/* 菜单上没有任何转动或按键，超过这段时间就进入锁屏。 */
#define MENU_IDLE_US (60LL * 1000000)
/* 白天锁屏画面停留这么久再换一次。换图是整屏更换，用全刷。 */
#define SLIDE_HOLD_US (10LL * 60 * 1000000)
/* 北京时间。9 点起可以换画面，20 点起停住，直到第二天 9 点。 */
#define SLIDE_DAY_START 9
#define SLIDE_DAY_END 20
/* 停在天气页时，隔这么久再向天气服务读一次。退出天气页后不再读。 */
#define WEATHER_REFRESH_US (1LL * 3600 * 1000000)

static int display_sec(void)
{
    if (s_running) {
        int64_t left = (s_end_us - esp_timer_get_time()) / 1000000;
        if (left <= 0) {
            s_running = 0;
            s_done = 1;
            ESP_LOGI(TAG, "%s到点", k_name[s_mode]);
            return 0;
        }
        return (int)left;
    }
    if (s_done) {
        return 0;
    }
    return k_sec[s_mode];
}

static void reset_choice(void)
{
    s_running = 0;
    s_done = 0;
    ESP_LOGI(TAG, "复位，当前%s", k_name[s_mode]);
}

static void present_pomo(void)
{
    int sec = display_sec();
    int mode_changed = s_mode != s_shown_mode;
    int x;
    int y;
    int w;
    int h;
    pomodoro_draw(s_fb, s_mode, sec);
    /* 到点时 s_done 已在 display_sec 里置位，此时屏上还是上一秒。到点后睡眠。 */
    int just_done = s_done && s_shown_sec > 0;
    if (just_done) {
        epd_full(s_fb);
    } else if (s_arm_timer) {
        /* 选定的这一档先做成底图，倒计时从全刷结束才开始。 */
        epd_base(s_fb);
        s_arm_timer = 0;
        s_running = 1;
        s_end_us = esp_timer_get_time() + (int64_t)k_sec[s_mode] * 1000000;
        sec = k_sec[s_mode];
        ESP_LOGI(TAG, "开始%s %d 秒", k_name[s_mode], k_sec[s_mode]);
    } else if (s_shown_sec < 0 || epd_asleep()) {
        epd_base(s_fb);
    } else if (mode_changed) {
        pomodoro_ui_bounds(&x, &y, &w, &h);
        epd_partial_window(s_prev, s_fb, x, y, w, h);
    } else {
        pomodoro_time_bounds(&x, &y, &w, &h);
        epd_partial_window(s_prev, s_fb, x, y, w, h);
    }
    memcpy(s_prev, s_fb, FB_BYTES);
    s_shown_sec = sec;
    s_shown_mode = s_mode;
}

static void on_single(void)
{
    if (!s_running && !s_done) {
        s_arm_timer = 1;
    } else if (s_done) {
        s_done = 0;
    }
}

static void show_menu(void)
{
    menu_draw(s_fb, s_pick);
    if (s_pick_shown < 0) {
        epd_full(s_fb);
    } else {
        epd_partial_rect(s_prev, s_fb, 0, 0, FB_W, FB_H);
    }
    memcpy(s_prev, s_fb, FB_BYTES);
    s_pick_shown = s_pick;
}

static void paint_weather(int full)
{
    char date[40];
    char hm[16];
    date[0] = 0;
    hm[0] = 0;
    clock_format(date, sizeof(date), hm, sizeof(hm));
    weather_draw(s_fb, calligraphy_bits(), calligraphy_len(), date, hm);
    if (full) {
        epd_full(s_fb);
    } else {
        epd_partial_rect(s_prev, s_fb, 0, 0, FB_W, FB_H);
    }
    memcpy(s_prev, s_fb, FB_BYTES);
    memcpy(s_date_shown, date, sizeof(s_date_shown));
    memcpy(s_hm_shown, hm, sizeof(s_hm_shown));
    s_clock_us = esp_timer_get_time();
}

static void enter_app(int app)
{
    /* 进门这一下不要在应用里再变成一次单击。 */
    s_quiet_us = esp_timer_get_time() + 1600000;
    s_screen = app;
    s_menu_idle_us = esp_timer_get_time();
    if (app == SCREEN_POMO) {
        s_shown_sec = -1;
        present_pomo();
        return;
    }
    /* 先把已有的数据画上去，全刷马上开始。对时结束后再读天气，回来补一次。 */
    calligraphy_prepare();
    paint_weather(1);
    s_weather_follow = 1;
    s_fetch_us = 0;
    ESP_LOGI(TAG, "进入天气");
}

static void service_weather(void)
{
    if (!weather_warm_done()) {
        return;
    }
    int64_t now = esp_timer_get_time();
    int changed = 0;
    int follow = s_weather_follow;
    if (follow || s_fetch_us == 0 || now - s_fetch_us >= WEATHER_REFRESH_US) {
        changed = weather_fetch();
        s_fetch_us = esp_timer_get_time();
        s_weather_follow = 0;
        now = s_fetch_us;
    }
    /* 进页后的第一轮即使数字没变，也要把农历和真实天气补上。 */
    if (follow || changed == 1 || calligraphy_poll()) {
        paint_weather(1);
        return;
    }
    if (now - s_clock_us < 30LL * 1000000) {
        return;
    }
    char date[40];
    char hm[16];
    date[0] = 0;
    hm[0] = 0;
    clock_format(date, sizeof(date), hm, sizeof(hm));
    if (strcmp(date, s_date_shown) != 0 || strcmp(hm, s_hm_shown) != 0) {
        if (strcmp(date, s_date_shown) != 0) {
            weather_lunar_fetch();
        }
        paint_weather(0);
    } else {
        s_clock_us = now;
    }
}

static void back_menu(void)
{
    s_screen = SCREEN_MENU;
    s_pick_shown = -1;
    show_menu();
    s_menu_idle_us = esp_timer_get_time();
    ESP_LOGI(TAG, "回到菜单");
}

static void paint_slide(void)
{
    slide_draw(s_fb);
    epd_full(s_fb);
    memcpy(s_prev, s_fb, FB_BYTES);
}

/* 已对时，并且小时落在 [9, 20) 里，才允许按 10 分钟换画面。 */
static int slide_rotate_open(void)
{
    int hour = clock_hour();
    return hour >= SLIDE_DAY_START && hour < SLIDE_DAY_END;
}

static void rotate_slide(const char *why)
{
    s_slide_us = esp_timer_get_time();
    slide_fetch(slide_id());
    ESP_LOGI(TAG, "%s %d", why, slide_id());
    paint_slide();
    /* 换图这几秒里碰到的编码器动作不算把锁屏关掉。 */
    encoder_take_tap();
    encoder_take_click();
    encoder_take_double();
    encoder_take_long();
    encoder_take_delta();
    encoder_cancel_pending();
}

/* 白天按 10 分钟醒一次。夜里睡到下一个 9 点。还没对上时按 10 分钟再试。 */
static uint64_t lock_sleep_us(void)
{
    time_t now = 0;
    struct tm local = {0};
    struct tm next = {0};
    time_t target;
    int hour = clock_hour();

    if (hour < 0) {
        return SLIDE_HOLD_US;
    }
    if (hour >= SLIDE_DAY_START && hour < SLIDE_DAY_END) {
        return SLIDE_HOLD_US;
    }
    time(&now);
    localtime_r(&now, &local);
    next = local;
    next.tm_hour = SLIDE_DAY_START;
    next.tm_min = 0;
    next.tm_sec = 0;
    if (hour >= SLIDE_DAY_END) {
        next.tm_mday += 1;
    }
    target = mktime(&next);
    if (target <= now) {
        return SLIDE_HOLD_US;
    }
    return (uint64_t)(target - now) * 1000000ULL;
}

static void lock_sleep_now(void)
{
    int card = slide_id();
    if (card <= 0) {
        card = power_lock_card_id();
    }
    power_lock_mark(card);
    power_lock_sleep(lock_sleep_us());
}

static void wait_radio_ready(void)
{
    int wait = 0;
    /* 后台对时还在跑时不要再进一次 clock_sync，免得两边同时开 Wi-Fi。 */
    while (!weather_warm_done() && wait < 250) {
        vTaskDelay(pdMS_TO_TICKS(100));
        wait++;
    }
    clock_sync();
}

static void enter_slide(void)
{
    s_screen = SCREEN_SLIDE;
    s_slide_us = esp_timer_get_time();
    s_slide_night = !slide_rotate_open();
    /* 进锁屏前保证能对时。后台对时若已完成，这里只确认射频还开着。 */
    wait_radio_ready();
    slide_fetch(power_lock_card_id());
    ESP_LOGI(TAG, "进入锁屏，%s", s_slide_night ? "夜间停住" : "白天轮换");
    paint_slide();
    /* 换页这几秒里碰到的编码器动作不算把轮播关掉。 */
    encoder_take_tap();
    encoder_take_click();
    encoder_take_double();
    encoder_take_long();
    encoder_take_delta();
    encoder_cancel_pending();
    lock_sleep_now();
}

/* 定时从锁屏深睡醒来。白天重画一次锁屏，夜里保持屏上原来的图。 */
static void resume_lock_timer(void)
{
    s_screen = SCREEN_SLIDE;
    /* 定时醒来时后台对时任务还没启动，直接自己连网。 */
    clock_sync();
    if (!slide_rotate_open()) {
        ESP_LOGI(TAG, "定时醒来，夜间不换画面");
        lock_sleep_now();
        return;
    }
    slide_fetch(power_lock_card_id());
    paint_slide();
    lock_sleep_now();
}

static void service_slide(void)
{
    if (!slide_rotate_open()) {
        /* 20 点之后、9 点之前，或还没对时：留着当前画面，不换。 */
        s_slide_night = 1;
        return;
    }
    if (s_slide_night) {
        /* 夜里一直亮着锁屏，到 9 点先换一次，白天节奏重新开始。 */
        s_slide_night = 0;
        rotate_slide("锁屏换到");
        return;
    }
    if (esp_timer_get_time() - s_slide_us < SLIDE_HOLD_US) {
        return;
    }
    rotate_slide("锁屏换到");
}

static void desk_task(void *arg)
{
    (void)arg;
    epd_hw_init();
    encoder_start();
    ESP_LOGI(TAG, "醒来标记 锁屏=%d 定时=%d 编码器=%d",
             power_lock_armed(), power_woke_timer(), power_woke_encoder());

    /* 定时醒来只处理锁屏，不先画菜单。 */
    if (power_lock_armed() && power_woke_timer()) {
        ESP_LOGI(TAG, "定时唤醒，继续锁屏");
        resume_lock_timer();
    }
    if (power_woke_encoder()) {
        ESP_LOGI(TAG, "编码器唤醒，回到菜单");
    }
    power_lock_clear();

    weather_warm();
    show_menu();
    s_menu_idle_us = esp_timer_get_time();
    /* 叫醒的那一下转动或按下，不再当成菜单上的操作。 */
    encoder_take_tap();
    encoder_take_click();
    encoder_take_double();
    encoder_take_long();
    encoder_take_delta();
    encoder_cancel_pending();

    for (;;) {
        int held = encoder_take_long();
        if (held && s_screen != SCREEN_MENU) {
            back_menu();
            /* 返回这几秒里若松开，不能再把这一下当成菜单上的确认。 */
            encoder_take_tap();
            encoder_take_click();
            encoder_take_double();
            encoder_cancel_pending();
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        int doubled = encoder_take_double();
        int click = encoder_take_click();
        int tap = encoder_take_tap();
        int delta = encoder_take_delta();
        if (s_screen == SCREEN_SLIDE) {
            if (doubled || click || tap || delta) {
                back_menu();
                encoder_take_tap();
                encoder_take_click();
                encoder_take_double();
                encoder_cancel_pending();
                vTaskDelay(pdMS_TO_TICKS(20));
                continue;
            }
            service_slide();
        } else if (s_screen == SCREEN_MENU) {
            if (held || delta || tap || click || doubled) {
                s_menu_idle_us = esp_timer_get_time();
            }
            if (delta) {
                int pick = s_pick + delta;
                pick %= MENU_N;
                if (pick < 0) {
                    pick += MENU_N;
                }
                s_pick = pick;
                s_turn_us = esp_timer_get_time();
                encoder_cancel_pending();
            } else if (tap) {
                encoder_cancel_pending();
                int app = menu_app_at(s_pick);
                if (app != 0) {
                    enter_app(app);
                    continue;
                }
            }
            int turning = esp_timer_get_time() - s_turn_us < TURN_SETTLE_US;
            if (s_pick != s_pick_shown && !turning) {
                show_menu();
            } else if (!turning && esp_timer_get_time() - s_menu_idle_us >= MENU_IDLE_US) {
                enter_slide();
            }
        } else if (s_screen == SCREEN_POMO) {
            int quiet = esp_timer_get_time() < s_quiet_us;
            if (doubled && !quiet) {
                reset_choice();
            } else if (click && !quiet) {
                on_single();
            }
            if (!doubled && !s_running && delta) {
                int mode = s_mode + delta;
                mode %= 3;
                if (mode < 0) {
                    mode += 3;
                }
                s_mode = mode;
                s_done = 0;
                s_turn_us = esp_timer_get_time();
                encoder_cancel_pending();
                ESP_LOGI(TAG, "选中%s", k_name[s_mode]);
            }
            int sec = display_sec();
            /* 刚走到 00:00 时重新起算闲置，先把到点画面留一会儿。 */
            if (s_done && s_shown_sec > 0) {
                s_menu_idle_us = esp_timer_get_time();
            }
            int mode_changed = s_mode != s_shown_mode;
            int turning = esp_timer_get_time() - s_turn_us < TURN_SETTLE_US;
            if (s_arm_timer || ((sec != s_shown_sec || mode_changed) &&
                                !(mode_changed && turning && sec == s_shown_sec))) {
                present_pomo();
            }
        } else if (s_screen == SCREEN_WEATHER) {
            service_weather();
        }
        /* 菜单自己的闲置在上面处理。番茄钟正在走时保持醒着。 */
        if (s_screen != SCREEN_MENU && s_screen != SCREEN_SLIDE) {
            if (held || delta || tap || click || doubled) {
                s_menu_idle_us = esp_timer_get_time();
            }
            if (!(s_screen == SCREEN_POMO && (s_running || s_arm_timer)) &&
                esp_timer_get_time() - s_menu_idle_us >= MENU_IDLE_US) {
                enter_slide();
            }
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

void app_main(void)
{
    xTaskCreate(desk_task, "desk", 24576, NULL, 5, NULL);
}
