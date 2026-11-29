/*
 * ssd1306.c - SSD1306 OLED over the ESP-IDF v5.2+ I2C master driver
 */
#include <string.h>
#include "ssd1306.h"
#include "font5x7.h"
#include "app_config.h"
#include "driver/i2c_master.h"
#include "esp_log.h"

static const char *TAG = "ssd1306";

#define PAGES (OLED_HEIGHT / 8)

static i2c_master_bus_handle_t s_bus;
static i2c_master_dev_handle_t s_dev;
static bool                    s_ok;
static uint8_t                 s_tx[1 + OLED_WIDTH * PAGES]; /* 0x40 + framebuffer */
static uint8_t * const         s_fb = &s_tx[1];

static esp_err_t cmd_list(const uint8_t *cmds, size_t n)
{
    uint8_t buf[32];
    if (n > sizeof(buf) - 1) {
        return ESP_ERR_INVALID_SIZE;
    }
    buf[0] = 0x00;                       /* control byte: command stream */
    memcpy(&buf[1], cmds, n);
    return i2c_master_transmit(s_dev, buf, n + 1, 50);
}

esp_err_t ssd1306_init(gpio_num_t sda, gpio_num_t scl, uint8_t addr)
{
    i2c_master_bus_config_t bcfg = {
        .i2c_port                     = I2C_NUM_0,
        .sda_io_num                   = sda,
        .scl_io_num                   = scl,
        .clk_source                   = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt            = 7,
        .flags.enable_internal_pullup = true,
    };
    ESP_ERROR_CHECK(i2c_new_master_bus(&bcfg, &s_bus));

    if (i2c_master_probe(s_bus, addr, 50) != ESP_OK) {
        ESP_LOGW(TAG, "OLED not found at 0x%02X - display disabled", addr);
        s_ok = false;
        return ESP_ERR_NOT_FOUND;
    }

    i2c_device_config_t dcfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address  = addr,
        .scl_speed_hz    = OLED_I2C_HZ,
    };
    ESP_ERROR_CHECK(i2c_master_bus_add_device(s_bus, &dcfg, &s_dev));

    const uint8_t init[] = {
        0xAE,                     /* display off                 */
        0xD5, 0x80,               /* clock divide                */
        0xA8, OLED_HEIGHT - 1,    /* multiplex                   */
        0xD3, 0x00,               /* display offset              */
        0x40,                     /* start line 0                */
        0x8D, 0x14,               /* charge pump on              */
        0x20, 0x00,               /* horizontal addressing       */
        0xA1,                     /* segment remap               */
        0xC8,                     /* COM scan dec                */
        0xDA, (OLED_HEIGHT == 32) ? 0x02 : 0x12, /* COM pins     */
        0x81, 0x8F,               /* contrast                    */
        0xD9, 0xF1,               /* pre-charge                  */
        0xDB, 0x40,               /* VCOMH                       */
        0xA4,                     /* resume RAM content          */
        0xA6,                     /* normal (not inverted)       */
        0xAF,                     /* display on                  */
    };
    esp_err_t err = cmd_list(init, sizeof(init));
    s_ok = (err == ESP_OK);
    s_tx[0] = 0x40;                /* control byte: data stream */
    ssd1306_clear();
    ssd1306_flush();
    ESP_LOGI(TAG, "OLED %dx%d ready", OLED_WIDTH, OLED_HEIGHT);
    return err;
}

bool ssd1306_present(void) { return s_ok; }

void ssd1306_clear(void)
{
    memset(s_fb, 0, OLED_WIDTH * PAGES);
}

void ssd1306_text(int col, int row, const char *s)
{
    if (row < 0 || row >= PAGES) {
        return;
    }
    int x = col * 6;
    while (*s && x <= OLED_WIDTH - 6) {
        uint8_t c = (uint8_t)*s++;
        if (c < FONT5X7_FIRST || c > FONT5X7_LAST) {
            c = '?';
        }
        const uint8_t *g = font5x7[c - FONT5X7_FIRST];
        uint8_t *dst = &s_fb[row * OLED_WIDTH + x];
        for (int i = 0; i < 5; i++) {
            dst[i] = g[i];
        }
        dst[5] = 0x00;
        x += 6;
    }
}

void ssd1306_hbar(int x, int row, int width, int pct)
{
    if (row < 0 || row >= PAGES) {
        return;
    }
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    int fill = (width - 2) * pct / 100;
    uint8_t *p = &s_fb[row * OLED_WIDTH];
    for (int i = 0; i < width && (x + i) < OLED_WIDTH; i++) {
        uint8_t v;
        if (i == 0 || i == width - 1) {
            v = 0x7E;                      /* side borders */
        } else if (i - 1 < fill) {
            v = 0x7E;                      /* filled       */
        } else {
            v = 0x42;                      /* top/bottom   */
        }
        p[x + i] = v;
    }
}

esp_err_t ssd1306_flush(void)
{
    if (!s_ok) {
        return ESP_ERR_INVALID_STATE;
    }
    const uint8_t win[] = { 0x21, 0, OLED_WIDTH - 1, 0x22, 0, PAGES - 1 };
    esp_err_t err = cmd_list(win, sizeof(win));
    if (err == ESP_OK) {
        err = i2c_master_transmit(s_dev, s_tx, sizeof(s_tx), 100);
    }
    return err;
}
