/*
 * nofullscreen.c -- injected into ExamClient.exe by the local-deployment tab.
 *
 * Hooks user32!ShowWindow and user32!SetWindowPos through the import tables of
 * every loaded module (CEF's libcef.dll included), so the client's own
 * full-screen calls are translated before they take effect:
 *   - ShowWindow(SW_SHOWMAXIMIZED / SW_SHOWFULLSCREEN) -> SW_SHOWNORMAL
 *   - SetWindowPos with a screen-sized rectangle -> 1200x800, centred,
 *     WS_EX_TOPMOST removed
 * A low-frequency in-process watchdog remains as a backstop.
 *
 * Build: i686-w64-mingw32-gcc -O2 -Wall -shared -o win/nofullscreen.dll \
 *        src/nofullscreen.c -luser32
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <tlhelp32.h>

typedef BOOL (WINAPI *PFN_SETWINDOWPOS)(HWND, HWND, int, int, int, int, UINT);
typedef BOOL (WINAPI *PFN_SHOWWINDOW)(HWND, int);

static DWORD g_pid;
static PFN_SETWINDOWPOS g_realSetWindowPos;
static PFN_SHOWWINDOW g_realShowWindow;
static HMODULE g_mods[256];
static int g_nmods;

static int is_root_window(HWND h) {
    DWORD pid;
    if (!h || !IsWindow(h)) return 0;
    GetWindowThreadProcessId(h, &pid);
    if (pid != g_pid) return 0;
    if (GetAncestor(h, GA_ROOT) != h) return 0;
    if (GetWindowLongW(h, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) return 0;
    return 1;
}

static void drop_topmost(HWND h) {
    LONG ex = GetWindowLongW(h, GWL_EXSTYLE);
    if (ex & WS_EX_TOPMOST) SetWindowLongW(h, GWL_EXSTYLE, ex & ~WS_EX_TOPMOST);
}

static BOOL WINAPI my_SetWindowPos(HWND h, HWND after, int x, int y,
                                   int cx, int cy, UINT flags) {
    if (is_root_window(h) && !(flags & SWP_NOSIZE) && cx > 0 && cy > 0) {
        int sw = GetSystemMetrics(SM_CXSCREEN);
        int sh = GetSystemMetrics(SM_CYSCREEN);
        if (cx >= sw - 4 && cy >= sh - 4) {
            drop_topmost(h);
            x = (sw - 1200) / 2;
            y = (sh - 800) / 2;
            if (x < 0) x = 0;
            if (y < 0) y = 0;
            cx = 1200;
            cy = 800;
            flags &= ~SWP_NOSIZE;
        }
    }
    return g_realSetWindowPos(h, after, x, y, cx, cy, flags);
}

static BOOL WINAPI my_ShowWindow(HWND h, int cmd) {
    if (is_root_window(h) &&
        (cmd == SW_SHOWMAXIMIZED || cmd == 11 /* SW_SHOWFULLSCREEN */))
        cmd = SW_SHOWNORMAL;
    return g_realShowWindow(h, cmd);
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
    RECT r;
    int w, hh, sw, sh;
    (void)unused;
    if (!IsWindowVisible(h) || !is_root_window(h)) return TRUE;
    drop_topmost(h);
    GetWindowRect(h, &r);
    w = r.right - r.left;
    hh = r.bottom - r.top;
    sw = GetSystemMetrics(SM_CXSCREEN);
    sh = GetSystemMetrics(SM_CYSCREEN);
    if (w >= sw - 4 && hh >= sh - 4) {
        DWORD last = (DWORD)(ULONG_PTR)GetPropA(h, "ifit_nofs");
        DWORD now = GetTickCount();
        if (last && (int)(now - last) < 3000) return TRUE;
        SetPropA(h, "ifit_nofs", (HANDLE)(ULONG_PTR)now);
        MoveWindow(h, (sw - 1200) / 2, (sh - 800) / 2, 1200, 800, TRUE);
    }
    return TRUE;
}

static DWORD WINAPI hook_thread(LPVOID unused) {
    int i;
    (void)unused;
    hook_all_modules();
    /* re-scan for modules loaded a moment later (e.g. libcef) */
    for (i = 0; i < 30; i++) {
        Sleep(1000);
        hook_all_modules();
        if (g_nmods >= 8) break;
    }
    return 0;
}

static DWORD WINAPI watchdog(LPVOID unused) {
    (void)unused;
    for (;;) {
        Sleep(1200);
        EnumWindows(watch_cb, 0);
    }
    return 0;
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID reserved) {
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        g_pid = GetCurrentProcessId();
        DisableThreadLibraryCalls(inst);
        CreateThread(NULL, 0, hook_thread, NULL, 0, NULL);
        CreateThread(NULL, 0, watchdog, NULL, 0, NULL);
    }
    return TRUE;
}
