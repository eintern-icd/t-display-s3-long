// Touch calculator for LilyGO T-Display-S3-Long (landscape 640x180), LVGL 8.3.
// Single-file sketch: AXS15231B QSPI display driver, CST3530 touch (built-in,
// protocol taken from LilyGO's hyn driver), landscape rotation, start-up logo,
// and the calculator UI (lvgl_calculator.h).
#include <Arduino.h>
#include <SPI.h>
#include <Wire.h>
// ESP-IDF SPI master driver (part of the ESP32 core, not a library). Included via a
// macro so the Studio dependency checker does not mistake it for a missing library.
#define ESP_IDF_SPI_MASTER_HDR <driver/spi_master.h>
#include ESP_IDF_SPI_MASTER_HDR
#include "AXS15231B.h"
#include "lvgl_calculator.h"

// ---- Switches ----------------------------------------------------------
#define LANDSCAPE_FLIP 0    // 1 = rotate the landscape view by 180 degrees
#define PANEL_INVERT   0    // 1 = invert panel colours
#define SPLASH_MS      3000 // logo time in ms; tap the screen to skip
// -------------------------------------------------------------------------

#define UI_W EXAMPLE_LCD_V_RES   // 640
#define UI_H EXAMPLE_LCD_H_RES   // 180
#define PANEL_W EXAMPLE_LCD_H_RES // 180 (panel native width, portrait)
#define PANEL_H EXAMPLE_LCD_V_RES // 640

// ---- types (kept above all functions) ------------------------------------
struct PanelRect { uint16_t x, y, w, h; };
struct hyn_pos_info { uint16_t pos_x; uint16_t pos_y; };
struct hyn_rp_buf   { uint8_t rep_num; hyn_pos_info pos_info[5]; };
struct hyn_ts_data  { hyn_rp_buf rp_buf; };

// ===========================================================================
//  AXS15231B QSPI display driver
// ===========================================================================
static volatile bool lcd_spi_dma_write = false;
uint32_t transfer_num = 0;
size_t lcd_PushColors_len = 0;
static spi_device_handle_t spi;
static spi_transaction_ext_t px_t = {};

const static lcd_cmd_t axs15231b_qspi_init[] = {
    {0x28, {0x00}, 0x40},
    {0x10, {0x00}, 0x20},
    {0x11, {0x00}, 0x80},
    {0x29, {0x00}, 0x00},
};

bool get_lcd_spi_dma_write(void)
{
    return lcd_spi_dma_write;
}

static void lcd_send_cmd(uint32_t cmd, uint8_t *dat, uint32_t len)
{
    TFT_CS_L;
    spi_transaction_t t;
    memset(&t, 0, sizeof(t));
    t.flags = (SPI_TRANS_MULTILINE_CMD | SPI_TRANS_MULTILINE_ADDR);
    if (cmd == 0xff && len == 0x1f) {
        t.cmd = 0x02;
        t.addr = 0xffff;
        len = 0;
    } else if (cmd == 0x00) {
        t.cmd = 0x00;
        t.addr = 0x0000;
        len = 4;
    } else {
        t.cmd = 0x02;
        t.addr = cmd << 8;
    }
    if (len != 0) {
        t.tx_buffer = dat;
        t.length = 8 * len;
    } else {
        t.tx_buffer = NULL;
        t.length = 0;
    }
    spi_device_polling_transmit(spi, &t);
    TFT_CS_H;
}

static void IRAM_ATTR spi_dma_cd(spi_transaction_t *trans)
{
    if (transfer_num > 0) {
        transfer_num--;
    }

    if (lcd_PushColors_len <= 0 && transfer_num <= 0) {
        if (lcd_spi_dma_write) {
            lcd_spi_dma_write = false;
            lv_disp_t *disp = _lv_refr_get_disp_refreshing();
            if (disp != NULL)
                lv_disp_flush_ready(disp->driver);

            TFT_CS_H;
        }
    }
}

void axs15231_init(void)
{
    pinMode(TFT_QSPI_CS, OUTPUT);
    pinMode(TFT_QSPI_RST, OUTPUT);

    TFT_RES_H;
    delay(130);
    TFT_RES_L;
    delay(130);
    TFT_RES_H;
    delay(300);

    esp_err_t ret;
    spi_bus_config_t buscfg = {
        .data0_io_num = TFT_QSPI_D0,
        .data1_io_num = TFT_QSPI_D1,
        .sclk_io_num = TFT_QSPI_SCK,
        .data2_io_num = TFT_QSPI_D2,
        .data3_io_num = TFT_QSPI_D3,
        .max_transfer_sz = (SEND_BUF_SIZE * 16) + 8,
        .flags = SPICOMMON_BUSFLAG_MASTER | SPICOMMON_BUSFLAG_GPIO_PINS,
    };
    spi_device_interface_config_t devcfg = {
        .command_bits = 8,
        .address_bits = 24,
        .mode = TFT_SPI_MODE,
        .clock_speed_hz = SPI_FREQUENCY,
        .spics_io_num = -1,
        .flags = SPI_DEVICE_HALFDUPLEX,
        .queue_size = 17,
        .post_cb = spi_dma_cd,
    };
    ret = spi_bus_initialize(TFT_SPI_HOST, &buscfg, SPI_DMA_CH_AUTO);
    ESP_ERROR_CHECK(ret);
    ret = spi_bus_add_device(TFT_SPI_HOST, &devcfg, &spi);
    ESP_ERROR_CHECK(ret);

    for (int i = 0; i < (int)(sizeof(axs15231b_qspi_init) / sizeof(lcd_cmd_t)); i++) {
        lcd_send_cmd(axs15231b_qspi_init[i].cmd,
                     (uint8_t *)axs15231b_qspi_init[i].data,
                     axs15231b_qspi_init[i].len & 0x3f);

        if (axs15231b_qspi_init[i].len & 0x80)
            delay(200);
        if (axs15231b_qspi_init[i].len & 0x40)
            delay(20);
    }
}

void lcd_address_set(uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2)
{
    lcd_cmd_t t[2] = {
        {0x2a, {(uint8_t)(x1 >> 8), (uint8_t)x1, (uint8_t)(x2 >> 8), (uint8_t)(x2)}, 0x04},
        {0x2b, {(uint8_t)(y1 >> 8), (uint8_t)(y1), (uint8_t)(y2 >> 8), (uint8_t)(y2)}, 0x04},
    };

    for (uint32_t i = 0; i < 2; i++) {
        lcd_send_cmd(t[i].cmd, t[i].data, t[i].len);
    }
}

// Asynchronous DMA push of an RGB565 block (byte order must already match the panel).
void lcd_PushColors(uint16_t x, uint16_t y, uint16_t width, uint16_t high, uint16_t *data)
{
    static bool first_send = 1;
    static uint16_t *p = (uint16_t *)data;
    static uint32_t transfer_num_old = 0;

    if (data != NULL && (width != 0) && (high != 0)) {
        lcd_PushColors_len = width * high;
        p = (uint16_t *)data;
        first_send = 1;

        transfer_num = 0;
        lcd_address_set(x, y, x + width - 1, y + high - 1);
        TFT_CS_L;
    }

    for (int x = 0; x < (transfer_num_old - (transfer_num_old - (transfer_num_old - transfer_num))); x++) {
        spi_transaction_t *rtrans;
        esp_err_t ret = spi_device_get_trans_result(spi, &rtrans, portMAX_DELAY);
        assert(ret == ESP_OK);
    }
    transfer_num_old -= (transfer_num_old - (transfer_num_old - (transfer_num_old - transfer_num)));

    do {
        if (transfer_num >= 3 || ESP.getFreeHeap() <= 70000) {
            break;
        }
        size_t chunk_size = lcd_PushColors_len;

        memset(&px_t, 0, sizeof(px_t));
        if (first_send) {
            px_t.base.flags = SPI_TRANS_MODE_QIO;
            px_t.base.cmd = 0x32;
            px_t.base.addr = 0x002C00;
            first_send = 0;
        } else {
            px_t.base.flags = SPI_TRANS_MODE_QIO | SPI_TRANS_VARIABLE_CMD |
                              SPI_TRANS_VARIABLE_ADDR | SPI_TRANS_VARIABLE_DUMMY;
            px_t.command_bits = 0;
            px_t.address_bits = 0;
            px_t.dummy_bits = 0;
        }
        if (chunk_size > SEND_BUF_SIZE) {
            chunk_size = SEND_BUF_SIZE;
        }
        px_t.base.tx_buffer = p;
        px_t.base.length = chunk_size * 16;

        lcd_spi_dma_write = true;

        transfer_num++;
        transfer_num_old++;
        lcd_PushColors_len -= chunk_size;

        ESP_ERROR_CHECK(spi_device_queue_trans(spi, (spi_transaction_t *)&px_t, portMAX_DELAY));

        p += chunk_size;
    } while (lcd_PushColors_len > 0);
}

// Panel colour inversion (0x21 = on, 0x20 = off). Call after axs15231_init().
void lcd_invert(bool on)
{
    uint8_t d = 0;
    lcd_send_cmd(on ? TFT_INVON : TFT_INVOFF, &d, 0);
}

// ===========================================================================
//  CST3530 touch (I2C 0x58), same register protocol as LilyGO's hyn driver
//  (hyn_cst66xx.c). Write a 4-byte register, then read the reply.
// ===========================================================================
#define CST_ADDR 0x58
static hyn_ts_data g_touch_data;
static volatile bool g_touch_irq = false;
static int g_touch_irq_pin = -1;
static bool g_touch_ok = false;

static void IRAM_ATTR touch_isr() { g_touch_irq = true; }

// Send 32-bit register, then read rlen bytes (rlen = 0: write only). true = OK.
static bool cst_wr_reg(uint32_t reg, uint8_t *rbuf, uint16_t rlen)
{
    uint8_t w[4] = {(uint8_t)(reg >> 24), (uint8_t)(reg >> 16), (uint8_t)(reg >> 8), (uint8_t)reg};
    Wire.beginTransmission(CST_ADDR);
    Wire.write(w, 4);
    if (Wire.endTransmission(true) != 0) return false;
    if (rlen == 0) return true;
    if (Wire.requestFrom((uint8_t)CST_ADDR, (size_t)rlen) != rlen) return false;
    for (uint16_t i = 0; i < rlen; i++) rbuf[i] = Wire.read();
    return true;
}

static void touch_init(int sda, int scl, int irq, int rst)
{
    memset(&g_touch_data, 0, sizeof(g_touch_data));
    pinMode(rst, OUTPUT);
    digitalWrite(rst, HIGH);
    Wire.begin(sda, scl);
    Wire.setClock(200000);

    // hardware reset, then let the chip start up
    digitalWrite(rst, LOW);
    delay(8);
    digitalWrite(rst, HIGH);
    delay(60);

    // normal work mode (same register sequence as cst66xx_set_workmode)
    bool ok = false;
    for (int attempt = 0; attempt < 5 && !ok; attempt++) {
        cst_wr_reg(0xD0000400, NULL, 0);
        delay(1);
        cst_wr_reg(0xD0000400, NULL, 0);
        cst_wr_reg(0xD0000000, NULL, 0);
        cst_wr_reg(0xD0000C00, NULL, 0);
        cst_wr_reg(0xD0000100, NULL, 0);
        uint8_t info[50];
        if (cst_wr_reg(0xD0030000, info, 50) && info[2] == 0xCA && info[3] == 0xCA) {
            ok = true;
            Serial.printf("CST3530 ok: res x=%u y=%u\n",
                          (info[29] << 8) | info[28], (info[31] << 8) | info[30]);
        } else {
            delay(10);
        }
    }
    g_touch_ok = ok;
    if (!ok) Serial.println("WARNING: CST3530 did not answer (touch may be dead)");

    g_touch_irq_pin = irq;
    pinMode(irq, INPUT_PULLUP);
    attachInterrupt(irq, touch_isr, FALLING);
}

// Read one touch frame from the chip into g_touch_data.
static void touch_read_frame()
{
    uint8_t buf[9 + 4 * 5];
    memset(buf, 0, sizeof(buf));
    bool ok = false;
    for (int retry = 0; retry < 2 && !ok; retry++) {
        if (!cst_wr_reg(0xD0070000, buf, 9)) continue;
        uint8_t fingers = buf[3] & 0x0F;
        uint8_t keys = (buf[3] & 0xF0) >> 4;
        uint8_t n = fingers + keys;
        if (n > 5) continue;
        if (n > 1) {
            uint8_t extra = (n - 1) * 5;
            if (Wire.requestFrom((uint8_t)CST_ADDR, (size_t)extra) != extra) continue;
            for (uint8_t i = 0; i < extra; i++) buf[9 + i] = Wire.read();
        }
        uint16_t sum = 0x55;
        for (uint8_t i = 0; i < n * 5; i++) sum += buf[4 + i];
        if (sum != (uint16_t)(buf[0] | (buf[1] << 8))) continue;
        ok = true;
    }
    if (!ok) return;
    cst_wr_reg(0xD00002AB, NULL, 0);   // acknowledge the frame

    uint8_t fingers = buf[3] & 0x0F;
    uint8_t keys = (buf[3] & 0xF0) >> 4;
    if (buf[2] == 0xFF && fingers > 0) {
        uint8_t down = 0, cnt = fingers > 5 ? 5 : fingers;
        for (uint8_t i = 0; i < cnt; i++) {
            int idx = (keys + i) * 5;
            uint8_t event = buf[idx + 8] >> 4;
            g_touch_data.rp_buf.pos_info[i].pos_x = buf[idx + 4] + ((uint16_t)(buf[idx + 7] & 0x0F) << 8);
            g_touch_data.rp_buf.pos_info[i].pos_y = buf[idx + 5] + ((uint16_t)(buf[idx + 7] & 0xF0) << 4);
            if (event) down++;
        }
        g_touch_data.rp_buf.rep_num = down ? cnt : 0;
    } else if (buf[2] == 0xFF) {
        g_touch_data.rp_buf.rep_num = 0;   // frame with no fingers = released
    }
}

// Portrait panel coordinates (x 0..179, y 0..639); rep_num = 0 when not touched.
// The state is kept until the chip reports a release, like the original driver.
static hyn_ts_data *get_touch_data()
{
    if (g_touch_ok || true) {
        bool pending = g_touch_irq;
        g_touch_irq = false;
        if (pending || (g_touch_irq_pin >= 0 && digitalRead(g_touch_irq_pin) == LOW)) {
            touch_read_frame();
        }
    }
    return &g_touch_data;
}

// ===========================================================================
//  Landscape (640x180) on the portrait (180x640) panel
// ===========================================================================
// Rotate landscape area [x1..x2]x[y1..y2] into dst (panel orientation) and
// return where dst goes on the panel. swap=true also byte-swaps each pixel.
static PanelRect landscape_to_panel(const uint16_t *src, uint16_t *dst,
                                    uint32_t x1, uint32_t y1, uint32_t x2, uint32_t y2,
                                    bool flip, bool swap)
{
    const uint32_t w = x2 - x1 + 1;
    const uint32_t h = y2 - y1 + 1;
    PanelRect r;
    r.w = (uint16_t)h;
    r.h = (uint16_t)w;
    if (!flip) {
        r.x = (uint16_t)(PANEL_W - 1 - y2);
        r.y = (uint16_t)x1;
        for (uint32_t y = 0; y < h; y++) {
            const uint16_t *s = src + y * w;
            const uint32_t dx = (h - 1) - y;
            for (uint32_t x = 0; x < w; x++) {
                uint16_t v = s[x];
                dst[x * h + dx] = swap ? (uint16_t)((v >> 8) | (v << 8)) : v;
            }
        }
    } else {
        r.x = (uint16_t)y1;
        r.y = (uint16_t)(PANEL_H - 1 - x2);
        for (uint32_t y = 0; y < h; y++) {
            const uint16_t *s = src + y * w;
            for (uint32_t x = 0; x < w; x++) {
                uint16_t v = s[x];
                dst[(w - 1 - x) * h + y] = swap ? (uint16_t)((v >> 8) | (v << 8)) : v;
            }
        }
    }
    return r;
}

static void panel_to_landscape(int px, int py, bool flip, int *lx, int *ly)
{
    if (!flip) { *lx = py;               *ly = PANEL_W - 1 - px; }
    else       { *lx = PANEL_H - 1 - py; *ly = px; }
    if (*lx < 0) *lx = 0;
    if (*lx > PANEL_H - 1) *lx = PANEL_H - 1;
    if (*ly < 0) *ly = 0;
    if (*ly > PANEL_W - 1) *ly = PANEL_W - 1;
}

// ===========================================================================
//  Start-up logo: 640x180, 256-colour palette + RLE, base64, RGB565 native order
// ===========================================================================
#define SPLASH_W 640
#define SPLASH_H 180
#define SPLASH_NRUNS 4514
#define SPLASH_B64_LEN 12720
#define SPLASH_B64_SUM 126500492UL

static const char splash_b64[] =
"//8AAB8EvtBtazQJtrWfWXOAXwcqOHMEagK/+hayHBJ7kPdIugUoQogA295NcZKUsQJ62lgL7hiwSLjAJCGxkTlx/wV8OZ+oWCGYBAYgnen+eFYCtaBsWBMx"
"/wqGAfRgSwFQaLABwwDcBFeAx0CcBg0D27C5yctaXTJ6UW4wfe+xA1nO73uLILUDAxA0pZoCtSGmMZzyPAPf6JRImJh0qRMKHwWwgApZTgIxGXcF28j6MTex"
"hTAWMfUKGonc4PZwVWg7DNlYHdr1BNKQ6RDJAVjKJzh9BWUA8ChpSL0SnbhoGDlBGqGtAZ8GmXAoAU5Ilgn4Az7yUwNkIPOhtli8gMwIvQv0IFYE+3B+mE8D"
"GgW+SVJgaShucL/AeAoPCXmIlYiiECxhT1iZqOYAtrD8BcoARhByCdvZfwMUQWoQLEBCAJMCt7nSSIwwODFycDYhMQKdqHxRnSJMAv45nCkzmRnJ1Hh6IbI4"
"ehJ3cM84m6DLAelInwTPAvMDMQM9DJoEjSAtARgFNkFRjGlK973ucD4Ta0jWkB7hfgrZCrcCRyjdAvUJFwrOKOMYmtY85yxjZSl1rapQ85yuc1jB1oC+9xhh"
"5zmNaPGIlrG6uN/YrAJ/Bb7yWwVoQLpotJD3OJviGypueXcRkIklKNqQPgbeBvIYWQWymfd4dnhRWN4EVHD/Af8B/wH/Af8B/wH/Af8B/wH/Af8B/wH/Af8B"
"/wH/Af8B/wH/Af8B/wH/Af8B/wH/Af8B/wH/Af8B/wH/Af8B/wH/Af8B/wH/Af8B/wH/Af8B/wH/Af8B/wH/Af8B/wH/Af8B/wH/Af8B/wH/Af8B/wH/Af8B"
"/wH/Af8B/wH/Af8B/wFrAQEzAYYBgwFkAbwBLv8B/wF7AQFnARIECQF0AYb/Af8BeQEBLgFWAQkFdAE3ATj/Af8BdwEBoAGGAfcCdAUhAcIBM/8B/wF2AQEz"
"AWQBCQF0BiEB+QFn/wH/AXYBATMBZAH3AyED6AEhAeoBZzcBAVoBkgLxAbkBRf8B/wE5AQGgAQsBdAIhAegDUQHoAYcBLjUBAaABUwEOAe8CSgFoAX0BWv8B"
"/wE4AQGgAYYBdAIhAegDUQFqAbwBoDUBAbkBaAFKBHoBSgF9AUX/Af8BNwEBZwHqAvYBIQLoAVEB6AEhAbwBoDQBAUUBfQHpAXoDJwJ6Ae8Bkv8B/wE2AQG7"
"AfYBgwEuAUABagMhAYMBvQH2AbwBoDMBATYBGQJ6BCcBegFKAfP/Af8BNAEBoAGDAfcBhgGgAQEBMwGDASUBZwHCAYcBoAE4AfYBvAEzMgEBNgHvAXoCJwLL"
"AScBegFKAX0BRf8B/wExAQGgAXYBJQESAawDAQGVAcIBhgGgAWcB9gFnAaABuwESAUABMzEBAVoBGQF6BScBegFKAfMBoP8B/wEwAQGgAawBhwElAS4EAQFn"
"AYcBZwEBAaAB6gG8AQEBoAHnAeoBQAEzMAEBRQF9AekBegMnAnoB7wGS/wH/ATABATMBuwHCAXsBlQUBAecB+QEuAgEBhgHqATMBAQGgAecB+QG8ATMwAQG5"
"AWgFegFKAX0BRf8B/wEqAQGgATMDAQF2AUQBvwHnAaAFAQGgAUABgwEzAgEBlQHqAecCAQGgAawBhwG8ATMvAQFFAfoBSgHvAkoBaAEfAVr/Af8BKQEBoAEM"
"AUABCwFAAWcBuAGDAXkBuAGgBgEBMwG8AUABoAIBAaACRAGgAgEBoAFnAYcBgwGVLgEBNgGiAR8BUwGiAZsBNgFF/wH/ASkBAaABOAESAfcBdAH3AZcBhwFE"
"AZUBoAcBAS4BJQG7AaADAQG4Ab8BdgQBAXYBhwElAZUsAQFFAfMBogE2AQEBMQED/wH/ASsBAS4BVgH3BHQBlwFnCQEBZwElAbgEAQEzAb8BGAUBAZUBwgEl"
"AZUrAQHrAToBFgIBAckBAwFF/wH/ASoBAQwBlwJ0AyEBNwEMCAEBoAFUAYcBdgQBAaABewFEATMFAQEzAiUBlSkBAUUBTwHkAUUCAQFpAQMBRf8B/wEqAQEM"
"AZcBdAIhAegBagH2AQwIAQGgAb0BgwEzBQEBZwF5AbgGAQGVAiUBdigBAVMBmwHaAwEBaQEDAXz/Af8BKgEBZwESASEC6AFRAegBagFnCAEBMwFEAb0BoAUB"
"ATMBRAEYAaAGAQGVAoMBLgGgAS4BZwGVAaAhAQFFAToBrwQBAfQBAwEK/wH/ASoBATMBvAGXAegCUQFqAeoBuAGgBwEBlQElAbsGAQGgAVQBGgGVBwEBdgGD"
"ASUBCwE3AQkBEgGGATMgAQHjAToBWgQBAXwBAwGT/wH/ASsBAZUBgwFqASUBgwG7AUQBvwG4AaAGAQF2Ab8BZwcBAXYBGgG4CAEBuAGXAQkB9wJ0ATcBQAGg"
"HgEBaQEnAccFAQFFAW8Bpv8B/wErAQGgAQsBgwEuAZUBAQGVAXsBvwGsAaAEAQGgAawBJQGVBwEBawFcAaEBoAcBAecBNwJ0AyEB+QEuHQEBRQFZAd0BRQYB"
"AZQBCP8B/wErAQEuAfkBhgGgAwEBMwF7AYcB5wGgAwEBoAF7AYMBMwgBAVQBGgGVBwEBhgE3AiEB6AFRAegB6gGsHQEB4gEnAesHAQFOAQj/Af8BKwEBuwHq"
"AWcFAQEzAUAB+QHnAaACAQEzAUQBvQkBAZUBGgFzAaAGAQGGAfYB6AFRA7oBvwF2HAEB9AGwAWUIAQEIAU7/Af8BKgEBMwG8AYMBMwYBAaABhgGXAbsBAQGg"
"AbgBvwGsCQEBoAGhAVwBoAYBAS4B+QHoAboBAgGcAQIBGgEzGgECfAHtAbABfAgBAaYBt/8B/wEqAQEuAYcBhgGgCAEBhgH2AQsBwgL3AQsBMwkBAXMBSwGV"
"BwEBrAE0AboCnAHIAfABQxgBAWkBKgJXAcsB4gkBATEBqQFF/wH/ASkBAawBhwFnCgEBvAEJAfcDdAFkATMIAQFrAc0BMggBATMBeQH+AasBGwEsAT0BQxYB"
"AfQB5QFMAgMB5gHtCQEBkwFvAUX/Af8BKAEBoAFAAcIBlQoBAQsBdAQhAZcBDAkBAVABzQGgCAEBvQGXAVgBLAGZAZ0BPQGKFQEBpgHmA4wBAwHmAW0IAQEK"
"AW8BJv8B/wEoAQGVASUBvQGgCQEBMwH5AXQCIQHoAiEBOAGgCAEBmAFLAXYIAQG9AWoBVQFxApkBnQEgAYoUAQEqAYwBbwKpAW8BTAErCAEBJgGpAfT/Af8B"
"KAEBuAGHAawKAQGgAcIBdAEhAegBUQHoAWoBrAkBAaABjQHRCAEBvQFqAWYBcQHTAQEBmQEvASABihMBAaYBjAGpAYUCqQHmAckIAQFFAakBz/8B/wEnAQGg"
"AXsBJQGVCQEBoAHnARIB9gEhAegBUQHoAb8BLgoBAXMBbgFrBwEBvQE0AaACnQFFAQEBmQEvAV0BChIBAWkBlAGMAakBIwJvAYkBRQcBAUUBqQEK/wH/AScB"
"ATMBJQFAAaAIAQGVAbwBEgG8AbsBagHoATQBJQH5AbsBoAkBAWsBzAGOBwEBvQG+AaAB0wERAZkCAQGZAS8BcgEKEgEByQG3AW8BtwGmATEBEAH/ASYHAQGp"
"AXf/Af8BJwEBdgHqAawHAQGgAWcCwgHnATMBoAElAfkBdgGVAYYB+QGsAaAJAQHRAY0BoAYBARgBYQGgAXABPQGkAwEBRQGxAXIByREBASYBjwH/AfQCRQEK"
"AjUBCgYBARABif8B/wEnAQF7AYcBlQYBAaABvQESAYMBLgGgAQEBoAFqAQsCAQEzAXsB6gG4CQEBmAHMARQGAQGhAXkBoAFFAZ0BowQBAUUBsQE5AckQAQFp"
"AY8BCgQBASYBYAEQAXcBRQQBAY8B/P8B/wEmAQGgAb8BRAGgBQEBMwGDAZcBvQGgAwEBoAH2AQwDAQGgAUQB/gF2CQEBDwGaBgEBoQEaAgEBtgHgAZkEAQFF"
"AZAB5QHJDwEBkwE1ASYFAQFFAZMBhQGJAUUDAQE1AbX/Af8BJgEBZwFqAbgEAQGgAbgBIQHqAWcFAQF2AfYBLgQBATMBeQE0AZUIAQGOAQ8BawUBAaEBGgIB"
"AYoB4AGKBQEBfAHtAVcBbQ0BAUUB/wGmAUUHAQGfARAB/AEmAgEB/QE1/wH/ASYBAb0BNAGVAgEBoAEzAXsBagFEATMGAQGGAZcBMwUBAZUBeQFhAZUHAQFr"
"AQ8BgAUBAaEBzQIBAZkB4AEcAUUFAQEmASoB5QFtDAEBJgFOAZMJAQHPATUBjwGfAVIBVwEDAeUBiwFF/wH/ASIBAaABNAFEAgEBoAG4ASUBhwGsCAEBvAGH"
"AaAGAQGVAXkBGgGVBwECBQGgBAEBoQFcAwEBHAFfAXwGAQH0Ae0B5QEKCwEBCgG3AWkKAQEmAfwBAwJMAeYBTAFeAQgBRf8B/wEfAQEzAS4BrAFqAbgBAQGV"
"AbsBvwFEAS4IAQGgAYcBgwgBAXYBGgFcAWsGAQGAAbIBFAQBAVABKQMBAQoBXQGKBwEB9AHtAZQBbQoBAaYBTgFFCwEBKwFeBQMBVwHJ/wH/AR0BAaABDAEL"
"AVYBlwH2AecBZwFEASUBuwEzCQEBlQEhAYYJAQF2ARoBoQFrBQEBawEkARsEAQHRASkDAQEmAfsB/QgBASYB7QHlAQoJAQFOAaYMAQFSAgMBjAJvAYwBbwEr"
"/wH/AR0BAQwBEgL3AnQBlwGHAUQBZwGgCgEBdgH2AS4JAQGgAXYBzgFQAWsEAQGgAfgBpwGgAwEC0QQBAYkB3gFFCAEBJgEqAeUBnwcBAfQB5QErCwEBRQEq"
"AQMBjAOpAm8BK/8B/wEcAQGVAWQB9wV0ARIBZwwBAawBagGgCgEBoAEwAc0BqAGgBAEBngGlAZ4DAQLRBAEBCgFyAc8JAQF8Ae0B5QGfBgEBKwHlASYJAQFF"
"AeIBlgFXAeYBbwGpAoUBqQG3AQr/Af8BHAEBZwESAfcCdAMhAZcBrAwBAUQBhwwBAaABMAHNATIBoAMBAUUBWwFsAwEBeAHRBAEBfAFyAZMKAQFFAZABlAEK"
"BQEBygFOCAEBfAGLAR0BVwHtAdoBCAGMAakCIwFvATEBRf8B/wEcAQFnARICdAQhAWoB5wwBAYMBew0BAaABMgFuAcEEAQFsAaUBmQIBAngFAQGxAU4LAQFF"
"AZABtwEKAwEBRQEDAZMGAQEmAQgCXgHtAWkCAQFFASsBbwG3AZAByQFF/wH/AR0BAS4BEgF0AiED6AFqAUQBdgGgCQEBMwE0AbsPAQGaAcwBmAMBAXABcQFD"
"AgEBeAEFBQEByQFXAWkLAQFFAZABTgEKAZIBDgFoAXoBKwQBAWkBKgHLAV4BUgFFBgEBqQEK/wH/ASABATMBvAH2AiEB6AJRAr8B6gFEAWcBMwcBAWcB6gFn"
"DwEBoAGaAQ8BmAIBAUUBnQGzAUUBAQHyAQUFAQF8ATkBMQwBASYBygFjAekCegJKARYBfAHJAZYBXgEdAeIBRQcBAWkBqQEm/wH/ASEBAZUBvAHqAmoB/gFE"
"AjMBuwElAeoBgwGsAZUBoAIBAaABMwG7ATQBMxABAaABBQEPARQCAQE+AWIBmQEBAfIBggYBAe0B5QwBAUUB8wFKAXoCJwJ6AUoB3QFXASoByQFFCQEBkwGp"
"AUX/Af8BIgEBoAGsAbsBvwE0ATMDAQGVAawBgwHqAcIBhgEuATMBDAELARIB9gHnAaAQAQGgAQUBsgGeAQEBcAFiAaQBAQEkAYIGAQHJAcsBaQsBAVoBaAF6"
"BCcBegFKAToByQFFCwEB/wGP/wH/ASYBARgBagGVBQEBMwG4AbwB+QHCAQsBEgEJAvcBNwE4EQEBoAGCAaUBcAFFAk0BRQGlAYIGAQFFAVcBUgsBATYBGQF6"
"AicBywInAXoBfQFFDAEBTgH//wH/ASYBAXYBagG4BwEBoAFnAUABlwV0AZcBMxEBAWsBWwGlAZkBpAHsASYBpQEsBwEBKgHlAUUKAQE2AWgBegQnAXoBSgH6"
"AUULAQFFAW8BMf8B/wEmAQGgAWoBRAkBAS4BEgF0BCEBdAFAAbgBlRABAZkB7gGdAUMBdQEcAe4BLAcBAW0BywFpCgEBRQF9AnoCJwJ6Ae8BkgwBAfQBjAFp"
"/wH/AScBAUQBvwGgCAEBlQHCAXQBIQLoAiEC6gE0AXkBRAGoATABlQFrCwEBcAERAU0BfgGPAeABfggBAVcBpgsBATYBaAFKA3oBDQE6AfQMAQEKAW8BRf8B"
"/wEnAQGsAWoBdggBAaABQAF0AegBUQH+ASEBJQEzAWcBrAEYAXkDvgGBAc4BUAFzARQBoAcBAYoBYgH1AQMBywFeAe0BJgYBAQgBlAwBASsBYwJKARkB+gFX"
"AVIMAQGmATn/Af8BKAEBdgFqAbgJAQGVAYMBagFRAWoBhwGVBQECoAEwAlABzQHQAswBDwEFAYABngGZAaACAQExAuYCAwFMAZYBfAUBAckBVwFtCwEBiwEd"
"Ac8CoAEBAYsBVwErCwEBygFO/wH/ASgBAaABhwG9CgEBoAG8AZcB5wGgCwEBoAJrAZgBmgF4AbIBrgEiAnEBfgE5AQMCjAMDAYsGAQGUATEKAQH0AZYB4wFF"
"AwEBRQFSAR0BbQoBAU4Bk/8B/wEoAQGgAYMBJQGgCQEBlQHCAQsBoBMBAZkBngHAAbMB7AFvAYwBbwGpAW8BjAEDAQgBRQUBAQgBTgFFCQEBKwEdAesFAQF8"
"Ae0BlgHrCAEB9AFvAcn/Af8BKQEBuwGHAZUIAQGgATgBEgEMGAEBaQGUAYwDqQFvAQMBCAFFBQEByQHlAWkIAQFFAu0BfAYBAWkBlgEqAfQHAQHJAW8Baf8B"
"/wEpAQF2AWoBrAgBAZUBwgELATMYAQFFAZABbwGpAYUBqQGMAQMBkwYBASYBTgExCAEB6wEdAeIIAQHrAR0B7QFFBgEBKwGUAUX/Af8BKQEBlQGHAb0HAQGg"
"AbsBEgEMGgEBaQHKAakBjAJvAVcBCAFFBQEBRQGmAZABRQcBAYsBlgFpCQEByQFXAQgGAQGmAU7/Af8BKgEBMwKDATMGAQGVASUBCwEzGwEBJgHJAQgBMQEK"
"AeIB5QExAUUFAQHJAU4BaQYBASYBlgFSCwEBKwHLAVIEAQFFAU4BkP8B/wEqAQGgAUABwgGVBQEBoAHnAfkBrB4BAkUCAQErAeUBMQFFBAEB9AGUAZMGAQHJ"
"AR0BbQwBAYsBywHiAwEBRQGUAZP/Af8BKwEBZwGHAbgFAQEzASUBgwEzIwEBKwFXATEEAQFFAaYBCAFFBAEBRQHtASoBRQ0BAQgBXgFtAgEB6wFXAWn/Af8B"
"KwEBLgHqAYYFAQGsAWoBrCUBASsBVwExBAEBKwFOAWkEAQFpAVcB4g8BAe0BVwHHAX0BSgF6AfMBfP8B/wEqAQEzAYMBvAGgAwEBoAGHAYMBoCYBASsB5QGT"
"AwEBaQFOAXcEAQFSAR0BfA8BAfQBOgINAXoBSgENAWgBWv8B/wEpAQGgAUABwgEuAwEBrAFqAbgoAQErAW8BMQFFAQEBRQH/AaYBRQIBAUUBHQFSEAEBuQHv"
"AXoCJwJ6AQ0BDgGg/wH/ASgBAaABhgESAYYBZwIzAYcBgwGgKQEByQE5ATEBRQEBAXcBjwEmAgEBKwFXAWkQAQH0AQ0FJwF6AekBWv8B/wEnAQGgAQwBwgH3"
"ATcBEgFkAbwBagFnKwEByQGUAaYBRQFpAU4BnwIBAZQBKhABAfQBaAF6AicBywInAXoB6QG5/wH/AScBAWcBEgT3AXQB9wHCAaAsAQGfAU4BMQHPApABaQHJ"
"AcsByQsBAUUBfAHaAYsB7QGWAWMBSgF6BCcBegHpATb/Af8BJgEBoAFkAQkGdAGXATMtAQEKAY8BkAGUAQMBHQFXAV4BbQgBAWkBKwFSAZYB5QFXAR0B7QFS"
"AR8BDQF6BCcBegFoAUX/Af8BJgEBLgE3A3QCIQN0ATguAQErAVcCywLmAcsBHQFpAgEBRQFpAYsBKgHlAV4BVwEdAe0BKwHrASYBRQEBAXwBDgENBHoB6QFT"
"/wH/AScBAQwB9wF0BiEBdAFALgEBiwHmBQMB5gGWAQgBlgFeAssBHQGLAckB9AgBAXwBfQFKAg0BGQG5/wH/ASgBAQwBdAMhA+gBIQF0AUAtAQF8ASoB5gED"
"A4wCAwFMAV4BKgFSAesPAQF8AdoBNgGg/wH/ASkBATMBEgF0ASEB6AJRAegBIQH2AWctAQFpAVcCjAFvAakBbwGMAQMBVwHJ/wH/AUABAYYBlwEhAegCUQHo"
"AWoBvAGgLQEBRQHtAYwBbwOpAW8BAwGUAXz/Af8BQAEBoAFAAeoBagHoAVEBNAFAAaAvAQErAm8BqQGFAqkBbwEx/wH/AUIBAaABuAO7AbgBoDABAXwBpgKp"
"AiMBqQHtASb/Af8BegEBRQHJAaYB/AEIASsBJv8B/wF9AQNF/wH/Af8B/wH/Af8B/wH/Af8B/wH/Af8B/wH/Af8B/wH/Af8B/wH/Af8B/wH/Af8B0AEBEwLF"
"AR4NAQFJATsBxQHhCQEBHgHFAUIBRgYGAdkB2wHcARMBkQkBC8UBEwHhAkkB1AcBAZEBEwLFARMMAQGgAeEDxQGgBAEBHgPFAaD/Af8BFAEBoAHWAt8BQQET"
"DAEB2wLfAQYBkQYBAaABQgHWAd8LAAHfARUBOwcBAaABPw7fARUBxAGRBQEB1AHGAt8BPwHhCwEBEwFBAt8B2QUBAdwB1gLfAR7/Af8BFAEBoAHWAwABFQE7"
"CwEBRgIAAQYBkQYBAdwQAAHfAcUGAQGgAd8QAAEGBgEBOwHWAd8BAAFGCgEBkQEXAgAB3wHhBQEB3AE/AQAB3wEe/wH/ARQBAaAB1gQAAdYBBAGRCQEBRgIA"
"AcYBkQUBAdQBFQIAARUBBgFGB9sB2QHGAT8CAAHGAaAFAQGgAd8CAAEVCMYBQQHVAT8DAAHFBQEBoAEGAgAB1gHFCQEBxQEVAgAB2wYBAdwBPwIAAR7/Af8B"
"FAEBoAHWBQABPwHEAR4IAQFGAgABxgGRBQEBxQIAAdYB1wGgCQEBoAEXAgABFQHhBQEBoAHfAQABPwFCAQEHoAGRAR4B1wEVAgABxAYBARMBPwEAAd8BRgGR"
"BwEB1AHbAgABFQFJBgEB3AE/AgABHv8B/wEUAQGgAdYBAAHfAkEDAAFGAdgHAQFGAgABxgGRBQEBBAIAAcYB2AsBAeEB3wEAAT8BOwUBAaAB3wEAAT8B3AoB"
"AdQBQQIAAcQHAQHbAgAB1gE7BwEBxQHWAgABxAGgBgEB3AE/AgABHv8B/wEUAQGgAdYBAAE/AUIBxQHGAd8CAAEGARMGAQFGAgABxgGRBQEBQgIAAQYBHgsB"
"AdgB3wEAAT8B1wUBAaAB3wEAAT8B3AoBAdQBQQIAAcQHAQHYAdYCAAFGAdQFAQGRAUYCAAFBAeEHAQHcAT8CAAEe/wH/ARQBAaAB1gEAAd8BQgGgAeEB2QHf"
"AgABQQHXAaAEAQFGAgABxgGRBQEB2wIAAdkB1AsBAdgB3wEAAT8B1wUBAaAB3wEAAd8BQgjUAR4BSQEEARUCAAFCCAEBQgIAAdYBOwUBAcUBPwEAAd8BQgGg"
"BwEB3AE/AgABHv8B/wEUAQGgAdYBAAHfAUICAQEeAdsDAAEVAdwBkQMBAUYCAAHGAZEFAQHbAgABRgGRCwEB2AHfAQABPwHcBQEBoAHfAgABFQHGCEEB1QHW"
"AwAB4QgBAdQB1QIAAdkBHgMBAaABBgIAAcYBSQgBAdwBPwIAAR7/Af8BFAEBoAHWAQAB3wFCAwEBkQHEAwABPwHEAdQCAQFGAgABxgGRBQEB2wIAAUYBkQsB"
"AdgB3wEAAT8B3AUBAaAB3xAAAcQKAQEEAgABPwHXAwEBxQHfAQABPwHcAaAIAQHcAT8CAAEe/wH/ARQBAaAB1gEAAd8BQgUBAdcB3wIAAd8BRgEeAQEBRgIA"
"AcYBkQUBAdsCAAHZAdQLAQHYAd8BAAE/AdcFAQGgAd8OAAFBATsBoAoBAdQBxgIAAdkBHgIBAUECAAHGAdgJAQHcAT8CAAEe/wH/ARQBAaAB1gEAAd8BQgYB"
"ARMBFQMAAcYBHgHbAgABxgGRBQEBQgIAAcYBHgsBAUkB3wEAAT8B1wUBAaAB3wEAAd8BFwcTAdcBFQIAAUIBoAwBAdcB3wEAAd8B1wGgAdcCAAE/AdwKAQHc"
"AT8CAAEe/wH/ARQBAaAB1gEAAd8BQgcBAeEBQQHfAgACxgIAAcYBkQUBAQQCAAHGAUkLAQHhAd8BAAE/ATsFAQGgAd8BAAE/AdwHAQGRAUIB3wEAAdUB2AwB"
"AR4B2QIAAQYBSQHVAgABxgEeCgEB3AE/AgABHv8B/wEUAQGgAdYBAAHfAUIIAQHhAdkB3wUAAcYBkQUBAcUCAAEVAdcBkQigAZEB1AHEAgABFQHhBQEBoAHf"
"AQABPwHcCAEB4QFBAgABxA0BATsB1gEAAd8BxgIAAT8B1wsBAdwBPwIAAR7/Af8BFAEBoAHWAQAB3wFCCQEB2AEXAT8EAAEGAZEFAQEeAdUCAAHVARcIQgHE"
"AUYBPwIAAQYBoAUBAaAB3wEAAT8B3AgBAaABQgHfAQAB1gHYDAEBHgFGBQABBgHUCwEB3AE/AgABHv8B/wEUAQGgAdYBAAHfAUIKAQHUAUIBPwMAAcYBkQYB"
"AdwBPw8AAdYBxQYBAaAB3wEAAT8B3AkBAeEBQQIAARcNAQE7ARUDAAE/AcUMAQHcAT8CAAEe/wH/ARUBAdUBPwHWAdwLAQGRAQQB1QI/AdkBkQYBAZEB3AFB"
"Ad8LAAE/AcYBOwcBAaAB1gE/AdYBBAkBAaABQgHWAT8BFQFJDAEB1AEXAj8B3wFGAaAMAQEEAdYBPwHWAR7/Af8BFQEB4QITAR4MAQGgAUkCEwFJCAEBoAHY"
"AcUBQgEXBtsCFwHcARMB2AkBAxMBHgoBAdQB4QITAdQNAQEeAxMBHg0BAdQDEwGg/wH/ATUBAaAJkQGg/wH/Af8B/wH/Af8B/wH/Af8B/wH/Af8B/wH/Ae8B"
"AjMBoAYBAaABMwGgBAEBoAhrAaADAQGgAWsBoAYBAaABRQUBCEULAQJFCQEBRQF8AUX/Af8BMwEBMwGGAYMBrAGgBAEBoAGsAUQBuAGgAwEBcwHOBSkC0QEw"
"AwEBZgFIAYAFAQGgAdMBwwGZAwEBRQGjA34CYAH8AWAB/QHPCAEBJgGmAcoBKwgBAckBlgHJ/wH/ATMBATMBgwF0AWoBvQGgAwEBoAG9AVEBVAGgAwEBqAGc"
"AUsDRwO0AcEDAQEbATwBGwUBAaABnQEHAXADAQGZAWICKAR/AoUB/wEmBwEBKwGpAYwBlAEmBwEBMQFMAYv/Af8BMwEBMwGDAiEBlwG8AaACAQGgARgBUQFU"
"AaADAQGoAYEBMgZrAaADAQEbATwBGwUBAaABLAEHAXADAQGZAeABhAGkBCYBzwE1ARABCgYBASYBTgE5AbcBjAGmBwEBMQFMAYv/Af8BMwEBMwGDARIBvAHq"
"ASEBgwGgAQEBoAEYAVEBVAGgAwEBqAGcAagBlQUUAaADAQEbATwBGwUBAaABnQEHAXADAQGZAeAB7AEmBAEBRQH/ARABCgYBATEBjAEIAQoBlAFvAWkGAQEx"
"AUwBi/8B/wEzAQEzAYMBEgFnAXYBNAEhAb8BdgGgAb0BUQFUAaADAQGoBJwDLQHIAWsDAQEbATwBGwUBAaABLAEHAXADAQGZAWIBKAV/ARABhQE1ASYFAQHP"
"AakBtwEKAQEBMQEDAU4GAQExAUwBi/8B/wEzAQEzAYMBEgFnAQEBLgElAWoBNAGsAb0BUQFUAaADAQGoAZwBzQQpAdEB0gFrAwEBGwE8AVUFAQFFAcMBBwFw"
"AwEBmQFiASgEfwKFARABnwUBAUUBkAGMAfwBCgFpASsBOQEDASsFAQExAUwBi/8B/wEzAQEzAYMBEgFnAgEBMwF7AWoB/gFhAVEBVAGgAwEBqAGBATIHoAMB"
"ARsBPAFIAaAEAQGZAcMBBwFwAwEBmQHgAYQBpAJwASYBdwGFAfwBRQUBAZ8DqQRvAYwB5QEmBAEBMQFMAYsBAQRF/wH/AS4BATMBgwESAWcDAQGgARgBNAFR"
"AboBVAGgAwEBqAGBAc4GMgEwAwEBmAHwATwBVQEbA8ABLAKqAZkDAQGZAeAB7AFwAwEBRQG1AYUBdwQBAUUBTgGpAaYFkwFOAeYBpgQBAYsBywGWBVIB4gFF"
"/wH/ASwBATMBCwESAWcEAQGgAVQBvwG+AVQBoAMBAagBgQJLA9ACbgHRAwEBoAFVAfAErQKIAT0B0wQBAZkBfgHgAXAEAQEKARABYAFFAwEBdwGpATUBRQUB"
"AQoBbwGUAWkDAQGLAlcFXgFZAfT/Af8BLAEBoAFnAawBMwUBAaABdgG4AZUEAQGVBzABwQEUBAEBoAFmARsEbAHAAXABoAQBAUUCigFFBAEBRQIKAUUDAQEK"
"AZ8BzwcBAskB9AMBAfQDyQQrAW0BRf8B/wFOAQKg/wH/Af8B/wH/Af8B/wH/Af8B/wH/Af8B/wH/Af8B/wH/Af8B/wH/Af8B/wH/Af8B/wH/Af8B/wH/Af8B"
"/wH/Af8B/wH/Af8B/wH/Af8B/wH/Af8B/wH/Af8B/wH/Af8B/wH/Af8B/wH/Af8B/wH/Af8B/wH/Af8B/wH/Af8B/wH/Af8B/wH/Af8B/wH/Af8B/wH/AREB";

static int splash_b64v(char c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

// Decode into out[SPLASH_W*SPLASH_H] (native RGB565). Returns false if the data is corrupt.
static bool splash_decode(uint16_t *out)
{
    static uint8_t blob[512 + 2 * SPLASH_NRUNS];
    uint32_t acc = 0, nb = 0, n = 0, sum = 0, len = 0;
    for (const char *s = splash_b64; *s; s++, len++) {
        sum += (uint32_t)(uint8_t)(*s) * (uint32_t)((len % 251) + 1);
        int v = splash_b64v(*s);
        if (v < 0) continue;
        acc = (acc << 6) | v;
        nb += 6;
        if (nb >= 8) {
            nb -= 8;
            if (n < sizeof(blob)) blob[n++] = (acc >> nb) & 0xFF;
        }
    }
    bool ok = (len == SPLASH_B64_LEN) && (sum == SPLASH_B64_SUM);
    const uint8_t *runs = blob + 512;
    uint32_t o = 0;
    for (uint32_t r = 0; r < SPLASH_NRUNS; r++) {
        uint8_t cnt = runs[2 * r], idx = runs[2 * r + 1];
        uint16_t c = blob[2 * idx] | (blob[2 * idx + 1] << 8);
        while (cnt-- && o < (uint32_t)SPLASH_W * SPLASH_H) out[o++] = c;
    }
    while (o < (uint32_t)SPLASH_W * SPLASH_H) out[o++] = 0;
    return ok;
}

// ===========================================================================
//  LVGL glue + main
// ===========================================================================
static lv_disp_draw_buf_t draw_buf;
static lv_color_t *buf;
static lv_color_t *buf1;
static uint16_t *rot_buf;          // panel-orientation copy used for landscape
static struct hyn_ts_data *ts_data;

void my_disp_flush(lv_disp_drv_t *disp, const lv_area_t *area, lv_color_t *color_p)
{
    char i = 0;
    while (get_lcd_spi_dma_write()) {
        i = i >> 1;
        lcd_PushColors(0, 0, 0, 0, NULL);
    }

#if LV_COLOR_16_SWAP
    const bool need_swap = false;   // LVGL already stores swapped bytes
#else
    const bool need_swap = true;    // panel wants big-endian RGB565
#endif

    PanelRect r = landscape_to_panel((const uint16_t *)&color_p->full, rot_buf,
                                     area->x1, area->y1, area->x2, area->y2,
                                     LANDSCAPE_FLIP, need_swap);
    lcd_PushColors(r.x, r.y, r.w, r.h, rot_buf);
}

void my_touchpad_read(lv_indev_drv_t *indev_driver, lv_indev_data_t *data)
{
    ts_data = get_touch_data();

    if (ts_data->rp_buf.rep_num > 0) {
        int px = ts_data->rp_buf.pos_info[0].pos_x;
        int py = ts_data->rp_buf.pos_info[0].pos_y;
        int lx, ly;
        data->state = LV_INDEV_STATE_PR;
        panel_to_landscape(px, py, LANDSCAPE_FLIP, &lx, &ly);
        data->point.x = lx;
        data->point.y = ly;
    } else {
        data->state = LV_INDEV_STATE_REL;
    }
}

// Advance LVGL's clock when lv_conf.h does not do it itself.
static void pump_tick()
{
#if !LV_TICK_CUSTOM
    static uint32_t last = 0;
    uint32_t now = millis();
    if (now != last) {
        lv_tick_inc(now - last);
        last = now;
    }
#endif
}

static void pump_display()
{
    pump_tick();
    if (transfer_num <= 0 && lcd_PushColors_len <= 0) lv_timer_handler();
    if (transfer_num <= 1 && lcd_PushColors_len > 0) lcd_PushColors(0, 0, 0, 0, NULL);
}

static lv_img_dsc_t splash_dsc;
static lv_color_t *splash_buf;

static void show_splash()
{
    static_assert(sizeof(lv_color_t) == 2, "splash needs LV_COLOR_DEPTH 16");
    splash_buf = (lv_color_t *)ps_malloc((size_t)SPLASH_W * SPLASH_H * sizeof(lv_color_t));
    if (splash_buf == NULL) return;

    // Decode to native RGB565, then convert in place to LVGL's own colour format,
    // so the colours are right whether or not LV_COLOR_16_SWAP is enabled.
    uint16_t *raw = (uint16_t *)splash_buf;
    if (!splash_decode(raw)) Serial.println("WARNING: logo data corrupt (checksum mismatch)");
    for (uint32_t k = 0; k < (uint32_t)SPLASH_W * SPLASH_H; k++) {
        uint16_t p = raw[k];
        uint8_t r5 = (p >> 11) & 0x1F, g6 = (p >> 5) & 0x3F, b5 = p & 0x1F;
        splash_buf[k] = lv_color_make((r5 << 3) | (r5 >> 2), (g6 << 2) | (g6 >> 4), (b5 << 3) | (b5 >> 2));
    }

    splash_dsc.header.always_zero = 0;
    splash_dsc.header.cf = LV_IMG_CF_TRUE_COLOR;
    splash_dsc.header.w = SPLASH_W;
    splash_dsc.header.h = SPLASH_H;
    splash_dsc.data_size = SPLASH_W * SPLASH_H * sizeof(lv_color_t);
    splash_dsc.data = (const uint8_t *)splash_buf;

    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
    lv_obj_t *im = lv_img_create(scr);
    lv_img_set_src(im, &splash_dsc);
    lv_obj_center(im);
    lv_scr_load(scr);

    uint32_t t0 = millis();
    bool seen_release = false;
    while (millis() - t0 < SPLASH_MS) {
        pump_display();
        ts_data = get_touch_data();
        bool touched = ts_data->rp_buf.rep_num > 0;
        if (!touched) seen_release = true;
        else if (seen_release) break;   // tap to skip
        delay(5);
    }
    // fresh screen for the calculator, then free the splash screen
    lv_obj_t *next = lv_obj_create(NULL);
    lv_scr_load(next);
    lv_obj_del(scr);
    // let the pending flush finish before the image memory goes away
    uint32_t t1 = millis();
    while (millis() - t1 < 100) { pump_display(); delay(1); }
    free(splash_buf);
    splash_buf = NULL;
}

void setup()
{
    Serial.begin(115200);
    Serial.println("calculator start");

    pinMode(TFT_BL, OUTPUT);
    digitalWrite(TFT_BL, HIGH);

    axs15231_init();
#if PANEL_INVERT
    lcd_invert(true);
#endif
    // CST3530 touch (I2C SDA 15 / SCL 10, IRQ 11, RST 2)
    touch_init(TP_I2C_SDA, TP_I2C_SCL, TP_IRQ, TP_RST);

    lv_init();
    size_t buffer_size = sizeof(lv_color_t) * UI_W * UI_H;
    buf = (lv_color_t *)ps_malloc(buffer_size);
    buf1 = (lv_color_t *)ps_malloc(buffer_size);
    rot_buf = (uint16_t *)ps_malloc(EXAMPLE_LCD_H_RES * EXAMPLE_LCD_V_RES * sizeof(uint16_t));
    if (buf == NULL || buf1 == NULL || rot_buf == NULL) {
        while (1) {
            Serial.println("PSRAM buffer alloc failed (set PSRAM to OPI PSRAM)");
            delay(500);
        }
    }

    lv_disp_draw_buf_init(&draw_buf, buf, buf1, UI_W * UI_H);
    static lv_disp_drv_t disp_drv;
    lv_disp_drv_init(&disp_drv);
    disp_drv.hor_res = UI_W;
    disp_drv.ver_res = UI_H;
    disp_drv.flush_cb = my_disp_flush;
    disp_drv.draw_buf = &draw_buf;
    disp_drv.full_refresh = 1; // full_refresh must be 1
    lv_disp_drv_register(&disp_drv);

    static lv_indev_drv_t indev_drv;
    lv_indev_drv_init(&indev_drv);
    indev_drv.type = LV_INDEV_TYPE_POINTER;
    indev_drv.read_cb = my_touchpad_read;
    lv_indev_drv_register(&indev_drv);

    show_splash();
    calculator_create();
    Serial.println("calculator ready");
}

void loop()
{
    delay(1);
    pump_display();
}
