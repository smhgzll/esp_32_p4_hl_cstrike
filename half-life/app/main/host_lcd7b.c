/* Start-up on the Waveshare ESP32-P4-WIFI6-Touch-LCD-7B: devices, SD card layout, game selection and what
   happens on quit, on a game change and after an error. There is no other app to return to, so each of these
   ends in a restart. */
#include "common.h"
#include "client.h"
#include "deathmatch_esp32.h"
#include "display.h"
#include "esp_core_dump.h"
#include "esp_elf.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lcd7b_esp32.h"
#include "ls_theme.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "ui_draw.h"
#include "waveshare_lcd7b.h"
#include "waveshare_p4_sd.h"
#include "wifi_link.h"
#include "xash_esp32.h"
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#include "module_imports.inc"

#define STRING_VALUE(value) #value
#define STRING(value) STRING_VALUE(value)
#define CARD XASH_ASSET_ROOT

static const char *const TAG = "host";
const char *xash_save_root = XASH_SAVE_ROOT;

bool xash_use_retail_menu(void) { return true; }

/* ---- Messages on the panel, for everything that happens without the engine */

void lcd7b_message(const char *title, const char *text)
{
    ESP_LOGW(TAG, "%s: %s", title, text);
    if (game_display_init() != ESP_OK) return;
    ui_pal = ls_theme_amber.palette;
    uint16_t *frame = game_display_buffer();
    memset(frame, 0, GAME_WIDTH * GAME_HEIGHT * sizeof(*frame));
    ui_t13(frame, 8, 8, title, ui_pal[11]);
    enum { GLYPH = 7, LINE = 13 };
    const int columns = (GAME_WIDTH - 16) / GLYPH;
    char line[160];
    for (int y = 30; *text && y < GAME_HEIGHT - LINE; y += LINE) {
        int length = strcspn(text, "\n");
        if (length > columns) {
            for (length = columns; length > 0 && text[length] != ' '; --length) {}
            if (!length) length = columns;
        }
        snprintf(line, sizeof(line), "%.*s", length, text);
        ui_t11(frame, 8, y, line, ui_pal[15]);
        text += length;
        if (*text == ' ' || *text == '\n') ++text;
    }
    if (game_display_present() == ESP_OK && game_display_wait_visible() == ESP_OK)
        game_display_brightness(xash_brightness());
}

/* ---- Leaving the engine */

static void restart(void)
{
    game_display_blank_for_restart();
    vTaskDelay(pdMS_TO_TICKS(50));  // the last log lines
    esp_restart();
}

void xash_quit_to_library(void)
{
    if (host.type == HOST_NORMAL && host.status != HOST_ERR_FATAL) Host_WriteConfig();
    restart();
}

void xash_return_to_title(void) { xash_quit_to_library(); }

/* Called from Sys_Error. The heap may be damaged, so nothing is shut down. */
void xash_fatal_message(const char *text)
{
    lcd7b_message("The game stopped", text);
    vTaskDelay(pdMS_TO_TICKS(15000));
}

void xash_recover_fatal(void) { restart(); }

/* The menu's "Change game" page ends here (Sys_NewInstance): the engine has shut down and would start itself
   again with other arguments. Remember the game and restart. */
int wai_getExecutablePath(char *out, int capacity, int *dirname_length)
{
    static const char name[] = "/xash";
    if (out && capacity >= (int)sizeof(name) - 1) memcpy(out, name, sizeof(name) - 1);
    if (dirname_length) *dirname_length = 0;
    return sizeof(name) - 1;
}

int execv(const char *path, char *const args[])
{
    (void)path;
    for (int i = 0; args[i]; ++i) {
        if (strcmp(args[i], "-game") || !args[i + 1]) continue;
        nvs_handle_t store;
        if (nvs_open("xash", NVS_READWRITE, &store) == ESP_OK) {
            if (nvs_set_str(store, "game", args[i + 1]) == ESP_OK) nvs_commit(store);
            nvs_close(store);
        }
    }
    restart();
    return -1;
}

/* The engine resolves its own host name to learn the address it is reachable at. */
int gethostname(char *out, size_t size)
{
    wifi_link_status wifi;
    wifi_link_get(&wifi);
    if (snprintf(out, size, "%s", wifi.address[0] ? wifi.address : "127.0.0.1") < (int)size) return 0;
    errno = ENAMETOOLONG;
    return -1;
}

/* ---- Console commands that need no engine state of their own */

static void practice_f(void)
{
    if (Q_stricmp(GI->gamefolder, "valve")) {
        Con_Printf("The practice opponent only exists in Half-Life\n");
        return;
    }
    xash_deathmatch_set_practice(true);
    Cbuf_AddText("disconnect\nmaxplayers 2\ncoop 0\ndeathmatch 1\nmap frenzy\n");
}

static void wifi_f(void)
{
    const char *action = Cmd_Argv(1);
    wifi_link_status status;
    wifi_link_network list[24];
    if (!Q_stricmp(action, "scan")) {
        if (wifi_link_scan() != ESP_OK) Con_Printf("Wi-Fi is not ready\n");
        else Con_Printf("Scanning; show the result with \"wifi list\"\n");
    } else if (!Q_stricmp(action, "list")) {
        const int count = wifi_link_scan_results(list, ARRAYSIZE(list));
        if (count < 0) Con_Printf("Still scanning\n");
        for (int i = 0; i < count; ++i)
            Con_Printf("%4d dBm  %s  %s\n", list[i].rssi, list[i].secured ? "secured" : "open   ", list[i].ssid);
    } else if (!Q_stricmp(action, "join") && Cmd_Argc() >= 3) {
        const esp_err_t error = wifi_link_join(Cmd_Argv(2), Cmd_Argc() > 3 ? Cmd_Argv(3) : "", true);
        if (error != ESP_OK) Con_Printf("Could not join: %s\n", esp_err_to_name(error));
    } else if (!Q_stricmp(action, "off") || !Q_stricmp(action, "forget")) {
        wifi_link_leave(!Q_stricmp(action, "forget"));
    } else {
        if (Cmd_Argc() > 1) Con_Printf(S_USAGE "wifi [scan | list | join <name> [password] | off | forget]\n");
        wifi_link_get(&status);
        Con_Printf("Wi-Fi %s", wifi_link_state_name(status.state));
        if (status.ssid[0]) Con_Printf(", network \"%s\"", status.ssid);
        if (status.address[0]) Con_Printf(", address %s, %d dBm", status.address, status.rssi);
        if (status.reason) Con_Printf(", last reason %d", status.reason);
        Con_Printf("\n");
    }
}

/* Not the password: "wifi join" reaches the console history only, never the configuration. */
void xash_register_launch_commands(void)
{
    Cmd_AddRestrictedCommand("ls_deathmatch", practice_f, "practice deathmatch against one simple opponent");
    Cmd_AddRestrictedCommand("wifi", wifi_f, "show, scan, join or leave Wi-Fi networks");
    lcd7b_register_input();
}

/* ---- Start-up */

static bool is_directory(const char *path)
{
    struct stat info;
    return stat(path, &info) == 0 && S_ISDIR(info.st_mode);
}

static esp_err_t mount_card(void)
{
    esp_err_t error = lcd7b_sd_power_on();
    if (error == ESP_OK) error = waveshare_p4_sd_mount_at(CARD, 48, WAVESHARE_P4_SD_KHZ_HIGHSPEED);
    if (error != ESP_OK) error = waveshare_p4_sd_mount_at(CARD, 48, WAVESHARE_P4_SD_KHZ_DEFAULT);
    // This also replaces the disk functions by ones that write single sectors, so it comes before any write.
    return error == ESP_OK ? waveshare_p4_sd_cache_sectors(256, 1024 * 1024, true) : error;
}

/* A panic leaves an ELF core dump in flash. Keep it on the card, where the next one does not overwrite it. */
static void save_core_dump(void)
{
    size_t address, size;
    const esp_partition_t *part =
        esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_COREDUMP, NULL);
    if (!part || esp_core_dump_image_get(&address, &size) != ESP_OK) return;
    char path[48];
    struct stat info;
    int number = 1;
    do snprintf(path, sizeof(path), CARD "/logs/crash%03d.bin", number);
    while (stat(path, &info) == 0 && ++number < 1000);
    FILE *file = fopen(path, "wb");
    if (!file) return;
    static char chunk[4096];
    bool ok = true;
    for (size_t done = 0; ok && done < size; done += sizeof(chunk)) {
        const size_t bytes = size - done < sizeof(chunk) ? size - done : sizeof(chunk);
        ok = esp_partition_read(part, address - part->address + done, chunk, bytes) == ESP_OK &&
             fwrite(chunk, 1, bytes, file) == bytes;
    }
    if (fclose(file)) ok = false;
    ESP_LOGW(TAG, "The last run crashed; core dump %s %s", ok ? "saved as" : "could not be written to", path);
    if (ok) esp_core_dump_image_erase();
}

/* A crash restarts the board. When it crashes again and again right after the start, stop instead of writing one core
   dump after the other to the card. A power-on starts anew. */
static RTC_NOINIT_ATTR struct { uint32_t valid, count; } crashes;
static void forget_crashes(void *unused) { crashes.count = 0; }

static void stop_after_crashes(void)
{
    enum { VALID = 0x43525348, MOST = 3, LONG_ENOUGH_S = 60 };
    const esp_reset_reason_t reason = esp_reset_reason();
    const bool crashed = reason == ESP_RST_PANIC || reason == ESP_RST_INT_WDT || reason == ESP_RST_TASK_WDT;
    crashes.count = crashed && crashes.valid == VALID ? crashes.count + 1 : 0;
    crashes.valid = VALID;
    if (crashes.count >= MOST) {
        lcd7b_message("The game keeps crashing", "It stopped several times in a row right after the start. The crash "
                      "reports are in the \"logs\" folder of the card.\n\nSwitch the board off and on to try again.");
        vTaskDelay(portMAX_DELAY);
    }
    const esp_timer_create_args_t timer = {.callback = forget_crashes, .name = "crashes"};
    esp_timer_handle_t handle;
    if (esp_timer_create(&timer, &handle) == ESP_OK) esp_timer_start_once(handle, LONG_ENOUGH_S * 1000000ull);
}

/* One argument per line, passed on to the engine: "-dev", "2", "+map", "crossfire". */
static int read_arguments(char **args, int count, int max)
{
    static char text[1024];
    FILE *file = fopen(CARD "/config/arguments.txt", "r");
    if (!file) return count;
    text[fread(text, 1, sizeof(text) - 1, file)] = 0;
    fclose(file);
    for (char *rest = text, *line; count < max && (line = strsep(&rest, "\r\n"));)
        if (*line && *line != '#') args[count++] = line;
    return count;
}

static void choose_game(char *game, size_t size, const char *root)
{
    nvs_handle_t store;
    size_t length = size;
    snprintf(game, size, "valve");
    if (nvs_open("xash", NVS_READONLY, &store) != ESP_OK) return;
    char saved[32], path[96];
    length = sizeof(saved);
    if (nvs_get_str(store, "game", saved, &length) == ESP_OK && !strpbrk(saved, "/\\:")) {
        snprintf(path, sizeof(path), "%s/%s", root, saved);
        if (is_directory(path)) snprintf(game, size, "%s", saved);
    }
    nvs_close(store);
}

/* Without a battery the clock starts in 1970 at every power-on, and the engine takes the newest file for the
   last save. Continue from the newest one there is. */
static void set_clock(const char *folder)
{
    time_t newest = 1766534400;  // 2025-12-24
    DIR *dir = opendir(folder);
    for (struct dirent *entry; dir && (entry = readdir(dir));) {
        char path[320];
        struct stat info;
        if (snprintf(path, sizeof(path), "%s/%s", folder, entry->d_name) >= (int)sizeof(path)) continue;
        if (stat(path, &info) == 0 && info.st_mtime > newest) newest = info.st_mtime;
    }
    if (dir) closedir(dir);
    if (time(NULL) > newest) return;
    const struct timeval now = {.tv_sec = newest + 60};
    settimeofday(&now, NULL);
}

// The menu offers "Change game" when Host_Main is given a function for it. The change itself is execv above.
static void change_game(const char *name) { (void)name; }

static void run_game(void)
{
    static char game[32], path[96];
    const char *root = is_directory(CARD "/games/valve") ? CARD "/games" : CARD;
    snprintf(path, sizeof(path), "%s/valve", root);
    while (!is_directory(path)) {
        lcd7b_message("No game files", "Copy the \"valve\" folder of your Half-Life installation to the \"games\" "
                      "folder of the card, then switch the board off and on.\n\nCounter-Strike needs \"cstrike\" "
                      "beside it.");
        vTaskDelay(portMAX_DELAY);
    }
    choose_game(game, sizeof(game), root);
    static const char *const folders[] = {CARD "/config", CARD "/saves", CARD "/logs"};
    for (size_t i = 0; i < ARRAYSIZE(folders); ++i) mkdir(folders[i], 0777);
    snprintf(path, sizeof(path), XASH_SAVE_ROOT "/%s", game);
    mkdir(path, 0777);
    if (!is_directory(path)) {
        lcd7b_message("The card cannot be written", "Check its write protection and free space.");
        vTaskDelay(pdMS_TO_TICKS(5000));
    }
    strlcat(path, "/save", sizeof(path));
    set_clock(path);
    save_core_dump();
    const esp_err_t wifi = wifi_link_start(CARD "/config/wifi.cfg");
    if (wifi != ESP_OK) ESP_LOGW(TAG, "Wi-Fi: %s", esp_err_to_name(wifi));
    xash_input_init();
    esp_log_level_set("ELF", ESP_LOG_WARN);
    if (esp_elf_register_symbol(module_imports) != 0) {
        lcd7b_message("The firmware is damaged", "Registering the module imports failed.");
        return;
    }

    enum { MAX_ARGS = 80 };
    static char *args[MAX_ARGS + 1] = {
        "xash", "-console", "-noch", "-noip6", "-nointro", "-ref", "soft",
        // Mix past slow frames; the default 0.12 s leaves gaps on any longer one.
        "+_snd_mixahead", "0.3",
        // The menu's pictures are released during a game.
        "+ui_renderworld", "1",
    };
    int count = 0;
    while (args[count]) ++count;
    args[count++] = "-rodir";
    args[count++] = (char *)root;
    args[count++] = "-game";
    args[count++] = game;
    args[count++] = "-clientlib";
    args[count++] = XASH_ASSET_ROOT "/client.so";
    // The columns the HUD needs; its scale follows from them and the picture size, see CL_GetScreenInfo.
    args[count++] = "+hud_scale_minimal_width";
    args[count++] = strcmp(game, "cstrike") ? "320" : "512";
    if (strcmp(game, "cstrike")) {
        args[count++] = "-dll";
        args[count++] = XASH_ASSET_ROOT "/server.so";
    } else {
        // The buy and team menus as numbered text menus: the panels need a menu library this build lacks.
        args[count++] = "+_vgui_menus";
        args[count++] = "0";
        args[count++] = "+_extended_menus";
        args[count++] = "0";
    }
    count = read_arguments(args, count, MAX_ARGS);
    args[count] = NULL;
    setenv("XASH3D_BASEDIR", XASH_SAVE_ROOT, 1);
    ESP_LOGI(TAG, "Starting %s from %s, %zu KB of PSRAM free", game, root,
             heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024);
    snprintf(path, sizeof(path), "%s/cstrike", root);
    const int status = Host_Main(count, args, "valve", 0, is_directory(path) ? change_game : NULL);
    ESP_LOGI(TAG, "The engine returned %d", status);
}

void app_main(void)
{
    xash_read_ahead(true);
    xash_small_blocks_init();
    xash_mark_game_thread();
    esp_err_t error = nvs_flash_init();
    if (error == ESP_ERR_NVS_NO_FREE_PAGES || error == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        error = nvs_flash_init();
    }
    if (error != ESP_OK) ESP_LOGE(TAG, "Settings storage: %s", esp_err_to_name(error));
    stop_after_crashes();
    lcd7b_message("XASH3D  ESP32-P4", "Reading the card...");
    for (bool told = false; mount_card() != ESP_OK; vTaskDelay(pdMS_TO_TICKS(1500))) {
        if (!told) lcd7b_message("No SD card", "Insert a FAT32 or exFAT card with your game files.");
        told = true;
    }
    run_game();
    restart();
}
