#include "app.h"
#include "nofullscreen_blob.h"

char g_clientRoot[MAX_PATH];
static char g_clientBin[MAX_PATH];

int pick_client_root(void) {
    BROWSEINFOA bi;
    LPITEMIDLIST id;
    char exe[MAX_PATH];
    memset(&bi, 0, sizeof(bi));
    bi.lpszTitle = zh("选择考生端安装目录（包含 bin\\ExamClient.exe）");
    id = SHBrowseForFolderA(&bi);
    if (!id) return 0;
    if (!SHGetPathFromIDListA(id, g_clientRoot)) { CoTaskMemFree(id); return 0; }
    CoTaskMemFree(id);
    snprintf(exe, sizeof(exe), "%s\\bin\\ExamClient.exe", g_clientRoot);
    if (GetFileAttributesA(exe) != INVALID_FILE_ATTRIBUTES) {
        snprintf(g_clientBin, sizeof(g_clientBin), "%s\\bin", g_clientRoot);
    } else {
        snprintf(exe, sizeof(exe), "%s\\ExamClient.exe", g_clientRoot);
        if (GetFileAttributesA(exe) == INVALID_FILE_ATTRIBUTES) {
            g_clientRoot[0] = 0;
            return 0;
        }
        strcpy(g_clientBin, g_clientRoot);
    }
    return 1;
}
/* ---------------- local client: cancel forced fullscreen ---------------- */

static char g_nofsDll[MAX_PATH];

volatile LONG g_nofsOn = 0;
static HANDLE g_nofsThread = NULL;

static int is_client_exe(const char *base) {
    if (_strnicmp(base, "ExamClient", 10) != 0) return 0;
    /* ExamClientAgentMK.exe 是服务端 agent，不注入 */
    if (_strnicmp(base, "ExamClientAgent", 15) == 0) return 0;
    return 1;
}

static int pid_is_examclient(DWORD pid) {
    char path[MAX_PATH];
    DWORD n = sizeof(path);
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    const char *base;
    int ok = 0;
    if (!p) return 0;
    if (QueryFullProcessImageNameA(p, 0, path, &n)) {
        base = strrchr(path, '\\');
        base = base ? base + 1 : path;
        ok = is_client_exe(base);
    }
    CloseHandle(p);
    return ok;
}

/* 主窗体类名是 Delphi 的 TFrmMain；即使进程名/注入都失败，
 * 也可以靠类名直接找到这个窗口。 */
static int is_exam_window(HWND h, DWORD pid) {
    char cls[64];
    if (pid && pid_is_examclient(pid)) return 1;
    if (GetClassNameA(h, cls, sizeof(cls)) && _stricmp(cls, "TFrmMain") == 0)
        return 1;
    return 0;
}

static BOOL CALLBACK nofs_enum_cb(HWND h, LPARAM unused) {
    DWORD pid;
    LONG st, ex;
    RECT r, wa;
    int w, hh, sw, sh, x, y;
    static int diag_done = 0;
    (void)unused;
    GetWindowThreadProcessId(h, &pid);
    if (!pid || !IsWindowVisible(h) || !is_exam_window(h, pid)) return TRUE;
    st = GetWindowLongW(h, GWL_STYLE);
    ex = GetWindowLongW(h, GWL_EXSTYLE);
    if (ex & WS_EX_TOPMOST)
        SetWindowLongW(h, GWL_EXSTYLE, ex & ~WS_EX_TOPMOST);
    GetWindowRect(h, &r);
    w = r.right - r.left;
    hh = r.bottom - r.top;
    if (!diag_done) {
        char cls[64], m[220];
        GetClassNameA(h, cls, sizeof(cls));
        diag_done = 1;
        snprintf(m, sizeof(m), "[诊断] 考试窗口 class=%s pid=%lu %dx%d style=0x%08lx",
                 cls, (unsigned long)pid, w, hh, (unsigned long)st);
        g3log(m);
    }
    if (!SystemParametersInfoA(SPI_GETWORKAREA, 0, &wa, 0)) {
        wa.left = wa.top = 0;
        wa.right = GetSystemMetrics(SM_CXSCREEN);
        wa.bottom = GetSystemMetrics(SM_CYSCREEN);
    }
    sw = wa.right - wa.left;
    sh = wa.bottom - wa.top;
    /* 关键：主窗体是 bsNone + wsMaximized，单纯 MoveWindow 不会取消最大化，
     * 必须先清 WS_MAXIMIZE 或 SW_RESTORE，再设置窗口大小。 */
    if ((st & WS_MAXIMIZE) || (w >= sw - 4 && hh >= sh - 4)) {
        if (st & WS_MAXIMIZE) {
            SetWindowLongW(h, GWL_STYLE, st & ~WS_MAXIMIZE);
            ShowWindow(h, SW_RESTORE);
        }
        w = sw - 160;
        hh = sh - 160;
        if (w > 1200) w = 1200;
        if (hh > 800) hh = 800;
        if (w < 640) w = sw;
        if (hh < 480) hh = sh;
        x = wa.left + (sw - w) / 2;
        y = wa.top + (sh - hh) / 2;
        MoveWindow(h, x, y, w, hh, TRUE);
    }
    return TRUE;
}

static DWORD WINAPI nofs_watch_thread(LPVOID unused) {
    (void)unused;
    while (g_nofsOn) {
        Sleep(250);
        EnumWindows(nofs_enum_cb, 0);
    }
    return 0;
}

/* external window watchdog: no DLL injection, so the client's self-check
 * cannot see an unknown module */
void start_nofs_watch(void) {
    if (g_nofsThread && WaitForSingleObject(g_nofsThread, 0) == WAIT_TIMEOUT) {
        g_nofsOn = 1;              /* thread still running */
        return;
    }
    if (g_nofsThread) { CloseHandle(g_nofsThread); g_nofsThread = NULL; }
    g_nofsOn = 1;
    g_nofsThread = CreateThread(NULL, 0, nofs_watch_thread, NULL, 0, NULL);
}

static const char *nofullscreen_dll(void) {
    char tmp[MAX_PATH];
    if (g_nofsDll[0]) return g_nofsDll;
    if (!GetTempPathA(sizeof(tmp), tmp)) return NULL;
    snprintf(g_nofsDll, sizeof(g_nofsDll), "%sifit_nofs_v2.dll", tmp);
    if (!write_file(g_nofsDll, nofullscreen_blob, nofullscreen_blob_len)) {
        g_nofsDll[0] = 0;
        return NULL;
    }
    return g_nofsDll;
}

static int inject_dll_pid(DWORD pid, const char *dll) {
    HANDLE p, th;
    void *mem;
    SIZE_T n;
    DWORD code = 0;
    WCHAR wpath[MAX_PATH * 2];
    if (!dll || !dll[0]) return 0;
    if (MultiByteToWideChar(CP_ACP, 0, dll, -1, wpath, MAX_PATH * 2) <= 0) return 0;
    p = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION |
                    PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ,
                    FALSE, pid);
    if (!p) return 0;
    n = (lstrlenW(wpath) + 1) * sizeof(WCHAR);
    mem = VirtualAllocEx(p, NULL, n, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!mem) { CloseHandle(p); return 0; }
    if (!WriteProcessMemory(p, mem, wpath, n, NULL)) {
        VirtualFreeEx(p, mem, 0, MEM_RELEASE);
        CloseHandle(p);
        return 0;
    }
    th = CreateRemoteThread(p, NULL, 0,
            (LPTHREAD_START_ROUTINE)GetProcAddress(GetModuleHandleA("kernel32.dll"),
                                                   "LoadLibraryW"),
            mem, 0, NULL);
    if (!th) {
        VirtualFreeEx(p, mem, 0, MEM_RELEASE);
        CloseHandle(p);
        return 0;
    }
    WaitForSingleObject(th, 5000);
    GetExitCodeThread(th, &code);
    CloseHandle(th);
    VirtualFreeEx(p, mem, 0, MEM_RELEASE);
    CloseHandle(p);
    return code != 0;
}

/* Inject the full-screen hook DLL into every running ExamClient.exe. */
int inject_nofs_running(void) {
    HANDLE snap;
    PROCESSENTRY32 pe;
    const char *dll = nofullscreen_dll();
    int n = 0;
    if (!dll) return 0;
    snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    memset(&pe, 0, sizeof(pe));
    pe.dwSize = sizeof(pe);
    if (Process32First(snap, &pe)) {
        do {
            if (is_client_exe(pe.szExeFile) &&
                inject_dll_pid(pe.th32ProcessID, dll))
                n++;
        } while (Process32Next(snap, &pe));
    }
    CloseHandle(snap);
    return n;
}
/* The client reads [Server] from bin\shell.ini (the installer ships one
 * pointing at the production server), so local deployment must repoint it. */
static int write_client_ini(void) {
    char path[MAX_PATH], buf[512];
    int n;
    snprintf(path, sizeof(path), "%s\\shell.ini", g_clientBin);
    n = snprintf(buf, sizeof(buf),
                 "[Application]\r\nAppTitle = IflyUTP\r\n\r\n[Server]\r\n"
                 "Server =127.0.0.1\r\nSocketPort = 9097\r\nServerPort = %u\r\n",
                 (unsigned)g_httpPort);
    return write_file(path, (const unsigned char *)buf, (DWORD)n);
}
/* The client renders a UPK module from <root>\modules.  A bare install has an
 * empty modules folder (that is the white screen).  The default task package
 * carries them under ExamData\kdxf\1000, so local deployment copies them over.
 * The client falls back to "Default.upk" when the task config has no
 * ModuleName, hence the extra copy under that name. */
static void copy_upks(const char *dir, const char *dstDir, int depth,
                      int *n, char *first, int firstSize, int *defDone) {
    WIN32_FIND_DATAA fd;
    HANDLE h;
    char pat[MAX_PATH];
    if (depth > 6) return;
    snprintf(pat, sizeof(pat), "%s\\*", dir);
    h = FindFirstFileA(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        char full[MAX_PATH];
        if (!strcmp(fd.cFileName, ".") || !strcmp(fd.cFileName, "..")) continue;
        snprintf(full, sizeof(full), "%s\\%s", dir, fd.cFileName);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            copy_upks(full, dstDir, depth + 1, n, first, firstSize, defDone);
            continue;
        }
        {
            const char *ext = strrchr(fd.cFileName, '.');
            char out[MAX_PATH];
            if (!ext || _stricmp(ext, ".upk") != 0) continue;
            if (!first[0]) snprintf(first, firstSize, "%s", full);
            snprintf(out, sizeof(out), "%s\\%s", dstDir, fd.cFileName);
            if (CopyFileA(full, out, FALSE)) (*n)++;
            if (!_stricmp(fd.cFileName, "MockExam.upk") && !*defDone) {
                snprintf(out, sizeof(out), "%s\\Default.upk", dstDir);
                if (CopyFileA(full, out, FALSE)) *defDone = 1;
            }
        }
    } while (FindNextFileA(h, &fd));
    FindClose(h);
}
static int copy_client_modules(void) {
    char src[MAX_PATH], dst[MAX_PATH], dst2[MAX_PATH], first[MAX_PATH] = "";
    int n = 0, defDone = 0, n2 = 0, defDone2 = 0;
    if (!g_serverRoot[0] || !g_clientRoot[0]) return 0;
    snprintf(src, sizeof(src), "%s\\ExamData\\kdxf\\1000", g_serverRoot);
    if (GetFileAttributesA(src) == INVALID_FILE_ATTRIBUTES) return 0;
    snprintf(dst, sizeof(dst), "%s\\modules", g_clientRoot);
    CreateDirectoryA(dst, NULL);
    copy_upks(src, dst, 0, &n, first, sizeof(first), &defDone);
    if (n > 0 && !defDone && first[0]) {
        char out[MAX_PATH];
        snprintf(out, sizeof(out), "%s\\Default.upk", dst);
        CopyFileA(first, out, FALSE);
    }
    /* the client may resolve "modules" relative to bin\ instead of the root */
    snprintf(dst2, sizeof(dst2), "%s\\modules", g_clientBin);
    if (_stricmp(dst, dst2) != 0) {
        CreateDirectoryA(dst2, NULL);
        copy_upks(src, dst2, 0, &n2, first, sizeof(first), &defDone2);
        if (n2 > 0 && !defDone2 && first[0]) {
            char out[MAX_PATH];
            snprintf(out, sizeof(out), "%s\\Default.upk", dst2);
            CopyFileA(first, out, FALSE);
        }
    }
    return n > n2 ? n : n2;
}
static int g_svcTried = 0;
volatile LONG g_srvBusy = 0;   /* start_server is clearing auto-started clients */
/* ExamClient.exe refuses to run unattended ("必须使用服务启动"): the agent
 * service starts it with the --shell-app-* switches.  So the local deployment
 * starts/creates that service first and lets it spawn the UI. */
static char g_svcName[64] = "ExamClientAgentMK";
static DWORD g_agentPid = 0;   /* agent started in the interactive session */
static volatile LONG g_localBusy = 0;   /* 防止连续点击启动产生两套流程 */

static void ensure_agent_service(void) {
    static const char *cand[] = { "ExamClientAgentMK", "ExamClientAgent", "ExamClientService" };
    char exe[MAX_PATH], cmd[1024], m[240];
    int rc, found = 0, i;
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    if (g_svcTried) return;
    g_svcTried = 1;
    snprintf(exe, sizeof(exe), "%s\\ExamClientAgentMK.exe", g_clientBin);
    for (i = 0; i < 3; i++) {
        snprintf(cmd, sizeof(cmd), "sc query %s", cand[i]);
        if (run_hidden(cmd) == 0) {
            strncpy(g_svcName, cand[i], sizeof(g_svcName) - 1);
            found = 1;
            break;
        }
    }
    if (!found) {
        snprintf(cmd, sizeof(cmd),
                 "sc create %s binPath= \"%s\" start= demand", g_svcName, exe);
        rc = run_hidden(cmd);
        if (rc == 0)
            snprintf(m, sizeof(m), "[*] 已注册考试机服务 %s", g_svcName);
        else
            snprintf(m, sizeof(m), "[!] 注册考试机服务失败 code=%d（需管理员权限）", rc);
        g3log(m);
    }

    /* The service runs in Session 0, so the client it spawns has no visible
     * desktop and it also terminates any ExamClient started elsewhere
     * (that is the clean exit code=0 we kept seeing).  Stop the service and
     * run the same agent binary inside the interactive session instead:
     * the client then inherits our session, is visible, and is its child. */
    snprintf(cmd, sizeof(cmd), "sc stop %s", g_svcName);
    run_nowait(cmd);
    for (i = 0; i < 24; i++) {
        if (!find_process("ExamClientAgentMK.exe")) break;
        Sleep(250);
    }
    if (find_process("ExamClientAgentMK.exe"))
        kill_all_named("ExamClientAgentMK.exe");

    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    memset(&pi, 0, sizeof(pi));
    snprintf(cmd, sizeof(cmd), "\"%s\"", exe);
    if (CreateProcessA(NULL, cmd, NULL, NULL, FALSE, 0, NULL, g_clientBin, &si, &pi)) {
        g_agentPid = pi.dwProcessId;
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        Sleep(1200);
    }
    if (find_process("ExamClientAgentMK.exe")) {
        snprintf(m, sizeof(m), "[*] 考试机进程已在当前登录会话启动 pid=%lu（考生端窗口可见）",
                 g_agentPid);
    } else {
        snprintf(m, sizeof(m), "[!] 会话内启动考试机失败，回退到系统服务（窗口不可见）");
        snprintf(cmd, sizeof(cmd), "sc start %s", g_svcName);
        run_nowait(cmd);
        Sleep(1500);
    }
    g3log(m);
}

static DWORD find_client_pid(void) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32 pe;
    DWORD pid = 0;
    if (snap == INVALID_HANDLE_VALUE) return 0;
    memset(&pe, 0, sizeof(pe));
    pe.dwSize = sizeof(pe);
    if (Process32First(snap, &pe)) {
        do {
            if (is_client_exe(pe.szExeFile)) { pid = pe.th32ProcessID; break; }
        } while (Process32Next(snap, &pe));
    }
    CloseHandle(snap);
    return pid;
}

/* Wait for the agent to spawn the client, report which session it landed in,
 * then inject the full-screen hook (once its loader has settled). */
static void wait_client_and_inject(int waitSec) {
    int i;
    DWORD pid = 0, sid = 0;
    char m[240];
    for (i = 0; i < waitSec * 4; i++) {
        pid = find_client_pid();
        if (pid) break;
        Sleep(250);
    }
    if (!pid) {
        g3log("[!] 等待考生端进程超时：考试机 agent 没有拉起客户端");
        return;
    }
    ProcessIdToSessionId(pid, &sid);
    snprintf(m, sizeof(m), "[*] 考生端 PID=%lu 会话=%lu %s", pid, sid,
             sid == 0 ? "（Session 0，桌面不可见）" : "（当前会话，应可见）");
    g3log(m);
    Sleep(600);
    if (SendMessageA(g3_nofs, BM_GETCHECK, 0, 0) == BST_CHECKED) {
        const char *nd = nofullscreen_dll();
        int ok = nd && inject_dll_pid(pid, nd);
        snprintf(m, sizeof(m), "[*] 取消全屏 DLL %s", ok ? "注入成功" : "注入失败");
        g3log(m);
        /* 外部兜底：即使注入成功也开一份，DLL 只处理本进程窗口，
         * 外部 watchdog 不受客户端模块检测影响。 */
        start_nofs_watch();
    }
}
DWORD WINAPI stop_client_thread(LPVOID unused) {
    int rc;
    (void)unused;
    {
        char cmd[128], m[160];
        snprintf(cmd, sizeof(cmd), "sc stop %s", g_svcName);
        rc = run_hidden(cmd);
        snprintf(m, sizeof(m), "[*] 停止考试机服务 %s -> %d", g_svcName, rc);
        g3log(m);
    }
    /* 不再外抛 taskkill.exe：跨 Session 不可靠，而且进程可能卡住不退出，
     * 反复点击就会在后台堆一堆 taskkill。按快照直接结束进程。 */
    kill_all_named("ExamClient.exe");
    kill_all_named("ExamClientAgentMK.exe");
    kill_all_named("ExamClient_60.exe");
    kill_all_named("ExamClient_GD.exe");
    kill_all_named("ExamClient_SZ.exe");
    g_svcTried = 0;
    g_nofsOn = 0;
    g3log("[+] 已停止考生端");
    return 0;
}
/* 每次启动/快速拉起前，尽量删掉上一轮考生端日志（被占用时忽略） */
static int clean_client_logs(void) {
    char pat[MAX_PATH], f[MAX_PATH];
    WIN32_FIND_DATAA fd;
    HANDLE h;
    int n = 0;
    if (!g_clientRoot[0]) return 0;
    snprintf(pat, sizeof(pat), "%s\\log\\ExamClient*.log", g_clientRoot);
    h = FindFirstFileA(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        /* 不删 Agent 日志，只清 ExamClient 自己的日志 */
        if (!_strnicmp(fd.cFileName, "ExamClientAgent", 15)) continue;
        snprintf(f, sizeof(f), "%s\\log\\%s", g_clientRoot, fd.cFileName);
        if (DeleteFileA(f)) n++;
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    return n;
}
/* The task's module is a UUID-named .upk (ModuleName from task config); the
 * client must receive it via --shell-app-package or it falls back to
 * Default.upk and loads the wrong flow.  The agent already resolved it and
 * printed it in its log, so read the newest agent log first. */
static void __attribute__((unused)) pick_module_package(char *out, size_t cap) {
    static const char key[] = "--shell-app-package=";
    char pat[MAX_PATH], f[MAX_PATH], dir[MAX_PATH];
    WIN32_FIND_DATAA fd;
    FILETIME best;
    HANDLE h;
    out[0] = 0;
    memset(&best, 0, sizeof(best));
    snprintf(pat, sizeof(pat), "%s\\log\\ExamClientAgent*.log", g_clientRoot);
    h = FindFirstFileA(pat, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            char *buf;
            DWORD sz, got = 0;
            HANDLE lh;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            if (CompareFileTime(&fd.ftLastWriteTime, &best) < 0) continue;
            snprintf(f, sizeof(f), "%s\\log\\%s", g_clientRoot, fd.cFileName);
            lh = CreateFileA(f, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                             NULL, OPEN_EXISTING, 0, NULL);
            if (lh == INVALID_HANDLE_VALUE) continue;
            sz = GetFileSize(lh, NULL);
            if (sz == INVALID_FILE_SIZE || sz == 0 || sz > (8u << 20)) {
                CloseHandle(lh);
                continue;
            }
            buf = malloc(sz + 1);
            if (buf && ReadFile(lh, buf, sz, &got, NULL)) {
                char *p = buf, *last = NULL;
                buf[got] = 0;
                while ((p = strstr(p, key)) != NULL) {
                    last = p + sizeof(key) - 1;
                    p = last;
                }
                if (last) {
                    size_t len = 0;
                    while (last[len] && last[len] != ' ' && last[len] != '\r' &&
                           last[len] != '\n' && last[len] != '"')
                        len++;
                    if (len > 0 && len < cap) {
                        memcpy(out, last, len);
                        out[len] = 0;
                        best = fd.ftLastWriteTime;
                    }
                }
            }
            free(buf);
            CloseHandle(lh);
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    if (out[0]) return;
    /* fallback: first .upk in the unpacked task */
    snprintf(dir, sizeof(dir), "%s\\ExamData\\kdxf\\1000\\Papers\\Modules", g_serverRoot);
    snprintf(pat, sizeof(pat), "%s\\*.upk", dir);
    h = FindFirstFileA(pat, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
                snprintf(out, cap, "%s", fd.cFileName);
                break;
            }
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    if (!out[0]) snprintf(out, cap, "Default.upk");
}
typedef struct {
    char mac[80];
    char room[24];
    char pkg[MAX_PATH];
    char ip[64];
    int ecpId;
} AGENTPARAM;

static void parse_agent_params(AGENTPARAM *ap);
/* The agent already resolved the exact launch parameters (real MAC, ecpId,
 * room, task .upk) and logs them before every launch:
 *   ====start ExamClient param==== --shell-app-IP=... --shell-app-Mac=...
 * Reuse the last such line so the UI we start matches the registered machine. */
static void __attribute__((unused)) parse_agent_params(AGENTPARAM *ap) {
    char pat[MAX_PATH], f[MAX_PATH];
    WIN32_FIND_DATAA fd;
    FILETIME best;
    HANDLE h;
    memset(ap, 0, sizeof(*ap));
    memset(&best, 0, sizeof(best));
    snprintf(pat, sizeof(pat), "%s\\log\\ExamClientAgent*.log", g_clientRoot);
    h = FindFirstFileA(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        char *buf, *mark, *line, *eol;
        DWORD sz, got = 0;
        HANDLE lh;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        if (CompareFileTime(&fd.ftLastWriteTime, &best) < 0) continue;
        snprintf(f, sizeof(f), "%s\\log\\%s", g_clientRoot, fd.cFileName);
        lh = CreateFileA(f, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                         NULL, OPEN_EXISTING, 0, NULL);
        if (lh == INVALID_HANDLE_VALUE) continue;
        sz = GetFileSize(lh, NULL);
        if (sz == INVALID_FILE_SIZE || sz == 0 || sz > (16u << 20)) {
            CloseHandle(lh);
            continue;
        }
        buf = malloc(sz + 1);
        if (buf && ReadFile(lh, buf, sz, &got, NULL)) {
            buf[got] = 0;
            mark = NULL;
            {
                char *p = buf;
                while ((p = strstr(p, "====start ExamClient param====")) != NULL) {
                    mark = p;
                    p += strlen("====start ExamClient param====");
                }
            }
            if (mark) {
                line = mark;
                eol = strchr(line, '\r');
                if (!eol) eol = strchr(line, '\n');
                if (eol) *eol = 0;
                take_val(ap->mac, sizeof(ap->mac), line, "--shell-app-mac=");
                take_val(ap->room, sizeof(ap->room), line, "--shell-app-ecproomcode=");
                take_val(ap->pkg, sizeof(ap->pkg), line, "--shell-app-package=");
                take_val(ap->ip, sizeof(ap->ip), line, "--shell-app-ip=");
                {
                    char idbuf[16];
                    idbuf[0] = 0;
                    take_val(idbuf, sizeof(idbuf), line, "--shell-app-ecpid=");
                    if (idbuf[0]) ap->ecpId = atoi(idbuf);
                }
                best = fd.ftLastWriteTime;
            }
        }
        free(buf);
        CloseHandle(lh);
    } while (FindNextFileA(h, &fd));
    FindClose(h);
}
/* Count registered exam machines.  Do not require status==1: the "online"
 * flag lives in a Redis heartbeat bucket, but setOneClickCheck only needs the
 * machine row, so a registered client is enough. */
static int count_online_clients(const char *body, DWORD n) {
    char *buf = malloc(n + 1);
    const char *p;
    int total = 0;
    if (!buf) return 0;
    memcpy(buf, body, n); buf[n] = 0;
    p = buf;
    while ((p = strstr(p, "\"ecpKey\":\"")) != NULL) {
        total++;
        p += 10;
    }
    free(buf);
    return total;
}
static DWORD WINAPI quick_launch_impl(LPVOID unused) {
    int st, online = 0, code = 0;
    unsigned char *b = NULL;
    DWORD n = 0;
    (void)unused;
    g_shellWant = 0;            /* 本地部署不自动连接反弹 shell */
    read_ports();
    if (!g_serverRoot[0] || !g_clientRoot[0]) {
        g3log("[!] 请先选择监考端和考生端目录");
        return 1;
    }
    if (!server_ok()) {
        if (!launch_server()) { g3log("[!] 监考端启动失败"); return 1; }
    }
    g3log("[+] 监考端已就绪");
    {
        int i;
        for (i = 0; i < 75 && g_srvBusy; i++) Sleep(200);
    }
    {
        char m[160];
        snprintf(m, sizeof(m), "[*] socket 127.0.0.1:9097 -> %s",
                 port_open(9097) ? "可连接" : "不可连接");
        g3log(m);
    }
    if (!api_token()) { g3log("[!] 取 token 失败"); return 1; }
    {
        int rm = clean_client_logs();
        if (rm) {
            char m[160];
            snprintf(m, sizeof(m), "[*] 已删除上一轮考生端日志 %d 个", rm);
            g3log(m);
        }
    }

    /* 1) 释放默认考试包（ExamData\1000.zip -> ExamData\kdxf\1000）。
     *    没有这一步客户端拿不到试卷/模块，界面就是白屏。 */
    b = NULL; n = 0;
    st = http_get_t("/environmentCheck/unZipDefaultTask", g_token, &b, &n);
    free(b);
    {
        char m[160];
        snprintf(m, sizeof(m), "[*] 释放默认考试包 -> HTTP %d", st);
        g3log(m);
    }
    /* 2) 释放默认考试包之后，客户端由当前会话的 agent 拉起（见第 4 步） */
    g_svcTried = 0;
    {
        int iniok = write_client_ini();
        char m[320];
        snprintf(m, sizeof(m), "[*] 写入 %s\\shell.ini -> %s", g_clientBin,
                 iniok ? "成功" : "失败");
        g3log(m);
    }
    ensure_agent_service();

    /* 3) 服务端必须先把 1000 设为当前任务：否则 getStartupInfoExamClient
     *    直接抛“未找到监考任务”，客户端连上后立刻退出；isStartUp=1 才会
     *    让考试机服务按服务端下发的完整参数自己拉起 UI。 */
    b = NULL; n = 0;
    st = http_get_t("/monitor/setDefaultPage?taskId=1000&url=/monitor/index.html",
                    g_token, &b, &n);
    free(b);
    {
        char m[160];
        snprintf(m, sizeof(m), "[*] 设置当前任务 1000 -> HTTP %d", st);
        g3log(m);
    }
    b = NULL; n = 0;
    st = http_get_t("/monitor/lockClient?lockStatus=1", g_token, &b, &n);
    free(b);
    {
        char m[160];
        snprintf(m, sizeof(m), "[*] 放行考试机启动 -> HTTP %d", st);
        g3log(m);
    }
    /* enterMonitor 会把 1000 的 .upk 算进 cuurenttaskmodulesmd 并置
     * isStartUp=1；不做这一步 agent 一直报“当前任务不存在”，也不会注册。 */
    b = NULL; n = 0;
    st = http_get_t("/monitor/enterMonitor?taskId=1000", g_token, &b, &n);
    free(b);
    {
        char m[160];
        snprintf(m, sizeof(m), "[*] 进入监考(生成模块MD5) -> HTTP %d", st);
        g3log(m);
    }

    /* 4) isStartUp 保持 1，由当前会话里的 agent 自己拉起客户端；这里只
     *    补齐模块、等待进程出现并在其加载完成后注入取消全屏 DLL。 */
    {
        char m[200];
        int nm = copy_client_modules();
        snprintf(m, sizeof(m), "[*] 复制考试模块 %d 个，等待考试机拉起考生端", nm);
        g3log(m);
    }
    wait_client_and_inject(40);

    /* 5) 注册数量仅用于提示，不再作为中止条件（心跳 status 不可靠） */
    b = NULL; n = 0;
    st = http_get_t("/client/getAllClients", g_token, &b, &n);
    online = (st == 200 && b) ? count_online_clients((char *)b, n) : 0;
    code = body_code(b, n);
    free(b);

    /* 5) 注册数量（setOneClickCheck 依赖考试机行） */
    {
        char m[200];
        snprintf(m, sizeof(m), "[*] 已注册考试机 %d 台 (HTTP %d, code %d)", online, st, code);
        g3log(m);
    }

    /* 6) 清掉上一轮的场次/考生，保证这一次按当前考试机重新生成 */
    b = NULL; n = 0;
    st = http_get_t("/environmentCheck/clearExamInfo", g_token, &b, &n);
    code = body_code(b, n);
    free(b);
    {
        char m[200];
        snprintf(m, sizeof(m), "[*] 清理旧检测数据 -> HTTP %d (code %d)", st, code);
        g3log(m);
    }

    /* 一键环境检测：服务端按已注册考试机生成考生，
     * 准考证号 = 场次号 + 三位座位号（也是客户端自动登录用的账号）。 */
    b = NULL; n = 0;
    st = http_get_t("/environmentCheck/setOneClickCheck?runNumber=1", g_token, &b, &n);
    code = body_code(b, n);
    free(b);
    {
        char m[200];
        snprintf(m, sizeof(m), "[*] 生成考试批次/考生 -> HTTP %d (code %d)", st, code);
        g3log(m);
    }

    /* 7) 开始检测：场次进入准备阶段，客户端环境检测页自动登录 */
    b = NULL; n = 0;
    st = http_get_t("/environmentCheck/beginAutoCheck", g_token, &b, &n);
    code = body_code(b, n);
    free(b);
    {
        char m[200];
        snprintf(m, sizeof(m), "[*] 开始环境检测 -> HTTP %d (code %d)", st, code);
        g3log(m);
    }
    g3log("[+] 虚拟考试已拉起，可在“考生端”页刷新名单");
    return 0;
}

DWORD WINAPI quick_launch_thread(LPVOID unused) {
    if (InterlockedExchange(&g_localBusy, 1)) {
        g3log("[*] 上一次启动还在进行，已忽略重复点击");
        return 1;
    }
    quick_launch_impl(unused);
    InterlockedExchange(&g_localBusy, 0);
    return 0;
}

static DWORD WINAPI start_clients_impl(LPVOID unused) {
    int i;
    unsigned char *b = NULL;
    DWORD n = 0;
    int st;
    (void)unused;
    g_shellWant = 0;            /* 本地部署不自动连接反弹 shell */
    read_ports();
    if (!g_clientRoot[0]) { g3log("[!] 未选择考生端目录"); return 1; }
    if (!api_token()) { g3log("[!] 取 token 失败（先启动监考端）"); return 1; }
    for (i = 0; i < 75 && g_srvBusy; i++) Sleep(200);
    {
        int rm = clean_client_logs();
        if (rm) {
            char m[160];
            snprintf(m, sizeof(m), "[*] 已删除上一轮考生端日志 %d 个", rm);
            g3log(m);
        }
    }
    /* 只点“启动考生端”时也要先释放默认考试包，否则 modules 为空会白屏 */
    b = NULL; n = 0;
    st = http_get_t("/environmentCheck/unZipDefaultTask", g_token, &b, &n);
    free(b);
    {
        char m[160];
        snprintf(m, sizeof(m), "[*] 释放默认考试包 -> HTTP %d", st);
        g3log(m);
    }
    g_svcTried = 0;
    {
        int iniok = write_client_ini();
        char m[320];
        snprintf(m, sizeof(m), "[*] 写入 %s\\shell.ini -> %s", g_clientBin,
                 iniok ? "成功" : "失败");
        g3log(m);
    }
    ensure_agent_service();
    {
        st = http_get_t("/monitor/setDefaultPage?taskId=1000&url=/monitor/index.html",
                        g_token, &b, &n);
        free(b);
        b = NULL; n = 0;
        st = http_get_t("/monitor/lockClient?lockStatus=1", g_token, &b, &n);
        free(b);
        b = NULL; n = 0;
        st = http_get_t("/monitor/enterMonitor?taskId=1000", g_token, &b, &n);
        free(b);
        {
            char m[160];
            snprintf(m, sizeof(m), "[*] 设置任务/生成模块MD5 -> HTTP %d", st);
            g3log(m);
        }
    }
    /* isStartUp=1，由当前会话里的 agent 拉起客户端；这里只补模块并等待 */
    {
        char m[200];
        int nm = copy_client_modules();
        snprintf(m, sizeof(m), "[*] 复制考试模块 %d 个，等待考试机拉起考生端", nm);
        g3log(m);
    }
    wait_client_and_inject(40);
    return 0;
}

DWORD WINAPI start_clients_thread(LPVOID unused) {
    if (InterlockedExchange(&g_localBusy, 1)) {
        g3log("[*] 上一次启动还在进行，已忽略重复点击");
        return 1;
    }
    start_clients_impl(unused);
    InterlockedExchange(&g_localBusy, 0);
    return 0;
}
