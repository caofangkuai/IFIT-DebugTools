/*
 * nofullscreen.c -- injected into ExamClient.exe by the local-deployment tab.
 *
 * Reverse-engineering notes (ExamClient.exe, Delphi VCL):
 *   - main form TFrmMain is defined in the DFM with
 *       BorderStyle = bsNone       -> WS_POPUP
 *       WindowState = wsMaximized  -> WS_MAXIMIZE
 *   - VCL TForm.SetWindowState (FUN_004c61d8) maps state 2 through the table at
 *     VA 0x683850 (1, 6, 3, ...) to ShowWindow(SW_SHOWMAXIMIZED), and
 *     TApplication.Run calls it at 0x4ce2d0+0x70.
 *   - the DLL is injected ~2.5 s after the process starts, i.e. after the form
 *     is already maximized, so hooking ShowWindow alone cannot undo it.
 *   - MoveWindow on a WS_MAXIMIZE window does NOT unmaximize; the old watchdog
 *     only moved the window and the state stayed maximized. That is why the
 *     previous DLL had no visible effect.
 *
 * This version:
 *   - strips WS_MAXIMIZE (and calls SW_RESTORE) before resizing;
 *   - hooks ShowWindow / SetWindowPos / SetWindowLongW/A;
 *   - does not skip WS_EX_TOOLWINDOW windows;
 *   - enforces once immediately, then every 800 ms.
 *
 * Build: i686-w64-mingw32-gcc -O2 -Wall -shared -o agents/nofullscreen.dll \
 *        src/nofullscreen.c -luser32
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <tlhelp32.h>

typedef BOOL (WINAPI *PFN_SETWINDOWPOS)(HWND, HWND, int, int, int, int, UINT);
typedef BOOL (WINAPI *PFN_SHOWWINDOW)(HWND, int);
typedef LONG (WINAPI *PFN_SETWINDOWLONG)(HWND, int, LONG);

static DWORD g_pid;
static PFN_SETWINDOWPOS g_realSetWindowPos;
static PFN_SHOWWINDOW g_realShowWindow;
static PFN_SETWINDOWLONG g_realSetWindowLongA;
static PFN_SETWINDOWLONG g_realSetWindowLongW;
static HMODULE g_mods[256];
static int g_nmods;

static int is_root_window(HWND h) {
    DWORD pid;
    if (!h || !IsWindow(h)) return 0;
    GetWindowThreadProcessId(h, &pid);
    if (pid != g_pid) return 0;
    if (GetAncestor(h, GA_ROOT) != h) return 0;
    /* 注意：考试模式下窗体可能带 WS_EX_TOOLWINDOW（隐藏任务栏按钮），
     * 旧版本在这里直接跳过，导致主窗体永远不处理。 */
    return 1;
}

static void drop_topmost(HWND h) {
    LONG ex = GetWindowLongW(h, GWL_EXSTYLE);
    if (ex & WS_EX_TOPMOST) SetWindowLongW(h, GWL_EXSTYLE, ex & ~WS_EX_TOPMOST);
}

static int screen_sized(HWND h) {
    RECT r;
    int w, hh, sw, sh;
    if (!GetWindowRect(h, &r)) return 0;
    w = r.right - r.left;
    hh = r.bottom - r.top;
    sw = GetSystemMetrics(SM_CXSCREEN);
    sh = GetSystemMetrics(SM_CYSCREEN);
    return w >= sw - 4 && hh >= sh - 4;
}

/* 把窗口从“最大化/铺满屏幕”恢复成 1200x800 的窗口。
 * 关键点：必须先清掉 WS_MAXIMIZE（或 SW_RESTORE），否则 MoveWindow 只会
 * 修改最大化窗口背后的还原尺寸，视觉上仍然是全屏。 */
static void make_windowed(HWND h) {
    LONG st = GetWindowLongW(h, GWL_STYLE);
    RECT wa;
    int sw, sh, w, hh, x, y;

    if (st & WS_MAXIMIZE) {
        g_realSetWindowLongW(h, GWL_STYLE, st & ~WS_MAXIMIZE);
        if (g_realShowWindow) g_realShowWindow(h, SW_RESTORE);
    }
    drop_topmost(h);

    if (!SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0)) {
        wa.left = wa.top = 0;
        wa.right = GetSystemMetrics(SM_CXSCREEN);
        wa.bottom = GetSystemMetrics(SM_CYSCREEN);
    }
    sw = wa.right - wa.left;
    sh = wa.bottom - wa.top;
    w = sw - 160;
    hh = sh - 160;
    if (w > 1200) w = 1200;
    if (hh > 800) hh = 800;
    if (w < 640) w = sw;
    if (hh < 480) hh = sh;
    x = wa.left + (sw - w) / 2;
    y = wa.top + (sh - hh) / 2;
    if (x < wa.left) x = wa.left;
    if (y < wa.top) y = wa.top;
    g_realSetWindowPos(h, HWND_NOTOPMOST, x, y, w, hh, SWP_NOACTIVATE);
    SetPropA(h, "ifit_nofs", (HANDLE)(ULONG_PTR)GetTickCount());
}

static BOOL WINAPI my_SetWindowPos(HWND h, HWND after, int x, int y,
                                   int cx, int cy, UINT flags) {
    if (is_root_window(h)) {
        LONG st = GetWindowLongW(h, GWL_STYLE);
        /* 客户端 tmr1 每 200ms 用 SetWindowPos(HWND_TOPMOST, NOSIZE|NOMOVE)
         * 重新置顶，这里直接改成 HWND_NOTOPMOST。 */
        if (after == HWND_TOPMOST) after = HWND_NOTOPMOST;
        if (!(flags & SWP_NOSIZE)) {
            /* 客户端想最大化（带尺寸地 SetWindowPos）时直接改成窗口化 */
            if (st & WS_MAXIMIZE) {
                make_windowed(h);
                return TRUE;
            }
            if (cx > 0 && cy > 0) {
                int sw = GetSystemMetrics(SM_CXSCREEN);
                int sh = GetSystemMetrics(SM_CYSCREEN);
                if (cx >= sw - 4 && cy >= sh - 4) {
                    make_windowed(h);
                    return TRUE;
                }
            }
        }
    }
    return g_realSetWindowPos(h, after, x, y, cx, cy, flags);
}

static BOOL WINAPI my_ShowWindow(HWND h, int cmd) {
    BOOL r;
    if (is_root_window(h)) {
        LONG st = GetWindowLongW(h, GWL_STYLE);
        if (cmd == SW_SHOWMAXIMIZED || cmd == 11 /* SW_SHOWFULLSCREEN */ ||
            ((cmd == SW_SHOW || cmd == SW_SHOWDEFAULT) && (st & WS_MAXIMIZE))) {
            if (st & WS_MAXIMIZE)
                g_realSetWindowLongW(h, GWL_STYLE, st & ~WS_MAXIMIZE);
            cmd = SW_SHOWNORMAL;
        }
    }
    r = g_realShowWindow(h, cmd);
    if ((cmd == SW_SHOWNORMAL || cmd == SW_SHOW) && is_root_window(h) &&
        screen_sized(h))
        make_windowed(h);
    return r;
}

static LONG WINAPI my_SetWindowLongA(HWND h, int idx, LONG val) {
    if (idx == GWL_STYLE) val &= ~WS_MAXIMIZE;
    else if (idx == GWL_EXSTYLE) val &= ~WS_EX_TOPMOST;
    return g_realSetWindowLongA(h, idx, val);
}

static LONG WINAPI my_SetWindowLongW(HWND h, int idx, LONG val) {
    if (idx == GWL_STYLE) val &= ~WS_MAXIMIZE;
    else if (idx == GWL_EXSTYLE) val &= ~WS_EX_TOPMOST;
    return g_realSetWindowLongW(h, idx, val);
}

static void patch_slot(void **slot, void *fn) {
    DWORD old;
    if (VirtualProtect(slot, sizeof(void *), PAGE_READWRITE, &old)) {
        *slot = fn;
        VirtualProtect(slot, sizeof(void *), old, &old);
    }
}

static void hook_module(HMODULE mod) {
    BYTE *base = (BYTE *)mod;
    IMAGE_DOS_HEADER *dos;
    IMAGE_NT_HEADERS *nt;
    IMAGE_IMPORT_DESCRIPTOR *imp;
    DWORD64 imports;
    int i;

    for (i = 0; i < g_nmods; i++)
        if (g_mods[i] == mod) return;
    if (g_nmods >= (int)(sizeof(g_mods) / sizeof(g_mods[0]))) return;

    dos = (IMAGE_DOS_HEADER *)base;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return;
    nt = (IMAGE_NT_HEADERS *)(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return;
    imports = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;
    if (!imports) return;

    imp = (IMAGE_IMPORT_DESCRIPTOR *)(base + imports);
    for (; imp->Name; imp++) {
        IMAGE_THUNK_DATA *lookup =
            (IMAGE_THUNK_DATA *)(base + (imp->OriginalFirstThunk ?
                                         imp->OriginalFirstThunk : imp->FirstThunk));
        IMAGE_THUNK_DATA *slot = (IMAGE_THUNK_DATA *)(base + imp->FirstThunk);
        for (; lookup->u1.AddressOfData; lookup++, slot++) {
            const char *name;
            void *cur = (void *)slot->u1.Function;
            if (lookup->u1.Ordinal & IMAGE_ORDINAL_FLAG32) continue;
            name = ((IMAGE_IMPORT_BY_NAME *)(base + lookup->u1.AddressOfData))->Name;
            if (!lstrcmpiA(name, "SetWindowPos")) {
                if (!g_realSetWindowPos) g_realSetWindowPos = (PFN_SETWINDOWPOS)cur;
                if (cur != (void *)my_SetWindowPos)
                    patch_slot((void **)&slot->u1.Function, (void *)my_SetWindowPos);
            } else if (!lstrcmpiA(name, "ShowWindow")) {
                if (!g_realShowWindow) g_realShowWindow = (PFN_SHOWWINDOW)cur;
                if (cur != (void *)my_ShowWindow)
                    patch_slot((void **)&slot->u1.Function, (void *)my_ShowWindow);
            } else if (!lstrcmpiA(name, "SetWindowLongA")) {
                if (!g_realSetWindowLongA) g_realSetWindowLongA = (PFN_SETWINDOWLONG)cur;
                if (cur != (void *)my_SetWindowLongA)
                    patch_slot((void **)&slot->u1.Function, (void *)my_SetWindowLongA);
            } else if (!lstrcmpiA(name, "SetWindowLongW")) {
                if (!g_realSetWindowLongW) g_realSetWindowLongW = (PFN_SETWINDOWLONG)cur;
                if (cur != (void *)my_SetWindowLongW)
                    patch_slot((void **)&slot->u1.Function, (void *)my_SetWindowLongW);
            }
        }
    }
    g_mods[g_nmods++] = mod;
}

static void hook_all_modules(void) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());
    MODULEENTRY32 me;
    if (snap == INVALID_HANDLE_VALUE) return;
    me.dwSize = sizeof(me);
    if (Module32First(snap, &me)) {
        do {
            hook_module(me.hModule);
        } while (Module32Next(snap, &me));
    }
    CloseHandle(snap);
}

static BOOL CALLBACK watch_cb(HWND h, LPARAM unused) {
    LONG st, ex;
    (void)unused;
    if (!IsWindowVisible(h) || !is_root_window(h)) return TRUE;

    st = GetWindowLongW(h, GWL_STYLE);
    ex = GetWindowLongW(h, GWL_EXSTYLE);
    if (ex & WS_EX_TOPMOST) drop_topmost(h);

    if (!(st & WS_MAXIMIZE) && !screen_sized(h)) return TRUE;

    {
        DWORD last = (DWORD)(ULONG_PTR)GetPropA(h, "ifit_nofs");
        DWORD now = GetTickCount();
        if (last && (int)(now - last) < 800) return TRUE;
        make_windowed(h);
    }
    return TRUE;
}

static void enforce_now(void) {
    if (g_realSetWindowPos && g_realShowWindow &&
        g_realSetWindowLongA && g_realSetWindowLongW)
        EnumWindows(watch_cb, 0);
}

static DWORD WINAPI hook_thread(LPVOID unused) {
    int i;
    (void)unused;
    hook_all_modules();
    /* 后期加载的模块（CEF 等）也补上钩子 */
    for (i = 0; i < 20; i++) {
        Sleep(1000);
        hook_all_modules();
    }
    return 0;
}

static DWORD WINAPI watchdog(LPVOID unused) {
    (void)unused;
    Sleep(300);
    for (;;) {
        enforce_now();
        Sleep(800);
    }
    return 0;
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID reserved) {
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        HMODULE u = GetModuleHandleA("user32.dll");
        g_pid = GetCurrentProcessId();
        if (u) {
            g_realShowWindow = (PFN_SHOWWINDOW)GetProcAddress(u, "ShowWindow");
            g_realSetWindowPos = (PFN_SETWINDOWPOS)GetProcAddress(u, "SetWindowPos");
            g_realSetWindowLongA = (PFN_SETWINDOWLONG)GetProcAddress(u, "SetWindowLongA");
            g_realSetWindowLongW = (PFN_SETWINDOWLONG)GetProcAddress(u, "SetWindowLongW");
        }
        DisableThreadLibraryCalls(inst);
        CreateThread(NULL, 0, hook_thread, NULL, 0, NULL);
        CreateThread(NULL, 0, watchdog, NULL, 0, NULL);
    }
    return TRUE;
}
