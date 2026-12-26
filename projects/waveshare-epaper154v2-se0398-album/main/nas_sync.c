/*
 * 模块：NAS published → TF /sdcard/photoframe（Wi-Fi STA + HTTP）
 *
 * 基地址见 wifi_local.h 的 PF_NAS_BASE_URL。
 * 仅下载缺失/长度不对的 .bin；整份覆盖本地 manifest.json。
 */
#include "nas_sync.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "board_config.h"
#include "cJSON.h"
#include "driver/gpio.h"
#include "esp_event.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "gallery_store.h"
#include "nvs.h"
#include "wifi_local.h"

static const char *TAG = "nas_sync";

#define WIFI_OK_BIT   BIT0
#define WIFI_FAIL_BIT BIT1
#define MANIFEST_MAX  (96 * 1024)
#define URL_MAX       192
#define PF_PATH_MAX   160
#define NVS_NS        "nas_sync"
#define NVS_KEY_TS    "ok_ts"
#define NVS_KEY_MANI  "mani" /* manifest updated_at 指纹（12 字符） */

static EventGroupHandle_t s_wifi_eg;
static int s_wifi_retry;

/** BOOT 低有效：同步过程中按下则中止，避免「按了键却要等下载完」 */
static bool boot_wants_abort(void)
{
    static bool gpio_ready;
    if (!gpio_ready) {
        gpio_config_t conf = {
            .pin_bit_mask = 1ULL << BOOT_PIN,
            .mode = GPIO_MODE_INPUT,
            .pull_up_en = GPIO_PULLUP_ENABLE,
            .pull_down_en = GPIO_PULLDOWN_DISABLE,
            .intr_type = GPIO_INTR_DISABLE,
        };
        gpio_config(&conf);
        gpio_ready = true;
    }
    return gpio_get_level(BOOT_PIN) == 0;
}

static void on_wifi(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)data;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        if (s_wifi_retry < 8) {
            s_wifi_retry++;
            esp_wifi_connect();
        } else {
            xEventGroupSetBits(s_wifi_eg, WIFI_FAIL_BIT);
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        s_wifi_retry = 0;
        xEventGroupSetBits(s_wifi_eg, WIFI_OK_BIT);
    }
}

static esp_err_t wifi_connect(void)
{
    static bool net_ready;
    if (!s_wifi_eg) {
        s_wifi_eg = xEventGroupCreate();
    }
    xEventGroupClearBits(s_wifi_eg, WIFI_OK_BIT | WIFI_FAIL_BIT);
    s_wifi_retry = 0;

    if (!net_ready) {
        ESP_ERROR_CHECK(esp_netif_init());
        ESP_ERROR_CHECK(esp_event_loop_create_default());
        esp_netif_create_default_wifi_sta();
        wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
        ESP_ERROR_CHECK(esp_wifi_init(&cfg));
        ESP_ERROR_CHECK(esp_event_handler_instance_register(
            WIFI_EVENT, ESP_EVENT_ANY_ID, &on_wifi, NULL, NULL));
        ESP_ERROR_CHECK(esp_event_handler_instance_register(
            IP_EVENT, IP_EVENT_STA_GOT_IP, &on_wifi, NULL, NULL));
        net_ready = true;
    }

    wifi_config_t wifi = {0};
    strncpy((char *)wifi.sta.ssid, PF_WIFI_SSID, sizeof(wifi.sta.ssid) - 1);
    strncpy((char *)wifi.sta.password, PF_WIFI_PASSWORD, sizeof(wifi.sta.password) - 1);
    wifi.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi));
    ESP_ERROR_CHECK(esp_wifi_start());
    ESP_LOGI(TAG, "连接 Wi-Fi SSID=%s", PF_WIFI_SSID);

    /* 分片等待，便于 BOOT 中止 */
    const TickType_t slice = pdMS_TO_TICKS(400);
    int waited_ms = 0;
    while (waited_ms < 25000) {
        if (boot_wants_abort()) {
            ESP_LOGW(TAG, "Wi-Fi 等待中 BOOT → 中止同步");
            esp_wifi_stop();
            return ESP_ERR_INVALID_STATE;
        }
        EventBits_t bits = xEventGroupWaitBits(
            s_wifi_eg, WIFI_OK_BIT | WIFI_FAIL_BIT, pdFALSE, pdFALSE, slice);
        if (bits & WIFI_OK_BIT) {
            /* 连上后对时（白天翻页依赖北京时间） */
            setenv("TZ", "CST-8", 1);
            tzset();
            static bool sntp_inited;
            if (!sntp_inited) {
                esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG("ntp.aliyun.com");
                if (esp_netif_sntp_init(&cfg) == ESP_OK) {
                    sntp_inited = true;
                }
            }
            if (sntp_inited) {
                if (esp_netif_sntp_sync_wait(pdMS_TO_TICKS(8000)) == ESP_OK) {
                    ESP_LOGI(TAG, "SNTP 对时完成");
                } else {
                    ESP_LOGW(TAG, "SNTP 超时，沿用现有时钟");
                }
            }
            return ESP_OK;
        }
        if (bits & WIFI_FAIL_BIT) {
            break;
        }
        waited_ms += 400;
    }
    ESP_LOGW(TAG, "Wi-Fi 失败");
    esp_wifi_stop();
    return ESP_ERR_TIMEOUT;
}

static void wifi_disconnect(void)
{
    esp_wifi_disconnect();
    esp_wifi_stop();
}

typedef struct {
    FILE *fp;
    size_t got;
    size_t expect;
    bool overflow;
} http_file_t;

static esp_err_t on_http_file(esp_http_client_event_t *evt)
{
    http_file_t *h = evt->user_data;
    if (evt->event_id != HTTP_EVENT_ON_DATA || !h || !h->fp || evt->data_len <= 0) {
        return ESP_OK;
    }
    if (h->expect && h->got + (size_t)evt->data_len > h->expect) {
        h->overflow = true;
        return ESP_FAIL;
    }
    size_t n = fwrite(evt->data, 1, (size_t)evt->data_len, h->fp);
    if (n != (size_t)evt->data_len) {
        return ESP_FAIL;
    }
    h->got += n;
    return ESP_OK;
}

typedef struct {
    char *buf;
    int len;
    int cap;
} http_mem_t;

static esp_err_t on_http_mem(esp_http_client_event_t *evt)
{
    http_mem_t *m = evt->user_data;
    if (evt->event_id != HTTP_EVENT_ON_DATA || !m || evt->data_len <= 0) {
        return ESP_OK;
    }
    if (m->len + evt->data_len >= m->cap) {
        return ESP_FAIL;
    }
    memcpy(m->buf + m->len, evt->data, (size_t)evt->data_len);
    m->len += evt->data_len;
    m->buf[m->len] = '\0';
    return ESP_OK;
}

static esp_err_t http_get_mem(const char *url, char *buf, int cap, int *out_len)
{
    http_mem_t mem = {.buf = buf, .len = 0, .cap = cap};
    buf[0] = '\0';
    esp_http_client_config_t cfg = {
        .url = url,
        .event_handler = on_http_mem,
        .user_data = &mem,
        .timeout_ms = 15000,
    };
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (!client) {
        return ESP_FAIL;
    }
    esp_err_t err = esp_http_client_perform(client);
    int status = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);
    if (err != ESP_OK || status != 200 || mem.len <= 0) {
        ESP_LOGW(TAG, "GET %s → %d %s", url, status, esp_err_to_name(err));
        return ESP_FAIL;
    }
    if (out_len) {
        *out_len = mem.len;
    }
    return ESP_OK;
}

static esp_err_t http_get_file(const char *url, const char *path, size_t expect)
{
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        ESP_LOGE(TAG, "无法写入 %s", path);
        return ESP_FAIL;
    }
    http_file_t hf = {.fp = fp, .got = 0, .expect = expect, .overflow = false};
    esp_http_client_config_t cfg = {
        .url = url,
        .event_handler = on_http_file,
        .user_data = &hf,
        .timeout_ms = 30000,
    };
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (!client) {
        fclose(fp);
        unlink(path);
        return ESP_FAIL;
    }
    esp_err_t err = esp_http_client_perform(client);
    int status = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);
    fclose(fp);

    if (err != ESP_OK || status != 200 || hf.overflow || (expect && hf.got != expect)) {
        ESP_LOGW(TAG, "下载失败 %s status=%d got=%u expect=%u", url, status,
                 (unsigned)hf.got, (unsigned)expect);
        unlink(path);
        return ESP_FAIL;
    }
    return ESP_OK;
}

static bool file_size_is(const char *path, size_t expect)
{
    struct stat st;
    return (stat(path, &st) == 0) && ((size_t)st.st_size == expect);
}

static void ensure_dir(const char *path)
{
    struct stat st;
    if (stat(path, &st) == 0 && S_ISDIR(st.st_mode)) {
        return;
    }
    if (mkdir(path, 0755) != 0) {
        ESP_LOGW(TAG, "mkdir %s 失败", path);
    }
}

static void mark_sync_ok(const char *updated_at)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    time_t now = time(NULL);
    if (now < 1700000000) {
        /* 未对时：用递增计数凑合，仍记一次成功 */
        now = 1700000000;
    }
    nvs_set_u32(h, NVS_KEY_TS, (uint32_t)now);
    if (updated_at && updated_at[0]) {
        /* 仅记指纹；清单变更不重置翻页——新图追加在末尾，进度续看 */
        char finger[40];
        snprintf(finger, sizeof(finger), "%s", updated_at);
        nvs_set_str(h, NVS_KEY_MANI, finger);
    }
    nvs_commit(h);
    nvs_close(h);
}

/** 读本地旧 manifest 中某专辑第 seq 帧的 id；没有则返回 false */
static bool local_frame_id_at(const cJSON *old_root, const char *album_id,
                              unsigned seq, char *out_id, size_t out_len)
{
    if (!old_root || !album_id || !out_id || out_len == 0) {
        return false;
    }
    const cJSON *albums = cJSON_GetObjectItemCaseSensitive(old_root, "albums");
    if (!cJSON_IsArray(albums)) {
        return false;
    }
    const cJSON *album;
    cJSON_ArrayForEach(album, albums) {
        const cJSON *jid = cJSON_GetObjectItemCaseSensitive(album, "id");
        if (!cJSON_IsString(jid) || strcmp(jid->valuestring, album_id) != 0) {
            continue;
        }
        const cJSON *jframes = cJSON_GetObjectItemCaseSensitive(album, "frames");
        if (!cJSON_IsArray(jframes)) {
            return false;
        }
        unsigned i = 0;
        const cJSON *fr;
        cJSON_ArrayForEach(fr, jframes) {
            if (i == seq) {
                const cJSON *fid = cJSON_GetObjectItemCaseSensitive(fr, "id");
                if (!cJSON_IsString(fid) || !fid->valuestring[0]) {
                    return false;
                }
                snprintf(out_id, out_len, "%s", fid->valuestring);
                return true;
            }
            i++;
        }
        return false;
    }
    return false;
}

static cJSON *load_local_manifest_json(void)
{
    FILE *fp = fopen(PF_MANIFEST_PATH, "rb");
    if (!fp) {
        return NULL;
    }
    if (fseek(fp, 0, SEEK_END) != 0) {
        fclose(fp);
        return NULL;
    }
    long sz = ftell(fp);
    if (sz <= 0 || sz > MANIFEST_MAX) {
        fclose(fp);
        return NULL;
    }
    if (fseek(fp, 0, SEEK_SET) != 0) {
        fclose(fp);
        return NULL;
    }
    char *buf = malloc((size_t)sz + 1);
    if (!buf) {
        fclose(fp);
        return NULL;
    }
    size_t n = fread(buf, 1, (size_t)sz, fp);
    fclose(fp);
    buf[n] = '\0';
    cJSON *root = cJSON_Parse(buf);
    free(buf);
    return root;
}

bool nas_sync_due(unsigned interval_sec)
{
    nvs_handle_t h;
    uint32_t ts = 0;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) {
        return true;
    }
    if (nvs_get_u32(h, NVS_KEY_TS, &ts) != ESP_OK || ts == 0) {
        nvs_close(h);
        return true;
    }
    nvs_close(h);
    time_t now = time(NULL);
    if (now < 1700000000) {
        return true; /* 无可靠时钟则每次尝试 */
    }
    if ((uint32_t)now < ts) {
        return true;
    }
    return ((uint32_t)now - ts) >= interval_sec;
}

static esp_err_t apply_manifest(const char *json_text)
{
    cJSON *root = cJSON_Parse(json_text);
    if (!root) {
        return ESP_ERR_INVALID_RESPONSE;
    }
    const cJSON *albums = cJSON_GetObjectItemCaseSensitive(root, "albums");
    if (!cJSON_IsArray(albums)) {
        cJSON_Delete(root);
        return ESP_ERR_INVALID_ARG;
    }

    ensure_dir(PF_ROOT_DIR);

    /* 旧清单：同位置同 id 才跳过，避免只比文件长度导致错位 */
    cJSON *old_root = load_local_manifest_json();

    FILE *albums_lst = fopen(PF_ALBUMS_LIST_PATH, "w");
    if (!albums_lst) {
        ESP_LOGE(TAG, "无法写 %s", PF_ALBUMS_LIST_PATH);
        cJSON_Delete(old_root);
        cJSON_Delete(root);
        return ESP_FAIL;
    }

    int downloaded = 0;
    int skipped = 0;
    const cJSON *album;
    cJSON_ArrayForEach(album, albums) {
        const cJSON *jid = cJSON_GetObjectItemCaseSensitive(album, "id");
        const cJSON *jframes = cJSON_GetObjectItemCaseSensitive(album, "frames");
        if (!cJSON_IsString(jid) || !jid->valuestring[0] || !cJSON_IsArray(jframes)) {
            continue;
        }
        const char *aid = jid->valuestring;
        if (strlen(aid) >= 16) {
            continue;
        }
        char album_path[64];
        snprintf(album_path, sizeof(album_path), PF_ROOT_DIR "/%s", aid);
        ensure_dir(album_path);

        unsigned seq = 0;
        const cJSON *fr;
        cJSON_ArrayForEach(fr, jframes) {
            if (boot_wants_abort()) {
                ESP_LOGW(TAG, "下载中 BOOT → 中止同步（已下 %d）", downloaded);
                fclose(albums_lst);
                cJSON_Delete(old_root);
                cJSON_Delete(root);
                return ESP_ERR_INVALID_STATE;
            }
            if (seq >= PF_MAX_FRAMES) {
                break;
            }
            const cJSON *fid = cJSON_GetObjectItemCaseSensitive(fr, "id");
            const cJSON *fbytes = cJSON_GetObjectItemCaseSensitive(fr, "bytes");
            if (!cJSON_IsString(fid) || !fid->valuestring[0]) {
                continue;
            }
            size_t expect = EPD_FRAME_BYTES;
            if (cJSON_IsNumber(fbytes) && fbytes->valuedouble > 0) {
                expect = (size_t)fbytes->valuedouble;
            }

            /* 本地按清单顺序写成 0000.bin…，翻页只认序号 */
            char seq_path[80];
            snprintf(seq_path, sizeof(seq_path), PF_ROOT_DIR "/%s/%04u.bin", aid, seq);
            char hash_path[96];
            snprintf(hash_path, sizeof(hash_path), PF_ROOT_DIR "/%s/%.40s.bin", aid, fid->valuestring);

            char old_id[48] = {0};
            const bool same_slot =
                local_frame_id_at(old_root, aid, seq, old_id, sizeof(old_id)) &&
                strcmp(old_id, fid->valuestring) == 0;

            /* 同序号且 id 未变、长度对 → 跳过（新图只会出现在末尾新序号） */
            if (same_slot && file_size_is(seq_path, expect)) {
                skipped++;
                seq++;
                continue;
            }
            /* 旧 hash 命名或已下到 hash 路径：改名/复用，免重下 */
            if (file_size_is(hash_path, expect)) {
                unlink(seq_path);
                if (rename(hash_path, seq_path) != 0) {
                    FILE *in = fopen(hash_path, "rb");
                    FILE *out = fopen(seq_path, "wb");
                    if (in && out) {
                        char buf[4096];
                        size_t r;
                        while ((r = fread(buf, 1, sizeof(buf), in)) > 0) {
                            fwrite(buf, 1, r, out);
                        }
                    }
                    if (in) {
                        fclose(in);
                    }
                    if (out) {
                        fclose(out);
                    }
                    unlink(hash_path);
                }
                skipped++;
                seq++;
                continue;
            }

            char url[URL_MAX];
            int un = snprintf(url, sizeof(url), "%s/%s/%s.bin", PF_NAS_BASE_URL, aid, fid->valuestring);
            if (un <= 0 || (size_t)un >= sizeof(url)) {
                ESP_LOGW(TAG, "URL 过长，跳过 %s/%s", aid, fid->valuestring);
                continue;
            }
            ESP_LOGI(TAG, "下载 %s → %04u.bin", aid, seq);
            if (http_get_file(url, seq_path, expect) == ESP_OK) {
                downloaded++;
                seq++;
            }
        }
        if (seq > 0) {
            fprintf(albums_lst, "%s\n", aid);
            gallery_set_album_count(aid, (uint16_t)seq);
            ESP_LOGI(TAG, "专辑 %s：%u 张（顺序编号）", aid, seq);
        }
    }
    fclose(albums_lst);
    cJSON_Delete(old_root);
    cJSON_Delete(root);

    FILE *fp = fopen(PF_MANIFEST_PATH, "wb");
    if (fp) {
        fwrite(json_text, 1, strlen(json_text), fp);
        fclose(fp);
    }
    ESP_LOGI(TAG, "同步完成：新下 %d，跳过 %d", downloaded, skipped);
    return ESP_OK;
}

esp_err_t nas_sync_run(void)
{
    if (gallery_mount() != ESP_OK) {
        ESP_LOGW(TAG, "TF 未挂载，跳过同步");
        return ESP_ERR_INVALID_STATE;
    }

    esp_err_t werr = wifi_connect();
    if (werr != ESP_OK) {
        return werr;
    }

    char *buf = malloc(MANIFEST_MAX);
    if (!buf) {
        wifi_disconnect();
        return ESP_ERR_NO_MEM;
    }

    char url[URL_MAX];
    snprintf(url, sizeof(url), "%s/manifest.json", PF_NAS_BASE_URL);
    ESP_LOGI(TAG, "拉取 %s", url);

    esp_err_t err = http_get_mem(url, buf, MANIFEST_MAX, NULL);
    if (err == ESP_OK) {
        err = apply_manifest(buf);
        if (err == ESP_OK) {
            const char *updated = NULL;
            cJSON *root = cJSON_Parse(buf);
            if (root) {
                const cJSON *u = cJSON_GetObjectItemCaseSensitive(root, "updated_at");
                if (cJSON_IsString(u)) {
                    updated = u->valuestring;
                }
            }
            mark_sync_ok(updated);
            cJSON_Delete(root);
        }
    }

    free(buf);
    wifi_disconnect();
    return err;
}
