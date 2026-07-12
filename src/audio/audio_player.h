#pragma once

#include <Arduino.h>

bool audio_player_init();
bool audio_player_is_ready();
void audio_player_play_test_tone(uint16_t frequency_hz = 880, uint16_t duration_ms = 450);
void audio_player_play_prompt(const char* text);


