/*
 * 模块：白天自动翻页排程（CST-8）
 * 9:00～18:00 每 30 分钟可自动下一张；其余时间只睡到次日/当日 9:00。
 */
#include "day_schedule.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "board_config.h"
#include "esp_log.h"

static const char *TAG = "day_sched";

#define DAY_START_HOUR  9
#define DAY_END_HOUR    18

static void ensure_tz(void)
{
    static bool done;
    if (done) {
        return;
    }
    setenv("TZ", "CST-8", 1);
    tzset();
    done = true;
}

bool day_schedule_time_valid(void)
{
    ensure_tz();
    time_t now = time(NULL);
    if (now < 1700000000) {
        return false;
    }
    struct tm local = {0};
    localtime_r(&now, &local);
    return (local.tm_year + 1900) >= 2024;
}

bool day_schedule_auto_flip_allowed(void)
{
    if (!day_schedule_time_valid()) {
        /* 无时钟时保守：不当作白天，避免夜间乱翻；仍靠 BOOT */
        return false;
    }
    time_t now = time(NULL);
    struct tm local = {0};
    localtime_r(&now, &local);
    return local.tm_hour >= DAY_START_HOUR && local.tm_hour < DAY_END_HOUR;
}

static time_t mktime_local(struct tm *t)
{
    return mktime(t);
}

uint32_t day_schedule_sleep_sec(void)
{
    ensure_tz();
    if (!day_schedule_time_valid()) {
        ESP_LOGW(TAG, "时钟无效 → 回退 %u 秒", (unsigned)GALLERY_AUTO_SEC);
        return GALLERY_AUTO_SEC;
    }

    time_t now = time(NULL);
    struct tm local = {0};
    localtime_r(&now, &local);

    struct tm target = local;
    target.tm_sec = 0;
    target.tm_isdst = -1;

    if (local.tm_hour < DAY_START_HOUR) {
        /* 今早 9:00 */
        target.tm_hour = DAY_START_HOUR;
        target.tm_min = 0;
        time_t t = mktime_local(&target);
        uint32_t sec = (t > now) ? (uint32_t)(t - now) : 60;
        ESP_LOGI(TAG, "未到白天 → 睡到今日 %02d:00（%u 秒）", DAY_START_HOUR, sec);
        return sec;
    }

    if (local.tm_hour >= DAY_END_HOUR) {
        /* 明日 9:00 */
        target.tm_mday += 1;
        target.tm_hour = DAY_START_HOUR;
        target.tm_min = 0;
        time_t t = mktime_local(&target);
        uint32_t sec = (t > now) ? (uint32_t)(t - now) : 60;
        ESP_LOGI(TAG, "已过白天 → 睡到次日 %02d:00（%u 秒）", DAY_START_HOUR, sec);
        return sec;
    }

    /* 白天：下一拍 = min(now+30min, 今日 18:00)；若已贴近 18:00 则睡到明日 9:00 */
    time_t next_flip = now + (time_t)GALLERY_AUTO_SEC;
    target.tm_hour = DAY_END_HOUR;
    target.tm_min = 0;
    time_t day_end = mktime_local(&target);

    if (next_flip >= day_end) {
        target = local;
        target.tm_mday += 1;
        target.tm_hour = DAY_START_HOUR;
        target.tm_min = 0;
        target.tm_sec = 0;
        target.tm_isdst = -1;
        time_t t = mktime_local(&target);
        uint32_t sec = (t > now) ? (uint32_t)(t - now) : 60;
        ESP_LOGI(TAG, "白天末班后 → 睡到次日 %02d:00（%u 秒）", DAY_START_HOUR, sec);
        return sec;
    }

    uint32_t sec = (uint32_t)(next_flip - now);
    if (sec < 30) {
        sec = 30;
    }
    ESP_LOGI(TAG, "白天内 → %u 秒后自动下一张", sec);
    return sec;
}
