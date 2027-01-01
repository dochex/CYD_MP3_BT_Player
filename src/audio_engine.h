#pragma once

#include "config.h"

void audio_init();
void audio_loop();

bool audio_play_track(int idx);
void audio_stop();
void audio_toggle_pause();

bool audio_is_playing();
bool audio_is_paused();
bool audio_is_sd_mounted();
int  audio_get_current_index();
uint32_t audio_get_elapsed_sec();
uint32_t audio_get_state_version();
const char* audio_get_last_error();
const std::vector<TrackItem>& audio_get_playlist();

// Appelée par bt_manager pour lire les échantillons stéréo 44,1 kHz
int32_t audio_read_bt_frames(void *destFrames, int32_t frameCount);

// Diagnostics
uint32_t audio_get_ring_used();
uint32_t audio_get_underruns();