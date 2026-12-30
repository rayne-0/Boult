cmake_minimum_required(VERSION 3.16)
project(boult LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(boult
    main.cpp
    actions.cpp
    llm.cpp
    tts.cpp
    voice.cpp
)

target_link_libraries(boult PRIVATE
    winhttp
    user32
    shell32
)

