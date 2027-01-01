#include "display_touch.h"
#include "config.h"
#include <TFT_eSPI.h>
#include <lvgl.h>

static TFT_eSPI tft = TFT_eSPI();
static uint32_t drawBuf[SCREEN_WIDTH * 8 * 2 / 4];
static volatile bool userTouching = false;

static void softSpiWrite8(uint8_t out) {
    for (int i = 7; i >= 0; i--) {
        digitalWrite(XPT2046_MOSI, (out >> i) & 1);
        delayMicroseconds(1);
        digitalWrite(XPT2046_CLK, HIGH);
        delayMicroseconds(1);
        digitalWrite(XPT2046_CLK, LOW);
        delayMicroseconds(1);
    }
}

static uint16_t softSpiTransfer16(uint16_t out) {
    uint16_t in = 0;
    for (int i = 15; i >= 0; i--) {
        digitalWrite(XPT2046_MOSI, (out >> i) & 1);
        delayMicroseconds(1);
        digitalWrite(XPT2046_CLK, HIGH);
        delayMicroseconds(1);
        if (digitalRead(XPT2046_MISO)) in |= (1 << i);
        digitalWrite(XPT2046_CLK, LOW);
        delayMicroseconds(1);
    }
    return in;
}

static void myTouchRead(lv_indev_t *indev, lv_indev_data_t *data) {
    if (digitalRead(XPT2046_IRQ) == LOW) {
        digitalWrite(XPT2046_CS, LOW);
        softSpiWrite8(0x91);
        uint16_t rx = (softSpiTransfer16(0xD1) >> 3) & 0x0FFF;
        uint16_t ry = (softSpiTransfer16(0xD0) >> 3) & 0x0FFF;
        softSpiTransfer16(0x0000);
        digitalWrite(XPT2046_CS, HIGH);

        if (rx > 50 && rx < 4050 && ry > 50 && ry < 4050) {
            userTouching = true;
            data->point.x = constrain(map(rx, TOUCH_X_MIN, TOUCH_X_MAX, 20, 300), 0, SCREEN_WIDTH - 1);
            data->point.y = constrain(map(ry, TOUCH_Y_MIN, TOUCH_Y_MAX, 20, 220), 0, SCREEN_HEIGHT - 1);
            data->state = LV_INDEV_STATE_PRESSED;
            return;
        }
    }
    userTouching = false;
    data->state = LV_INDEV_STATE_RELEASED;
}

static uint32_t myTickCb(void) {
    return millis();
}

static void myDispFlush(lv_display_t *disp, const lv_area_t *area, uint8_t *pxMap) {
    uint32_t w = lv_area_get_width(area);
    uint32_t h = lv_area_get_height(area);
    tft.startWrite();
    tft.setAddrWindow(area->x1, area->y1, w, h);
    tft.pushColors((uint16_t *)pxMap, w * h, true);
    tft.endWrite();
    lv_display_flush_ready(disp);
}

void display_init() {
    pinMode(XPT2046_IRQ, INPUT);
    pinMode(XPT2046_MISO, INPUT);
    pinMode(XPT2046_MOSI, OUTPUT);
    pinMode(XPT2046_CLK, OUTPUT);
    pinMode(XPT2046_CS, OUTPUT);
    digitalWrite(XPT2046_CS, HIGH);
    digitalWrite(XPT2046_CLK, LOW);

    // Démarrage propre : coupe le rétroéclairage le temps d'effacer la GRAM
    tft.begin();
    pinMode(TFT_BL, OUTPUT);
    digitalWrite(TFT_BL, LOW);
    tft.setRotation(1);
    tft.fillScreen(TFT_BLACK);

    lv_init();
    lv_tick_set_cb(myTickCb);

    lv_display_t *disp = lv_display_create(SCREEN_WIDTH, SCREEN_HEIGHT);
    lv_display_set_flush_cb(disp, myDispFlush);
    lv_display_set_buffers(disp, drawBuf, NULL, sizeof(drawBuf), LV_DISPLAY_RENDER_MODE_PARTIAL);

    lv_indev_t *indev = lv_indev_create();
    lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev, myTouchRead);
}

void display_set_backlight(bool on) {
    digitalWrite(TFT_BL, on ? HIGH : LOW);
}

bool display_is_touching() {
    return userTouching;
}