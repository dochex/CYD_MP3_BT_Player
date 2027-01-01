#include "bt_manager.h"
#include "audio_engine.h"
#include <Preferences.h>
#include "esp_gap_bt_api.h"
#include "BluetoothA2DPSource.h"

static Preferences prefs;
static BluetoothA2DPSource a2dp_source;
static SemaphoreHandle_t btMutex = nullptr;

static std::vector<BtDevice> btDevices;
static String selectedBtName = "";
static esp_bd_addr_t selectedBtAddr = {0};
static bool hasSelectedBt   = false;
static bool btShouldConnect = false;
static bool btBrowsing      = false;
static int  currentVolume   = DEFAULT_VOLUME;

static volatile bool btListDirty  = false;
static volatile bool btStateDirty = false;
static volatile uint32_t btCallbacks = 0;
static volatile esp_a2d_connection_state_t lastBtState = ESP_A2D_CONNECTION_STATE_DISCONNECTED;

static int32_t btAudioDataCallback(Frame *frames, int32_t frameCount) {
    btCallbacks++;
    return audio_read_bt_frames(frames, frameCount);
}

static bool btDiscoveryCallback(const char *ssid, esp_bd_addr_t address, int rssi) {
    bool hasRealName = (ssid && strlen(ssid) > 0);
    String devName;
    if (hasRealName) {
        devName = String(ssid);
    } else {
        char macStr[20];
        snprintf(macStr, sizeof(macStr), "BT_%02X:%02X:%02X", address[3], address[4], address[5]);
        devName = String(macStr);
    }

    if ((btShouldConnect || (!btBrowsing && hasSelectedBt)) && memcmp(address, selectedBtAddr, 6) == 0) {
        btShouldConnect = false;
        return true;
    }

    if (btMutex && xSemaphoreTake(btMutex, pdMS_TO_TICKS(30)) == pdTRUE) {
        bool found = false;
        bool changed = false;
        for (auto &d : btDevices) {
            if (memcmp(d.addr, address, 6) == 0) {
                d.rssi = rssi;
                if (hasRealName && d.name != devName) {
                    d.name = devName;
                    changed = true;
                }
                found = true;
                break;
            }
        }
        if (!found && btDevices.size() < 16) {
            BtDevice item;
            item.name = devName;
            memcpy(item.addr, address, 6);
            item.rssi = rssi;
            btDevices.push_back(item);
            changed = true;
        }
        if (changed) btListDirty = true;
        xSemaphoreGive(btMutex);
    }

    return false;
}

static void btConnStateCallback(esp_a2d_connection_state_t state, void *ptr) {
    lastBtState = state;
    btStateDirty = true;
}

static void btAudioStateCallback(esp_a2d_audio_state_t state, void *ptr) {
    Serial.printf("AudioState -> %d (2=Started)\n", (int)state);
}

void bt_init() {
    btMutex = xSemaphoreCreateMutex();

    prefs.begin("bt_player", false);
    selectedBtName = prefs.getString("bt_name", "");
    if (selectedBtName.length() > 0 && prefs.getBytesLength("bt_addr") == 6) {
        prefs.getBytes("bt_addr", selectedBtAddr, 6);
        hasSelectedBt = true;
    }

    a2dp_source.set_local_name("CYD-MP3-Player");
    a2dp_source.set_ssp_enabled(true);
    a2dp_source.set_reset_ble(true);
    a2dp_source.set_pin_code("0000", ESP_BT_PIN_TYPE_FIXED);
    a2dp_source.set_ssid_callback(btDiscoveryCallback);
    a2dp_source.set_on_connection_state_changed(btConnStateCallback);
    a2dp_source.set_on_audio_state_changed(btAudioStateCallback);
    a2dp_source.set_data_callback_in_frames(btAudioDataCallback);
    a2dp_source.set_volume((uint8_t)map(currentVolume, 0, 100, 0, 127));

    if (hasSelectedBt) {
        a2dp_source.set_auto_reconnect(true);
        a2dp_source.start(selectedBtName.c_str());
    } else {
        a2dp_source.set_auto_reconnect(false);
        a2dp_source.start();
    }
}

void bt_loop() {
    if (btShouldConnect && !a2dp_source.is_discovery_active() && lastBtState == ESP_A2D_CONNECTION_STATE_DISCONNECTED) {
        esp_bt_gap_start_discovery(ESP_BT_INQ_MODE_GENERAL_INQUIRY, 6, 0);
    }

    if (btStateDirty) {
        if (lastBtState == ESP_A2D_CONNECTION_STATE_CONNECTED) {
            a2dp_source.set_volume((uint8_t)map(currentVolume, 0, 100, 0, 127));
            if (hasSelectedBt) {
                prefs.putString("bt_name", selectedBtName);
                prefs.putBytes("bt_addr", selectedBtAddr, 6);
            }
            if (btMutex && xSemaphoreTake(btMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
                btDevices.clear();
                btDevices.shrink_to_fit();
                xSemaphoreGive(btMutex);
            }
        }
    }
}

void bt_start_discovery() {
    if (a2dp_source.is_connected()) a2dp_source.disconnect();
    btBrowsing = true;
    btShouldConnect = false;

    if (btMutex && xSemaphoreTake(btMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
        btDevices.clear();
        xSemaphoreGive(btMutex);
    }
    btListDirty = true;

    if (!a2dp_source.is_discovery_active()) {
        esp_bt_gap_start_discovery(ESP_BT_INQ_MODE_GENERAL_INQUIRY, 6, 0);
    }
}

bool bt_connect_device(int idx) {
    bool ok = false;
    if (btMutex && xSemaphoreTake(btMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
        if (idx >= 0 && idx < (int)btDevices.size()) {
            selectedBtName = btDevices[idx].name;
            memcpy(selectedBtAddr, btDevices[idx].addr, 6);
            ok = true;
        }
        xSemaphoreGive(btMutex);
    }
    if (!ok) return false;

    hasSelectedBt = true;
    btBrowsing = false;
    btShouldConnect = true;
    btListDirty = false;

    if (a2dp_source.is_connected()) a2dp_source.disconnect();
    if (!a2dp_source.is_discovery_active()) {
        esp_bt_gap_start_discovery(ESP_BT_INQ_MODE_GENERAL_INQUIRY, 6, 0);
    }
    return true;
}

bool bt_reconnect_saved() {
    if (!hasSelectedBt) return false;
    btBrowsing = false;
    btShouldConnect = true;
    if (a2dp_source.is_connected()) a2dp_source.disconnect();
    if (!a2dp_source.is_discovery_active()) {
        esp_bt_gap_start_discovery(ESP_BT_INQ_MODE_GENERAL_INQUIRY, 6, 0);
    }
    return true;
}

void bt_set_volume(int volPct) {
    currentVolume = constrain(volPct, 0, 100);
    a2dp_source.set_volume((uint8_t)map(currentVolume, 0, 100, 0, 127));
}

int bt_get_volume() { return currentVolume; }

BtConnState bt_get_state() {
    if (lastBtState == ESP_A2D_CONNECTION_STATE_CONNECTED) return BT_STATE_CONNECTED;
    if (btShouldConnect || lastBtState == ESP_A2D_CONNECTION_STATE_CONNECTING) return BT_STATE_CONNECTING;
    return BT_STATE_DISCONNECTED;
}

bool bt_is_discovering()             { return a2dp_source.is_discovery_active(); }
bool bt_has_saved_device()           { return hasSelectedBt; }
String bt_get_saved_name()           { return selectedBtName; }
const uint8_t* bt_get_saved_addr()   { return selectedBtAddr; }
uint32_t bt_get_callbacks_count()    { return btCallbacks; }

std::vector<BtDevice> bt_get_devices_copy() {
    std::vector<BtDevice> copy;
    if (btMutex && xSemaphoreTake(btMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
        copy = btDevices;
        xSemaphoreGive(btMutex);
    }
    return copy;
}

bool bt_consume_list_dirty() {
    if (btListDirty) { btListDirty = false; return true; }
    return false;
}

bool bt_consume_state_dirty() {
    if (btStateDirty) { btStateDirty = false; return true; }
    return false;
}