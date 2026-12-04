/* app.h -- shared declarations for the IFIT DebugTools GUI modules. */
#ifndef APP_H
#define APP_H

#define WIN32_LEAN_AND_MEAN
#ifndef FD_SETSIZE
#define FD_SETSIZE 1024
#endif
#include <winsock2.h>
#include <windows.h>
#include <iphlpapi.h>
#include <shlobj.h>
#include <shellapi.h>
#include <commdlg.h>
#include <tlhelp32.h>
#include <iptypes.h>
#include <commctrl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

#define ID_IP            101
#define ID_HTTP          102
#define ID_PORT          103
#define ID_LOCAL_DEPLOY  104
#define ID_LOCAL_RESTORE 105
#define ID_REMOTE_DEPLOY 106
#define ID_REMOTE_RESTORE 107
#define ID_CMD           108
#define ID_SEND          109
#define ID_LOG           110
#define ID_START         111
#define ID_STOP          112
#define ID_FILES         113
#define ID_SCAN          114
#define ID_TAB           115

/* 考生端 tab */
#define ID2_REFRESH      130
#define ID2_PUSH         131
#define ID2_BACK         132
#define ID2_SEND         133
#define ID2_LIST         134
#define ID2_STATUS       135
#define ID2_LOG          136
#define ID2_CMD          137
#define ID2_PORT         138
#define ID2_FILES        162
#define ID2_LOCK         163
#define ID2_CLOSE        164
#define ID2_UNLOCK       165
#define ID2_RESTART      166

/* 本地部署 tab */
#define ID3_SRV_DIR      150
#define ID3_SRV_START    151
#define ID3_SRV_STOP     152
#define ID3_CLI_DIR      153
#define ID3_CLI_START    154
#define ID3_QUICK        155
#define ID3_COUNT        156
#define ID3_SEAT         157
#define ID3_LOG          158
#define ID3_NOFS         159
#define ID3_CLI_STOP     160
#define ID3_EXPORT       161

#define WM_LOGLINE   (WM_APP + 1)
#define WM_SHELLOK   (WM_APP + 2)
#define WM_SHELLOUT  (WM_APP + 3)
#define WM_SCANIP    (WM_APP + 4)
#define WM_STUDENTOK (WM_APP + 5)
#define WM_STUDENTOUT (WM_APP + 6)
#define WM_STATUS2   (WM_APP + 7)
#define WM_STATUS3   (WM_APP + 8)
#define WM_STUDENTLIST (WM_APP + 9)
#define WM_SHELLDOWN (WM_APP + 10)
#define WM_STUDENTBACK (WM_APP + 11)

typedef struct {
    char name[80];
    char seat[16];
    char ip[40];
    char mac[80];
    char room[24];
    int ecpId;
    int online;
} STUDENT;
#define MAX_STUDENT 256

/* ---- cross-file globals (defined in exactly one module) ---- */
extern HWND g_main, g_log, g_ip, g_send, g_rdeploy, g2_refresh, g3_nofs,
            g3_count, g3_seat;
extern char g_guiLogPath[MAX_PATH];

extern char g_serverRoot[MAX_PATH];
extern volatile LONG g_shellWant;
extern unsigned char *g_origLocal;
extern DWORD g_origLocalLen;
extern unsigned char *g_origRemote;
extern DWORD g_origRemoteLen;
extern int g_deployLocal;
extern unsigned short g_shellPort;
extern char g_token[1600];
extern char g_taskId[80];
extern unsigned long g_cbIp;

extern unsigned long g_targetIp;
extern unsigned short g_httpPort;

extern char g_clientRoot[MAX_PATH];
extern volatile LONG g_srvBusy;
extern volatile LONG g_nofsOn;

extern SOCKET g_shell;
extern SOCKET g_student;
extern CRITICAL_SECTION g_stuLock;
extern CRITICAL_SECTION g_pushLock;
extern CRITICAL_SECTION g_capLock;
extern CRITICAL_SECTION g_shellIo;
extern unsigned short g_studentPort;
extern int g_stMode;
extern int g_stuCur;
extern STUDENT g_stu[MAX_STUDENT];
extern int g_stuN;

/* ---- util.c ---- */
const char *zh(const char *u8);
const char *u8_or_acp(const char *s);
void flog(const char *a);
void logmsg(const char *fmt, ...);
void g3log(const char *s);
void stu_log(const char *s);
int read_file(const char *path, unsigned char **out, DWORD *outLen);
int write_file(const char *path, const unsigned char *data, DWORD len);
void join_path(char *out, const char *a, const char *b);
int run_hidden(const char *cmdline);
void clean_temp_profiles(void);
void run_nowait(const char *cmdline);
int run_capture(const char *cwd, const char *cmdline, DWORD ms, char **out);
int find_process(const char *name);
DWORD find_pid(const char *name);
int kill_all_named(const char *exe);
char *b64_encode(const unsigned char *in, DWORD n, DWORD *outn);
unsigned char *b64_decode(const char *s, DWORD n, DWORD *outn);
char *ci_strstr(const char *h, const char *n);
void take_val(char *dst, size_t cap, const char *line, const char *key);
char *json_val(const char *body, const char *needle);
int jget_str(const char *obj, const char *key, char *out, int cap);
int jget_num(const char *obj, const char *key, int *out);
int body_code(const unsigned char *b, DWORD n);

/* ---- net.c ---- */
int private_ip(unsigned long ip_net);
unsigned long detect_cb(unsigned long target);
void detect_lan_ip(char *out, int cap);
int port_open(unsigned short port);
int server_ok(void);
int http_get_t(const char *path, const char *token, unsigned char **out, DWORD *outlen);
int http_post_json(const char *path, const char *token, const char *json,
                   unsigned char **out, DWORD *outlen);
int http_upload(const char *logName, const unsigned char *data, DWORD len);
DWORD WINAPI scan_thread(LPVOID unused);

/* ---- shell.c ---- */
int shell_alive(void);
void shell_discard(void);
void shell_send_cmd(const char *cmd);
int sh_exec(const char *cmd, char **out, DWORD timeoutMs);
void trigger_shell(void);
void shell_ready(void);
void status2(const char *s);
DWORD WINAPI refresh_students_thread(LPVOID unused);
DWORD WINAPI push_student_thread(LPVOID param);
DWORD WINAPI student_recv(LPVOID unused);
void student_send_cmd(const char *cmd);
void push_client_async(int idx, int code, const char *label);
void stu_init(void);
void stu_cancel(void);
int stu_exec(const char *cmd, char **out, DWORD timeoutMs);

/* ---- server.c ---- */
int pick_root(void);
int launch_server(void);
DWORD WINAPI stop_server_thread(LPVOID unused);
DWORD WINAPI deploy_local_thread(LPVOID unused);
DWORD WINAPI deploy_remote_thread(LPVOID unused);
DWORD WINAPI restore_remote_thread(LPVOID unused);
int api_token(void);
void export_logs_dialog(void);
DWORD WINAPI start_server_thread(LPVOID unused);

/* ---- local.c ---- */
int pick_client_root(void);
void start_nofs_watch(void);
int inject_nofs_running(void);
DWORD WINAPI stop_client_thread(LPVOID unused);
DWORD WINAPI quick_launch_thread(LPVOID unused);
DWORD WINAPI start_clients_thread(LPVOID unused);

/* ---- ui.c ---- */
LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
void read_ports(void);

#endif
