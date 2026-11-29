/*
 * App Store: download Lua apps (games...) onto the watch, update and remove them.
 *
 * Nothing is installed by default. The catalogue lives in the firmware's GitHub repo:
 *   examples/apps/index.json        {"apps":[{"id","name","version","description","files":[...]}]}
 *   examples/apps/<id>/<file>       the app's files (main.lua, manifest.json, ...)
 * and is read with the GitHub contents API, using the same repo + read-only token as
 * firmware updates (Settings > Updates), so it works for a private repo too.
 * Branch: "main", or whatever `storeref <branch>` on the console saved (for testing).
 *
 * Installing writes every file as <name>.part first and renames them at the end, so a
 * failed download never leaves a half-installed app. Updating keeps the app's saved data
 * (data.json: best scores...). Downloads run in one worker task with its stack in PSRAM.
 */
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "apps.h"
#include "cJSON.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "file_manager.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "lua_apps.h"
#include "nvs.h"
#include "settings.h"
#include "ui.h"
#include "wifi_svc.h"

static const char *TAG = "store";

#define STORE_PATH   "examples/apps"
#define MAX_APPS     24
#define MAX_FILES    8
#define MAX_FILE_KB  256

typedef struct {
    char id[32];
    char name[32];
    char version[16];
    char description[96];
    char files[MAX_FILES][32];
    int  file_count;
} store_app_t;

typedef enum { JOB_CATALOG, JOB_INSTALL } job_kind_t;
typedef struct {
    job_kind_t kind;
    int        index;
} job_t;

static store_app_t   s_apps[MAX_APPS];
static int           s_app_count;
static bool          s_loaded, s_busy, s_page_open;
static bool          s_auto_tried;          /* loaded once per visit; after that: "Refresh list" */
static char          s_status[96] = "";
static QueueHandle_t s_jobs;

/* ------------------------------------------------------------------ settings */

/* The catalogue branch, read from NVS in the UI task. The download worker runs on a PSRAM
 * stack and must never touch flash (NVS / spi_flash disable the cache: that asserts). */
static char s_ref[48] = "main";

static void load_ref(void)
{
    strlcpy(s_ref, "main", sizeof(s_ref));
    nvs_handle_t h;
    if (nvs_open("store", NVS_READONLY, &h) == ESP_OK) {
        size_t len = sizeof(s_ref);
        if (nvs_get_str(h, "ref", s_ref, &len) != ESP_OK) strlcpy(s_ref, "main", sizeof(s_ref));
        nvs_close(h);
    }
}

void app_store_set_ref(const char *ref)
{
    nvs_handle_t h;
    if (nvs_open("store", NVS_READWRITE, &h) == ESP_OK) {
        if (ref && ref[0]) nvs_set_str(h, "ref", ref);
        else nvs_erase_key(h, "ref");
        nvs_commit(h);
        nvs_close(h);
    }
    load_ref();
    s_loaded = false;                       /* re-read the catalogue from the new branch */
}

static bool valid_id(const char *s)
{
    if (!s[0] || strlen(s) >= 32) return false;
    for (; *s; s++) {
        if (!((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') || (*s >= '0' && *s <= '9') ||
              *s == '-' || *s == '_')) {
            return false;
        }
    }
    return true;
}

static bool valid_file(const char *s)
{
    if (!s[0] || strlen(s) >= 32 || s[0] == '.' || strstr(s, "..")) return false;
    for (; *s; s++) {
        if (*s == '/' || *s == '\\') return false;
    }
    return true;
}

/* ------------------------------------------------------------------ HTTP */

/* GET one file of the repo (raw). Returns a malloc'd, NUL-terminated buffer or NULL. */
static char *repo_get(const char *path, int *status, size_t *out_len)
{
    char url[256];
    snprintf(url, sizeof(url), "https://api.github.com/repos/%s/contents/%s?ref=%s",
             settings()->ota_repo, path, s_ref);
    esp_http_client_config_t cfg = { .url = url, .crt_bundle_attach = esp_crt_bundle_attach,
                                     .timeout_ms = 15000, .buffer_size = 2048, .buffer_size_tx = 1024 };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    *status = 0;
    if (!c) return NULL;
    esp_http_client_set_header(c, "User-Agent", "esp-watch-os");
    esp_http_client_set_header(c, "Accept", "application/vnd.github.raw");
    const char *tok = settings()->ota_token;
    if (tok[0]) {
        char h[128];
        snprintf(h, sizeof(h), "Bearer %s", tok);
        esp_http_client_set_header(c, "Authorization", h);
    }
    char *body = NULL;
    size_t len = 0;
    if (esp_http_client_open(c, 0) == ESP_OK) {
        esp_http_client_fetch_headers(c);
        *status = esp_http_client_get_status_code(c);
        size_t cap = MAX_FILE_KB * 1024;
        body = malloc(cap + 1);                 /* large: PSRAM */
        int r;
        while (body && (r = esp_http_client_read(c, body + len, cap - len)) > 0) {
            len += r;
            if (len >= cap) break;
        }
        if (body) body[len] = '\0';
    }
    esp_http_client_cleanup(c);
    if (*status != 200) {
        free(body);
        return NULL;
    }
    if (out_len) *out_len = len;
    return body;
}

static void http_error_text(int status, char *out, size_t size)
{
    if (status == 0) snprintf(out, size, "No connection to GitHub");
    else if (status == 401 || status == 403 || status == 404)
        snprintf(out, size, "Not found (%d) - check the token in Settings > Updates", status);
    else snprintf(out, size, "Download failed (HTTP %d)", status);
}

/* ------------------------------------------------------------------ jobs (worker task) */

static void load_catalog(void)
{
    int status;
    char *body = repo_get(STORE_PATH "/index.json", &status, NULL);
    if (!body) {
        http_error_text(status, s_status, sizeof(s_status));
        return;
    }
    cJSON *root = cJSON_Parse(body);
    free(body);
    cJSON *list = root ? cJSON_GetObjectItem(root, "apps") : NULL;
    int n = 0;
    cJSON *a;
    cJSON_ArrayForEach(a, list) {
        if (n >= MAX_APPS) break;
        store_app_t *s = &s_apps[n];
        memset(s, 0, sizeof(*s));
        const char *id = cJSON_GetStringValue(cJSON_GetObjectItem(a, "id"));
        if (!id || !valid_id(id)) continue;
        strlcpy(s->id, id, sizeof(s->id));
        const char *v;
        if ((v = cJSON_GetStringValue(cJSON_GetObjectItem(a, "name")))) strlcpy(s->name, v, sizeof(s->name));
        else strlcpy(s->name, id, sizeof(s->name));
        if ((v = cJSON_GetStringValue(cJSON_GetObjectItem(a, "version")))) strlcpy(s->version, v, sizeof(s->version));
        if ((v = cJSON_GetStringValue(cJSON_GetObjectItem(a, "description"))))
            strlcpy(s->description, v, sizeof(s->description));
        cJSON *f;
        cJSON_ArrayForEach(f, cJSON_GetObjectItem(a, "files")) {
            const char *fn = cJSON_GetStringValue(f);
            if (fn && valid_file(fn) && s->file_count < MAX_FILES) {
                strlcpy(s->files[s->file_count++], fn, sizeof(s->files[0]));
            }
        }
        bool has_main = false;
        for (int i = 0; i < s->file_count; i++) has_main |= strcmp(s->files[i], "main.lua") == 0;
        if (has_main) n++;
    }
    cJSON_Delete(root);
    if (!list) {
        snprintf(s_status, sizeof(s_status), "The app list is damaged");
        return;
    }
    s_app_count = n;
    s_loaded = true;
    s_status[0] = '\0';
    ESP_LOGI(TAG, "catalogue: %d apps", n);
}

static void install(int index)
{
    store_app_t *a = &s_apps[index];
    char dir[64], path[128], part[136], remote[128];
    mkdir(LUA_APPS_DIR, 0775);
    snprintf(dir, sizeof(dir), LUA_APPS_DIR "/%s", a->id);
    mkdir(dir, 0775);
    char running[32];
    if (lua_apps_running(running, sizeof(running)) && strcmp(running, a->id) == 0) lua_apps_stop();

    /* 1. download everything as .part */
    for (int i = 0; i < a->file_count; i++) {
        snprintf(remote, sizeof(remote), STORE_PATH "/%s/%s", a->id, a->files[i]);
        int status;
        size_t len = 0;
        char *body = repo_get(remote, &status, &len);
        if (!body) {
            http_error_text(status, s_status, sizeof(s_status));
            goto fail;
        }
        snprintf(part, sizeof(part), "%s/%s.part", dir, a->files[i]);
        FILE *f = fopen(part, "wb");
        bool ok = f && fwrite(body, 1, len, f) == len;
        if (f && fclose(f) != 0) ok = false;
        free(body);
        if (!ok) {
            snprintf(s_status, sizeof(s_status), "Can't write to the SD card");
            goto fail;
        }
    }
    /* 2. all there: swap them in (saved data such as data.json is left alone) */
    for (int i = 0; i < a->file_count; i++) {
        snprintf(path, sizeof(path), "%s/%s", dir, a->files[i]);
        snprintf(part, sizeof(part), "%s.part", path);
        unlink(path);
        if (rename(part, path) != 0) {
            snprintf(s_status, sizeof(s_status), "Can't write to the SD card");
            goto fail;
        }
    }
    snprintf(s_status, sizeof(s_status), "%s installed", a->name);
    ESP_LOGI(TAG, "installed %s %s", a->id, a->version);
    return;
fail:
    for (int i = 0; i < a->file_count; i++) {
        snprintf(part, sizeof(part), "%s/%s.part", dir, a->files[i]);
        unlink(part);
    }
    snprintf(path, sizeof(path), "%s/main.lua", dir);
    struct stat st;
    if (stat(path, &st) != 0) rmdir(dir);       /* new install that failed: no empty folder */
    ESP_LOGW(TAG, "install %s failed: %s", a->id, s_status);
}

static void worker_task(void *arg)
{
    job_t j;
    while (true) {
        if (xQueueReceive(s_jobs, &j, portMAX_DELAY) != pdTRUE) continue;
        if (j.kind == JOB_CATALOG) load_catalog();
        else install(j.index);
        bool show_msg = j.kind == JOB_INSTALL;
        if (ui_lock()) {
            s_busy = false;
            if (show_msg && s_status[0]) ui_toast(s_status);
            if (j.kind == JOB_INSTALL && s_loaded) s_status[0] = '\0';
            if (s_page_open) ui_page_rebuild();
            ui_unlock();
        }
    }
}

static bool submit(job_kind_t kind, int index, const char *msg)
{
    if (s_busy) return false;
    if (!s_jobs) {
        s_jobs = xQueueCreate(2, sizeof(job_t));
        /* TLS + HTTP need ~8 KB of stack: put it in PSRAM, internal RAM is scarce */
        if (!s_jobs || xTaskCreatePinnedToCoreWithCaps(worker_task, "store", 10240, NULL, 3, NULL,
                                                       tskNO_AFFINITY, MALLOC_CAP_SPIRAM) != pdPASS) {
            ui_toast("Not enough memory");
            return false;
        }
    }
    s_busy = true;
    strlcpy(s_status, msg, sizeof(s_status));
    job_t j = { kind, index };
    xQueueSend(s_jobs, &j, 0);
    return true;
}

/* ------------------------------------------------------------------ UI (LVGL context) */

static bool wifi_ok(void)
{
    wifi_status_t w;
    wifi_svc_status(&w);
    return w.state == WIFI_ST_CONNECTED;
}

static void uninstall_yes(void *u)
{
    store_app_t *a = &s_apps[(int)(intptr_t)u];
    char m[64];
    snprintf(m, sizeof(m), lua_apps_remove(a->id) ? "%s removed" : "Couldn't remove %s", a->name);
    ui_toast(m);
    ui_page_rebuild();
}

static void install_yes(void *u)
{
    int i = (int)(intptr_t)u;
    if (!wifi_ok()) {
        ui_toast("Connect to Wi-Fi first");
        return;
    }
    char m[64];
    snprintf(m, sizeof(m), "Downloading %s...", s_apps[i].name);
    if (submit(JOB_INSTALL, i, m)) ui_page_rebuild();
}

static void installed_choice(int choice, void *u)
{
    int i = (int)(intptr_t)u;
    lua_app_info_t info;
    bool update = lua_apps_get(s_apps[i].id, &info) && strcmp(info.version, s_apps[i].version) != 0;
    if (choice == 0) {
        ui_go_home();
        lua_apps_run(s_apps[i].id);
    } else if (update && choice == 1) {
        install_yes(u);
    } else {
        char m[96];
        snprintf(m, sizeof(m), "Remove %s from the watch? Its saved scores are deleted too.", s_apps[i].name);
        ui_confirm("Uninstall", m, "Uninstall", 0xFF453A, uninstall_yes, u);
    }
}

static void row_click(lv_event_t *e)
{
    if (s_busy) return;
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    store_app_t *a = &s_apps[i];
    lua_app_info_t info;
    if (lua_apps_get(a->id, &info)) {
        bool update = strcmp(info.version, a->version) != 0;
        static const char *with_update[] = { "Open", "Update", "Uninstall" };
        static const char *no_update[] = { "Open", "Uninstall" };
        ui_choose(a->name, update ? with_update : no_update, update ? 3 : 2, -1, installed_choice,
                  (void *)(intptr_t)i);
    } else {
        char m[160];
        snprintf(m, sizeof(m), "%s\n\nDownload and install it?", a->description[0] ? a->description : a->name);
        ui_confirm(a->name, m, "Install", 0x30D158, install_yes, (void *)(intptr_t)i);
    }
}

static void refresh_click(lv_event_t *e)
{
    if (!wifi_ok()) {
        ui_toast("Connect to Wi-Fi first");
        return;
    }
    if (submit(JOB_CATALOG, 0, "Loading the app list...")) ui_page_rebuild();
}

static void build(lv_obj_t *c, void *ctx)
{
    s_page_open = true;
    if (!s_loaded && !s_busy && !s_auto_tried) {
        s_auto_tried = true;
        if (wifi_ok()) submit(JOB_CATALOG, 0, "Loading the app list...");
        else strlcpy(s_status, "Turn on Wi-Fi to see the apps you can download", sizeof(s_status));
    }
    if (s_status[0]) {
        lv_obj_t *l = ui_label(c, s_status, &lv_font_montserrat_16, s_busy ? 0x8E8E93 : 0xFF9F0A);
        lv_obj_set_width(l, lv_pct(100));
        lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    }
    if (s_loaded) {
        ui_section(c, "Games & apps");
        for (int i = 0; i < s_app_count; i++) {
            lua_app_info_t info;
            const char *state = "Get";
            uint32_t color = 0x30D158;
            if (lua_apps_get(s_apps[i].id, &info)) {
                bool update = strcmp(info.version, s_apps[i].version) != 0;
                state = update ? "Update" : "Installed";
                color = update ? 0xFF9F0A : 0x8E8E93;
            }
            lv_obj_t *r = ui_row(c, LV_SYMBOL_DOWNLOAD, color, s_apps[i].name, state, row_click,
                                 (void *)(intptr_t)i);
            if (s_busy) lv_obj_add_state(r, LV_STATE_DISABLED);
        }
        if (s_app_count == 0) ui_label(c, "No apps in the store yet", &lv_font_montserrat_16, 0x8E8E93);
    }
    if (!s_busy) ui_row(c, LV_SYMBOL_REFRESH, 0x0A84FF, "Refresh list", NULL, refresh_click, NULL);
}

static void on_close(void *ctx)
{
    s_page_open = false;
    s_auto_tried = false;
}

void app_store_open(void)
{
    static bool ref_loaded;
    if (!ref_loaded) {
        load_ref();
        ref_loaded = true;
    }
    ui_page_push("App Store", build, on_close, NULL);
}
