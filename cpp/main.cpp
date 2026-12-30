#include <algorithm>
#include <cctype>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "actions.hpp"
#include "llm.hpp"
#include "tts.hpp"
#include "voice.hpp"

namespace {

std::string trim(const std::string& s) {
    size_t start = 0;
    while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) ++start;
    size_t end = s.size();
    while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1]))) --end;
    return s.substr(start, end - start);
}

std::string to_lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

bool try_parse_direct_code(const std::string& input, std::vector<ToolCall>& out_calls) {
    std::string trimmed = trim(input);
    if (trimmed.empty()) return false;

    size_t sp = trimmed.find(' ');
    std::string code = (sp == std::string::npos) ? trimmed : trimmed.substr(0, sp);
    std::string arg_str = (sp == std::string::npos) ? "" : trim(trimmed.substr(sp + 1));

    const CommandMeta* meta = find_by_code(code);
    if (!meta) return false;

    json_mini::Object args;
    if (!arg_str.empty()) {
        if (meta->action_name == "open_target") {
            args["target"] = arg_str;
        } else if (meta->action_name == "close_apps") {
            json_mini::Array arr;
            std::stringstream ss(arg_str);
            std::string item;
            while (std::getline(ss, item, ',')) {
                std::string clean = trim(item);
                if (!clean.empty()) arr.emplace_back(clean);
            }
            args["app_names"] = std::move(arr);
        } else if (meta->action_name == "control_volume") {
            args["action"] = arg_str;
        } else if (meta->action_name == "shutdown_pc" || meta->action_name == "restart_pc") {
            try {
                args["delay_seconds"] = std::stoi(arg_str);
            } catch (...) {
            }
        }
    }

    out_calls.push_back(ToolCall{meta->action_name, json_mini::Value(std::move(args))});
    return true;
}

std::string spoken_phrase(const ToolCall& call) {
    if (call.name == "open_target") {
        std::string target = call.arguments.get("target").as_string("that");
        return "Opening " + target + ".";
    }
    if (call.name == "close_apps") return "Closing those apps.";
    if (call.name == "close_all_apps") return "Closing all open apps.";
    if (call.name == "shutdown_pc") return "Shutting down now.";
    if (call.name == "sleep_pc") return "Putting the PC to sleep.";
    if (call.name == "restart_pc") return "Restarting now.";
    if (call.name == "lock_screen") return "Locking the screen.";
    if (call.name == "control_volume") {
        std::string act = to_lower(call.arguments.get("action").as_string());
        if (act == "mute" || act == "toggle_mute") return "Muted.";
        if (act == "unmute") return "Unmuted.";
        if (act == "up") return "Turning volume up.";
        if (act == "down") return "Turning volume down.";
    }
    return "Done.";
}

void execute_plan(const std::vector<ToolCall>& calls, bool dry_run, bool auto_yes, bool tts_enabled,
                  const std::string& user_text = "", const std::string& llm_reply = "") {
    bool has_destructive = false;
    std::string action_summary;
    std::cout << "Planned actions:\n";
    for (size_t i = 0; i < calls.size(); ++i) {
        const CommandMeta* meta = find_by_action(calls[i].name);
        if (meta && meta->destructive) has_destructive = true;
        std::string formatted = format_tool_call(calls[i]);
        if (!action_summary.empty()) action_summary += ", ";
        action_summary += formatted;
        std::cout << "  " << (i + 1) << ". " << formatted << "\n";
    }

    if (has_destructive && !dry_run && !auto_yes) {
        std::string confirm_line = llm_reply.empty() ? "You sure you want me to do that?" : (llm_reply + " Go ahead?");
        if (tts_enabled) speak_text(confirm_line);
        std::cout << "Proceed with these actions? [y/N]: ";
        std::string ans;
        std::getline(std::cin, ans);
        std::string low = to_lower(trim(ans));
        if (low != "y" && low != "yes") {
            std::cout << "Cancelled.\n";
            if (tts_enabled) speak_text("Alright, cancelled.");
            return;
        }
    }

    for (const auto& call : calls) {
        std::string result = execute_action(call.name, call.arguments, dry_run);
        std::cout << "-> " << result << "\n";
    }

    std::string final_reply = llm_reply;
    if (final_reply.empty() && !user_text.empty()) {
        final_reply = generate_action_reply(user_text, action_summary);
    }
    if (!final_reply.empty()) {
        std::cout << final_reply << "\n";
        if (tts_enabled) speak_text(final_reply);
    } else if (tts_enabled && !calls.empty()) {
        speak_text(spoken_phrase(calls.front()));
    }
}

void handle_input(const std::string& text, bool dry_run, bool auto_yes, bool tts_enabled) {
    std::vector<ToolCall> direct_calls;
    if (try_parse_direct_code(text, direct_calls)) {
        execute_plan(direct_calls, dry_run, auto_yes, tts_enabled);
        return;
    }

    LlmResult res = parse_command(text);
    if (!res.tool_calls.empty()) {
        execute_plan(res.tool_calls, dry_run, auto_yes, tts_enabled, text, res.reply);
    } else if (!res.reply.empty()) {
        std::cout << res.reply << "\n";
        if (tts_enabled) speak_text(res.reply);
    } else {
        std::cout << "No matching command found.\n";
    }
}

void print_help() {
    std::cout << "Commands: /voice (speak), /tts (toggle voice output), /dry (toggle dry-run), exit\n";
    std::cout << "Codes:\n";
    for (const auto& cmd : get_command_registry()) {
        std::cout << "  " << cmd.code << " " << cmd.label << "\n";
    }
    std::cout << "Examples: 'open chrome', 'V1 mute', 'close everything and shut down'\n";
}

} // namespace

int main(int argc, char* argv[]) {
    bool voice_mode = false;
    bool dry_run = false;
    bool auto_yes = false;
    bool tts_enabled = true;
    std::string single_command;

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--voice") voice_mode = true;
        else if (arg == "--dry-run") dry_run = true;
        else if (arg == "--yes") auto_yes = true;
        else if (arg == "--no-tts") tts_enabled = false;
        else if ((arg == "-c" || arg == "--command") && i + 1 < argc) {
            single_command = argv[++i];
        }
    }

    if (tts_enabled && single_command.empty()) {
        ensure_tts_running();
    }

    try {
        ensure_ollama_running();
    } catch (const std::exception& ex) {
        std::cerr << "Error: " << ex.what() << "\n";
        stop_tts_if_owned();
        return 1;
    }

    if (!single_command.empty()) {
        try {
            handle_input(single_command, dry_run, auto_yes, tts_enabled && is_tts_available());
        } catch (const std::exception& ex) {
            std::cerr << "Error: " << ex.what() << "\n";
            return 1;
        }
        return 0;
    }

    std::cout << "Boult C++ Assistant ready (model: qwen2.5:3b, dry_run=" << (dry_run ? "true" : "false")
              << ", tts=" << (tts_enabled ? "on" : "off") << ")\n";
    std::cout << "Type a command, '/voice' to speak, '/tts' to toggle voice output, '/dry' to toggle dry-run, '/help' for codes, or 'exit' to quit.\n";

    while (true) {
        std::string user_text;
        if (voice_mode) {
            std::cout << "\nPress Enter to speak (or type a command / 'exit'): ";
            std::string line;
            if (!std::getline(std::cin, line)) break;
            line = trim(line);
            if (line.empty()) {
                user_text = listen_once();
                if (user_text.empty()) continue;
            } else {
                user_text = line;
            }
        } else {
            std::cout << "\n> ";
            if (!std::getline(std::cin, user_text)) break;
            user_text = trim(user_text);
        }

        if (user_text.empty()) continue;
        std::string low = to_lower(user_text);
        if (low == "exit" || low == "quit" || low == "/exit" || low == "/quit") {
            std::cout << "Bye.\n";
            break;
        }
        if (low == "/dry" || low == "/dry-run") {
            dry_run = !dry_run;
            std::cout << "dry_run is now " << (dry_run ? "true" : "false") << "\n";
            continue;
        }
        if (low == "/tts") {
            tts_enabled = !tts_enabled;
            if (tts_enabled && !is_tts_available()) {
                std::cout << "TTS server not reachable at http://127.0.0.1:5050 (run tts_server.py first).\n";
                tts_enabled = false;
            } else {
                std::cout << "tts is now " << (tts_enabled ? "on" : "off") << "\n";
            }
            continue;
        }
        if (low == "/voice" || low == "v") {
            std::string spoken = listen_once();
            if (!spoken.empty()) {
                try {
                    handle_input(spoken, dry_run, auto_yes, tts_enabled);
                } catch (const std::exception& ex) {
                    std::cerr << "Error: " << ex.what() << "\n";
                }
            }
            continue;
        }
        if (low == "/help") {
            print_help();
            continue;
        }

        try {
            handle_input(user_text, dry_run, auto_yes, tts_enabled);
        } catch (const std::exception& ex) {
            std::cerr << "Error: " << ex.what() << "\n";
        }
    }

    stop_tts_if_owned();
    return 0;
}

