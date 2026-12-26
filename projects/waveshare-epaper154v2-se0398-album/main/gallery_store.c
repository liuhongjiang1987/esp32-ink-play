/*
 * 模块：SD 图库 —— 顺序帧翻页（专辑 + 序号），不维护帧 id 表
 *
 * 路径：/sdcard/photoframe/<album>/0000.bin …
 * 唤醒：NVS 取专辑与页码 → 直接 fopen 该序号；切专辑才读 albums.lst
 */
#include "gallery_store.h"

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "board_config.h"
#include "driver/sdmmc_host.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "nvs.h"
#include "sdmmc_cmd.h"

static const char *TAG = "gallery";

#define NVS_NS          "gallery"
#define NVS_KEY_INDEX   "idx"
#define NVS_KEY_ALBUM   "alb"

static sdmmc_card_t *s_card;
static bool s_mounted;

static char s_album_id[PF_ALBUM_ID_MAX];
static uint16_t s_frame_count;

static char s_album_ids[PF_MAX_ALBUMS][PF_ALBUM_ID_MAX];
static int s_album_n;
static bool s_album_list_ok;

static void index_nvs_key(char *out, size_t out_len, const char *album_id)
{
    if (!out || out_len == 0) {
        return;
    }
    if (!album_id || !album_id[0]) {
        snprintf(out, out_len, "%s", NVS_KEY_INDEX);
        return;
    }
    snprintf(out, out_len, "i.%.12s", album_id);
}

static void count_nvs_key(char *out, size_t out_len, const char *album_id)
{
    snprintf(out, out_len, "n.%.12s", album_id ? album_id : "");
}

static bool id_ok(const char *id, size_t max_len)
{
    if (!id || !id[0] || strlen(id) >= max_len) {
        return false;
    }
    for (const char *p = id; *p; ++p) {
        const char c = *p;
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
              c == '_' || c == '-')) {
            return false;
        }
    }
    return true;
}

esp_err_t gallery_mount(void)
{
    if (s_mounted) {
        return ESP_OK;
    }
    esp_vfs_fat_sdmmc_mount_config_t mount = {
        .format_if_mount_failed = false,
        .max_files = 8,
        .allocation_unit_size = 16 * 1024,
    };
    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.max_freq_khz = SDMMC_FREQ_DEFAULT;

    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.width = 1;
    slot.clk = SD_PIN_CLK;
    slot.cmd = SD_PIN_CMD;
    slot.d0 = SD_PIN_D0;
    slot.cd = SDMMC_SLOT_NO_CD;
    slot.wp = SDMMC_SLOT_NO_WP;
    slot.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;

    esp_err_t err = esp_vfs_fat_sdmmc_mount(GALLERY_MOUNT, &host, &slot, &mount, &s_card);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "挂载 TF 失败：%s", esp_err_to_name(err));
        s_mounted = false;
        return err;
    }
    s_mounted = true;
    ESP_LOGI(TAG, "TF 已挂载 %s", GALLERY_MOUNT);
    return ESP_OK;
}

bool gallery_is_mounted(void)
{
    return s_mounted;
}

uint16_t gallery_get_album_count(const char *album_id)
{
    if (!album_id || !album_id[0]) {
        return 0;
    }
    char key[16];
    count_nvs_key(key, sizeof(key), album_id);
    nvs_handle_t h;
    uint16_t n = 0;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        if (nvs_get_u16(h, key, &n) != ESP_OK) {
            n = 0;
        }
        nvs_close(h);
    }
    if (n > 0) {
        return n;
    }
    /* 回退：读 photoframe/<album>/count */
    char path[96];
    snprintf(path, sizeof(path), PF_ROOT_DIR "/%s/count", album_id);
    FILE *fp = fopen(path, "r");
    if (!fp) {
        return 0;
    }
    unsigned v = 0;
    if (fscanf(fp, "%u", &v) != 1) {
        v = 0;
    }
    fclose(fp);
    if (v > PF_MAX_FRAMES) {
        v = PF_MAX_FRAMES;
    }
    return (uint16_t)v;
}

void gallery_set_album_count(const char *album_id, uint16_t count)
{
    if (!album_id || !album_id[0]) {
        return;
    }
    if (count > PF_MAX_FRAMES) {
        count = PF_MAX_FRAMES;
    }
    char key[16];
    count_nvs_key(key, sizeof(key), album_id);
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u16(h, key, count);
        nvs_commit(h);
        nvs_close(h);
    }
    char path[96];
    snprintf(path, sizeof(path), PF_ROOT_DIR "/%s/count", album_id);
    FILE *fp = fopen(path, "w");
    if (fp) {
        fprintf(fp, "%u\n", (unsigned)count);
        fclose(fp);
    }
    if (strcmp(s_album_id, album_id) == 0) {
        s_frame_count = count;
    }
}

static bool read_id_line(FILE *fp, char *out, size_t out_len)
{
    char line[96];
    while (fgets(line, sizeof(line), fp)) {
        char *s = line;
        while (*s == ' ' || *s == '\t') {
            s++;
        }
        if (*s == '#' || *s == '\0' || *s == '\n' || *s == '\r') {
            continue;
        }
        size_t n = strlen(s);
        while (n > 0 && (s[n - 1] == '\n' || s[n - 1] == '\r' || s[n - 1] == ' ')) {
            s[--n] = '\0';
        }
        if (n == 0 || n >= out_len || !id_ok(s, out_len)) {
            continue;
        }
        memcpy(out, s, n + 1);
        return true;
    }
    return false;
}

/** 仅切专辑时用：读 albums.lst */
static esp_err_t load_album_list(void)
{
    s_album_n = 0;
    s_album_list_ok = false;
    FILE *fp = fopen(PF_ALBUMS_LIST_PATH, "r");
    if (!fp) {
        /* 无 lst：若当前专辑有效，至少有一个 */
        if (s_album_id[0] && s_frame_count > 0) {
            strncpy(s_album_ids[0], s_album_id, PF_ALBUM_ID_MAX - 1);
            s_album_n = 1;
            s_album_list_ok = true;
            return ESP_OK;
        }
        return ESP_ERR_NOT_FOUND;
    }
    char aid[PF_ALBUM_ID_MAX];
    while (s_album_n < PF_MAX_ALBUMS && read_id_line(fp, aid, sizeof(aid))) {
        strncpy(s_album_ids[s_album_n], aid, PF_ALBUM_ID_MAX - 1);
        s_album_ids[s_album_n][PF_ALBUM_ID_MAX - 1] = '\0';
        s_album_n++;
    }
    fclose(fp);
    s_album_list_ok = (s_album_n > 0);
    return s_album_list_ok ? ESP_OK : ESP_ERR_NOT_FOUND;
}

static esp_err_t load_legacy_epd(void)
{
    /* 旧 /epd/00.bin … */
    unsigned n = 0;
    for (; n < GALLERY_MAX; ++n) {
        char path[64];
        snprintf(path, sizeof(path), GALLERY_DIR "/%02u.bin", n);
        struct stat st;
        if (stat(path, &st) != 0 || (size_t)st.st_size != (size_t)EPD_FRAME_BYTES) {
            break;
        }
    }
    if (n == 0) {
        return ESP_ERR_NOT_FOUND;
    }
    strncpy(s_album_id, "epd", sizeof(s_album_id) - 1);
    s_frame_count = (uint16_t)n;
    gallery_nvs_save_album("epd");
    gallery_set_album_count("epd", s_frame_count);
    strncpy(s_album_ids[0], "epd", PF_ALBUM_ID_MAX - 1);
    s_album_n = 1;
    s_album_list_ok = true;
    ESP_LOGI(TAG, "legacy %s：%u 张", GALLERY_DIR, n);
    return ESP_OK;
}

esp_err_t gallery_prepare(bool force_album_list)
{
    if (gallery_mount() != ESP_OK) {
        return ESP_ERR_NOT_FOUND;
    }

    char want[PF_ALBUM_ID_MAX] = {0};
    gallery_nvs_load_album(want, sizeof(want));

    if (want[0]) {
        strncpy(s_album_id, want, sizeof(s_album_id) - 1);
        s_frame_count = gallery_get_album_count(s_album_id);
    } else {
        s_album_id[0] = '\0';
        s_frame_count = 0;
    }

    if (force_album_list || !s_album_list_ok) {
        load_album_list();
    }

    /* 无当前专辑：取专辑表第一项 */
    if ((!s_album_id[0] || s_frame_count == 0) && s_album_n > 0) {
        strncpy(s_album_id, s_album_ids[0], sizeof(s_album_id) - 1);
        s_frame_count = gallery_get_album_count(s_album_id);
        if (s_frame_count > 0) {
            gallery_nvs_save_album(s_album_id);
        }
    }

    if (s_frame_count == 0) {
        if (load_legacy_epd() == ESP_OK) {
            return ESP_OK;
        }
        ESP_LOGW(TAG, "无可用专辑帧");
        return ESP_ERR_NOT_FOUND;
    }

    ESP_LOGI(TAG, "就绪专辑 %s，%u 张（序号文件）", s_album_id, (unsigned)s_frame_count);
    return ESP_OK;
}

int gallery_album_count(void)
{
    if (!s_album_list_ok) {
        load_album_list();
    }
    return s_album_n;
}

const char *gallery_album_id_at(int index)
{
    if (!s_album_list_ok) {
        load_album_list();
    }
    if (index < 0 || index >= s_album_n) {
        return NULL;
    }
    return s_album_ids[index];
}

const char *gallery_album_title_at(int index)
{
    return gallery_album_id_at(index);
}

esp_err_t gallery_select_album(const char *album_id)
{
    if (!album_id || !id_ok(album_id, PF_ALBUM_ID_MAX)) {
        return ESP_ERR_INVALID_ARG;
    }
    uint16_t n = gallery_get_album_count(album_id);
    if (n == 0) {
        return ESP_ERR_NOT_FOUND;
    }
    strncpy(s_album_id, album_id, sizeof(s_album_id) - 1);
    s_album_id[sizeof(s_album_id) - 1] = '\0';
    s_frame_count = n;
    return ESP_OK;
}

const char *gallery_current_album_id(void)
{
    return s_album_id[0] ? s_album_id : NULL;
}

const char *gallery_current_album_title(void)
{
    return gallery_current_album_id();
}

int gallery_frame_count(void)
{
    return (int)s_frame_count;
}

esp_err_t gallery_load_frame(int index, uint8_t *dst)
{
    if (!dst || !s_album_id[0] || index < 0 || index >= (int)s_frame_count) {
        return ESP_ERR_INVALID_ARG;
    }

    char path[96];
    if (strcmp(s_album_id, "epd") == 0) {
        snprintf(path, sizeof(path), GALLERY_DIR "/%02u.bin", (unsigned)index);
    } else {
        snprintf(path, sizeof(path), PF_ROOT_DIR "/%s/%04u.bin", s_album_id, (unsigned)index);
    }

    FILE *fp = fopen(path, "rb");
    if (!fp) {
        ESP_LOGE(TAG, "打开失败 %s", path);
        return ESP_FAIL;
    }
    const size_t n = fread(dst, 1, EPD_FRAME_BYTES, fp);
    fclose(fp);
    if (n != (size_t)EPD_FRAME_BYTES) {
        return ESP_FAIL;
    }
    ESP_LOGI(TAG, "加载 %s #%d", s_album_id, index);
    return ESP_OK;
}

void gallery_nvs_load_album(char *out, size_t out_len)
{
    if (!out || out_len == 0) {
        return;
    }
    out[0] = '\0';
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) {
        return;
    }
    size_t len = out_len;
    if (nvs_get_str(h, NVS_KEY_ALBUM, out, &len) != ESP_OK) {
        out[0] = '\0';
    }
    nvs_close(h);
}

void gallery_nvs_save_album(const char *album_id)
{
    if (!album_id || !album_id[0]) {
        return;
    }
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    nvs_set_str(h, NVS_KEY_ALBUM, album_id);
    nvs_commit(h);
    nvs_close(h);
}

uint16_t gallery_nvs_load_index_for(const char *album_id, unsigned count)
{
    uint16_t idx = 0;
    if (count == 0) {
        return 0;
    }
    char key[16];
    index_nvs_key(key, sizeof(key), album_id);
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) {
        return 0;
    }
    if (nvs_get_u16(h, key, &idx) != ESP_OK) {
        uint8_t legacy = 0;
        if (nvs_get_u8(h, key, &legacy) == ESP_OK) {
            idx = legacy;
        } else {
            idx = 0;
        }
    }
    nvs_close(h);
    /* 张数变少时落到末张，不从头再来 */
    if (idx >= count) {
        idx = (uint16_t)(count - 1);
    }
    return idx;
}

void gallery_nvs_reset_indices(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    char keys[40][16];
    int nkeys = 0;
    nvs_iterator_t it = NULL;
    esp_err_t err = nvs_entry_find_in_handle(h, NVS_TYPE_ANY, &it);
    while (err == ESP_OK && it != NULL && nkeys < 40) {
        nvs_entry_info_t info;
        nvs_entry_info(it, &info);
        if (strncmp(info.key, "i.", 2) == 0 || strcmp(info.key, NVS_KEY_INDEX) == 0) {
            strncpy(keys[nkeys], info.key, sizeof(keys[0]) - 1);
            keys[nkeys][sizeof(keys[0]) - 1] = '\0';
            nkeys++;
        }
        err = nvs_entry_next(&it);
    }
    nvs_release_iterator(it);
    for (int i = 0; i < nkeys; i++) {
        nvs_erase_key(h, keys[i]);
    }
    nvs_commit(h);
    nvs_close(h);
    ESP_LOGI(TAG, "已重置各专辑翻页进度");
}

void gallery_nvs_save_index_for(const char *album_id, uint16_t idx)
{
    if (!album_id || !album_id[0]) {
        return;
    }
    char key[16];
    index_nvs_key(key, sizeof(key), album_id);
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    nvs_erase_key(h, key);
    nvs_erase_key(h, NVS_KEY_INDEX);
    nvs_set_u16(h, key, idx);
    nvs_set_u16(h, NVS_KEY_INDEX, idx);
    nvs_commit(h);
    nvs_close(h);
}

uint16_t gallery_nvs_load_index(unsigned count)
{
    return gallery_nvs_load_index_for(s_album_id, count);
}

void gallery_nvs_save_index(uint16_t idx)
{
    gallery_nvs_save_index_for(s_album_id, idx);
}
