#include "app.h"

int WINAPI WinMain(HINSTANCE hinst, HINSTANCE prev, LPSTR cmdline, int show) {
    WNDCLASSA wc;
    HWND hwnd;
    MSG msg;
    RECT r;
    (void)prev; (void)cmdline;
    InitializeCriticalSection(&g_capLock);
    InitializeCriticalSection(&g_shellIo);
    InitializeCriticalSection(&g_stuLock);
    InitializeCriticalSection(&g_pushLock);
    WSAStartup(MAKEWORD(2, 2), &(WSADATA){0});
    InitCommonControls();
    clean_temp_profiles();
    stu_init();
    {
        char exe[MAX_PATH];
        char *p;
        GetModuleFileNameA(NULL, exe, MAX_PATH);
        p = strrchr(exe, '\\');
        if (p) *p = 0;
        snprintf(g_guiLogPath, MAX_PATH, "%s\\IFIT_DebugTools.log", exe);
        /* 每次启动清空上一轮 DebugTools 日志（UTF-8 BOM） */
        {
            static const unsigned char bom[3] = { 0xEF, 0xBB, 0xBF };
            DWORD wr = 0;
            HANDLE h = CreateFileA(g_guiLogPath, GENERIC_WRITE, 0, NULL,
                                   CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
            if (h != INVALID_HANDLE_VALUE) {
                WriteFile(h, bom, 3, &wr, NULL);
                CloseHandle(h);
            }
        }
    }

    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hinst;
    wc.lpszClassName = "PocGui";
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    RegisterClassA(&wc);

    r.left = 0; r.top = 0; r.right = 640; r.bottom = 500;
    AdjustWindowRect(&r, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, FALSE);
    hwnd = CreateWindowA("PocGui", "IFIT DebugTools",
                         WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
                         CW_USEDEFAULT, CW_USEDEFAULT,
                         r.right - r.left, r.bottom - r.top,
                         NULL, NULL, hinst, NULL);
    ShowWindow(hwnd, show);
    UpdateWindow(hwnd);
    while (GetMessageA(&msg, NULL, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    return 0;
}
