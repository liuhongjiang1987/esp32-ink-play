/*
 * 模块：锂电池 ADC 采样与临界低电滞回
 * 硬件：微雪 ESP32-S3-ePaper-1.54 — GPIO4 / ADC1_CH3，分压 200K/200K
 */
#include "bat_adc.h"

#include "board_config.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_log.h"
#include "nvs.h"

#include <stdlib.h>

static const char *TAG = "bat_adc";
static const char *NS = "epd398";

static adc_oneshot_unit_handle_t s_adc;
static adc_cali_handle_t s_cali;
static bool s_cali_ok;
static bool s_low_latched;
static bool s_icon_shown;

static int cmp_int(const void *a, const void *b)
{
    return (*(const int *)a) - (*(const int *)b);
}

static esp_err_t load_icon_flag(void)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NS, NVS_READONLY, &h);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        s_icon_shown = false;
        return ESP_OK;
    }
    if (err != ESP_OK) {
        return err;
    }
    uint8_t v = 0;
    if (nvs_get_u8(h, "lb_icon", &v) == ESP_OK) {
        s_icon_shown = (v != 0);
        s_low_latched = s_icon_shown;
    }
    nvs_close(h);
    return ESP_OK;
}

esp_err_t bat_adc_init(void)
{
    adc_oneshot_unit_init_cfg_t init_cfg = {
        .unit_id = ADC_UNIT_1,
    };
    esp_err_t err = adc_oneshot_new_unit(&init_cfg, &s_adc);
    if (err != ESP_OK) {
        return err;
    }

    adc_oneshot_chan_cfg_t chan_cfg = {
        .atten = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    err = adc_oneshot_config_channel(s_adc, BAT_ADC_CHANNEL, &chan_cfg);
    if (err != ESP_OK) {
        return err;
    }

#if ADC_CALI_SCHEME_CURVE_FITTING_SUPPORTED
    adc_cali_curve_fitting_config_t cali_cfg = {
        .unit_id = ADC_UNIT_1,
        .chan = BAT_ADC_CHANNEL,
        .atten = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    err = adc_cali_create_scheme_curve_fitting(&cali_cfg, &s_cali);
    s_cali_ok = (err == ESP_OK);
    if (!s_cali_ok) {
        ESP_LOGW(TAG, "曲线校准不可用，退回原始换算 err=%s", esp_err_to_name(err));
    }
#else
    s_cali_ok = false;
#endif

    err = load_icon_flag();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "读取 lb_icon 失败 %s，默认未刷过", esp_err_to_name(err));
        s_icon_shown = false;
        s_low_latched = false;
    }
    ESP_LOGI(TAG, "BAT_ADC 就绪 channel=%d cali=%d icon_shown=%d",
             (int)BAT_ADC_CHANNEL, (int)s_cali_ok, (int)s_icon_shown);
    return ESP_OK;
}

esp_err_t bat_adc_read_mv(int *out_mv)
{
    if (out_mv == NULL || s_adc == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    enum { N = 9 };
    int samples[N];
    for (int i = 0; i < N; i++) {
        esp_err_t err = adc_oneshot_read(s_adc, BAT_ADC_CHANNEL, &samples[i]);
        if (err != ESP_OK) {
            return err;
        }
    }
    qsort(samples, N, sizeof(samples[0]), cmp_int);
    int raw = samples[N / 2];

    int adc_mv = 0;
    if (s_cali_ok) {
        esp_err_t err = adc_cali_raw_to_voltage(s_cali, raw, &adc_mv);
        if (err != ESP_OK) {
            return err;
        }
    } else {
        adc_mv = (raw * 3300) / 4095;
    }

    *out_mv = adc_mv * BAT_ADC_DIVIDER_RATIO;
    ESP_LOGI(TAG, "raw=%d adc=%dmV vbat=%dmV", raw, adc_mv, *out_mv);
    return ESP_OK;
}

bool bat_adc_is_critical(int mv)
{
    if (s_low_latched) {
        if (mv >= BAT_RECOVER_MV) {
            s_low_latched = false;
            return false;
        }
        return true;
    }
    if (mv < BAT_CRITICAL_MV) {
        s_low_latched = true;
        return true;
    }
    return false;
}

bool bat_adc_low_icon_shown(void)
{
    return s_icon_shown;
}

esp_err_t bat_adc_set_low_icon_shown(bool shown)
{
    s_icon_shown = shown;
    if (!shown) {
        s_low_latched = false;
    }
    nvs_handle_t h;
    esp_err_t err = nvs_open(NS, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_set_u8(h, "lb_icon", shown ? 1 : 0);
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    return err;
}
