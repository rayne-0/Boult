#include "voice.hpp"

#include <cstdio>
#include <iostream>
#include <string>

std::string listen_once() {
    std::cout << "Listening... (speak now)\n";

    const char* ps_cmd =
        "powershell -NoProfile -Command \""
        "Add-Type -AssemblyName System.Speech; "
        "$rec = New-Object System.Speech.Recognition.SpeechRecognitionEngine; "
        "$rec.LoadGrammar((New-Object System.Speech.Recognition.DictationGrammar)); "
        "$rec.SetInputToDefaultAudioDevice(); "
        "$res = $rec.Recognize([TimeSpan]::FromSeconds(8)); "
        "if ($res) { Write-Output $res.Text }\"";

    FILE* pipe = _popen(ps_cmd, "r");
    if (!pipe) {
        std::cout << "Failed to start Windows speech recognizer.\n";
        return "";
    }

    std::string output;
    char buffer[256];
    while (fgets(buffer, sizeof(buffer), pipe) != nullptr) {
        output += buffer;
    }
    _pclose(pipe);

    while (!output.empty() && (output.back() == '\n' || output.back() == '\r' || output.back() == ' ')) {
        output.pop_back();
    }

    if (output.empty()) {
        std::cout << "No speech detected.\n";
    } else {
        std::cout << "Heard: " << output << "\n";
    }
    return output;
}

