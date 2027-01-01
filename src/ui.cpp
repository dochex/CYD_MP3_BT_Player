#include "ui.h"
#include "config.h"
#include "display_touch.h"
#include "audio_engine.h"
#include "bt_manager.h"
#include <lvgl.h>

static lv_obj_t *scrPlayer      = nullptr;
static lv_obj_t *btHeaderLbl    = nullptr;
static lv_obj_t *trackTitleLbl  = nullptr;
static lv_obj_t *trackSubLbl    = nullptr;
static lv_obj_t *progressBar    = nullptr;
static lv_obj_t *timeElapsedLbl = nullptr;
static lv_obj_t *timeTotalLbl   = nullptr;
static lv_obj_t *playPauseIcon  = nullptr;
static lv_obj_t *volSlider      = nullptr;
static lv_obj_t *volPctLbl      = nullptr;

static lv_obj_t *scrTracks      = nullptr;
static lv_obj_t *trackListCont  = nullptr;
static lv_obj_t *tracksPageLbl  = nullptr;

static lv_obj_t *scrBt          = nullptr;
static lv_obj_t *btStatusLbl    = nullptr;
static lv_obj_t *btListCont     = nullptr;
static lv_obj_t *btQuickBtn     = nullptr;
static lv_obj_t *btQuickLbl     = nullptr;

static int tracksPage              = 0;
static int pendingTrackIdx         = -1;
static bool pendingToPlayer        = false;
static bool pendingTogglePause     = false;
static uint32_t lastAudioVerShown  = 0xFFFFFFFF;
static uint32_t lastPlayedSecShown = 0xFFFFFFFF;
static uint32_t lastBtUiRefreshMs  = 0;

static void buildTracksScreen();
static void buildBtScreen();
static void populateTracksPage();
static void refreshBtListUI();
static void trackItemClickCb(lv_event_t *e);

static String fmtTime(uint32_t sec) {
    char buf[12];
    snprintf(buf, sizeof(buf), "%02u:%02u", (unsigned)(sec / 60), (unsigned)(sec % 60));
    return String(buf);
}

static void updateBtStatusUI() {
    BtConnState st = bt_get_state();
    String btName = bt_get_saved_name();

    if (st == BT_STATE_CONNECTED) {
        lv_label_set_text_fmt(btHeaderLbl, LV_SYMBOL_BLUETOOTH " %s", btName.c_str());
        lv_obj_set_style_text_color(btHeaderLbl, lv_color_hex(0x4ADE80), 0);
        if (btStatusLbl) {
            lv_label_set_text_fmt(btStatusLbl, LV_SYMBOL_OK " Connecte : %s", btName.c_str());
            lv_obj_set_style_text_color(btStatusLbl, lv_color_hex(0x4ADE80), 0);
        }
    } else if (st == BT_STATE_CONNECTING) {
        lv_label_set_text(btHeaderLbl, LV_SYMBOL_BLUETOOTH " Connexion...");
        lv_obj_set_style_text_color(btHeaderLbl, lv_color_hex(0x38BDF8), 0);
        if (btStatusLbl) {
            lv_label_set_text_fmt(btStatusLbl, "Connexion a %s...", btName.c_str());
            lv_obj_set_style_text_color(btStatusLbl, lv_color_hex(0x38BDF8), 0);
        }
    } else {
        lv_label_set_text(btHeaderLbl, LV_SYMBOL_BLUETOOTH " Non connecte");
        lv_obj_set_style_text_color(btHeaderLbl, lv_color_hex(0xF59E0B), 0);
        if (btStatusLbl) {
            lv_label_set_text(btStatusLbl, bt_is_discovering() ? "Recherche en cours..." : "Selectionnez une enceinte");
            lv_obj_set_style_text_color(btStatusLbl, lv_color_hex(0x94A3B8), 0);
        }
    }
}

static void syncPlayerTrackUI() {
    lastAudioVerShown = audio_get_state_version();
    lv_label_set_text(playPauseIcon, (audio_is_playing() && !audio_is_paused()) ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);

    const auto &pl = audio_get_playlist();
    int cur = audio_get_current_index();

    if (strlen(audio_get_last_error()) > 0 && !audio_is_playing()) {
        lv_label_set_text(trackTitleLbl, audio_get_last_error());
        lv_label_set_text(timeElapsedLbl, "00:00");
        lv_bar_set_value(progressBar, 0, LV_ANIM_OFF);
        return;
    }

    if (cur >= 0 && cur < (int)pl.size()) {
        const TrackItem &t = pl[cur];
        lv_label_set_text(trackTitleLbl, t.name.c_str());
        String dirSub = String(t.isWav ? "WAV" : "MP3") + "  •  " + t.path;
        lv_label_set_text(trackSubLbl, dirSub.c_str());
        lv_label_set_text(timeTotalLbl, t.durationSec > 0 ? fmtTime(t.durationSec).c_str() : "--:--");
        if (!audio_is_playing()) {
            lv_label_set_text(timeElapsedLbl, "00:00");
            lv_bar_set_value(progressBar, 0, LV_ANIM_OFF);
        }
    } else if (!pl.empty()) {
        lv_label_set_text(trackTitleLbl, pl[0].name.c_str());
        lv_label_set_text(trackSubLbl, "Appuyez sur Play ou Pistes");
        lv_label_set_text(timeTotalLbl, pl[0].durationSec > 0 ? fmtTime(pl[0].durationSec).c_str() : "--:--");
    }
}

// --- Callbacks ---
static void openTracksCb(lv_event_t *e) {
    if (lv_event_get_code(e) != LV_EVENT_CLICKED) return;
    if (!scrTracks) buildTracksScreen();
    int cur = audio_get_current_index();
    if (cur >= 0) tracksPage = cur / TRACKS_PER_PAGE;
    populateTracksPage();
    lv_screen_load(scrTracks);
}

static void openBtCb(lv_event_t *e) {
    if (lv_event_get_code(e) != LV_EVENT_CLICKED) return;
    if (!scrBt) buildBtScreen();
    updateBtStatusUI();
    lv_screen_load(scrBt);
    if (bt_get_devices_copy().empty() && bt_get_state() != BT_STATE_CONNECTED) {
        bt_start_discovery();
    }
    refreshBtListUI();
}

static void backToPlayerCb(lv_event_t *e) {
    if (lv_event_get_code(e) == LV_EVENT_CLICKED) pendingToPlayer = true;
}

static void playPauseCb(lv_event_t *e) {
    if (lv_event_get_code(e) == LV_EVENT_CLICKED) pendingTogglePause = true;
}

static void prevTrackCb(lv_event_t *e) {
    if (lv_event_get_code(e) == LV_EVENT_CLICKED && !audio_get_playlist().empty()) {
        pendingTrackIdx = audio_get_current_index() - 1;
    }
}

static void nextTrackCb(lv_event_t *e) {
    if (lv_event_get_code(e) == LV_EVENT_CLICKED && !audio_get_playlist().empty()) {
        pendingTrackIdx = audio_get_current_index() + 1;
    }
}

static void tracksPrevPageCb(lv_event_t *e) {
    if (lv_event_get_code(e) == LV_EVENT_CLICKED && tracksPage > 0) {
        tracksPage--;
        populateTracksPage();
    }
}

static void tracksNextPageCb(lv_event_t *e) {
    if (lv_event_get_code(e) != LV_EVENT_CLICKED) return;
    int totalPages = ((int)audio_get_playlist().size() + TRACKS_PER_PAGE - 1) / TRACKS_PER_PAGE;
    if (tracksPage + 1 < totalPages) {
        tracksPage++;
        populateTracksPage();
    }
}

static void volSliderCb(lv_event_t *e) {
    if (lv_event_get_code(e) == LV_EVENT_VALUE_CHANGED) {
        int vol = lv_slider_get_value(volSlider);
        bt_set_volume(vol);
        lv_label_set_text_fmt(volPctLbl, "%d%%", vol);
    }
}

static void trackItemClickCb(lv_event_t *e) {
    if (lv_event_get_code(e) != LV_EVENT_CLICKED) return;
    pendingTrackIdx = (int)(intptr_t)lv_event_get_user_data(e);
    pendingToPlayer = true;
}

static void btDeviceClickCb(lv_event_t *e) {
    if (lv_event_get_code(e) != LV_EVENT_CLICKED) return;
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (bt_connect_device(idx)) {
        if (btQuickBtn && btQuickLbl) {
            lv_label_set_text_fmt(btQuickLbl, LV_SYMBOL_BLUETOOTH " Reconnecter : %s", bt_get_saved_name().c_str());
            lv_obj_set_hidden(btQuickBtn, false);
        }
        updateBtStatusUI();
    }
}

static void btQuickReconnectCb(lv_event_t *e) {
    if (lv_event_get_code(e) != LV_EVENT_CLICKED) return;
    if (bt_reconnect_saved()) updateBtStatusUI();
}

static void btScanCb(lv_event_t *e) {
    if (lv_event_get_code(e) != LV_EVENT_CLICKED) return;
    bt_start_discovery();
    updateBtStatusUI();
    refreshBtListUI();
}

// --- Construction des écrans ---
static void buildPlayerScreen() {
    scrPlayer = lv_screen_active();
    lv_obj_set_style_bg_color(scrPlayer, lv_color_hex(0x0B1120), 0);
    lv_obj_set_style_pad_all(scrPlayer, 0, 0);
    lv_obj_set_flex_flow(scrPlayer, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(scrPlayer, 0, 0);
    lv_obj_set_scrollable(scrPlayer, false);

    lv_obj_t *header = lv_obj_create(scrPlayer);
    lv_obj_set_size(header, SCREEN_WIDTH, 38);
    lv_obj_set_style_bg_color(header, lv_color_hex(0x1E293B), 0);
    lv_obj_set_style_radius(header, 0, 0);
    lv_obj_set_style_border_width(header, 0, 0);
    lv_obj_set_style_pad_hor(header, 8, 0);
    lv_obj_set_flex_flow(header, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(header, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(header, false);

    lv_obj_t *btnList = lv_button_create(header);
    lv_obj_set_size(btnList, 68, 26);
    lv_obj_set_style_bg_color(btnList, lv_color_hex(0x334155), 0);
    lv_obj_set_style_radius(btnList, 6, 0);
    lv_obj_set_style_shadow_width(btnList, 0, 0);
    lv_obj_add_event_cb(btnList, openTracksCb, LV_EVENT_CLICKED, nullptr);
    lv_obj_t *lLbl = lv_label_create(btnList);
    lv_label_set_text(lLbl, LV_SYMBOL_LIST " Pistes");
    lv_obj_set_style_text_font(lLbl, &lv_font_montserrat_12, 0);
    lv_obj_center(lLbl);

    btHeaderLbl = lv_label_create(header);
    lv_obj_set_flex_grow(btHeaderLbl, 1);
    lv_label_set_long_mode(btHeaderLbl, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(btHeaderLbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(btHeaderLbl, &lv_font_montserrat_12, 0);
    lv_label_set_text(btHeaderLbl, LV_SYMBOL_BLUETOOTH " Non connecte");
    lv_obj_set_style_text_color(btHeaderLbl, lv_color_hex(0xF59E0B), 0);

    lv_obj_t *btnBt = lv_button_create(header);
    lv_obj_set_size(btnBt, 46, 26);
    lv_obj_set_style_bg_color(btnBt, lv_color_hex(0x0284C7), 0);
    lv_obj_set_style_radius(btnBt, 6, 0);
    lv_obj_set_style_shadow_width(btnBt, 0, 0);
    lv_obj_add_event_cb(btnBt, openBtCb, LV_EVENT_CLICKED, nullptr);
    lv_obj_t *bLbl = lv_label_create(btnBt);
    lv_label_set_text(bLbl, LV_SYMBOL_BLUETOOTH " BT");
    lv_obj_set_style_text_font(bLbl, &lv_font_montserrat_12, 0);
    lv_obj_center(bLbl);

    lv_obj_t *body = lv_obj_create(scrPlayer);
    lv_obj_set_width(body, lv_pct(100));
    lv_obj_set_flex_grow(body, 1);
    lv_obj_set_style_bg_opa(body, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(body, 0, 0);
    lv_obj_set_style_pad_hor(body, 16, 0);
    lv_obj_set_style_pad_ver(body, 12, 0);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(body, LV_FLEX_ALIGN_SPACE_AROUND, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(body, false);

    lv_obj_t *infoCard = lv_obj_create(body);
    lv_obj_set_size(infoCard, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(infoCard, lv_color_hex(0x111827), 0);
    lv_obj_set_style_border_color(infoCard, lv_color_hex(0x1E293B), 0);
    lv_obj_set_style_border_width(infoCard, 1, 0);
    lv_obj_set_style_radius(infoCard, 10, 0);
    lv_obj_set_style_pad_all(infoCard, 10, 0);
    lv_obj_set_flex_flow(infoCard, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(infoCard, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(infoCard, 4, 0);
    lv_obj_set_scrollable(infoCard, false);

    trackTitleLbl = lv_label_create(infoCard);
    lv_obj_set_width(trackTitleLbl, 268);
    lv_label_set_long_mode(trackTitleLbl, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(trackTitleLbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(trackTitleLbl, "Aucun morceau selectionne");
    lv_obj_set_style_text_color(trackTitleLbl, lv_color_hex(0xF8FAFC), 0);
    lv_obj_set_style_text_font(trackTitleLbl, &lv_font_montserrat_16, 0);

    trackSubLbl = lv_label_create(infoCard);
    lv_obj_set_width(trackSubLbl, 268);
    lv_label_set_long_mode(trackSubLbl, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(trackSubLbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(trackSubLbl, "Choisissez une piste MP3 / WAV");
    lv_obj_set_style_text_color(trackSubLbl, lv_color_hex(0x94A3B8), 0);
    lv_obj_set_style_text_font(trackSubLbl, &lv_font_montserrat_12, 0);

    lv_obj_t *progBox = lv_obj_create(body);
    lv_obj_set_size(progBox, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(progBox, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(progBox, 0, 0);
    lv_obj_set_style_pad_all(progBox, 0, 0);
    lv_obj_set_flex_flow(progBox, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(progBox, 6, 0);
    lv_obj_set_scrollable(progBox, false);

    progressBar = lv_bar_create(progBox);
    lv_obj_set_size(progressBar, lv_pct(100), 10);
    lv_bar_set_range(progressBar, 0, 1000);
    lv_bar_set_value(progressBar, 0, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(progressBar, lv_color_hex(0x1E293B), LV_PART_MAIN);
    lv_obj_set_style_bg_color(progressBar, lv_color_hex(0x38BDF8), LV_PART_INDICATOR);
    lv_obj_set_style_radius(progressBar, 5, LV_PART_MAIN);
    lv_obj_set_style_radius(progressBar, 5, LV_PART_INDICATOR);

    lv_obj_t *timeRow = lv_obj_create(progBox);
    lv_obj_set_size(timeRow, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(timeRow, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(timeRow, 0, 0);
    lv_obj_set_style_pad_all(timeRow, 0, 0);
    lv_obj_set_flex_flow(timeRow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(timeRow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(timeRow, false);

    timeElapsedLbl = lv_label_create(timeRow);
    lv_label_set_text(timeElapsedLbl, "00:00");
    lv_obj_set_style_text_color(timeElapsedLbl, lv_color_hex(0xCBD5E1), 0);
    lv_obj_set_style_text_font(timeElapsedLbl, &lv_font_montserrat_12, 0);

    timeTotalLbl = lv_label_create(timeRow);
    lv_label_set_text(timeTotalLbl, "00:00");
    lv_obj_set_style_text_color(timeTotalLbl, lv_color_hex(0x94A3B8), 0);
    lv_obj_set_style_text_font(timeTotalLbl, &lv_font_montserrat_12, 0);

    lv_obj_t *ctrlFooter = lv_obj_create(scrPlayer);
    lv_obj_set_size(ctrlFooter, SCREEN_WIDTH, 76);
    lv_obj_set_style_bg_color(ctrlFooter, lv_color_hex(0x1E293B), 0);
    lv_obj_set_style_radius(ctrlFooter, 0, 0);
    lv_obj_set_style_border_width(ctrlFooter, 0, 0);
    lv_obj_set_style_pad_hor(ctrlFooter, 14, 0);
    lv_obj_set_style_pad_ver(ctrlFooter, 6, 0);
    lv_obj_set_flex_flow(ctrlFooter, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(ctrlFooter, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(ctrlFooter, false);

    lv_obj_t *btnRow = lv_obj_create(ctrlFooter);
    lv_obj_set_size(btnRow, 200, 40);
    lv_obj_set_style_bg_opa(btnRow, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(btnRow, 0, 0);
    lv_obj_set_style_pad_all(btnRow, 0, 0);
    lv_obj_set_flex_flow(btnRow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(btnRow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(btnRow, false);

    lv_obj_t *btnPrev = lv_button_create(btnRow);
    lv_obj_set_size(btnPrev, 44, 34);
    lv_obj_set_style_radius(btnPrev, 17, 0);
    lv_obj_set_style_bg_color(btnPrev, lv_color_hex(0x334155), 0);
    lv_obj_set_style_shadow_width(btnPrev, 0, 0);
    lv_obj_add_event_cb(btnPrev, prevTrackCb, LV_EVENT_CLICKED, nullptr);
    lv_obj_t *pIcon = lv_label_create(btnPrev);
    lv_label_set_text(pIcon, LV_SYMBOL_PREV);
    lv_obj_center(pIcon);

    lv_obj_t *btnPlay = lv_button_create(btnRow);
    lv_obj_set_size(btnPlay, 56, 38);
    lv_obj_set_style_radius(btnPlay, 19, 0);
    lv_obj_set_style_bg_color(btnPlay, lv_color_hex(0x0284C7), 0);
    lv_obj_set_style_shadow_width(btnPlay, 0, 0);
    lv_obj_add_event_cb(btnPlay, playPauseCb, LV_EVENT_CLICKED, nullptr);
    playPauseIcon = lv_label_create(btnPlay);
    lv_label_set_text(playPauseIcon, LV_SYMBOL_PLAY);
    lv_obj_center(playPauseIcon);

    lv_obj_t *btnNext = lv_button_create(btnRow);
    lv_obj_set_size(btnNext, 44, 34);
    lv_obj_set_style_radius(btnNext, 17, 0);
    lv_obj_set_style_bg_color(btnNext, lv_color_hex(0x334155), 0);
    lv_obj_set_style_shadow_width(btnNext, 0, 0);
    lv_obj_add_event_cb(btnNext, nextTrackCb, LV_EVENT_CLICKED, nullptr);
    lv_obj_t *nIcon = lv_label_create(btnNext);
    lv_label_set_text(nIcon, LV_SYMBOL_NEXT);
    lv_obj_center(nIcon);

    lv_obj_t *volRow = lv_obj_create(ctrlFooter);
    lv_obj_set_size(volRow, lv_pct(100), 20);
    lv_obj_set_style_bg_opa(volRow, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(volRow, 0, 0);
    lv_obj_set_style_pad_all(volRow, 0, 0);
    lv_obj_set_flex_flow(volRow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(volRow, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(volRow, 10, 0);
    lv_obj_set_scrollable(volRow, false);

    lv_obj_t *vIcon = lv_label_create(volRow);
    lv_label_set_text(vIcon, LV_SYMBOL_VOLUME_MAX);
    lv_obj_set_style_text_color(vIcon, lv_color_hex(0x94A3B8), 0);
    lv_obj_set_style_text_font(vIcon, &lv_font_montserrat_12, 0);

    volSlider = lv_slider_create(volRow);
    lv_obj_set_flex_grow(volSlider, 1);
    lv_obj_set_height(volSlider, 6);
    lv_slider_set_range(volSlider, 0, 100);
    lv_slider_set_value(volSlider, bt_get_volume(), LV_ANIM_OFF);
    lv_obj_set_style_bg_color(volSlider, lv_color_hex(0x0F172A), LV_PART_MAIN);
    lv_obj_set_style_bg_color(volSlider, lv_color_hex(0x22C55E), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(volSlider, lv_color_hex(0xF8FAFC), LV_PART_KNOB);
    lv_obj_set_style_pad_all(volSlider, 4, LV_PART_KNOB);
    lv_obj_add_event_cb(volSlider, volSliderCb, LV_EVENT_VALUE_CHANGED, nullptr);

    volPctLbl = lv_label_create(volRow);
    lv_obj_set_width(volPctLbl, 36);
    lv_label_set_text_fmt(volPctLbl, "%d%%", bt_get_volume());
    lv_obj_set_style_text_color(volPctLbl, lv_color_hex(0xCBD5E1), 0);
    lv_obj_set_style_text_font(volPctLbl, &lv_font_montserrat_12, 0);
}

static void populateTracksPage() {
    if (!trackListCont) return;
    lv_obj_clean(trackListCont);

    const auto &pl = audio_get_playlist();
    if (pl.empty()) {
        lv_label_set_text(tracksPageLbl, "0 / 0");
        lv_obj_t *emp = lv_label_create(trackListCont);
        lv_label_set_text(emp, audio_is_sd_mounted() ? "Aucun fichier .mp3 ou .wav trouve" : "Carte microSD non detectee");
        lv_obj_set_style_text_color(emp, lv_color_hex(0xEF4444), 0);
        return;
    }

    int totalPages = ((int)pl.size() + TRACKS_PER_PAGE - 1) / TRACKS_PER_PAGE;
    tracksPage = constrain(tracksPage, 0, totalPages - 1);
    lv_label_set_text_fmt(tracksPageLbl, "Page %d / %d", tracksPage + 1, totalPages);

    int start = tracksPage * TRACKS_PER_PAGE;
    int end   = min(start + TRACKS_PER_PAGE, (int)pl.size());
    int cur   = audio_get_current_index();

    for (int i = start; i < end; i++) {
        const TrackItem &t = pl[i];
        bool isCur = (i == cur);

        lv_obj_t *card = lv_obj_create(trackListCont);
        lv_obj_set_width(card, lv_pct(100));
        lv_obj_set_height(card, 30);
        lv_obj_set_style_bg_color(card, lv_color_hex(0x1E293B), 0);
        lv_obj_set_style_bg_color(card, lv_color_hex(0x334155), LV_STATE_PRESSED);
        lv_obj_set_style_border_color(card, isCur ? lv_color_hex(0x38BDF8) : lv_color_hex(0x334155), 0);
        lv_obj_set_style_border_width(card, isCur ? 2 : 1, 0);
        lv_obj_set_style_radius(card, 6, 0);
        lv_obj_set_style_pad_hor(card, 8, 0);
        lv_obj_set_style_pad_ver(card, 2, 0);
        lv_obj_set_flex_flow(card, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(card, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(card, 8, 0);
        lv_obj_set_scrollable(card, false);
        lv_obj_add_event_cb(card, trackItemClickCb, LV_EVENT_CLICKED, (void*)(intptr_t)i);

        lv_obj_t *ico = lv_label_create(card);
        lv_label_set_text(ico, LV_SYMBOL_AUDIO);
        lv_obj_set_style_text_color(ico, t.isWav ? lv_color_hex(0x22C55E) : lv_color_hex(0x38BDF8), 0);
        lv_obj_set_style_text_font(ico, &lv_font_montserrat_12, 0);

        lv_obj_t *nLbl = lv_label_create(card);
        lv_obj_set_flex_grow(nLbl, 1);
        lv_label_set_long_mode(nLbl, LV_LABEL_LONG_DOT);
        lv_label_set_text(nLbl, t.name.c_str());
        lv_obj_set_style_text_color(nLbl, lv_color_hex(0xF8FAFC), 0);
        lv_obj_set_style_text_font(nLbl, &lv_font_montserrat_12, 0);

        lv_obj_t *dLbl = lv_label_create(card);
        lv_label_set_text(dLbl, t.durationSec > 0 ? fmtTime(t.durationSec).c_str() : "--:--");
        lv_obj_set_style_text_color(dLbl, lv_color_hex(0x94A3B8), 0);
        lv_obj_set_style_text_font(dLbl, &lv_font_montserrat_12, 0);
    }
}

static void buildTracksScreen() {
    scrTracks = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scrTracks, lv_color_hex(0x0F172A), 0);
    lv_obj_set_style_pad_all(scrTracks, 0, 0);
    lv_obj_set_flex_flow(scrTracks, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(scrTracks, 0, 0);
    lv_obj_set_scrollable(scrTracks, false);

    lv_obj_t *header = lv_obj_create(scrTracks);
    lv_obj_set_size(header, SCREEN_WIDTH, 38);
    lv_obj_set_style_bg_color(header, lv_color_hex(0x1E293B), 0);
    lv_obj_set_style_radius(header, 0, 0);
    lv_obj_set_style_border_width(header, 0, 0);
    lv_obj_set_style_pad_hor(header, 8, 0);
    lv_obj_set_flex_flow(header, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(header, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(header, false);

    lv_obj_t *backBtn = lv_button_create(header);
    lv_obj_set_size(backBtn, 84, 26);
    lv_obj_set_style_bg_color(backBtn, lv_color_hex(0x334155), 0);
    lv_obj_set_style_radius(backBtn, 6, 0);
    lv_obj_set_style_shadow_width(backBtn, 0, 0);
    lv_obj_add_event_cb(backBtn, backToPlayerCb, LV_EVENT_CLICKED, nullptr);
    lv_obj_t *bLbl = lv_label_create(backBtn);
    lv_label_set_text(bLbl, LV_SYMBOL_LEFT " Lecteur");
    lv_obj_set_style_text_font(bLbl, &lv_font_montserrat_12, 0);
    lv_obj_center(bLbl);

    lv_obj_t *tLbl = lv_label_create(header);
    lv_label_set_text(tLbl, "Morceaux SD");
    lv_obj_set_style_text_color(tLbl, lv_color_hex(0xF8FAFC), 0);
    lv_obj_set_style_text_font(tLbl, &lv_font_montserrat_16, 0);

    lv_obj_t *cntLbl = lv_label_create(header);
    lv_label_set_text_fmt(cntLbl, "%d", (int)audio_get_playlist().size());
    lv_obj_set_style_text_color(cntLbl, lv_color_hex(0x38BDF8), 0);

    trackListCont = lv_obj_create(scrTracks);
    lv_obj_set_width(trackListCont, lv_pct(100));
    lv_obj_set_flex_grow(trackListCont, 1);
    lv_obj_set_style_bg_opa(trackListCont, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(trackListCont, 0, 0);
    lv_obj_set_style_pad_hor(trackListCont, 8, 0);
    lv_obj_set_style_pad_ver(trackListCont, 5, 0);
    lv_obj_set_style_pad_row(trackListCont, 3, 0);
    lv_obj_set_flex_flow(trackListCont, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollable(trackListCont, false);

    lv_obj_t *pager = lv_obj_create(scrTracks);
    lv_obj_set_size(pager, SCREEN_WIDTH, 34);
    lv_obj_set_style_bg_color(pager, lv_color_hex(0x1E293B), 0);
    lv_obj_set_style_radius(pager, 0, 0);
    lv_obj_set_style_border_width(pager, 0, 0);
    lv_obj_set_style_pad_hor(pager, 10, 0);
    lv_obj_set_flex_flow(pager, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(pager, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(pager, false);

    lv_obj_t *prevPageBtn = lv_button_create(pager);
    lv_obj_set_size(prevPageBtn, 78, 24);
    lv_obj_set_style_bg_color(prevPageBtn, lv_color_hex(0x334155), 0);
    lv_obj_set_style_radius(prevPageBtn, 6, 0);
    lv_obj_set_style_shadow_width(prevPageBtn, 0, 0);
    lv_obj_add_event_cb(prevPageBtn, tracksPrevPageCb, LV_EVENT_CLICKED, nullptr);
    lv_obj_t *ppLbl = lv_label_create(prevPageBtn);
    lv_label_set_text(ppLbl, LV_SYMBOL_LEFT " Prec.");
    lv_obj_set_style_text_font(ppLbl, &lv_font_montserrat_12, 0);
    lv_obj_center(ppLbl);

    tracksPageLbl = lv_label_create(pager);
    lv_label_set_text(tracksPageLbl, "Page 1 / 1");
    lv_obj_set_style_text_color(tracksPageLbl, lv_color_hex(0xCBD5E1), 0);
    lv_obj_set_style_text_font(tracksPageLbl, &lv_font_montserrat_12, 0);

    lv_obj_t *nextPageBtn = lv_button_create(pager);
    lv_obj_set_size(nextPageBtn, 78, 24);
    lv_obj_set_style_bg_color(nextPageBtn, lv_color_hex(0x334155), 0);
    lv_obj_set_style_radius(nextPageBtn, 6, 0);
    lv_obj_set_style_shadow_width(nextPageBtn, 0, 0);
    lv_obj_add_event_cb(nextPageBtn, tracksNextPageCb, LV_EVENT_CLICKED, nullptr);
    lv_obj_t *npLbl = lv_label_create(nextPageBtn);
    lv_label_set_text(npLbl, "Suiv. " LV_SYMBOL_RIGHT);
    lv_obj_set_style_text_font(npLbl, &lv_font_montserrat_12, 0);
    lv_obj_center(npLbl);
}

static void refreshBtListUI() {
    if (!btListCont) return;
    lv_obj_clean(btListCont);

    std::vector<BtDevice> copy = bt_get_devices_copy();
    if (copy.empty()) {
        lv_obj_t *emp = lv_label_create(btListCont);
        lv_label_set_text(emp, "Aucun appareil Bluetooth detecte.\nMettez votre enceinte en mode appairage.");
        lv_obj_set_style_text_align(emp, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_color(emp, lv_color_hex(0x94A3B8), 0);
        lv_obj_set_style_text_font(emp, &lv_font_montserrat_12, 0);
        return;
    }

    bool hasSaved = bt_has_saved_device();
    const uint8_t *savedAddr = bt_get_saved_addr();

    for (int i = 0; i < (int)copy.size(); i++) {
        bool isCurrent = hasSaved && (memcmp(copy[i].addr, savedAddr, 6) == 0);
        lv_obj_t *card = lv_obj_create(btListCont);
        lv_obj_set_width(card, lv_pct(100));
        lv_obj_set_height(card, 40);
        lv_obj_set_style_bg_color(card, lv_color_hex(0x1E293B), 0);
        lv_obj_set_style_bg_color(card, lv_color_hex(0x334155), LV_STATE_PRESSED);
        lv_obj_set_style_border_color(card, isCurrent ? lv_color_hex(0x38BDF8) : lv_color_hex(0x334155), 0);
        lv_obj_set_style_border_width(card, isCurrent ? 2 : 1, 0);
        lv_obj_set_style_radius(card, 8, 0);
        lv_obj_set_style_pad_hor(card, 10, 0);
        lv_obj_set_flex_flow(card, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(card, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(card, 8, 0);
        lv_obj_set_scrollable(card, false);
        lv_obj_add_event_cb(card, btDeviceClickCb, LV_EVENT_CLICKED, (void*)(intptr_t)i);

        lv_obj_t *ico = lv_label_create(card);
        lv_label_set_text(ico, LV_SYMBOL_BLUETOOTH);
        lv_obj_set_style_text_color(ico, lv_color_hex(0x38BDF8), 0);

        lv_obj_t *nLbl = lv_label_create(card);
        lv_obj_set_flex_grow(nLbl, 1);
        lv_label_set_long_mode(nLbl, LV_LABEL_LONG_DOT);
        lv_label_set_text(nLbl, copy[i].name.c_str());
        lv_obj_set_style_text_color(nLbl, lv_color_hex(0xF8FAFC), 0);
        lv_obj_set_style_text_font(nLbl, &lv_font_montserrat_12, 0);

        lv_obj_t *rLbl = lv_label_create(card);
        lv_label_set_text_fmt(rLbl, "%d dBm", copy[i].rssi);
        lv_obj_set_style_text_color(rLbl, lv_color_hex(0x94A3B8), 0);
        lv_obj_set_style_text_font(rLbl, &lv_font_montserrat_12, 0);
    }
}

static void buildBtScreen() {
    scrBt = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scrBt, lv_color_hex(0x0F172A), 0);
    lv_obj_set_style_pad_all(scrBt, 0, 0);
    lv_obj_set_flex_flow(scrBt, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(scrBt, 0, 0);
    lv_obj_set_scrollable(scrBt, false);

    lv_obj_t *header = lv_obj_create(scrBt);
    lv_obj_set_size(header, SCREEN_WIDTH, 40);
    lv_obj_set_style_bg_color(header, lv_color_hex(0x1E293B), 0);
    lv_obj_set_style_radius(header, 0, 0);
    lv_obj_set_style_border_width(header, 0, 0);
    lv_obj_set_style_pad_hor(header, 8, 0);
    lv_obj_set_flex_flow(header, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(header, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(header, false);

    lv_obj_t *backBtn = lv_button_create(header);
    lv_obj_set_size(backBtn, 84, 26);
    lv_obj_set_style_bg_color(backBtn, lv_color_hex(0x334155), 0);
    lv_obj_set_style_radius(backBtn, 6, 0);
    lv_obj_set_style_shadow_width(backBtn, 0, 0);
    lv_obj_add_event_cb(backBtn, backToPlayerCb, LV_EVENT_CLICKED, nullptr);
    lv_obj_t *bLbl = lv_label_create(backBtn);
    lv_label_set_text(bLbl, LV_SYMBOL_LEFT " Lecteur");
    lv_obj_set_style_text_font(bLbl, &lv_font_montserrat_12, 0);
    lv_obj_center(bLbl);

    lv_obj_t *tLbl = lv_label_create(header);
    lv_label_set_text(tLbl, "Bluetooth");
    lv_obj_set_style_text_color(tLbl, lv_color_hex(0xF8FAFC), 0);
    lv_obj_set_style_text_font(tLbl, &lv_font_montserrat_16, 0);

    lv_obj_t *scanBtn = lv_button_create(header);
    lv_obj_set_size(scanBtn, 68, 26);
    lv_obj_set_style_bg_color(scanBtn, lv_color_hex(0x0284C7), 0);
    lv_obj_set_style_radius(scanBtn, 6, 0);
    lv_obj_set_style_shadow_width(scanBtn, 0, 0);
    lv_obj_add_event_cb(scanBtn, btScanCb, LV_EVENT_CLICKED, nullptr);
    lv_obj_t *sLbl = lv_label_create(scanBtn);
    lv_label_set_text(sLbl, LV_SYMBOL_REFRESH " Scan");
    lv_obj_set_style_text_font(sLbl, &lv_font_montserrat_12, 0);
    lv_obj_center(sLbl);

    lv_obj_t *subBar = lv_obj_create(scrBt);
    lv_obj_set_size(subBar, SCREEN_WIDTH, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(subBar, lv_color_hex(0x111827), 0);
    lv_obj_set_style_radius(subBar, 0, 0);
    lv_obj_set_style_border_width(subBar, 0, 0);
    lv_obj_set_style_pad_hor(subBar, 10, 0);
    lv_obj_set_style_pad_ver(subBar, 6, 0);
    lv_obj_set_flex_flow(subBar, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(subBar, 6, 0);
    lv_obj_set_scrollable(subBar, false);

    btStatusLbl = lv_label_create(subBar);
    lv_label_set_text(btStatusLbl, "Pret");
    lv_obj_set_style_text_color(btStatusLbl, lv_color_hex(0x94A3B8), 0);
    lv_obj_set_style_text_font(btStatusLbl, &lv_font_montserrat_12, 0);

    btQuickBtn = lv_button_create(subBar);
    lv_obj_set_size(btQuickBtn, lv_pct(100), 30);
    lv_obj_set_style_bg_color(btQuickBtn, lv_color_hex(0x065F46), 0);
    lv_obj_set_style_radius(btQuickBtn, 6, 0);
    lv_obj_set_style_shadow_width(btQuickBtn, 0, 0);
    lv_obj_add_event_cb(btQuickBtn, btQuickReconnectCb, LV_EVENT_CLICKED, nullptr);
    btQuickLbl = lv_label_create(btQuickBtn);
    lv_obj_set_style_text_font(btQuickLbl, &lv_font_montserrat_12, 0);
    lv_obj_center(btQuickLbl);
    if (bt_has_saved_device()) {
        lv_label_set_text_fmt(btQuickLbl, LV_SYMBOL_BLUETOOTH " Reconnecter : %s", bt_get_saved_name().c_str());
    } else {
        lv_obj_set_hidden(btQuickBtn, true);
    }

    btListCont = lv_obj_create(scrBt);
    lv_obj_set_width(btListCont, lv_pct(100));
    lv_obj_set_flex_grow(btListCont, 1);
    lv_obj_set_style_bg_opa(btListCont, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(btListCont, 0, 0);
    lv_obj_set_style_pad_all(btListCont, 8, 0);
    lv_obj_set_style_pad_row(btListCont, 6, 0);
    lv_obj_set_flex_flow(btListCont, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scroll_dir(btListCont, LV_DIR_VER);
}

void ui_init() {
    buildPlayerScreen();
    updateBtStatusUI();
    syncPlayerTrackUI();
}

void ui_loop() {
    if (pendingToPlayer) {
        pendingToPlayer = false;
        lv_obj_t *cur = lv_screen_active();
        lv_screen_load(scrPlayer);
        if (cur == scrTracks && scrTracks) {
            lv_obj_delete(scrTracks);
            scrTracks = nullptr;
            trackListCont = nullptr;
            tracksPageLbl = nullptr;
        }
        if (cur == scrBt && scrBt) {
            lv_obj_delete(scrBt);
            scrBt = nullptr;
            btListCont = nullptr;
            btStatusLbl = nullptr;
            btQuickBtn = nullptr;
            btQuickLbl = nullptr;
        }
    }

    if (pendingTogglePause) {
        pendingTogglePause = false;
        audio_toggle_pause();
    }

    if (pendingTrackIdx >= 0) {
        int idx = pendingTrackIdx;
        pendingTrackIdx = -1;
        audio_play_track(idx);
    }

    if (audio_get_state_version() != lastAudioVerShown) {
        syncPlayerTrackUI();
    }

    if (bt_consume_state_dirty()) {
        updateBtStatusUI();
    }

    uint32_t now = millis();
    if (scrBt && lv_screen_active() == scrBt && !display_is_touching() &&
        bt_get_state() != BT_STATE_CONNECTING && (now - lastBtUiRefreshMs >= 1500)) {
        if (bt_consume_list_dirty()) {
            lastBtUiRefreshMs = now;
            refreshBtListUI();
        }
    }

    if (audio_is_playing() && !audio_is_paused()) {
        uint32_t elapsedSec = audio_get_elapsed_sec();
        if (elapsedSec != lastPlayedSecShown) {
            lastPlayedSecShown = elapsedSec;
            lv_label_set_text(timeElapsedLbl, fmtTime(elapsedSec).c_str());

            const auto &pl = audio_get_playlist();
            int cur = audio_get_current_index();
            uint32_t totalSec = (cur >= 0 && cur < (int)pl.size()) ? pl[cur].durationSec : 0;
            if (totalSec > 0) {
                int pct = (int)(((uint64_t)elapsedSec * 1000ULL) / totalSec);
                lv_bar_set_value(progressBar, constrain(pct, 0, 1000), LV_ANIM_OFF);
            }
        }
    }
}