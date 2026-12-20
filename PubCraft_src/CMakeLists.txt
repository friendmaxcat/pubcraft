cmake_minimum_required(VERSION 3.16)
project(PubCraft LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(COMMON_SRC
  src/world.cpp
  src/mob.cpp
  src/network.cpp
  src/relay.cpp
  src/save.cpp
)

add_executable(PubCraft WIN32
  src/main.cpp
  src/platform_win32.cpp
  src/gl_renderer.cpp
  src/player.cpp
  src/ui.cpp
  src/audio.cpp
  ${COMMON_SRC}
)
target_include_directories(PubCraft PRIVATE src src/third_party)
target_compile_definitions(PubCraft PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0601)
target_link_libraries(PubCraft PRIVATE opengl32 glu32 gdi32 winmm ws2_32 winhttp ole32 uuid comdlg32 shell32 shlwapi)

add_executable(PubCraftServer
  src/server_main.cpp
  ${COMMON_SRC}
)
target_include_directories(PubCraftServer PRIVATE src src/third_party)
target_compile_definitions(PubCraftServer PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0601 PUBCRAFT_DEDICATED)
target_link_libraries(PubCraftServer PRIVATE ws2_32 winhttp ole32 uuid shell32 shlwapi)
