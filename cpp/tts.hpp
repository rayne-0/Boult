#pragma once

#include <string>

void ensure_tts_running();
void stop_tts_if_owned();
bool is_tts_available();
bool speak_text(const std::string& text);
