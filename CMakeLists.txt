cmake_minimum_required(VERSION 3.20)
project(cs2-wraith VERSION 1.48.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
    add_compile_options(/W4 /permissive- /utf-8)
    add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
endif()
add_compile_definitions(CS2_WRAITH_VERSION="${PROJECT_VERSION}")

add_executable(cs2-wraith WIN32
    src/main.cpp
    src/config.cpp
    src/offsets.cpp
    src/process.cpp
    src/game_window.cpp
    src/entities.cpp
    src/esp_render.cpp
    src/overlay.cpp
    src/update.cpp
    src/agent.cpp
)
target_include_directories(cs2-wraith PRIVATE src third_party)
target_link_libraries(cs2-wraith PRIVATE user32 gdi32 gdiplus winmm winhttp bcrypt)

add_custom_command(TARGET cs2-wraith POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_SOURCE_DIR}/offsets.json"
            "$<TARGET_FILE_DIR:cs2-wraith>/offsets.json"
    COMMENT "Copying offsets.json next to cs2-wraith.exe"
)

enable_testing()
add_executable(cs2-wraith-tests
    tests/selftest.cpp
    src/config.cpp
    src/offsets.cpp
    src/game_window.cpp
    src/update.cpp
    src/agent.cpp
)
target_include_directories(cs2-wraith-tests PRIVATE src third_party)
target_link_libraries(cs2-wraith-tests PRIVATE winhttp bcrypt ws2_32)
if(MSVC)
    # The selftest keeps many Snapshot objects on the stack; give it room.
    target_link_options(cs2-wraith-tests PRIVATE /STACK:4194304)
endif()
add_test(NAME selftest COMMAND cs2-wraith-tests "${CMAKE_SOURCE_DIR}")

add_executable(cs2-wraith-preview
    tests/preview.cpp
    src/esp_render.cpp
)
target_include_directories(cs2-wraith-preview PRIVATE src third_party)
target_link_libraries(cs2-wraith-preview PRIVATE gdi32 gdiplus)
