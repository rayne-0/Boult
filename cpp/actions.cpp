#include "actions.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#include <tlhelp32.h>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <map>
#include <set>
#include <sstream>

namespace {

std::string to_lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

std::string trim(const std::string& s) {
    size_t start = 0;
    while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) ++start;
    size_t end = s.size();
    while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1]))) --end;
    return s.substr(start, end - start);
}

const std::map<std::string, std::string>& app_aliases() {
    static const std::map<std::string, std::string> aliases = {
        {"chrome", "chrome.exe"},
        {"google chrome", "chrome.exe"},
        {"edge", "msedge.exe"},
        {"firefox", "firefox.exe"},
        {"notepad", "notepad.exe"},
        {"calculator", "calc.exe"},
        {"calc", "calc.exe"},
        {"explorer", "explorer.exe"},
        {"file explorer", "explorer.exe"},
        {"cmd", "cmd.exe"},
        {"terminal", "wt.exe"},
        {"powershell", "powershell.exe"},
        {"vscode", "code"},
        {"vs code", "code"},
        {"code", "code"},
        {"spotify", "spotify.exe"},
        {"discord", "discord.exe"},
        {"vlc", "vlc.exe"},
        {"paint", "mspaint.exe"},
        {"task manager", "taskmgr.exe"},
    };
    return aliases;
}

const std::set<std::string>& protected_processes() {
    static const std::set<std::string> procs = {
        "explorer.exe", "ollama.exe", "ollama app.exe", "cmd.exe",
        "powershell.exe", "pwsh.exe", "windowsterminal.exe", "wt.exe",
        "code.exe", "conhost.exe", "dwm.exe", "csrss.exe",
        "winlogon.exe", "services.exe", "lsass.exe", "svchost.exe",
        "textinputhost.exe", "boult.exe",
    };
    return procs;
}

BOOL CALLBACK enum_windows_proc(HWND hwnd, LPARAM lparam) {
    if (IsWindowVisible(hwnd) && GetWindowTextLengthW(hwnd) > 0) {
        DWORD pid = 0;
        GetWindowThreadProcessId(hwnd, &pid);
        if (pid != 0) {
            reinterpret_cast<std::set<DWORD>*>(lparam)->insert(pid);
        }
    }
    return TRUE;
}

std::set<DWORD> get_visible_window_pids() {
    std::set<DWORD> pids;
    EnumWindows(enum_windows_proc, reinterpret_cast<LPARAM>(&pids));
    return pids;
}

std::string join_names(const std::set<std::string>& names) {
    std::string out;
    for (const auto& n : names) {
        if (!out.empty()) out += ", ";
        out += n;
    }
    return out;
}

std::string resolve_env_path(const char* var_name, const std::string& suffix = "") {
    char buf[MAX_PATH]{};
    DWORD len = GetEnvironmentVariableA(var_name, buf, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) return "";
    return std::string(buf) + suffix;
}

std::string find_installed_app(const std::string& query) {
    std::string q = to_lower(trim(query));
    if (q.size() > 4 && q.substr(q.size() - 4) == ".exe") {
        q = q.substr(0, q.size() - 4);
    }
    if (q.empty()) return "";

    std::vector<std::filesystem::path> shortcut_dirs = {
        resolve_env_path("APPDATA", "\\Microsoft\\Windows\\Start Menu\\Programs"),
        resolve_env_path("PROGRAMDATA", "\\Microsoft\\Windows\\Start Menu\\Programs"),
        resolve_env_path("USERPROFILE", "\\Desktop"),
        resolve_env_path("PUBLIC", "\\Desktop"),
    };

    std::string partial_match;
    std::error_code ec;

    // 1. Search Start Menu & Desktop shortcuts (.lnk / .exe / .appref-ms)
    for (const auto& dir : shortcut_dirs) {
        if (dir.empty() || !std::filesystem::exists(dir, ec)) continue;
        for (const auto& entry : std::filesystem::recursive_directory_iterator(
                 dir, std::filesystem::directory_options::skip_permission_denied, ec)) {
            if (!entry.is_regular_file(ec)) continue;
            std::string ext = to_lower(entry.path().extension().string());
            if (ext != ".lnk" && ext != ".exe" && ext != ".appref-ms" && ext != ".url") continue;

            std::string stem = to_lower(entry.path().stem().string());
            if (stem.find("uninstall") != std::string::npos) continue;
            if (stem == q) return entry.path().string();
            if (partial_match.empty() && stem.find(q) != std::string::npos) {
                partial_match = entry.path().string();
            }
        }
    }
    if (!partial_match.empty()) return partial_match;

    // 2. Search top-level / 2-level app folders in AppData, LocalAppData, Program Files
    std::vector<std::filesystem::path> app_roots = {
        resolve_env_path("APPDATA"),
        resolve_env_path("LOCALAPPDATA", "\\Programs"),
        resolve_env_path("LOCALAPPDATA"),
        resolve_env_path("ProgramFiles"),
        resolve_env_path("ProgramFiles(x86)"),
    };

    for (const auto& root : app_roots) {
        if (root.empty() || !std::filesystem::exists(root, ec)) continue;
        for (const auto& sub : std::filesystem::directory_iterator(
                 root, std::filesystem::directory_options::skip_permission_denied, ec)) {
            if (!sub.is_directory(ec)) continue;
            std::string folder = to_lower(sub.path().filename().string());
            if (folder.find(q) == std::string::npos) continue;

            for (const auto& file : std::filesystem::recursive_directory_iterator(
                     sub.path(), std::filesystem::directory_options::skip_permission_denied, ec)) {
                if (!file.is_regular_file(ec)) continue;
                if (to_lower(file.path().extension().string()) != ".exe") continue;
                std::string stem = to_lower(file.path().stem().string());
                if (stem.find("unins") != std::string::npos || stem.find("update") != std::string::npos) continue;
                if (stem == q) return file.path().string();
                if (partial_match.empty() && stem.find(q) != std::string::npos) {
                    partial_match = file.path().string();
                }
            }
        }
    }
    return partial_match;
}

bool shell_launch(const std::string& target) {
    HINSTANCE res = ShellExecuteA(nullptr, "open", target.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    return reinterpret_cast<INT_PTR>(res) > 32;
}

std::string open_target(const std::string& target, bool dry_run) {
    std::string cleaned = trim(target);
    std::string lower = to_lower(cleaned);

    bool is_url = lower.rfind("http://", 0) == 0 || lower.rfind("https://", 0) == 0 ||
                  (cleaned.find('.') != std::string::npos &&
                   cleaned.find(' ') == std::string::npos &&
                   !std::filesystem::exists(cleaned));
    if (is_url) {
        std::string url = (lower.rfind("http://", 0) == 0 || lower.rfind("https://", 0) == 0)
                              ? cleaned
                              : "https://" + cleaned;
        if (dry_run) return "[dry-run] Would open URL: " + url;
        return shell_launch(url) ? ("Opened URL: " + url) : ("Failed to open URL: " + url);
    }

    if (std::filesystem::exists(cleaned)) {
        if (dry_run) return "[dry-run] Would open path: " + cleaned;
        return shell_launch(cleaned) ? ("Opened path: " + cleaned) : ("Failed to open path: " + cleaned);
    }

    const auto& aliases = app_aliases();
    auto it = aliases.find(lower);
    std::string cmd = (it != aliases.end()) ? it->second : cleaned;
    if (dry_run) return "[dry-run] Would launch app: " + cmd;

    if (shell_launch(cmd)) {
        return "Launched: " + cmd;
    }

    std::string resolved = find_installed_app(cleaned);
    if (!resolved.empty() && shell_launch(resolved)) {
        return "Launched: " + resolved;
    }

    return "Could not find or launch: " + cleaned;
}

std::string close_apps(const std::vector<std::string>& app_names, bool dry_run) {
    if (app_names.empty()) return "No application names provided.";

    const auto& aliases = app_aliases();
    std::vector<std::string> targets;
    for (const auto& name : app_names) {
        std::string low = to_lower(trim(name));
        auto it = aliases.find(low);
        targets.push_back(it != aliases.end() ? it->second : low);
    }

    DWORD current_pid = GetCurrentProcessId();
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return "Failed to enumerate processes.";

    PROCESSENTRY32 pe{};
    pe.dwSize = sizeof(pe);
    std::vector<DWORD> matched_pids;
    std::set<std::string> matched_names;

    if (Process32First(snap, &pe)) {
        do {
            if (pe.th32ProcessID == current_pid) continue;
            std::string pname = to_lower(pe.szExeFile);
            if (protected_processes().count(pname)) continue;
            for (const auto& t : targets) {
                if (pname.find(t) != std::string::npos) {
                    matched_pids.push_back(pe.th32ProcessID);
                    matched_names.insert(pe.szExeFile);
                    break;
                }
            }
        } while (Process32Next(snap, &pe));
    }
    CloseHandle(snap);

    if (matched_pids.empty()) return "No matching running apps found.";
    std::string joined = join_names(matched_names);
    if (dry_run) {
        return "[dry-run] Would close " + std::to_string(matched_pids.size()) + " process(es): " + joined;
    }

    int closed = 0;
    for (DWORD pid : matched_pids) {
        HANDLE h = OpenProcess(PROCESS_TERMINATE, FALSE, pid);
        if (h) {
            if (TerminateProcess(h, 0)) ++closed;
            CloseHandle(h);
        }
    }
    return "Closed " + std::to_string(closed) + " process(es): " + joined;
}

std::string close_all_apps(bool dry_run) {
    std::set<DWORD> visible = get_visible_window_pids();
    DWORD current_pid = GetCurrentProcessId();

    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return "Failed to enumerate processes.";

    PROCESSENTRY32 pe{};
    pe.dwSize = sizeof(pe);
    std::vector<DWORD> to_close;
    std::set<std::string> names;

    if (Process32First(snap, &pe)) {
        do {
            if (pe.th32ProcessID == current_pid || !visible.count(pe.th32ProcessID)) continue;
            std::string pname = to_lower(pe.szExeFile);
            if (protected_processes().count(pname)) continue;
            to_close.push_back(pe.th32ProcessID);
            names.insert(pe.szExeFile);
        } while (Process32Next(snap, &pe));
    }
    CloseHandle(snap);

    if (to_close.empty()) return "No open user applications found to close.";
    std::string joined = join_names(names);
    if (dry_run) {
        return "[dry-run] Would close all open apps (" + std::to_string(to_close.size()) + "): " + joined;
    }

    int closed = 0;
    for (DWORD pid : to_close) {
        HANDLE h = OpenProcess(PROCESS_TERMINATE, FALSE, pid);
        if (h) {
            if (TerminateProcess(h, 0)) ++closed;
            CloseHandle(h);
        }
    }
    return "Closed " + std::to_string(closed) + " app(s): " + joined;
}

std::string run_detached(const std::string& cmd) {
    STARTUPINFOA si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::string mutable_cmd = cmd;
    if (CreateProcessA(nullptr, mutable_cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return "";
    }
    return "Failed to launch command: " + cmd;
}

std::string shutdown_pc(int delay_seconds, bool dry_run) {
    int delay = std::max(0, delay_seconds);
    if (dry_run) return "[dry-run] Would shut down PC in " + std::to_string(delay) + "s";
    run_detached("shutdown /s /t " + std::to_string(delay));
    return "Shutting down PC in " + std::to_string(delay) + " seconds.";
}

std::string restart_pc(int delay_seconds, bool dry_run) {
    int delay = std::max(0, delay_seconds);
    if (dry_run) return "[dry-run] Would restart PC in " + std::to_string(delay) + "s";
    run_detached("shutdown /r /t " + std::to_string(delay));
    return "Restarting PC in " + std::to_string(delay) + " seconds.";
}

std::string sleep_pc(bool dry_run) {
    if (dry_run) return "[dry-run] Would put PC to sleep";
    run_detached("rundll32.exe powrprof.dll,SetSuspendState 0,1,0");
    return "Putting PC to sleep.";
}

std::string lock_screen(bool dry_run) {
    if (dry_run) return "[dry-run] Would lock the screen";
    LockWorkStation();
    return "Screen locked.";
}

std::string control_volume(const std::string& action, int steps, bool dry_run) {
    std::string act = to_lower(trim(action));
    BYTE vk = 0;
    if (act == "mute" || act == "unmute" || act == "toggle_mute") vk = VK_VOLUME_MUTE;
    else if (act == "down") vk = VK_VOLUME_DOWN;
    else if (act == "up") vk = VK_VOLUME_UP;
    else return "Unknown volume action '" + action + "'. Use: up, down, mute, unmute.";

    int count = (vk == VK_VOLUME_MUTE) ? 1 : std::clamp(steps, 1, 25);
    if (dry_run) {
        return "[dry-run] Would adjust volume: " + act + " (x" + std::to_string(count) + ")";
    }

    for (int i = 0; i < count; ++i) {
        keybd_event(vk, 0, 0, 0);
        keybd_event(vk, 0, KEYEVENTF_KEYUP, 0);
    }
    return "Volume action executed: " + act + (count > 1 ? " (" + std::to_string(count) + " steps)" : "");
}

} // namespace

const std::vector<CommandMeta>& get_command_registry() {
    static const std::vector<CommandMeta> registry = {
        {"O1", "Open", "open_target", false},
        {"C1", "Close Apps", "close_apps", true},
        {"C2", "Close All", "close_all_apps", true},
        {"S1", "Shutdown", "shutdown_pc", true},
        {"S2", "Sleep", "sleep_pc", true},
        {"R1", "Restart", "restart_pc", true},
        {"L1", "Lock", "lock_screen", false},
        {"V1", "Volume", "control_volume", false},
    };
    return registry;
}

const CommandMeta* find_by_action(const std::string& action_name) {
    for (const auto& cmd : get_command_registry()) {
        if (cmd.action_name == action_name) return &cmd;
    }
    return nullptr;
}

const CommandMeta* find_by_code(const std::string& code) {
    std::string upper = code;
    std::transform(upper.begin(), upper.end(), upper.begin(), [](unsigned char c) {
        return static_cast<char>(std::toupper(c));
    });
    for (const auto& cmd : get_command_registry()) {
        if (cmd.code == upper) return &cmd;
    }
    return nullptr;
}

std::string format_tool_call(const ToolCall& call) {
    const CommandMeta* meta = find_by_action(call.name);
    std::string prefix = meta ? (meta->code + " " + meta->label) : ("?? " + call.name);
    if (call.arguments.is_object() && !call.arguments.as_object().empty()) {
        return prefix + " " + json_mini::dump(call.arguments);
    }
    return prefix;
}

std::string execute_action(const std::string& action_name, const json_mini::Value& args, bool dry_run) {
    if (action_name == "open_target") {
        return open_target(args.get("target").as_string(), dry_run);
    }
    if (action_name == "close_apps") {
        std::vector<std::string> names;
        for (const auto& item : args.get("app_names").as_array()) {
            if (item.is_string()) names.push_back(item.as_string());
        }
        return close_apps(names, dry_run);
    }
    if (action_name == "close_all_apps") {
        return close_all_apps(dry_run);
    }
    if (action_name == "shutdown_pc") {
        return shutdown_pc(args.get("delay_seconds").as_int(5), dry_run);
    }
    if (action_name == "restart_pc") {
        return restart_pc(args.get("delay_seconds").as_int(5), dry_run);
    }
    if (action_name == "sleep_pc") {
        return sleep_pc(dry_run);
    }
    if (action_name == "lock_screen") {
        return lock_screen(dry_run);
    }
    if (action_name == "control_volume") {
        return control_volume(args.get("action").as_string(), args.get("steps").as_int(5), dry_run);
    }
    return "Unknown action: " + action_name;
}

json_mini::Value build_tools_schema() {
    using namespace json_mini;
    auto make_tool = [](const std::string& name, const std::string& desc, Object props, Array req = {}) {
        Object params{
            {"type", "object"},
            {"properties", Value(std::move(props))},
        };
        if (!req.empty()) params["required"] = Value(std::move(req));
        return Value(Object{
            {"type", "function"},
            {"function", Value(Object{
                {"name", name},
                {"description", desc},
                {"parameters", Value(std::move(params))},
            })},
        });
    };

    return Value(Array{
        make_tool("open_target", "[O1 Open] Open an app, website URL, or local folder/file path.",
                  Object{{"target", Value(Object{{"type", "string"}, {"description", "App name, URL, or path."}})}},
                  Array{"target"}),
        make_tool("close_apps", "[C1 Close Apps] Close specific running applications by name.",
                  Object{{"app_names", Value(Object{{"type", "array"}, {"items", Value(Object{{"type", "string"}})}})}},
                  Array{"app_names"}),
        make_tool("close_all_apps", "[C2 Close All] Close all currently open user applications.", Object{}),
        make_tool("shutdown_pc", "[S1 Shutdown] Shut down the computer.",
                  Object{{"delay_seconds", Value(Object{{"type", "integer"}})}}),
        make_tool("sleep_pc", "[S2 Sleep] Put the computer to sleep.", Object{}),
        make_tool("restart_pc", "[R1 Restart] Restart the computer.",
                  Object{{"delay_seconds", Value(Object{{"type", "integer"}})}}),
        make_tool("lock_screen", "[L1 Lock] Lock the computer screen.", Object{}),
        make_tool("control_volume", "[V1 Volume] Control system volume: up, down, mute, or unmute.",
                  Object{
                      {"action", Value(Object{{"type", "string"}, {"enum", Value(Array{"up", "down", "mute", "unmute"})}})},
                      {"steps", Value(Object{{"type", "integer"}})},
                  },
                  Array{"action"}),
    });
}

