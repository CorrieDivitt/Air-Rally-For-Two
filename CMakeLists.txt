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
add_executable(test_net tests/test_net.cpp src/game.cpp src/net.cpp src/internet.cpp src/secret.cpp src/voice.cpp)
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

add_executable(air-rally src/main.cpp src/game.cpp src/sound.cpp src/scene.cpp src/net.cpp src/internet.cpp src/secret.cpp src/voice.cpp src/talk.cpp)
target_link_libraries(air-rally PRIVATE SDL3::SDL3-static ws2_32 iphlpapi bcrypt)

# The version for other players: no console window, asks for the disc by itself, without the test options in the menus.
add_executable(air-rally-friends WIN32 src/main.cpp src/setup.cpp src/game.cpp src/sound.cpp src/scene.cpp src/net.cpp src/internet.cpp src/secret.cpp
               src/voice.cpp src/talk.cpp packaging/air-rally.manifest)
target_compile_definitions(air-rally-friends PRIVATE FOR_FRIENDS)
target_link_libraries(air-rally-friends PRIVATE SDL3::SDL3-static ws2_32 iphlpapi bcrypt)
target_link_options(air-rally-friends PRIVATE /ENTRY:mainCRTStartup)
set_target_properties(air-rally-friends PROPERTIES OUTPUT_NAME "Air Rally")
