@echo off
setlocal EnableExtensions
cd /d "%~dp0"
set "MINGW=C:\msys64\mingw64\bin"
set "GPP=%MINGW%\g++.exe"
if not exist "%GPP%" (
  set "GPP=g++"
) else (
  set "PATH=%MINGW%;%PATH%"
)
echo Building PubCraft Dedicated Server...
"%GPP%" -std=c++17 -O2 -DUNICODE -D_UNICODE -DWIN32_LEAN_AND_MEAN -D_WIN32_WINNT=0x0601 -DPUBCRAFT_DEDICATED ^
  src\server_main.cpp src\world.cpp src\mob.cpp src\network.cpp src\relay.cpp src\save.cpp src\player.cpp ^
  -I src -I src\third_party ^
  -lws2_32 -lwinhttp -lole32 -luuid -lshell32 -lshlwapi -static-libgcc -static-libstdc++ ^
  -o PubCraftServer.exe
if %errorlevel% neq 0 (
  echo Build failed.
  exit /b %errorlevel%
)
echo Build OK: PubCraftServer.exe
endlocal
