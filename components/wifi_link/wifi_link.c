#include "wifi_link.h"
#include "wifi_link_internal.h"
#include "esp_check.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *TAG = "wifi_link";
enum { SCAN_MAX = 24, RSSI_PERIOD_US = 5000000 };
#define NVS_SPACE "wifi"

typedef struct {
    enum { REQUEST_JOIN, REQUEST_LEAVE, REQUEST_SCAN } op;
    char ssid[33], password[65];
} request_t;

static SemaphoreHandle_t lock;
static QueueHandle_t requests;
static esp_netif_t *station;
static wifi_link_status link_status;
static bool wanted;
static unsigned retries;
static int64_t retry_at, rssi_at;
static wifi_link_network found[SCAN_MAX];
static int found_count;
static bool scanning;

static void set_state(wifi_link_state state)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    link_status.state = state;
    xSemaphoreGive(lock);
}

static bool load(char *ssid, size_t ssid_size, char *password, size_t password_size)
{
    nvs_handle_t store;
    if (nvs_open(NVS_SPACE, NVS_READONLY, &store) != ESP_OK) return false;
    const bool ok = nvs_get_str(store, "ssid", ssid, &ssid_size) == ESP_OK && ssid[0];
    if (!ok || nvs_get_str(store, "pass", password, &password_size) != ESP_OK) password[0] = 0;
    nvs_close(store);
    return ok;
}

static esp_err_t save(const char *ssid, const char *password)
{
    nvs_handle_t store;
    ESP_RETURN_ON_ERROR(nvs_open(NVS_SPACE, NVS_READWRITE, &store), TAG, "settings");
    esp_err_t result = ssid ? nvs_set_str(store, "ssid", ssid) : nvs_erase_all(store);
    if (result == ESP_OK && ssid) result = nvs_set_str(store, "pass", password);
    if (result == ESP_OK) result = nvs_commit(store);
    nvs_close(store);
    return result;
}

static bool read_file(const char *path, char *ssid, size_t ssid_size, char *password, size_t password_size)
{
    FILE *file = path ? fopen(path, "r") : NULL;
    if (!file) return false;
    char line[128];
    ssid[0] = password[0] = 0;
    while (fgets(line, sizeof(line), file)) {
        line[strcspn(line, "\r\n")] = 0;
        // Everything after the '=' counts: spaces are legal in both.
        if (!strncmp(line, "ssid=", 5)) strlcpy(ssid, line + 5, ssid_size);
        else if (!strncmp(line, "password=", 9)) strlcpy(password, line + 9, password_size);
    }
    fclose(file);
    return ssid[0] != 0;
}

static esp_err_t start_radio(void)
{
    if (link_status.state != WIFI_LINK_OFF) return link_status.state == WIFI_LINK_NO_CHIP ? ESP_ERR_NOT_FOUND : ESP_OK;
    if (wifi_link_coprocessor() < 0) {
        set_state(WIFI_LINK_NO_CHIP);
        return ESP_ERR_NOT_FOUND;
    }
    set_state(WIFI_LINK_STARTING);
    station = esp_netif_create_default_wifi_sta();
    // The buffers are taken from the ESP32-C6's memory, not from ours. The defaults are chosen for a chip with PSRAM
    // (16 fixed buffers each way, 1.6 KB apiece), and the C6 has none: its largest free block shrank to 800 bytes, and
    // it silently dropped every longer packet. These are the C6's own defaults.
    wifi_init_config_t config = WIFI_INIT_CONFIG_DEFAULT();
    config.static_rx_buf_num = 10;
    config.dynamic_rx_buf_num = 32;
    config.rx_ba_win = 6;
    config.tx_buf_type = 1;  // allocated for each packet
    config.static_tx_buf_num = 0;
    config.dynamic_tx_buf_num = 32;
    config.cache_tx_buf_num = 0;
    config.feature_caps &= ~(uint64_t)CONFIG_FEATURE_CACHE_TX_BUF_BIT;
    esp_err_t result = esp_wifi_init(&config);
    if (result == ESP_OK) result = esp_wifi_set_storage(WIFI_STORAGE_RAM);
    if (result == ESP_OK) result = esp_wifi_set_mode(WIFI_MODE_STA);
    if (result == ESP_OK) result = esp_wifi_start();
    // Power save holds packets back for up to a beacon interval or more: unplayable.
    if (result == ESP_OK) result = esp_wifi_set_ps(WIFI_PS_NONE);
    if (result != ESP_OK) ESP_LOGE(TAG, "radio start: %s", esp_err_to_name(result));
    set_state(result == ESP_OK ? WIFI_LINK_IDLE : WIFI_LINK_NO_CHIP);
    return result;
}

static void join(const request_t *request)
{
    if (start_radio() != ESP_OK) return;
    wifi_config_t config = {0};
    memcpy(config.sta.ssid, request->ssid, strnlen(request->ssid, sizeof(config.sta.ssid)));
    memcpy(config.sta.password, request->password, strnlen(request->password, sizeof(config.sta.password)));
    config.sta.threshold.authmode = request->password[0] ? WIFI_AUTH_WPA_PSK : WIFI_AUTH_OPEN;
    config.sta.pmf_cfg.capable = true;
    config.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    config.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
    xSemaphoreTake(lock, portMAX_DELAY);
    snprintf(link_status.ssid, sizeof(link_status.ssid), "%s", request->ssid);
    link_status.address[0] = 0;
    link_status.reason = 0;
    link_status.state = WIFI_LINK_CONNECTING;
    wanted = true;
    retries = 0;
    retry_at = 0;
    xSemaphoreGive(lock);
    esp_wifi_disconnect();
    esp_err_t result = esp_wifi_set_config(WIFI_IF_STA, &config);
    if (result == ESP_OK) result = esp_wifi_connect();
    if (result != ESP_OK) {
        ESP_LOGE(TAG, "join: %s", esp_err_to_name(result));
        xSemaphoreTake(lock, portMAX_DELAY);
        wanted = false;
        link_status.state = WIFI_LINK_IDLE;
        xSemaphoreGive(lock);
    }
}

static void scan(void)
{
    // The strongest come first. A longer answer needs more memory in the ESP32-C6: before start_radio() left it enough,
    // an answer with 13 arrived, one with 19 never did, and the list stayed empty. More than 12 were not tried since.
    enum { ONE_PACKET = 12 };
    uint16_t count = ONE_PACKET;
    wifi_ap_record_t *records = NULL;
    if (start_radio() == ESP_OK && esp_wifi_scan_start(NULL, true) == ESP_OK) {
        records = calloc(ONE_PACKET, sizeof(*records));
        const esp_err_t result = records ? esp_wifi_scan_get_ap_records(&count, records) : ESP_ERR_NO_MEM;
        if (result != ESP_OK) count = 0;
        ESP_LOGI(TAG, "scan: %u access points, %s", count, esp_err_to_name(result));
    } else {
        count = 0;
    }
    xSemaphoreTake(lock, portMAX_DELAY);
    found_count = 0;
    for (int i = 0; i < count; ++i) {
        const char *ssid = (const char *)records[i].ssid;
        bool known = !ssid[0];  // hidden, or an access point of a network already listed
        for (int j = 0; j < found_count && !known; ++j) known = !strcmp(found[j].ssid, ssid);
        if (known) continue;
        wifi_link_network *entry = &found[found_count++];
        snprintf(entry->ssid, sizeof(entry->ssid), "%s", ssid);
        entry->rssi = records[i].rssi;
        entry->secured = records[i].authmode != WIFI_AUTH_OPEN;
    }
    scanning = false;
    xSemaphoreGive(lock);
    free(records);
}

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    xSemaphoreTake(lock, portMAX_DELAY);
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        const wifi_event_sta_disconnected_t *event = data;
        if (link_status.state == WIFI_LINK_CONNECTED) ++link_status.drops;
        link_status.reason = event->reason;
        link_status.address[0] = 0;
        link_status.state = wanted ? WIFI_LINK_CONNECTING : WIFI_LINK_IDLE;
        if (wanted) {
            // Try again at once after a drop: a short gap need not end the match. Then 2, 4, 8, 16 s.
            const unsigned delay = retries ? 1u << (retries < 4 ? retries : 4) : 0;
            ++retries;
            retry_at = esp_timer_get_time() + delay * 1000000LL + 1;
        }
        ESP_LOGW(TAG, "disconnected, reason %d", event->reason);
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *event = data;
        snprintf(link_status.address, sizeof(link_status.address), IPSTR, IP2STR(&event->ip_info.ip));
        link_status.broadcast = event->ip_info.ip.addr | ~event->ip_info.netmask.addr;
        link_status.state = WIFI_LINK_CONNECTED;
        retries = 0;
        rssi_at = 0;
        ESP_LOGI(TAG, "connected, address %s", link_status.address);
    } else if (base == IP_EVENT && id == IP_EVENT_STA_LOST_IP) {
        link_status.address[0] = 0;
        if (link_status.state == WIFI_LINK_CONNECTED) link_status.state = WIFI_LINK_CONNECTING;
    }
    xSemaphoreGive(lock);
}

static void link_task(void *arg)
{
    (void)arg;
    request_t request;
    for (;;) {
        if (xQueueReceive(requests, &request, pdMS_TO_TICKS(250)) == pdTRUE) {
            switch (request.op) {
            case REQUEST_JOIN: join(&request); break;
            case REQUEST_SCAN: scan(); break;
            case REQUEST_LEAVE:
                xSemaphoreTake(lock, portMAX_DELAY);
                wanted = false;
                xSemaphoreGive(lock);
                if (link_status.state >= WIFI_LINK_CONNECTING && link_status.state <= WIFI_LINK_CONNECTED)
                    esp_wifi_disconnect();
                break;
            }
            memset(&request, 0, sizeof(request));
        }
        const int64_t now = esp_timer_get_time();
        xSemaphoreTake(lock, portMAX_DELAY);
        const bool retry = wanted && link_status.state == WIFI_LINK_CONNECTING && retry_at && now >= retry_at;
        const bool measure = link_status.state == WIFI_LINK_CONNECTED && now >= rssi_at;
        if (retry) retry_at = 0;
        if (measure) rssi_at = now + RSSI_PERIOD_US;
        xSemaphoreGive(lock);
        if (retry) esp_wifi_connect();
        int rssi;
        if (measure && esp_wifi_sta_get_rssi(&rssi) == ESP_OK) {
            xSemaphoreTake(lock, portMAX_DELAY);
            link_status.rssi = rssi;
            xSemaphoreGive(lock);
        }
    }
}

esp_err_t wifi_link_start(const char *config_file)
{
    if (requests) return ESP_OK;
    lock = xSemaphoreCreateMutex();
    QueueHandle_t queue = xQueueCreate(4, sizeof(request_t));
    ESP_RETURN_ON_FALSE(lock && queue, ESP_ERR_NO_MEM, TAG, "no memory");
    ESP_RETURN_ON_ERROR(esp_netif_init(), TAG, "TCP/IP stack");
    const esp_err_t loop = esp_event_loop_create_default();
    if (loop != ESP_OK && loop != ESP_ERR_INVALID_STATE) return loop;
    ESP_RETURN_ON_ERROR(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL), TAG, "events");
    ESP_RETURN_ON_ERROR(esp_event_handler_register(IP_EVENT, ESP_EVENT_ANY_ID, on_event, NULL), TAG, "events");
    ESP_RETURN_ON_FALSE(xTaskCreatePinnedToCore(link_task, "wifi_link", 4096, NULL, 4, NULL, 1) == pdPASS,
                        ESP_ERR_NO_MEM, TAG, "task");
    requests = queue;

    request_t request = {.op = REQUEST_JOIN};
    if (read_file(config_file, request.ssid, sizeof(request.ssid), request.password, sizeof(request.password))) {
        char ssid[33], password[65];
        if (!load(ssid, sizeof(ssid), password, sizeof(password)) || strcmp(ssid, request.ssid) ||
            strcmp(password, request.password))
            save(request.ssid, request.password);
    } else if (!load(request.ssid, sizeof(request.ssid), request.password, sizeof(request.password))) {
        ESP_LOGI(TAG, "no saved network");
        return ESP_OK;
    }
    ESP_LOGI(TAG, "joining the saved network");
    xQueueSend(requests, &request, 0);
    return ESP_OK;
}

void wifi_link_get(wifi_link_status *status)
{
    memset(status, 0, sizeof(*status));
    if (!requests) return;
    xSemaphoreTake(lock, portMAX_DELAY);
    *status = link_status;
    xSemaphoreGive(lock);
}

esp_err_t wifi_link_join(const char *ssid, const char *password, bool keep)
{
    if (!requests) return ESP_ERR_INVALID_STATE;
    if (!password) password = "";
    if (!ssid || !ssid[0] || strlen(ssid) > 32 || strlen(password) > 64) return ESP_ERR_INVALID_ARG;
    if (keep) ESP_RETURN_ON_ERROR(save(ssid, password), TAG, "saving the network");
    request_t request = {.op = REQUEST_JOIN};
    strcpy(request.ssid, ssid);
    strcpy(request.password, password);
    return xQueueSend(requests, &request, 0) == pdTRUE ? ESP_OK : ESP_ERR_NO_MEM;
}

void wifi_link_leave(bool forget)
{
    if (!requests) return;
    if (forget) save(NULL, NULL);
    const request_t request = {.op = REQUEST_LEAVE};
    xQueueSend(requests, &request, 0);
}

esp_err_t wifi_link_scan(void)
{
    if (!requests) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(lock, portMAX_DELAY);
    const bool busy = scanning;
    scanning = true;
    xSemaphoreGive(lock);
    if (busy) return ESP_OK;
    const request_t request = {.op = REQUEST_SCAN};
    if (xQueueSend(requests, &request, 0) == pdTRUE) return ESP_OK;
    xSemaphoreTake(lock, portMAX_DELAY);
    scanning = false;
    xSemaphoreGive(lock);
    return ESP_ERR_NO_MEM;
}

int wifi_link_scan_results(wifi_link_network *out, int max)
{
    if (!requests) return 0;
    xSemaphoreTake(lock, portMAX_DELAY);
    int count = scanning ? -1 : found_count < max ? found_count : max;
    if (count > 0) memcpy(out, found, count * sizeof(*out));
    xSemaphoreGive(lock);
    return count;
}

const char *wifi_link_state_name(wifi_link_state state)
{
    static const char *const names[] = {
        "off", "starting", "not connected", "connecting", "connected", "wireless chip not answering",
    };
    return state <= WIFI_LINK_NO_CHIP ? names[state] : "?";
}
