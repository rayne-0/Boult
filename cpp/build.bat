@echo off
where g++ >nul 2>nul
if %ERRORLEVEL%==0 (
    g++ -std=c++17 -O2 -static main.cpp actions.cpp llm.cpp tts.cpp voice.cpp -o boult.exe -lwinhttp -luser32 -lshell32
    exit /b %ERRORLEVEL%
)

where cl >nul 2>nul
if %ERRORLEVEL%==0 (
    cl /std:c++17 /EHsc /O2 main.cpp actions.cpp llm.cpp tts.cpp voice.cpp /Fe:boult.exe winhttp.lib user32.lib shell32.lib
    exit /b %ERRORLEVEL%
)

echo No C++ compiler (g++ or cl) found in PATH.
exit /b 1

