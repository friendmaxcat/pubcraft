#pragma once
#include "common.hpp"

struct InputState {
    bool keys[256] = {};
    bool keysPressed[256] = {}; // edge
    bool mouseButtons[3] = {};
    bool mousePressed[3] = {};
    int mouseDX = 0, mouseDY = 0;
    int wheel = 0;
    std::string textInput; // utf8 chars this frame
    bool quit = false;
};

struct Platform {
    HINSTANCE hInst = nullptr;
    HWND hwnd = nullptr;
    HDC hdc = nullptr;
    HGLRC hglrc = nullptr;
    int width = 1280;
    int height = 720;
    bool focused = true;
    bool mouseCaptured = false;
    bool running = true;
    bool fullscreen = false;
    RECT windowedRect{};
    InputState input;
    POINT captureCenter{};
    bool ignoreNextMouseDelta = false;

    bool init(const wchar_t* title, int w, int h);
    void toggleFullscreen();
    void shutdown();
    void pollEvents();
    void swap();
    void setMouseCapture(bool on);
    void setTitle(const std::string& s);
    double timeSeconds();
    void sleepMs(int ms);
};

extern Platform g_platform;