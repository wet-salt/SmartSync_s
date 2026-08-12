#pragma once

#include <Arduino.h>

bool audio_player_init();
bool audio_player_is_ready();
bool audio_player_microphone_is_ready();
size_t audio_player_read_microphone(int16_t* samples, size_t max_samples);
size_t audio_player_write_pcm_mono(const int16_t* samples, size_t sample_count);
void audio_player_play_test_tone(uint16_t frequency_hz = 880, uint16_t duration_ms = 450);
void audio_player_play_prompt(const char* text);

void audio_player_set_volume(uint8_t percent);
uint8_t audio_player_get_volume();
void audio_player_set_muted(bool muted);
bool audio_player_is_muted();
bool audio_player_toggle_muted();
