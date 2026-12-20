#include "platform.hpp"
#include <gl/GL.h>
#include <mmsystem.h>
#pragma comment(lib, "opengl32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "winmm.lib")

Platform g_platform;

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam){
    Platform& p = g_platform;
    switch(msg){
    case WM_CLOSE: p.running=false; p.input.quit=true; return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    case WM_SIZE:
        p.width = LOWORD(lParam); p.height = HIWORD(lParam); return 0;
    case WM_SETFOCUS: p.focused=true; return 0;
    case WM_KILLFOCUS: p.focused=false; p.setMouseCapture(false); return 0;
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN: {
        int vk = (int)wParam & 255;
        if(!p.input.keys[vk]) p.input.keysPressed[vk]=true;
        p.input.keys[vk]=true;
        return 0;
    }
    case WM_KEYUP:
    case WM_SYSKEYUP: {
        int vk = (int)wParam & 255;
        p.input.keys[vk]=false;
        return 0;
    }
    case WM_LBUTTONDOWN: p.input.mouseButtons[0]=true; p.input.mousePressed[0]=true; return 0;
    case WM_LBUTTONUP:   p.input.mouseButtons[0]=false; return 0;
    case WM_RBUTTONDOWN: p.input.mouseButtons[1]=true; p.input.mousePressed[1]=true; return 0;
    case WM_RBUTTONUP:   p.input.mouseButtons[1]=false; return 0;
    case WM_MBUTTONDOWN: p.input.mouseButtons[2]=true; p.input.mousePressed[2]=true; return 0;
    case WM_MBUTTONUP:   p.input.mouseButtons[2]=false; return 0;
    case WM_MOUSEWHEEL: p.input.wheel += GET_WHEEL_DELTA_WPARAM(wParam) / WHEEL_DELTA; return 0;
    case WM_CHAR: {
        wchar_t ch = (wchar_t)wParam;
        if(ch >= 32 && ch != 127) {
            wchar_t tmp[2] = {ch,0};
            p.input.textInput += toUtf8(tmp);
        } else if(ch == 8) {
            p.input.textInput += "\b";
        }
        return 0;
    }
    case WM_INPUT: {
        // raw mouse delta while captured
        if(!p.mouseCaptured) break;
        UINT size=0; GetRawInputData((HRAWINPUT)lParam, RID_INPUT, NULL, &size, sizeof(RAWINPUTHEADER));
        if(size == 0 || size > 256) break;
        BYTE buf[256]; if(GetRawInputData((HRAWINPUT)lParam, RID_INPUT, buf, &size, sizeof(RAWINPUTHEADER)) != size) break;
        RAWINPUT* ri = (RAWINPUT*)buf;
        if(ri->header.dwType == RIM_TYPEMOUSE){
            const RAWMOUSE& m = ri->data.mouse;
            if((m.usFlags & MOUSE_MOVE_ABSOLUTE) == 0){
                p.input.mouseDX += (int)m.lLastX;
                p.input.mouseDY += (int)m.lLastY;
            }
        }
        return 0;
    }
    }
    return DefWindowProc(hwnd,msg,wParam,lParam);
}

bool Platform::init(const wchar_t* title, int w, int h){
    width=w; height=h;
    hInst = GetModuleHandleW(NULL);
    WNDCLASSW wc{}; wc.style = CS_OWNDC | CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProc; wc.hInstance = hInst; wc.lpszClassName = L"PubCraftWnd";
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    RegisterClassW(&wc);

    RECT rc{0,0,w,h}; AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW, FALSE);
    hwnd = CreateWindowExW(0, wc.lpszClassName, title, WS_OVERLAPPEDWINDOW|WS_VISIBLE,
        CW_USEDEFAULT, CW_USEDEFAULT, rc.right-rc.left, rc.bottom-rc.top, NULL, NULL, hInst, NULL);
    if(!hwnd) return false;
    GetWindowRect(hwnd, &windowedRect);
    hdc = GetDC(hwnd);

    PIXELFORMATDESCRIPTOR pfd{}; pfd.nSize=sizeof(pfd); pfd.nVersion=1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA; pfd.cColorBits=32; pfd.cDepthBits=24; pfd.cStencilBits=8; pfd.iLayerType=PFD_MAIN_PLANE;
    int pf = ChoosePixelFormat(hdc, &pfd); if(!pf) return false;
    if(!SetPixelFormat(hdc, pf, &pfd)) return false;
    hglrc = wglCreateContext(hdc); if(!hglrc) return false;
    if(!wglMakeCurrent(hdc, hglrc)) return false;

    // Raw input for mouse
    RAWINPUTDEVICE rid{}; rid.usUsagePage = 0x01; rid.usUsage = 0x02; rid.dwFlags = 0; rid.hwndTarget = hwnd;
    RegisterRawInputDevices(&rid, 1, sizeof(rid));

    // Enable vsync if available
    typedef BOOL (WINAPI *PFNWGLSWAPINTERVALEXTPROC)(int);
    auto wglSwapIntervalEXT = (PFNWGLSWAPINTERVALEXTPROC)wglGetProcAddress("wglSwapIntervalEXT");
    if(wglSwapIntervalEXT) wglSwapIntervalEXT(1);

    // Optional: improve Sleep granularity; may be unavailable in some MinGW header setups.
    // timeBeginPeriod(1);
    return true;
}

void Platform::toggleFullscreen(){
    if(!hwnd) return;
    if(!fullscreen){
        RECT rc; GetWindowRect(hwnd, &rc);
        // Remember the last normal window position/size, not the minimised one.
        if(!IsIconic(hwnd) && rc.right>rc.left && rc.bottom>rc.top) windowedRect=rc;
        int w = GetSystemMetrics(SM_CXSCREEN);
        int h = GetSystemMetrics(SM_CYSCREEN);
        SetWindowLongPtr(hwnd, GWL_STYLE, WS_POPUP | WS_VISIBLE);
        SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, w, h, SWP_FRAMECHANGED | SWP_SHOWWINDOW);
        fullscreen=true;
    } else {
        SetWindowLongPtr(hwnd, GWL_STYLE, WS_OVERLAPPEDWINDOW | WS_VISIBLE);
        int w = windowedRect.right-windowedRect.left;
        int h = windowedRect.bottom-windowedRect.top;
        if(w<=0) w=1280;
        if(h<=0) h=720;
        SetWindowPos(hwnd, HWND_NOTOPMOST, windowedRect.left, windowedRect.top, w, h,
                     SWP_FRAMECHANGED | SWP_SHOWWINDOW);
        fullscreen=false;
    }
    InvalidateRect(hwnd, NULL, TRUE);
}

void Platform::shutdown(){
    setMouseCapture(false);
    if(hglrc){ wglMakeCurrent(NULL,NULL); wglDeleteContext(hglrc); hglrc=NULL; }
    if(hdc && hwnd){ ReleaseDC(hwnd, hdc); hdc=NULL; }
    if(hwnd){ DestroyWindow(hwnd); hwnd=NULL; }
    // timeEndPeriod(1);
}

void Platform::pollEvents(){
    input.mouseDX = input.mouseDY = 0;
    input.wheel = 0;
    input.textInput.clear();
    std::fill(std::begin(input.keysPressed), std::end(input.keysPressed), false);
    std::fill(std::begin(input.mousePressed), std::end(input.mousePressed), false);

    MSG msg;
    while(PeekMessageW(&msg, NULL, 0,0, PM_REMOVE)){
        if(msg.message == WM_QUIT){ running=false; input.quit=true; }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if(mouseCaptured && focused){
        // keep cursor centered
        RECT rc; GetClientRect(hwnd,&rc);
        POINT c{ (rc.right-rc.left)/2, (rc.bottom-rc.top)/2 };
        POINT screen=c; ClientToScreen(hwnd,&screen);
        SetCursorPos(screen.x, screen.y);
    }
}

void Platform::swap(){
    SwapBuffers(hdc);
}

void Platform::setMouseCapture(bool on){
    if(mouseCaptured == on) return;
    mouseCaptured = on;
    ShowCursor(!on);
    if(on){
        RECT rc; GetClientRect(hwnd,&rc);
        POINT c{ (rc.right-rc.left)/2, (rc.bottom-rc.top)/2 };
        POINT screen=c; ClientToScreen(hwnd,&screen);
        SetCursorPos(screen.x, screen.y);
        // clip
        RECT clip; GetClientRect(hwnd,&clip);
        POINT tl{clip.left,clip.top}, br{clip.right,clip.bottom};
        ClientToScreen(hwnd,&tl); ClientToScreen(hwnd,&br);
        RECT scr{tl.x,tl.y,br.x,br.y}; ClipCursor(&scr);
    } else {
        ClipCursor(NULL);
    }
}

void Platform::setTitle(const std::string& s){
    std::wstring w = toWide(s);
    SetWindowTextW(hwnd, w.c_str());
}

double Platform::timeSeconds(){
    static LARGE_INTEGER freq{}; static bool init=false;
    if(!init){ QueryPerformanceFrequency(&freq); init=true; }
    LARGE_INTEGER c; QueryPerformanceCounter(&c);
    return (double)c.QuadPart / (double)freq.QuadPart;
}

void Platform::sleepMs(int ms){ Sleep(ms); }
