#pragma once

#include <Arduino.h>
#include <vector>

// --- Écran ---
#define SCREEN_WIDTH  320
#define SCREEN_HEIGHT 240

#ifndef TFT_BL
#define TFT_BL 21
#endif

// --- Tactile XPT2046 (bit-bang) ---
#define XPT2046_IRQ   36
#define XPT2046_MOSI  32
#define XPT2046_MISO  39
#define XPT2046_CLK   25
#define XPT2046_CS    33

// Calibration validée de la dalle
#define TOUCH_X_MIN   557
#define TOUCH_X_MAX   3508
#define TOUCH_Y_MIN   446
#define TOUCH_Y_MAX   3480

// --- Carte microSD (VSPI) ---
#define SD_SCK_PIN    18
#define SD_MISO_PIN   19
#define SD_MOSI_PIN   23
#define SD_CS_PIN     5

// --- Paramètres lecteur ---
#define RING_FRAMES     2048 // ~46 ms de tampon audio
#define TRACKS_PER_PAGE 5
#define MAX_TRACKS      100
#define DEFAULT_VOLUME  75

// --- Structures partagées ---
struct TrackItem {
    String name;
    String path;
    bool isWav;
    uint32_t durationSec;
};

struct BtDevice {
    String name;
    uint8_t addr[6];
    int rssi;
};

enum BtConnState {
    BT_STATE_DISCONNECTED,
    BT_STATE_CONNECTING,
    BT_STATE_CONNECTED
};
