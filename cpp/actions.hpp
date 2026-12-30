#pragma once

#include <string>
#include <vector>

#include "json_mini.hpp"

struct CommandMeta {
    std::string code;
    std::string label;
    std::string action_name;
    bool destructive;
};

struct ToolCall {
    std::string name;
    json_mini::Value arguments;
};

const std::vector<CommandMeta>& get_command_registry();
const CommandMeta* find_by_action(const std::string& action_name);
const CommandMeta* find_by_code(const std::string& code);

std::string format_tool_call(const ToolCall& call);
std::string execute_action(const std::string& action_name, const json_mini::Value& args, bool dry_run);
json_mini::Value build_tools_schema();

