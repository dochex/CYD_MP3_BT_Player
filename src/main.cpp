#include <Arduino.h>
#include <lvgl.h>
#include "display_touch.h"
#include "audio_engine.h"
#include "bt_manager.h"
#include "ui.h"

void setup() {
    Serial.begin(115200);

    display_init(); // Écran noir, rétroéclairage coupé pendant le chargement
    audio_init();   // Monte la SD, scanne les pistes et démarre AudioTask
    ui_init();      // Crée l'interface du lecteur
    bt_init();      // Démarre le Bluetooth (et reconnexion auto si mémorisée)

    lv_timer_handler();          // Dessine immédiatement l'écran prêt
    display_set_backlight(true); // Allume le rétroéclairage sans neige !
}

void loop() {
    audio_loop();
    bt_loop();
    ui_loop();

    /* Optionnel : décommenter le bloc pour surveiller les stats toutes les 5s
    static uint32_t lastLogMs = 0;
    if (millis() - lastLogMs >= 5000) {
        lastLogMs = millis();
        Serial.printf("[Audio] BT=%d Play=%d Ring=%lu BtCb=%lu Underrun=%lu Heap=%u\n",
                      (int)bt_get_state(), (int)(audio_is_playing() && !audio_is_paused()),
                      (unsigned long)audio_get_ring_used(), (unsigned long)bt_get_callbacks_count(),
                      (unsigned long)audio_get_underruns(), ESP.getFreeHeap());
    }
    */

    lv_timer_handler();
    delay(5);
}