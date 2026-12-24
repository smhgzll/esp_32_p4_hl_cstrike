/* Wi-Fi station on the board's ESP32-C6. Everything slow runs in its own task: no call here blocks. */
#pragma once
#include "esp_err.h"
#include <stdbool.h>
#include <stdint.h>

typedef enum {
    WIFI_LINK_OFF, WIFI_LINK_STARTING, WIFI_LINK_IDLE, WIFI_LINK_CONNECTING, WIFI_LINK_CONNECTED,
    WIFI_LINK_NO_CHIP,   /* the C6 does not answer */
} wifi_link_state;

typedef struct {
    wifi_link_state state;
    char ssid[33];
    char address[16];      /* "" until connected */
    uint32_t broadcast;    /* network byte order */
    int rssi;              /* dBm when connected, refreshed every few seconds */
    int reason;            /* last wifi_err_reason_t, 0 if none */
    unsigned drops;        /* disconnections since the start */
} wifi_link_status;

typedef struct {
    char ssid[33];
    int8_t rssi;
    bool secured;
} wifi_link_network;

/* Starts the stack and joins the saved network. A file with "ssid=" and "password=" lines replaces what is
   saved (first setup without a keyboard); NULL or a missing file is fine. */
esp_err_t wifi_link_start(const char *config_file);
void wifi_link_get(wifi_link_status *status);
/* Joins and, when `save` is set, remembers a network. It is kept joined, with increasing pauses between tries. */
esp_err_t wifi_link_join(const char *ssid, const char *password, bool save);
void wifi_link_leave(bool forget);
esp_err_t wifi_link_scan(void);
/* -1 while a scan runs, else the number of networks written, strongest first. */
int wifi_link_scan_results(wifi_link_network *out, int max);
const char *wifi_link_state_name(wifi_link_state state);
