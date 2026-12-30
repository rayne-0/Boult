#include "llm.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winhttp.h>

#include <cstdlib>
#include <filesystem>
#include <stdexcept>
#include <string>

namespace {

constexpr const char* MODEL_NAME = "qwen2.5:3b";
constexpr const wchar_t* OLLAMA_HOST = L"localhost";
constexpr INTERNET_PORT OLLAMA_PORT = 11434;

std::vector<std::pair<std::string, std::string>>& chat_history() {
    static std::vector<std::pair<std::string, std::string>> history;
    return history;
}

void push_history(const std::string& role, const std::string& content) {
    auto& h = chat_history();
    h.emplace_back(role, content);
    if (h.size() > 6) {
        h.erase(h.begin(), h.begin() + static_cast<ptrdiff_t>(h.size() - 6));
    }
}

const char* BASE_SYSTEM_PROMPT =
    "You are Boult, a chill, casual desktop buddy on Windows. "
    "Talk like a laid-back human friend in 1 short sentence—never sound like a customer-service bot "
    "(never say 'How can I assist you', 'Certainly', or 'As an AI'). No markdown, no file extensions like .exe. "
    "When the user asks to do something on the PC, map it to the matching tool call(s) in order.";

std::string http_request(const wchar_t* method, const wchar_t* path, const std::string& body) {
    HINTERNET session = WinHttpOpen(L"BoultCpp/1.0", WINHTTP_ACCESS_TYPE_NO_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) throw std::runtime_error("WinHttpOpen failed");

    WinHttpSetTimeouts(session, 2000, 2000, 5000, 60000);

    HINTERNET connect = WinHttpConnect(session, OLLAMA_HOST, OLLAMA_PORT, 0);
    if (!connect) {
        WinHttpCloseHandle(session);
        throw std::runtime_error("WinHttpConnect failed");
    }

    HINTERNET request = WinHttpOpenRequest(connect, method, path, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, 0);
    if (!request) {
        WinHttpCloseHandle(connect);
        WinHttpCloseHandle(session);
        throw std::runtime_error("WinHttpOpenRequest failed");
    }

    const wchar_t* headers = body.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : L"Content-Type: application/json\r\n";
    BOOL sent = WinHttpSendRequest(
        request,
        headers,
        body.empty() ? 0 : static_cast<DWORD>(-1),
        body.empty() ? WINHTTP_NO_REQUEST_DATA : const_cast<char*>(body.data()),
        static_cast<DWORD>(body.size()),
        static_cast<DWORD>(body.size()),
        0);

    if (!sent || !WinHttpReceiveResponse(request, nullptr)) {
        WinHttpCloseHandle(request);
        WinHttpCloseHandle(connect);
        WinHttpCloseHandle(session);
        throw std::runtime_error("HTTP request to Ollama failed");
    }

    std::string response;
    DWORD available = 0;
    while (WinHttpQueryDataAvailable(request, &available) && available > 0) {
        std::string chunk(available, '\0');
        DWORD read = 0;
        if (WinHttpReadData(request, chunk.data(), available, &read) && read > 0) {
            response.append(chunk.data(), read);
        }
    }

    WinHttpCloseHandle(request);
    WinHttpCloseHandle(connect);
    WinHttpCloseHandle(session);
    return response;
}

bool is_ollama_up() {
    try {
        std::string res = http_request(L"GET", L"/api/tags", "");
        return !res.empty();
    } catch (...) {
        return false;
    }
}

} // namespace

void ensure_ollama_running() {
    if (is_ollama_up()) return;

    char local_app_data[MAX_PATH]{};
    std::string cmd = "ollama serve";
    if (GetEnvironmentVariableA("LOCALAPPDATA", local_app_data, MAX_PATH) > 0) {
        std::string candidate = std::string(local_app_data) + "\\Programs\\Ollama\\ollama.exe";
        if (std::filesystem::exists(candidate)) {
            cmd = "\"" + candidate + "\" serve";
        }
    }

    STARTUPINFOA si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (CreateProcessA(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }

    for (int i = 0; i < 15; ++i) {
        Sleep(500);
        if (is_ollama_up()) return;
    }

    throw std::runtime_error("Could not connect to or start Ollama at http://localhost:11434.");
}

LlmResult parse_command(const std::string& user_text) {
    using namespace json_mini;

    Array messages;
    messages.emplace_back(Object{{"role", "system"}, {"content", BASE_SYSTEM_PROMPT}});
    for (const auto& [role, content] : chat_history()) {
        messages.emplace_back(Object{{"role", role}, {"content", content}});
    }
    messages.emplace_back(Object{{"role", "user"}, {"content", user_text}});

    Value payload(Object{
        {"model", MODEL_NAME},
        {"stream", false},
        {"messages", Value(std::move(messages))},
        {"tools", build_tools_schema()},
        {"options", Value(Object{{"temperature", 0.7}, {"num_ctx", 2048}})},
    });

    std::string raw = http_request(L"POST", L"/api/chat", dump(payload));
    Value json_resp = parse(raw);
    const Value& msg = json_resp.get("message");

    LlmResult result;
    result.reply = msg.get("content").as_string();

    for (const auto& call : msg.get("tool_calls").as_array()) {
        const Value& fn = call.get("function");
        std::string name = fn.get("name").as_string();
        if (!name.empty()) {
            result.tool_calls.push_back(ToolCall{name, fn.get("arguments")});
        }
    }

    push_history("user", user_text);
    if (!result.reply.empty()) {
        push_history("assistant", result.reply);
    }

    return result;
}

std::string generate_action_reply(const std::string& user_text, const std::string& action_summary) {
    using namespace json_mini;

    Array messages;
    messages.emplace_back(Object{
        {"role", "system"},
        {"content",
         "You are Boult, a chill, casual desktop buddy on Windows. "
         "Reply in 1 short, natural spoken sentence (no markdown, no .exe) confirming what you just did. "
         "Never sound robotic or formal."},
    });
    messages.emplace_back(Object{
        {"role", "user"},
        {"content", "User said: \"" + user_text + "\". You just ran: " + action_summary + ". Give a quick casual reply."},
    });

    Value payload(Object{
        {"model", MODEL_NAME},
        {"stream", false},
        {"messages", Value(std::move(messages))},
        {"options", Value(Object{{"temperature", 0.75}, {"num_ctx", 1024}, {"num_predict", 40}})},
    });

    try {
        std::string raw = http_request(L"POST", L"/api/chat", dump(payload));
        std::string reply = parse(raw).get("message").get("content").as_string();
        if (!reply.empty()) {
            push_history("assistant", reply);
        }
        return reply;
    } catch (...) {
        return "";
    }
}

