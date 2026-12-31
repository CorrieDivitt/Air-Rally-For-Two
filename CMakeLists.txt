cmake_minimum_required(VERSION 3.24)
project(AirRally2P LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")  # nothing extra to install
if(MSVC)
  add_compile_options(/W3 /utf-8)
  add_compile_definitions(_CRT_SECURE_NO_WARNINGS NOMINMAX)
endif()

add_executable(test_game tests/test_game.cpp src/game.cpp)
enable_testing()
add_test(NAME rules COMMAND test_game)
add_executable(test_twin tests/test_twin.cpp src/twin.cpp src/game.cpp)   # TRIAL: two shuttles
add_test(NAME twin COMMAND test_twin)
add_executable(test_net tests/test_net.cpp src/game.cpp src/net.cpp src/internet.cpp src/secret.cpp src/voice.cpp src/clips.cpp)
target_link_libraries(test_net PRIVATE ws2_32 iphlpapi bcrypt)
add_test(NAME network COMMAND test_net)

# SDL is not part of this repository. Point SDL_SOURCE at an SDL 3.4.10 source folder, or let CMake fetch it.
set(SDL_SOURCE "" CACHE PATH "Folder with the SDL 3.4.10 sources")
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
if(SDL_SOURCE)
  add_subdirectory("${SDL_SOURCE}" sdl EXCLUDE_FROM_ALL)
else()
  include(FetchContent)
  FetchContent_Declare(SDL3 GIT_REPOSITORY https://github.com/libsdl-org/SDL.git GIT_TAG release-3.4.10 GIT_SHALLOW TRUE)
  FetchContent_MakeAvailable(SDL3)
endif()

set(GAME_FILES src/main.cpp src/app_match.cpp src/app_menus.cpp src/app_lobby.cpp src/app_link.cpp src/app_voices.cpp src/app_calibrate.cpp src/app_controls.cpp src/app_tests.cpp
    src/game.cpp src/sound.cpp src/scene.cpp src/net.cpp src/internet.cpp src/secret.cpp src/voice.cpp src/talk.cpp src/clips.cpp
    src/twin.cpp src/app_twin.cpp src/pictures.cpp src/devices.cpp)
add_executable(air-rally ${GAME_FILES})
target_link_libraries(air-rally PRIVATE SDL3::SDL3-static ws2_32 iphlpapi bcrypt)

# The version for other players: no console window, asks for the disc by itself, without the test options in the menus.
add_executable(air-rally-friends WIN32 ${GAME_FILES} src/setup.cpp packaging/air-rally.manifest)
target_compile_definitions(air-rally-friends PRIVATE FOR_FRIENDS)
target_link_libraries(air-rally-friends PRIVATE SDL3::SDL3-static ws2_32 iphlpapi bcrypt)
target_link_options(air-rally-friends PRIVATE /ENTRY:mainCRTStartup)
set_target_properties(air-rally-friends PROPERTIES OUTPUT_NAME "Air Rally")

# See-Saw: the second stage, a program of its own.
add_executable(test_seesaw tests/test_seesaw.cpp src/seesaw_rules.cpp)
add_test(NAME seesaw COMMAND test_seesaw "${CMAKE_SOURCE_DIR}/build/import_seesaw")
# sound, net and json are Air Rally's, unchanged; game.cpp is linked for its Tempo and Song.
add_executable(see-saw src/seesaw_main.cpp src/seesaw_rules.cpp src/seesaw_scene.cpp src/game.cpp src/sound.cpp src/net.cpp src/internet.cpp
               src/secret.cpp src/voice.cpp src/clips.cpp)
target_link_libraries(see-saw PRIVATE SDL3::SDL3-static ws2_32 iphlpapi bcrypt)
