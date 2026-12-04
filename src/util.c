#include "app.h"
#include <shlobj.h>

/* 删除本机 temp 下遗留的 Chrome 隔离 profile（ifit_chrome_*）。每次启动
 * 工具清一次，本地部署/反复测试不会越积越多。 */
void clean_temp_profiles(void) {
    char dir[MAX_PATH], pat[MAX_PATH];
    WIN32_FIND_DATAA fd;
    HANDLE h;
    GetTempPathA(MAX_PATH, dir);
    snprintf(pat, sizeof(pat), "%sifit_chrome_*", dir);
    h = FindFirstFileA(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        SHFILEOPSTRUCTA op;
        char full[MAX_PATH + 2];
        size_t n;
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
        if (!strcmp(fd.cFileName, ".") || !strcmp(fd.cFileName, "..")) continue;
        snprintf(full, sizeof(full), "%s%s", dir, fd.cFileName);
        n = strlen(full);
        full[n + 1] = 0;              /* SHFileOperation 需要双 NUL 结尾 */
        memset(&op, 0, sizeof(op));
        op.wFunc = FO_DELETE;
        op.pFrom = full;
        op.fFlags = FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI | FOF_NOCONFIRMMKDIR;
        SHFileOperationA(&op);
    } while (FindNextFileA(h, &fd));
    FindClose(h);
}

const char *zh(const char *u8) {
    static char bufs[8][1024];
    static int idx = 0;
    static WCHAR wbuf[1024];
    char *out = bufs[idx = (idx + 1) % 8];
    if (MultiByteToWideChar(CP_UTF8, 0, u8, -1, wbuf, 1024) <= 0) return u8;
    WideCharToMultiByte(CP_ACP, 0, wbuf, -1, out, 1024, NULL, NULL);
    return out;
}

/* Output coming back from cmd.exe / PowerShell is already in the local ANSI
 * code page.  Convert it only when it really is valid UTF-8 (our own
 * disconnect notices); otherwise pass it through untouched so GBK banners
 * like "Microsoft Windows [版本 ...]" are not mangled. */
const char *u8_or_acp(const char *s) {
    static char bufs[4][4096];
    static int idx = 0;
    WCHAR w[2048];
    char *out;
    if (!s) return "";
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, -1, w, 2048) <= 0)
        return s;
    out = bufs[idx = (idx + 1) % 4];
    if (WideCharToMultiByte(CP_ACP, 0, w, -1, out, 4096, NULL, NULL) <= 0)
        return s;
    return out;
}
char g_guiLogPath[MAX_PATH];
/* append one line to the DebugTools log file (used by the log exporter).
 * Callers feed a mix of UTF-8 literals and CP_ACP (GBK) strings produced by
 * zh(), so normalize to UTF-8 before writing; the file itself starts with a
 * UTF-8 BOM so editors do not guess wrong. */
void flog(const char *a) {
    HANDLE h;
    DWORD wr;
    SYSTEMTIME st;
    char line[4096], u8[8192];
    WCHAR w[4096];
    int n, wl, ul;
    if (!g_guiLogPath[0]) return;
    GetLocalTime(&st);
    n = snprintf(line, sizeof(line), "[%02d:%02d:%02d] %s\r\n",
                 st.wHour, st.wMinute, st.wSecond, a);
    if (n < 0) return;
    if (n >= (int)sizeof(line)) n = sizeof(line) - 1;
    line[n] = 0;
    wl = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, line, -1, w, 4096);
    if (wl <= 0)
        wl = MultiByteToWideChar(CP_ACP, 0, line, -1, w, 4096);
    ul = wl > 0 ? WideCharToMultiByte(CP_UTF8, 0, w, -1, u8, sizeof(u8) - 1, NULL, NULL) : 0;
    if (ul <= 0) return;
    u8[ul] = 0;
    h = CreateFileA(g_guiLogPath, FILE_APPEND_DATA,
                    FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                    OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h != INVALID_HANDLE_VALUE) {
        WriteFile(h, u8, (DWORD)(ul - 1), &wr, NULL);
        CloseHandle(h);
    }
}

void logmsg(const char *fmt, ...) {
    char u8[2048], a[2048];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(u8, sizeof(u8), fmt, ap);
    va_end(ap);
    strncpy(a, zh(u8), sizeof(a) - 1);
    a[sizeof(a) - 1] = 0;
    flog(a);
    SendMessageA(g_log, EM_SETSEL, (WPARAM)-1, (LPARAM)-1);
    SendMessageA(g_log, EM_REPLACESEL, FALSE, (LPARAM)a);
    SendMessageA(g_log, EM_REPLACESEL, FALSE, (LPARAM)"\r\n");
}
int read_file(const char *path, unsigned char **out, DWORD *outLen) {
    HANDLE h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           NULL, OPEN_EXISTING, 0, NULL);
    DWORD size, got = 0;
    if (h == INVALID_HANDLE_VALUE) return 0;
    size = GetFileSize(h, NULL);
    if (size == INVALID_FILE_SIZE) { CloseHandle(h); return 0; }
    *out = malloc(size ? size : 1);
    if (!ReadFile(h, *out, size, &got, NULL) || got != size) {
        CloseHandle(h); free(*out); *out = NULL; return 0;
    }
    CloseHandle(h);
    *outLen = size;
    return 1;
}

int write_file(const char *path, const unsigned char *data, DWORD len) {
    HANDLE h = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    DWORD wrote = 0;
    int ok;
    if (h == INVALID_HANDLE_VALUE) return 0;
    ok = WriteFile(h, data, len, &wrote, NULL) && wrote == len;
    CloseHandle(h);
    return ok;
}
void join_path(char *out, const char *a, const char *b) {
    size_t la = strlen(a);
    if (la && (a[la - 1] == '\\' || a[la - 1] == '/')) snprintf(out, MAX_PATH, "%s%s", a, b);
    else snprintf(out, MAX_PATH, "%s\\%s", a, b);
}
char *json_val(const char *body, const char *needle) {
    const char *p, *e;
    char *v;
    size_t n;
    if (!body) return NULL;
    p = strstr(body, needle);
    if (!p) return NULL;
    p += strlen(needle);
    e = strchr(p, '"');
    if (!e) return NULL;
    n = (size_t)(e - p);
    v = malloc(n + 1);
    if (!v) return NULL;
    memcpy(v, p, n);
    v[n] = 0;
    return v;
}
/* --- tiny flat-JSON helpers (server responses are small and flat) --- */
int jget_str(const char *obj, const char *key, char *out, int cap) {
    char pat[96];
    const char *p;
    int o = 0;
    snprintf(pat, sizeof(pat), "\"%s\":\"", key);
    p = strstr(obj, pat);
    if (!p) return 0;
    p += strlen(pat);
    while (*p && *p != '"' && o < cap - 1) {
        if (*p == '\\' && p[1]) p++;
        out[o++] = *p++;
    }
    out[o] = 0;
    return 1;
}

int jget_num(const char *obj, const char *key, int *out) {
    char pat[96];
    const char *p;
    snprintf(pat, sizeof(pat), "\"%s\":", key);
    p = strstr(obj, pat);
    if (!p) return 0;
    p += strlen(pat);
    while (*p == ' ') p++;
    *out = atoi(p);
    return 1;
}
void stu_log(const char *s) {
    char *d = _strdup(s);
    flog(s);
    if (d) PostMessageA(g_main, WM_STUDENTOUT, 0, (LPARAM)d);
}
void g3log(const char *s) {
    char *d = _strdup(s);
    flog(s);
    if (d) PostMessageA(g_main, WM_STATUS3, 0, (LPARAM)d);
}
/* extract the business "code" field from a response body (0 if absent) */
int body_code(const unsigned char *b, DWORD n) {
    int code = 0;
    if (b && n) {
        char *s = malloc(n + 1);
        if (s) {
            memcpy(s, b, n); s[n] = 0;
            jget_num(s, "code", &code);
            free(s);
        }
    }
    return code;
}
DWORD find_pid(const char *name) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32 pe;
    DWORD pid = 0;
    if (snap == INVALID_HANDLE_VALUE) return 0;
    pe.dwSize = sizeof(pe);
    if (Process32First(snap, &pe)) {
        do {
            if (!_stricmp(pe.szExeFile, name)) { pid = pe.th32ProcessID; break; }
        } while (Process32Next(snap, &pe));
    }
    CloseHandle(snap);
    return pid;
}

int find_process(const char *name) {
    return find_pid(name) != 0;
}

/* Kill every process with this image name (all sessions).  taskkill /IM can
 * silently miss processes from other sessions; PIDs from the snapshot do not. */
int kill_all_named(const char *exe) {
    int n = 0, round;
    for (round = 0; round < 3; round++) {
        HANDLE snap;
        PROCESSENTRY32 pe;
        int found = 0;
        snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snap == INVALID_HANDLE_VALUE) break;
        memset(&pe, 0, sizeof(pe));
        pe.dwSize = sizeof(pe);
        if (Process32First(snap, &pe)) {
            do {
                if (_stricmp(pe.szExeFile, exe)) continue;
                {
                    HANDLE p = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE,
                                           pe.th32ProcessID);
                    if (p) {
                        TerminateProcess(p, 1);
                        WaitForSingleObject(p, 2000);
                        CloseHandle(p);
                        n++;
                        found = 1;
                    }
                }
            } while (Process32Next(snap, &pe));
        }
        CloseHandle(snap);
        if (!found) break;
        Sleep(300);
    }
    return n;
}
int run_hidden(const char *cmdline) {
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    char buf[1024];
    DWORD rc = 1;
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    memset(&pi, 0, sizeof(pi));
    snprintf(buf, sizeof(buf), "%s", cmdline);
    if (!CreateProcessA(NULL, buf, NULL, NULL, FALSE, CREATE_NO_WINDOW,
                        NULL, NULL, &si, &pi)) return -1;
    if (WaitForSingleObject(pi.hProcess, 30000) == WAIT_TIMEOUT)
        TerminateProcess(pi.hProcess, 1);   /* hung tool (e.g. taskkill) must not linger */
    GetExitCodeProcess(pi.hProcess, &rc);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return (int)rc;
}

/* Fire-and-forget helper: `sc start` can block for a long time (the service
 * never reports RUNNING in some installs), so do not wait for it. */
void run_nowait(const char *cmdline) {
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    char buf[1024];
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    memset(&pi, 0, sizeof(pi));
    snprintf(buf, sizeof(buf), "%s", cmdline);
    if (CreateProcessA(NULL, buf, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
}
/* Run a local process (no shell, hidden) with its cwd, capture stdout+stderr
 * for up to ms milliseconds.  Used for the local-server DLL injection so it
 * does not depend on the reverse shell at all. */
int run_capture(const char *cwd, const char *cmdline, DWORD ms, char **out) {
    SECURITY_ATTRIBUTES sa;
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    HANDLE rd = NULL, wr = NULL;
    char *buf = NULL;
    size_t len = 0, cap = 0;
    DWORD start;
    BOOL ok;

    if (out) *out = NULL;
    memset(&sa, 0, sizeof(sa));
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    if (!CreatePipe(&rd, &wr, &sa, 0)) return 0;
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = wr;
    si.hStdError = wr;
    {
        char *cl = _strdup(cmdline);
        memset(&pi, 0, sizeof(pi));
        ok = cl && CreateProcessA(NULL, cl, NULL, NULL, TRUE,
                                  CREATE_NO_WINDOW, NULL, cwd, &si, &pi);
        free(cl);
    }
    CloseHandle(wr);
    if (!ok) { CloseHandle(rd); return 0; }

    start = GetTickCount();
    for (;;) {
        DWORD avail = 0, got = 0, want;
        char tmp[2048];
        if (PeekNamedPipe(rd, NULL, 0, NULL, &avail, NULL) && avail) {
            want = avail > sizeof(tmp) ? (DWORD)sizeof(tmp) : avail;
            if (ReadFile(rd, tmp, want, &got, NULL) && got) {
                if (len + got + 1 > cap) {
                    size_t nc = cap ? cap * 2 : 4096;
                    while (nc < len + got + 1) nc *= 2;
                    buf = realloc(buf, nc);
                    cap = nc;
                }
                memcpy(buf + len, tmp, got);
                len += got;
                buf[len] = 0;
            }
            continue;
        }
        if (WaitForSingleObject(pi.hProcess, 0) == WAIT_OBJECT_0) break;
        if (GetTickCount() - start > ms) {
            TerminateProcess(pi.hProcess, 1);
            break;
        }
        Sleep(50);
    }
    /* drain what is left after the child exited */
    for (;;) {
        DWORD got = 0;
        char tmp[2048];
        if (!ReadFile(rd, tmp, sizeof(tmp), &got, NULL) || got == 0) break;
        if (len + got + 1 > cap) {
            size_t nc = cap ? cap * 2 : 4096;
            while (nc < len + got + 1) nc *= 2;
            buf = realloc(buf, nc);
            cap = nc;
        }
        memcpy(buf + len, tmp, got);
        len += got;
        buf[len] = 0;
    }
    CloseHandle(rd);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    if (!buf) { buf = malloc(1); if (buf) buf[0] = 0; }
    if (out) *out = buf;
    else free(buf);
    return 1;
}
/* ---------------- base64 ---------------- */

static const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

char *b64_encode(const unsigned char *in, DWORD n, DWORD *outn) {
    DWORD i, o = 0;
    char *out = malloc(((n + 2) / 3) * 4 + 4);
    for (i = 0; i + 2 < n; i += 3) {
        unsigned v = (in[i] << 16) | (in[i + 1] << 8) | in[i + 2];
        out[o++] = B64[(v >> 18) & 63];
        out[o++] = B64[(v >> 12) & 63];
        out[o++] = B64[(v >> 6) & 63];
        out[o++] = B64[v & 63];
    }
    if (i < n) {
        unsigned v = in[i] << 16;
        int rem = (int)(n - i);
        if (rem == 2) v |= in[i + 1] << 8;
        out[o++] = B64[(v >> 18) & 63];
        out[o++] = B64[(v >> 12) & 63];
        out[o++] = (rem == 2) ? B64[(v >> 6) & 63] : '=';
        out[o++] = '=';
    }
    out[o] = 0;
    *outn = o;
    return out;
}

static int b64val(int c) {
    const char *p;
    if (c == '=') return -2;
    p = strchr(B64, c);
    return p ? (int)(p - B64) : -1;
}

unsigned char *b64_decode(const char *s, DWORD n, DWORD *outn) {
    unsigned char *out = malloc(n / 4 * 3 + 4);
    DWORD i, o = 0;
    int quad[4], q = 0;
    for (i = 0; i < n; i++) {
        int v = b64val((unsigned char)s[i]);
        if (v == -1) continue;
        if (v == -2) { q++; if (q == 4) break; continue; }
        quad[q++] = v;
        if (q == 4) {
            out[o++] = (unsigned char)((quad[0] << 2) | (quad[1] >> 4));
            out[o++] = (unsigned char)(((quad[1] & 15) << 4) | (quad[2] >> 2));
            out[o++] = (unsigned char)(((quad[2] & 3) << 6) | quad[3]);
            q = 0;
        }
    }
    if (q == 3) {
        out[o++] = (unsigned char)((quad[0] << 2) | (quad[1] >> 4));
        out[o++] = (unsigned char)(((quad[1] & 15) << 4) | (quad[2] >> 2));
    } else if (q == 2) {
        out[o++] = (unsigned char)((quad[0] << 2) | (quad[1] >> 4));
    }
    *outn = o;
    return out;
}
/* case-insensitive substring */
char *ci_strstr(const char *h, const char *n) {
    size_t nl = strlen(n);
    for (; *h; h++) {
        if (!_strnicmp(h, n, nl)) return (char *)h;
    }
    return NULL;
}

void take_val(char *dst, size_t cap, const char *line, const char *key) {
    const char *p = ci_strstr(line, key);
    size_t n = 0;
    if (!p) return;
    p += strlen(key);
    while (p[n] && p[n] != ' ' && p[n] != '\r' && p[n] != '\n' && p[n] != '"') n++;
    if (n > 0 && n < cap) {
        memcpy(dst, p, n);
        dst[n] = 0;
    }
}
