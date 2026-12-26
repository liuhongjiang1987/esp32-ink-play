/*
 * 模块：画出待机天气，并按本地配置的地址读取 NAS 上的 weather.json。
 * 坐标按现行天气画面。地名固定「成都」，不跟 JSON 里的地名走。
 * 还没读到或读取失败时，继续用下面这份样例，避免把空画面刷上去。
 * weather_warm 在后台对时并读农历。天气等进入天气页再读。
 * 气温下面的一行是「农历：」加月日，有节日就接在后面。这一行不来自 NAS。
 *
 * JSON 形状见仓库 nas/weather/fetch_weather.py 写出的 weather.json。
 */
#include "weather.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "clock.h"
#include "draw.h"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "weather_icons.h"
#include "wifi_local.h"

/* 两个标题同一字号、同一行。下面按 8px 一档拉开，避免地名和气温贴在一起。 */
#define COL_X 72
#define HOUR_X 340
#define HOUR_COL_W 60
#define DAY_X 340
#define TRACK_X 138
#define TRACK_W 176

#define LABEL_Y 80
#define CITY_Y 128
/* 成都行框底在 182，气温数字墨迹顶比行顶低 9。上下空白按优化前的 26px、24px 放大到 2 倍。 */
#define TEMP_Y 225
#define HL_Y 368
#define HOUR_LABEL_Y 128
/* 数字墨迹顶在 TEMP_Y+9。图标 48px 是 24px 线稿的 2 倍，和数字顶边对齐。 */
#define NOW_ICON 48
/* 农历行左侧的小日历，高和 22px 粗体的行框一致。 */
#define LUNAR_ICON_W 20
#define LUNAR_ICON_GAP 6

typedef struct {
    char label[16];
    int temp;
    int icon;
    int sunset;
} hour_slot_t;

typedef struct {
    char name[16];
    int lo;
    int hi;
    int icon;
} day_slot_t;

static hour_slot_t s_hours[7] = {
    {"现在", 13, 101, 0},
    {"18时", 13, 101, 0},
    {"日落", 0, 0, 1},
    {"19时", 13, 101, 0},
    {"20时", 13, 101, 0},
    {"21时", 12, 101, 0},
    {"22时", 11, 101, 0},
};

static day_slot_t s_days[5] = {
    {"今天", 10, 15, 101},
    {"周五", 9, 19, 100},
    {"周六", 8, 18, 100},
    {"周日", 9, 17, 100},
    {"周一", 8, 14, 101},
};

static int s_temp = 13;
static int s_max = 15;
static int s_min = 10;
static int s_icon = 101;
/* 农历一行。读到之前留空，不拿样例冒充。 */
static char s_lunar[80];
static SemaphoreHandle_t s_view_lock;
static volatile int s_warm_state;

static void view_lock(void)
{
    if (s_view_lock) {
        xSemaphoreTake(s_view_lock, portMAX_DELAY);
    }
}

static void view_unlock(void)
{
    if (s_view_lock) {
        xSemaphoreGive(s_view_lock);
    }
}

/* 两根装订环加黑顶栏。画在农历文字左边，行框 22px。 */
static void draw_calendar(uint8_t *fb, int x, int y)
{
    fb_fill(fb, x + 4, y, 2, 5, 1);
    fb_fill(fb, x + 14, y, 2, 5, 1);
    fb_fill(fb, x, y + 3, LUNAR_ICON_W, 18, 1);
    fb_fill(fb, x + 2, y + 9, LUNAR_ICON_W - 4, 10, 0);
}

static int lunar_text_limit(void)
{
    int prefix = LUNAR_ICON_W + LUNAR_ICON_GAP + fb_text_width(&oppo_bold_22, "农历：");
    return DAY_X - COL_X - 16 - prefix;
}

static void draw_centered(uint8_t *fb, const lv_font_t *font, int cx, int y, const char *s)
{
    int w = fb_text_width(font, s);
    fb_text(fb, font, cx - w / 2, y, s);
}

static void draw_hours(uint8_t *fb)
{
    fb_text(fb, &oppo_regular_24, HOUR_X, LABEL_Y, "天气状况");
    for (int i = 0; i < 7; i++) {
        const hour_slot_t *h = &s_hours[i];
        int cx = HOUR_X + i * HOUR_COL_W + HOUR_COL_W / 2;
        draw_centered(fb, &oppo_regular_20, cx, HOUR_LABEL_Y, h->label);
        const uint8_t *icon = h->sunset ? weather_icon_sunset() : weather_icon_bits(h->icon);
        fb_icon(fb, cx - 12, HOUR_LABEL_Y + 26, 24, icon);
        if (!h->sunset) {
            char buf[8];
            snprintf(buf, sizeof(buf), "%d°", h->temp);
            draw_centered(fb, &oppo_regular_22, cx, HOUR_LABEL_Y + 54, buf);
        }
    }
}

static void draw_days(uint8_t *fb)
{
    int lo = s_days[0].lo;
    int hi = s_days[0].hi;
    for (int i = 1; i < 5; i++) {
        if (s_days[i].lo < lo) {
            lo = s_days[i].lo;
        }
        if (s_days[i].hi > hi) {
            hi = s_days[i].hi;
        }
    }
    int span = hi - lo;
    if (span < 1) {
        span = 1;
    }
    for (int i = 0; i < 5; i++) {
        const day_slot_t *d = &s_days[i];
        int y = 228 + i * 38;
        char lo_buf[8];
        char hi_buf[8];
        snprintf(lo_buf, sizeof(lo_buf), "%d°", d->lo);
        snprintf(hi_buf, sizeof(hi_buf), "%d°", d->hi);
        fb_text(fb, &oppo_regular_22, DAY_X, y + 2, d->name);
        fb_icon(fb, DAY_X + 56, y + 2, 22, weather_icon_bits(d->icon));
        fb_text(fb, &oppo_regular_22, DAY_X + 86, y + 2, lo_buf);
        fb_text(fb, &oppo_regular_22, DAY_X + 330, y + 2, hi_buf);
        int seg_x = (d->lo - lo) * TRACK_W / span;
        int seg_w = (d->hi - d->lo) * TRACK_W / span;
        if (seg_w < 4) {
            seg_w = 4;
        }
        fb_pill(fb, DAY_X + TRACK_X, y + 9, TRACK_W, 8, 0, 6);
        fb_pill(fb, DAY_X + TRACK_X + seg_x, y + 9, seg_w, 8, 1, 0);
    }
}

void weather_draw(uint8_t *fb, const uint8_t *ltx, unsigned ltx_len,
                  const char *date, const char *hm)
{
    char num[8];
    int x;

    view_lock();
    fb_clear(fb);
    fb_calligraphy(fb, ltx, ltx_len);

    fb_text(fb, &oppo_regular_22, COL_X, 36, date);
    x = fb_text_width(&oppo_regular_22, date);
    fb_text(fb, &oppo_regular_22, COL_X + x + 8, 36, hm);

    fb_text(fb, &oppo_regular_24, COL_X, LABEL_Y, "我的位置");
    fb_text(fb, &fz_xiaobiaosong_56, COL_X, CITY_Y, "成都");

    snprintf(num, sizeof(num), "%d", s_temp);
    x = fb_text(fb, &oppo_light_108, COL_X, TEMP_Y, num);
    /* 字库里的度数圆圈有 38px，这里改画 26px，贴在数字右上。 */
    fb_ring(fb, x + 6, TEMP_Y + 9, 26, 3);
    fb_icon(fb, x + 48, TEMP_Y + 9, NOW_ICON, weather_icon_bits(s_icon));

    if (s_lunar[0]) {
        draw_calendar(fb, COL_X, HL_Y);
        int tx = COL_X + LUNAR_ICON_W + LUNAR_ICON_GAP;
        tx = fb_text(fb, &oppo_bold_22, tx, HL_Y, "农历：");
        fb_text(fb, &oppo_bold_22, tx, HL_Y, s_lunar);
    }

    draw_hours(fb);
    draw_days(fb);
    view_unlock();
}

static const char *TAG = "weather";
#define BODY_MAX 8192

static char *s_body;
static int s_body_len;

static esp_err_t on_http(esp_http_client_event_t *evt)
{
    if (evt->event_id != HTTP_EVENT_ON_DATA || evt->data_len <= 0 || !s_body) {
        return ESP_OK;
    }
    if (s_body_len + evt->data_len >= BODY_MAX) {
        return ESP_FAIL;
    }
    memcpy(s_body + s_body_len, evt->data, (size_t)evt->data_len);
    s_body_len += evt->data_len;
    s_body[s_body_len] = 0;
    return ESP_OK;
}

static const char *skip_ws(const char *p)
{
    while (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t') {
        p++;
    }
    return p;
}

static const char *skip_value(const char *p)
{
    p = skip_ws(p);
    if (*p == '"') {
        p++;
        while (*p && *p != '"') {
            p++;
        }
        return *p == '"' ? p + 1 : NULL;
    }
    if (*p == '-' || (*p >= '0' && *p <= '9')) {
        if (*p == '-') {
            p++;
        }
        while (*p >= '0' && *p <= '9') {
            p++;
        }
        return p;
    }
    if (strncmp(p, "true", 4) == 0) {
        return p + 4;
    }
    if (strncmp(p, "false", 5) == 0) {
        return p + 5;
    }
    if (strncmp(p, "null", 4) == 0) {
        return p + 4;
    }
    if (*p == '{' || *p == '[') {
        char open = *p;
        char close = open == '{' ? '}' : ']';
        int depth = 0;
        do {
            if (*p == '"') {
                p++;
                while (*p && *p != '"') {
                    p++;
                }
            } else if (*p == open) {
                depth++;
            } else if (*p == close) {
                depth--;
            }
            if (*p == 0) {
                return NULL;
            }
            p++;
        } while (depth > 0);
        return p;
    }
    return NULL;
}

static const char *parse_string(const char *p, char *dst, size_t n)
{
    p = skip_ws(p);
    if (*p != '"') {
        return NULL;
    }
    p++;
    size_t i = 0;
    while (*p && *p != '"') {
        if (i + 1 < n) {
            dst[i++] = *p;
        }
        p++;
    }
    if (*p != '"') {
        return NULL;
    }
    dst[i] = 0;
    return p + 1;
}

static const char *parse_int(const char *p, int *out)
{
    p = skip_ws(p);
    int sign = 1;
    if (*p == '-') {
        sign = -1;
        p++;
    }
    if (*p < '0' || *p > '9') {
        return NULL;
    }
    int value = 0;
    while (*p >= '0' && *p <= '9') {
        value = value * 10 + (*p - '0');
        p++;
    }
    *out = value * sign;
    return p;
}

static const char *parse_hour(const char *p, hour_slot_t *slot)
{
    p = skip_ws(p);
    if (*p != '{') {
        return NULL;
    }
    p++;
    memset(slot, 0, sizeof(*slot));
    for (;;) {
        p = skip_ws(p);
        if (*p == '}') {
            return p + 1;
        }
        if (*p == ',') {
            p++;
            continue;
        }
        char key[24];
        p = parse_string(p, key, sizeof(key));
        if (!p) {
            return NULL;
        }
        p = skip_ws(p);
        if (*p != ':') {
            return NULL;
        }
        p++;
        if (strcmp(key, "label") == 0) {
            p = parse_string(p, slot->label, sizeof(slot->label));
        } else if (strcmp(key, "temperature") == 0) {
            p = parse_int(p, &slot->temp);
        } else if (strcmp(key, "icon") == 0) {
            p = parse_int(p, &slot->icon);
        } else if (strcmp(key, "sunset") == 0) {
            p = skip_ws(p);
            if (strncmp(p, "true", 4) == 0) {
                slot->sunset = 1;
                p += 4;
            } else if (strncmp(p, "false", 5) == 0) {
                p += 5;
            } else {
                return NULL;
            }
        } else {
            p = skip_value(p);
        }
        if (!p) {
            return NULL;
        }
    }
}

static const char *parse_day(const char *p, day_slot_t *slot)
{
    p = skip_ws(p);
    if (*p != '{') {
        return NULL;
    }
    p++;
    memset(slot, 0, sizeof(*slot));
    for (;;) {
        p = skip_ws(p);
        if (*p == '}') {
            return p + 1;
        }
        if (*p == ',') {
            p++;
            continue;
        }
        char key[24];
        p = parse_string(p, key, sizeof(key));
        if (!p) {
            return NULL;
        }
        p = skip_ws(p);
        if (*p != ':') {
            return NULL;
        }
        p++;
        if (strcmp(key, "name") == 0) {
            p = parse_string(p, slot->name, sizeof(slot->name));
        } else if (strcmp(key, "lo") == 0) {
            p = parse_int(p, &slot->lo);
        } else if (strcmp(key, "hi") == 0) {
            p = parse_int(p, &slot->hi);
        } else if (strcmp(key, "icon") == 0) {
            p = parse_int(p, &slot->icon);
        } else {
            p = skip_value(p);
        }
        if (!p) {
            return NULL;
        }
    }
}

static const char *find_key(const char *json, const char *key)
{
    char pattern[40];
    snprintf(pattern, sizeof(pattern), "\"%s\"", key);
    const char *hit = strstr(json, pattern);
    if (!hit) {
        return NULL;
    }
    hit = skip_ws(hit + strlen(pattern));
    if (*hit != ':') {
        return NULL;
    }
    return skip_ws(hit + 1);
}

static bool parse_body(const char *json, int *temp, int *tmax, int *tmin, int *icon,
                       hour_slot_t *hours, day_slot_t *days)
{
    const char *p = find_key(json, "temperature");
    const char *pmax = find_key(json, "temp_max");
    const char *pmin = find_key(json, "temp_min");
    const char *picon = find_key(json, "weather_icon");
    const char *phour = find_key(json, "hourly");
    const char *pdays = find_key(json, "days");
    if (!p || !pmax || !pmin || !phour || !pdays) {
        return false;
    }
    if (!parse_int(p, temp) || !parse_int(pmax, tmax) || !parse_int(pmin, tmin)) {
        return false;
    }
    if (!picon || !parse_int(picon, icon)) {
        *icon = 0;
    }
    phour = skip_ws(phour);
    pdays = skip_ws(pdays);
    if (*phour != '[' || *pdays != '[') {
        return false;
    }
    phour++;
    pdays++;
    for (int i = 0; i < 7; i++) {
        phour = parse_hour(phour, &hours[i]);
        if (!phour || hours[i].label[0] == 0 || (!hours[i].sunset && hours[i].icon == 0)) {
            return false;
        }
        phour = skip_ws(phour);
        if (*phour == ',') {
            phour++;
        }
    }
    for (int i = 0; i < 5; i++) {
        pdays = parse_day(pdays, &days[i]);
        if (!pdays || days[i].name[0] == 0) {
            return false;
        }
        pdays = skip_ws(pdays);
        if (*pdays == ',') {
            pdays++;
        }
    }
    if (*icon == 0 && days[0].icon != 0) {
        *icon = days[0].icon;
    }
    return *icon != 0;
}

static bool same_view(int temp, int tmax, int tmin, int icon,
                      const hour_slot_t *hours, const day_slot_t *days)
{
    if (temp != s_temp || tmax != s_max || tmin != s_min || icon != s_icon) {
        return false;
    }
    for (int i = 0; i < 7; i++) {
        if (strcmp(hours[i].label, s_hours[i].label) != 0 || hours[i].temp != s_hours[i].temp ||
            hours[i].icon != s_hours[i].icon || hours[i].sunset != s_hours[i].sunset) {
            return false;
        }
    }
    for (int i = 0; i < 5; i++) {
        if (strcmp(days[i].name, s_days[i].name) != 0 || days[i].lo != s_days[i].lo ||
            days[i].hi != s_days[i].hi || days[i].icon != s_days[i].icon) {
            return false;
        }
    }
    return true;
}

int weather_fetch(void)
{
    if (!s_body) {
        s_body = malloc(BODY_MAX);
        if (!s_body) {
            ESP_LOGE(TAG, "天气缓冲分配失败");
            return -1;
        }
    }
    s_body_len = 0;
    s_body[0] = 0;

    esp_http_client_config_t cfg = {
        .url = DESK_WEATHER_URL,
        .event_handler = on_http,
        /* NAS 缓存过期时会先拉上游，板子要等它写完再收 JSON。timeout_ms 是等待响应的网络超时。 */
        .timeout_ms = 45000,
    };
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (!client) {
        ESP_LOGW(TAG, "天气请求没有建立");
        return -1;
    }
    esp_err_t err = esp_http_client_perform(client);
    int status = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);
    if (err != ESP_OK || status != 200 || s_body_len == 0) {
        ESP_LOGW(TAG, "天气读取失败，状态 %d", status);
        return -1;
    }

    int temp = 0;
    int tmax = 0;
    int tmin = 0;
    int icon = 0;
    hour_slot_t hours[7];
    day_slot_t days[5];
    if (!parse_body(s_body, &temp, &tmax, &tmin, &icon, hours, days)) {
        ESP_LOGW(TAG, "天气 JSON 不完整");
        return -1;
    }
    view_lock();
    if (same_view(temp, tmax, tmin, icon, hours, days)) {
        view_unlock();
        ESP_LOGI(TAG, "天气没有变化");
        return 0;
    }
    s_temp = temp;
    s_max = tmax;
    s_min = tmin;
    s_icon = icon;
    memcpy(s_hours, hours, sizeof(s_hours));
    memcpy(s_days, days, sizeof(s_days));
    view_unlock();
    ESP_LOGI(TAG, "天气已更新：%d℃ 图标 %d", s_temp, s_icon);
    return 1;
}

static void copy_festivals(const char *p, char *dst, size_t n)
{
    size_t used = 0;
    dst[0] = 0;
    p = skip_ws(p);
    if (*p != '[') {
        return;
    }
    p++;
    for (;;) {
        char one[24];
        p = skip_ws(p);
        if (*p == ']' || *p == 0) {
            return;
        }
        if (*p == ',') {
            p++;
            continue;
        }
        p = parse_string(p, one, sizeof(one));
        if (!p || one[0] == 0) {
            return;
        }
        size_t add = strlen(one);
        size_t gap = used ? 1 : 0;
        if (used + gap + add + 1 > n) {
            return;
        }
        if (gap) {
            dst[used++] = ' ';
        }
        memcpy(dst + used, one, add);
        used += add;
        dst[used] = 0;
    }
}

static void store_lunar(const char *month, const char *day, const char *fest)
{
    char line[32];
    size_t n = 0;
    while (month[n] && n + 1 < sizeof(line)) {
        line[n] = month[n];
        n++;
    }
    for (size_t i = 0; day[i] && n + 1 < sizeof(line); i++) {
        line[n++] = day[i];
    }
    line[n] = 0;
    if (fest && fest[0]) {
        char with[80];
        size_t w = n;
        if (w + 1 < sizeof(with)) {
            memcpy(with, line, w);
            with[w++] = ' ';
            for (size_t i = 0; fest[i] && w + 1 < sizeof(with); i++) {
                with[w++] = fest[i];
            }
            with[w] = 0;
            /* 右列从 340 开始。日历和「农历：」占掉左侧，放不下节日就只留月日。 */
            if (fb_text_width(&oppo_bold_22, with) <= lunar_text_limit()) {
                memcpy(s_lunar, with, w + 1);
                return;
            }
        }
    }
    memcpy(s_lunar, line, n + 1);
}

void weather_lunar_fetch(void)
{
    if (!s_body) {
        s_body = malloc(BODY_MAX);
        if (!s_body) {
            ESP_LOGE(TAG, "农历缓冲分配失败");
            return;
        }
    }
    s_body_len = 0;
    s_body[0] = 0;

    time_t now = 0;
    time(&now);
    char url[128];
    struct tm local = {0};
    localtime_r(&now, &local);
    if (local.tm_year + 1900 >= 2024) {
        snprintf(url, sizeof(url),
                 "https://uapis.cn/api/v1/misc/lunartime?ts=%lld&timezone=Asia/Shanghai",
                 (long long)now);
    } else {
        snprintf(url, sizeof(url), "https://uapis.cn/api/v1/misc/lunartime?timezone=Asia/Shanghai");
    }

    esp_http_client_config_t cfg = {
        .url = url,
        .event_handler = on_http,
        .timeout_ms = 8000,
        .crt_bundle_attach = esp_crt_bundle_attach,
    };
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (!client) {
        ESP_LOGW(TAG, "农历请求没有建立");
        return;
    }
    esp_err_t err = esp_http_client_perform(client);
    int status = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);
    if (err != ESP_OK || status != 200 || s_body_len == 0) {
        ESP_LOGW(TAG, "农历读取失败，状态 %d", status);
        return;
    }

    const char *pm = find_key(s_body, "lunar_month_cn");
    const char *pd = find_key(s_body, "lunar_day_cn");
    char month[16];
    char day[16];
    char fest[40];
    if (!pm || !parse_string(pm, month, sizeof(month)) || month[0] == 0) {
        ESP_LOGW(TAG, "农历月份缺失");
        return;
    }
    if (!pd || !parse_string(pd, day, sizeof(day)) || day[0] == 0) {
        ESP_LOGW(TAG, "农历日期缺失");
        return;
    }
    fest[0] = 0;
    const char *pf = find_key(s_body, "lunar_festivals");
    if (pf) {
        copy_festivals(pf, fest, sizeof(fest));
    }
    view_lock();
    store_lunar(month, day, fest);
    view_unlock();
    ESP_LOGI(TAG, "农历 %s", s_lunar);
}

static void warm_task(void *arg)
{
    (void)arg;
    clock_sync();
    weather_lunar_fetch();
    s_warm_state = 2;
    vTaskDelete(NULL);
}

void weather_warm(void)
{
    if (s_warm_state != 0) {
        return;
    }
    if (!s_view_lock) {
        s_view_lock = xSemaphoreCreateMutex();
    }
    s_warm_state = 1;
    /* 比画面任务高一级，开机全刷占着 CPU 时网络仍能往前走。 */
    if (xTaskCreate(warm_task, "weather-net", 16384, NULL, 6, NULL) != pdPASS) {
        s_warm_state = 2;
    }
}

int weather_warm_done(void)
{
    return s_warm_state == 2;
}
