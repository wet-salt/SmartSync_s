#pragma once

#include <Arduino.h>

bool audio_player_init();
bool audio_player_is_ready();
bool audio_player_is_playing();
bool audio_player_is_enabled();
void audio_player_set_enabled(bool enabled);
void audio_player_play_test_tone(uint16_t frequency_hz = 880, uint16_t duration_ms = 450);
void audio_player_play_prompt(const char* text);
bool audio_player_play_file(const char* path, const char* format);
void audio_player_stop();

// Read microphone PCM from the ES8311 full-duplex I2S bus. The codec provides
// one microphone in the left slot; this helper returns mono 16-bit samples.
size_t audio_player_read_microphone(int16_t* samples, size_t max_samples);

typedef void (*audio_playback_cb_t)(bool success, const char* error_code);
void audio_player_set_playback_callback(audio_playback_cb_t callback);


