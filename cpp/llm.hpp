#pragma once

#include <string>
#include <vector>

#include "actions.hpp"

struct LlmResult {
    std::vector<ToolCall> tool_calls;
    std::string reply;
};

void ensure_ollama_running();
LlmResult parse_command(const std::string& user_text);
std::string generate_action_reply(const std::string& user_text, const std::string& action_summary);
