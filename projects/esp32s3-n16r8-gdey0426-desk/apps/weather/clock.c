/*
 * 模块：Station 连路由器，再向 ntp.aliyun.com 对时。时区固定北京时间，无夏令时。
 */
#include "clock.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include "nvs_flash.h"

#include "wifi_local.h"

static const char *TAG = "clock";

#define WIFI_CONNECTED_BIT BIT0
#define WIFI_FAIL_BIT BIT1

static EventGroupHandle_t s_wifi_events;
static int s_retry;
static bool s_wifi_ready;
static bool s_sntp_ready;
static bool s_wifi_started;
/* 深睡前主动停射频时，断开事件不要再去重连。 */
static bool s_wifi_stopping;

static void on_wifi(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        s_wifi_ready = false;
        if (s_wifi_stopping) {
            return;
        }
        if (s_retry < 6) {
            s_retry++;
            ESP_LOGW(TAG, "Wi-Fi 断开，重试 %d/6", s_retry);
            esp_wifi_connect();
        } else {
            xEventGroupSetBits(s_wifi_events, WIFI_FAIL_BIT);
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        s_retry = 0;
        s_wifi_ready = true;
        xEventGroupSetBits(s_wifi_events, WIFI_CONNECTED_BIT);
    }
    (void)data;
}

static bool time_is_valid(void)
{
    time_t now = 0;
    struct tm local = {0};
    time(&now);
    localtime_r(&now, &local);
    return local.tm_year + 1900 >= 2024;
}

static void wifi_bringup(void)
{
    if (s_wifi_events) {
        if (!s_wifi_started) {
            s_wifi_ready = false;
            s_wifi_stopping = false;
            s_retry = 0;
            xEventGroupClearBits(s_wifi_events, WIFI_CONNECTED_BIT | WIFI_FAIL_BIT);
            ESP_ERROR_CHECK(esp_wifi_start());
            s_wifi_started = true;
            ESP_LOGI(TAG, "重新打开 Wi-Fi");
            return;
        }
        if (!s_wifi_ready && s_retry >= 6) {
            s_retry = 0;
            xEventGroupClearBits(s_wifi_events, WIFI_FAIL_BIT);
            esp_wifi_connect();
        }
        return;
    }

    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    s_wifi_events = xEventGroupCreate();
    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        WIFI_EVENT, ESP_EVENT_ANY_ID, &on_wifi, NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        IP_EVENT, IP_EVENT_STA_GOT_IP, &on_wifi, NULL, NULL));

    wifi_config_t wifi = {0};
    strncpy((char *)wifi.sta.ssid, DESK_WIFI_SSID, sizeof(wifi.sta.ssid) - 1);
    strncpy((char *)wifi.sta.password, DESK_WIFI_PASSWORD, sizeof(wifi.sta.password) - 1);
    wifi.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi));
    ESP_ERROR_CHECK(esp_wifi_start());
    s_wifi_started = true;
    ESP_LOGI(TAG, "正在连接 Wi-Fi");
}

void clock_radio_stop(void)
{
    if (!s_wifi_events || !s_wifi_started) {
        return;
    }
    s_wifi_ready = false;
    s_retry = 0;
    s_wifi_stopping = true;
    esp_wifi_disconnect();
    if (esp_wifi_stop() == ESP_OK) {
        s_wifi_started = false;
        ESP_LOGI(TAG, "Wi-Fi 已停");
    } else {
        s_wifi_stopping = false;
    }
}

bool clock_sync(void)
{
    setenv("TZ", "CST-8", 1);
    tzset();
    /* 复位后系统时间常常还在。农历和天气仍要上网，所以即使不用再对时也要先连 Wi-Fi。 */
    wifi_bringup();
    EventBits_t bits = xEventGroupWaitBits(
        s_wifi_events, WIFI_CONNECTED_BIT | WIFI_FAIL_BIT,
        pdFALSE, pdFALSE, pdMS_TO_TICKS(20000));
    if ((bits & WIFI_CONNECTED_BIT) == 0) {
        ESP_LOGW(TAG, "Wi-Fi 未连上，时钟先用样例时间");
        return time_is_valid();
    }
    if (time_is_valid()) {
        return true;
    }

    if (!s_sntp_ready) {
        esp_sntp_config_t config = ESP_NETIF_SNTP_DEFAULT_CONFIG("ntp.aliyun.com");
        ESP_ERROR_CHECK(esp_netif_sntp_init(&config));
        s_sntp_ready = true;
    }
    esp_err_t wait = esp_netif_sntp_sync_wait(pdMS_TO_TICKS(15000));
    if (wait != ESP_OK || !time_is_valid()) {
        ESP_LOGW(TAG, "SNTP 未完成");
        return false;
    }
    ESP_LOGI(TAG, "已对时");
    return true;
}

bool clock_format(char *date, size_t date_n, char *hm, size_t hm_n)
{
    if (!time_is_valid()) {
        return false;
    }
    time_t now = 0;
    struct tm local = {0};
    time(&now);
    localtime_r(&now, &local);
    snprintf(date, date_n, "%d年%d月%d日",
             local.tm_year + 1900, local.tm_mon + 1, local.tm_mday);
    snprintf(hm, hm_n, "%02d:%02d", local.tm_hour, local.tm_min);
    return true;
}

int clock_hour(void)
{
    time_t now = 0;
    struct tm local = {0};
    if (!time_is_valid()) {
        return -1;
    }
    time(&now);
    localtime_r(&now, &local);
    return local.tm_hour;
}
