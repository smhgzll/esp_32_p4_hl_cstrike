#include "waveshare_lcd7b.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/ledc.h"
#include "esp_cache.h"
#include "esp_check.h"
#include "esp_lcd_ek79007.h"
#include "esp_lcd_mipi_dsi.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_ldo_regulator.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>

static const char *TAG = "lcd7b";

enum {
    PIN_SDA = 7, PIN_SCL = 8, PIN_BACKLIGHT = 32, PIN_LCD_RESET = 33, PIN_SD_POWER = 45,
    DSI_PHY_LDO = 3, DSI_PHY_MV = 2500,
};
#define BL_TIMER LEDC_TIMER_1
#define BL_CHANNEL LEDC_CHANNEL_0

static bool backlight_ready;

static esp_err_t backlight_init(void)
{
    const ledc_timer_config_t timer = {
        .speed_mode = LEDC_LOW_SPEED_MODE, .timer_num = BL_TIMER,
        .duty_resolution = LEDC_TIMER_10_BIT, .freq_hz = 5000, .clk_cfg = LEDC_AUTO_CLK,
    };
    ESP_RETURN_ON_ERROR(ledc_timer_config(&timer), TAG, "backlight timer");
    const ledc_channel_config_t channel = {
        .gpio_num = PIN_BACKLIGHT, .speed_mode = LEDC_LOW_SPEED_MODE, .channel = BL_CHANNEL,
        .timer_sel = BL_TIMER, .duty = 0, .flags.output_invert = 1,  /* active low */
    };
    ESP_RETURN_ON_ERROR(ledc_channel_config(&channel), TAG, "backlight channel");
    backlight_ready = true;
    return ESP_OK;
}

esp_err_t lcd7b_brightness(unsigned percent)
{
    if (!backlight_ready) return ESP_ERR_INVALID_STATE;
    if (percent > 100) return ESP_ERR_INVALID_ARG;
    ESP_RETURN_ON_ERROR(ledc_set_duty(LEDC_LOW_SPEED_MODE, BL_CHANNEL, 1023 * percent / 100), TAG, "duty");
    return ledc_update_duty(LEDC_LOW_SPEED_MODE, BL_CHANNEL);
}

esp_err_t lcd7b_panel_init(int frame_buffers, esp_lcd_panel_handle_t *out)
{
    ESP_RETURN_ON_ERROR(backlight_init(), TAG, "backlight");

    static esp_ldo_channel_handle_t phy_power;
    const esp_ldo_channel_config_t ldo = {.chan_id = DSI_PHY_LDO, .voltage_mv = DSI_PHY_MV};
    ESP_RETURN_ON_ERROR(esp_ldo_acquire_channel(&ldo, &phy_power), TAG, "DSI PHY power");

    esp_lcd_dsi_bus_handle_t bus;
    const esp_lcd_dsi_bus_config_t bus_config = {
        .bus_id = 0, .num_data_lanes = 2, .phy_clk_src = 0, .lane_bit_rate_mbps = 1000,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_dsi_bus(&bus_config, &bus), TAG, "DSI bus");
    esp_lcd_panel_io_handle_t io;
    const esp_lcd_dbi_io_config_t io_config = {.virtual_channel = 0, .lcd_cmd_bits = 8, .lcd_param_bits = 8};
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_dbi(bus, &io_config, &io), TAG, "DSI control IO");

    esp_lcd_dpi_panel_config_t dpi = EK79007_1024_600_PANEL_60HZ_CONFIG(LCD_COLOR_PIXEL_FORMAT_RGB565);
    dpi.num_fbs = frame_buffers;
    ek79007_vendor_config_t vendor = {
        .mipi_config = {.dsi_bus = bus, .dpi_config = &dpi, .lane_num = 2},
    };
    const esp_lcd_panel_dev_config_t device = {
        .reset_gpio_num = PIN_LCD_RESET, .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = 16, .vendor_config = &vendor,
    };
    esp_lcd_panel_handle_t panel;
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_ek79007(io, &device, &panel), TAG, "EK79007");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_reset(panel), TAG, "panel reset");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_init(panel), TAG, "panel init");

    void *buffers[3] = {0};
    if (frame_buffers == 1) esp_lcd_dpi_panel_get_frame_buffer(panel, 1, &buffers[0]);
    else esp_lcd_dpi_panel_get_frame_buffer(panel, 2, &buffers[0], &buffers[1]);
    const size_t bytes = LCD7B_WIDTH * LCD7B_HEIGHT * 2;
    for (int i = 0; i < 2 && buffers[i]; ++i) {
        // The letterbox bars are never written again.
        memset(buffers[i], 0, bytes);
        ESP_RETURN_ON_ERROR(esp_cache_msync(buffers[i], bytes,
                            ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED), TAG, "clear");
    }
    *out = panel;
    return ESP_OK;
}

esp_err_t lcd7b_sd_power_on(void)
{
    const gpio_config_t io = {.pin_bit_mask = 1ULL << PIN_SD_POWER, .mode = GPIO_MODE_OUTPUT};
    ESP_RETURN_ON_ERROR(gpio_config(&io), TAG, "SD supply pin");
    ESP_RETURN_ON_ERROR(gpio_set_level(PIN_SD_POWER, 0), TAG, "SD supply on");
    vTaskDelay(pdMS_TO_TICKS(20));
    return ESP_OK;
}

/* ---- GT911 */
enum { GT_PRODUCT = 0x8140, GT_STATUS = 0x814e, GT_POINTS = 0x814f, GT_POINT_BYTES = 8, GT_TIMEOUT_MS = 5 };
static i2c_master_dev_handle_t touch;

static esp_err_t gt_read(i2c_master_dev_handle_t device, uint16_t reg, uint8_t *data, size_t length)
{
    const uint8_t address[] = {reg >> 8, reg & 0xff};
    return i2c_master_transmit_receive(device, address, sizeof(address), data, length, GT_TIMEOUT_MS);
}

esp_err_t lcd7b_touch_init(void)
{
    if (touch) return ESP_OK;
    i2c_master_bus_handle_t bus;
    if (i2c_master_get_bus_handle(I2C_NUM_0, &bus) != ESP_OK) {
        const i2c_master_bus_config_t config = {
            .i2c_port = I2C_NUM_0, .sda_io_num = PIN_SDA, .scl_io_num = PIN_SCL,
            .clk_source = I2C_CLK_SRC_DEFAULT, .glitch_ignore_cnt = 7,
            .flags.enable_internal_pullup = true,
        };
        ESP_RETURN_ON_ERROR(i2c_new_master_bus(&config, &bus), TAG, "I2C bus");
    }
    // The GT911 does not answer in the first 200 ms after power-up.
    const int64_t up = esp_timer_get_time() / 1000;
    if (up < 200) vTaskDelay(pdMS_TO_TICKS(200 - up) + 1);
    static const uint8_t addresses[] = {0x5d, 0x14};
    for (size_t i = 0; i < sizeof(addresses); ++i) {
        const i2c_device_config_t config = {
            .dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = addresses[i], .scl_speed_hz = 400000,
        };
        i2c_master_dev_handle_t device;
        if (i2c_master_bus_add_device(bus, &config, &device) != ESP_OK) continue;
        uint8_t id[4] = {0};
        if (gt_read(device, GT_PRODUCT, id, sizeof(id)) == ESP_OK && !memcmp(id, "911", 3)) {
            touch = device;
            ESP_LOGI(TAG, "GT911 at 0x%02x", addresses[i]);
            return ESP_OK;
        }
        i2c_master_bus_rm_device(device);
    }
    return ESP_ERR_NOT_FOUND;
}

int lcd7b_touch_read(lcd7b_touch points[LCD7B_MAX_TOUCHES])
{
    if (!touch) return -1;
    uint8_t status;
    if (gt_read(touch, GT_STATUS, &status, 1) != ESP_OK || !(status & 0x80)) return -1;
    int count = status & 0x0f;
    if (count > LCD7B_MAX_TOUCHES) count = LCD7B_MAX_TOUCHES;
    uint8_t raw[LCD7B_MAX_TOUCHES * GT_POINT_BYTES];
    const bool ok = !count || gt_read(touch, GT_POINTS, raw, count * GT_POINT_BYTES) == ESP_OK;
    const uint8_t ack[] = {GT_STATUS >> 8, GT_STATUS & 0xff, 0};
    i2c_master_transmit(touch, ack, sizeof(ack), GT_TIMEOUT_MS);
    if (!ok) return -1;
    int valid = 0;
    for (int i = 0; i < count; ++i) {
        const uint8_t *p = raw + i * GT_POINT_BYTES;
        const uint16_t x = p[1] | (uint16_t)p[2] << 8, y = p[3] | (uint16_t)p[4] << 8;
        if (x < LCD7B_WIDTH && y < LCD7B_HEIGHT)
            points[valid++] = (lcd7b_touch){.x = x, .y = y, .id = p[0] & 0x0f};
    }
    return valid;
}
