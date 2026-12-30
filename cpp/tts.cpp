#include "tts.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winhttp.h>

#include <filesystem>

#include "json_mini.hpp"

namespace {

constexpr const wchar_t* TTS_HOST = L"127.0.0.1";
constexpr INTERNET_PORT TTS_PORT = 5050;
HANDLE g_tts_process = nullptr;

std::filesystem::path get_exe_dir() {
    char buf[MAX_PATH]{};
    DWORD len = GetModuleFileNameA(nullptr, buf, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) return std::filesystem::current_path();
    return std::filesystem::path(buf).parent_path();
}

bool send_tts_request(const wchar_t* method, const wchar_t* path, const std::string& body) {
    HINTERNET session = WinHttpOpen(L"BoultTTS/1.0", WINHTTP_ACCESS_TYPE_NO_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) return false;

    WinHttpSetTimeouts(session, 500, 500, 2000, 5000);

    HINTERNET connect = WinHttpConnect(session, TTS_HOST, TTS_PORT, 0);
    if (!connect) {
        WinHttpCloseHandle(session);
        return false;
    }

    HINTERNET request = WinHttpOpenRequest(connect, method, path, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, 0);
    if (!request) {
        WinHttpCloseHandle(connect);
        WinHttpCloseHandle(session);
        return false;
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

    bool ok = sent && WinHttpReceiveResponse(request, nullptr);
    WinHttpCloseHandle(request);
    WinHttpCloseHandle(connect);
    WinHttpCloseHandle(session);
    return ok;
}

} // namespace

void ensure_tts_running() {
    if (is_tts_available() || g_tts_process != nullptr) return;

    std::filesystem::path exe_dir = get_exe_dir();
    std::filesystem::path root = std::filesystem::exists(exe_dir / "tts_server.py")
                                     ? exe_dir
                                     : exe_dir.parent_path();

    std::filesystem::path python_exe = root / ".venv" / "Scripts" / "python.exe";
    std::filesystem::path server_py = root / "tts_server.py";
    if (!std::filesystem::exists(python_exe) || !std::filesystem::exists(server_py)) {
        return;
    }

    std::string cmd = "\"" + python_exe.string() + "\" \"" + server_py.string() + "\"";
    STARTUPINFOA si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (CreateProcessA(
            nullptr,
            cmd.data(),
            nullptr,
            nullptr,
            FALSE,
            CREATE_NO_WINDOW,
            nullptr,
            root.string().c_str(),
            &si,
            &pi)) {
        CloseHandle(pi.hThread);
        g_tts_process = pi.hProcess;
    }
}

void stop_tts_if_owned() {
    if (g_tts_process != nullptr) {
        TerminateProcess(g_tts_process, 0);
        CloseHandle(g_tts_process);
        g_tts_process = nullptr;
    }
}

bool is_tts_available() {
    return send_tts_request(L"GET", L"/health", "");
}

bool speak_text(const std::string& text) {
    if (text.empty()) return false;
    json_mini::Value payload(json_mini::Object{{"text", text}});
    return send_tts_request(L"POST", L"/speak", json_mini::dump(payload));
}
