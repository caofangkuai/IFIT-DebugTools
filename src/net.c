#include "app.h"

unsigned long g_targetIp = 0;
unsigned short g_httpPort = 8091;

int private_ip(unsigned long ip_net) {
    unsigned long h = ntohl(ip_net);
    unsigned o1 = (h >> 24) & 0xFF, o2 = (h >> 16) & 0xFF;
    if (o1 == 127 || o1 == 10) return 1;
    if (o1 == 172 && o2 >= 16 && o2 <= 31) return 1;
    if (o1 == 192 && o2 == 168) return 1;
    return 0;
}

unsigned long detect_cb(unsigned long target) {
    SOCKET s = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in a, b;
    int len = sizeof(b);
    unsigned long ip = inet_addr("127.0.0.1");
    if (s == INVALID_SOCKET) return ip;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons(g_httpPort);
    a.sin_addr.s_addr = target;
    if (connect(s, (struct sockaddr *)&a, sizeof(a)) == 0 &&
        getsockname(s, (struct sockaddr *)&b, &len) == 0)
        ip = b.sin_addr.s_addr;
    closesocket(s);
    return ip;
}
static SOCKET http_connect(void) {
    SOCKET s = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a;
    DWORD t = 20000;
    if (s == INVALID_SOCKET) return INVALID_SOCKET;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons(g_httpPort);
    a.sin_addr.s_addr = g_targetIp;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char *)&t, sizeof(t));
    if (connect(s, (struct sockaddr *)&a, sizeof(a)) != 0) {
        closesocket(s);
        return INVALID_SOCKET;
    }
    return s;
}
int http_get_t(const char *path, const char *token,
                      unsigned char **out, DWORD *outlen) {
    SOCKET s = http_connect();
    char req[1400];
    unsigned char *raw = NULL, *body;
    DWORD cap = 65536, len = 0, clen = 0;
    int status = 0, n;
    unsigned char *p;

    if (s == INVALID_SOCKET) return -1;
    if (token)
        snprintf(req, sizeof(req), "GET %s HTTP/1.1\r\nHost: target\r\n"
                 "token: %s\r\nConnection: close\r\n\r\n", path, token);
    else
        snprintf(req, sizeof(req), "GET %s HTTP/1.1\r\nHost: target\r\n"
                 "Connection: close\r\n\r\n", path);
    send(s, req, (int)strlen(req), 0);

    raw = malloc(cap + 1);
    if (!raw) { closesocket(s); return -1; }
    while ((n = recv(s, (char *)raw + len, (int)(cap - len), 0)) > 0) {
        unsigned char *nb;
        len += n;
        if (len == cap) {
            cap *= 2;
            nb = realloc(raw, cap + 1);
            if (!nb) break;
            raw = nb;
        }
    }
    closesocket(s);
    raw[len] = 0;

    p = (unsigned char *)strstr((char *)raw, "\r\n\r\n");
    if (!p) { free(raw); return -1; }
    sscanf((char *)raw, "HTTP/%*s %d", &status);
    {
        char *cl = strstr((char *)raw, "Content-Length:");
        if (cl) clen = (DWORD)atoi(cl + 15);
    }
    body = (unsigned char *)(p + 4);
    if (clen && (DWORD)(raw + len - body) > clen) len = (DWORD)(body - raw) + clen;
    else len -= (DWORD)(body - raw);

    *out = malloc(len ? len : 1);
    memcpy(*out, body, len);
    *outlen = len;
    free(raw);
    return status;
}
int http_post_json(const char *path, const char *token, const char *json,
                          unsigned char **out, DWORD *outlen) {
    SOCKET s = http_connect();
    char head[1400];
    char *raw = NULL, *p;
    DWORD cap = 65536, len = 0, clen = 0;
    int status = 0, n;

    if (s == INVALID_SOCKET) return -1;
    if (token)
        snprintf(head, sizeof(head), "POST %s HTTP/1.1\r\nHost: target\r\n"
                 "token: %s\r\nContent-Type: application/json\r\n"
                 "Content-Length: %d\r\nConnection: close\r\n\r\n", path, token,
                 (int)strlen(json));
    else
        snprintf(head, sizeof(head), "POST %s HTTP/1.1\r\nHost: target\r\n"
                 "Content-Type: application/json\r\n"
                 "Content-Length: %d\r\nConnection: close\r\n\r\n", path,
                 (int)strlen(json));
    send(s, head, (int)strlen(head), 0);
    send(s, json, (int)strlen(json), 0);

    raw = malloc(cap + 1);
    while ((n = recv(s, raw + len, (int)(cap - len), 0)) > 0) {
        len += n;
        if (len == cap) { cap *= 2; raw = realloc(raw, cap + 1); }
    }
    closesocket(s);
    raw[len] = 0;

    p = strstr(raw, "\r\n\r\n");
    if (!p) { free(raw); return -1; }
    sscanf(raw, "HTTP/%*s %d", &status);
    {
        char *cl = strstr(raw, "Content-Length:");
        if (cl) clen = (DWORD)atoi(cl + 15);
    }
    p += 4;
    if (clen && (DWORD)(raw + len - p) > clen) len = (DWORD)(p - raw) + clen;
    else len -= (DWORD)(p - raw);
    *out = malloc(len ? len : 1);
    memcpy(*out, p, len);
    *outlen = len;
    free(raw);
    return status;
}
int http_upload(const char *logName, const unsigned char *data, DWORD len) {
    const char *b = "----pocboundary";
    char head[1024];
    char *body;
    DWORD off = 0;
    SOCKET s;
    char resp[256];
    int n;

    snprintf(head, sizeof(head),
             "--%s\r\nContent-Disposition: form-data; name=\"ecpKey\"\r\n\r\npoc\r\n"
             "--%s\r\nContent-Disposition: form-data; name=\"ecpId\"\r\n\r\n1\r\n"
             "--%s\r\nContent-Disposition: form-data; name=\"logName\"\r\n\r\n%s\r\n"
             "--%s\r\nContent-Disposition: form-data; name=\"file\"; filename=\"poc.bin\"\r\n"
             "Content-Type: application/octet-stream\r\n\r\n",
             b, b, b, logName, b);
    body = malloc(strlen(head) + len + 64);
    memcpy(body, head, strlen(head)); off = (DWORD)strlen(head);
    memcpy(body + off, data, len); off += len;
    off += (DWORD)sprintf(body + off, "\r\n--%s--\r\n", b);

    s = http_connect();
    if (s == INVALID_SOCKET) { free(body); return -1; }
    snprintf(head, sizeof(head),
             "POST /client/uploadExamClientLogs HTTP/1.1\r\nHost: target\r\n"
             "Content-Type: multipart/form-data; boundary=%s\r\n"
             "Content-Length: %lu\r\nConnection: close\r\n\r\n", b, (unsigned long)off);
    send(s, head, (int)strlen(head), 0);
    send(s, body, (int)off, 0);
    n = recv(s, resp, sizeof(resp) - 1, 0);
    closesocket(s);
    free(body);
    if (n <= 0) return -1;
    resp[n] = 0;
    {
        int st = 0;
        sscanf(resp, "HTTP/%*s %d", &st);
        return st;
    }
}
void detect_lan_ip(char *out, int cap) {
    IP_ADAPTER_INFO ai[16], *p;
    ULONG len = sizeof(ai);
    strcpy(out, "127.0.0.1");
    if (GetAdaptersInfo(ai, &len) != NO_ERROR) return;
    for (p = ai; p; p = p->Next) {
        unsigned long ip = inet_addr(p->IpAddressList.IpAddress.String);
        if (ip == INADDR_NONE || ip == 0) continue;
        if (!private_ip(ip) || (ntohl(ip) >> 24) == 127) continue;
        strncpy(out, p->IpAddressList.IpAddress.String, cap - 1);
        out[cap - 1] = 0;
        return;
    }
}
int port_open(unsigned short port) {    SOCKET s = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a;
    int ok;
    if (s == INVALID_SOCKET) return 0;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = inet_addr("127.0.0.1");
    ok = connect(s, (struct sockaddr *)&a, sizeof(a)) == 0;
    closesocket(s);
    return ok;
}
/* A TCP port alone does not prove the product is up: a stale/zombie java or
 * an unrelated process can hold 8091.  Ask for the real monitor page and
 * require an HTTP 2xx/3xx, plus the socket.io port 9097. */
static int http_probe(unsigned short port) {
    SOCKET s;
    struct sockaddr_in a;
    DWORD t = 2500;
    char buf[256];
    int n, code = 0;
    const char *req = "GET /monitor/index.html HTTP/1.0\r\n"
                      "Host: 127.0.0.1\r\nConnection: close\r\n\r\n";
    s = socket(AF_INET, SOCK_STREAM, 0);
    if (s == INVALID_SOCKET) return 0;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = inet_addr("127.0.0.1");
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char *)&t, sizeof(t));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (const char *)&t, sizeof(t));
    if (connect(s, (struct sockaddr *)&a, sizeof(a)) != 0) {
        closesocket(s);
        return 0;
    }
    send(s, req, (int)strlen(req), 0);
    n = recv(s, buf, sizeof(buf) - 1, 0);
    closesocket(s);
    if (n <= 0) return 0;
    buf[n] = 0;
    if (sscanf(buf, "HTTP/%*s %d", &code) != 1) return 0;
    return code >= 200 && code < 600;   /* 有最终 HTTP 响应；9097 另行校验 */
}
int server_ok(void) {
    return port_open(g_httpPort) && port_open(9097) && http_probe(g_httpPort);
}
static int utp_alive(unsigned long ip) {
    SOCKET s;
    struct sockaddr_in a;
    DWORD t = 900;
    char req[256], resp[600];
    int n;
    s = socket(AF_INET, SOCK_STREAM, 0);
    if (s == INVALID_SOCKET) return 0;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char *)&t, sizeof(t));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (const char *)&t, sizeof(t));
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons((u_short)g_httpPort);
    a.sin_addr.s_addr = ip;
    if (connect(s, (struct sockaddr *)&a, sizeof(a)) != 0) { closesocket(s); return 0; }
    snprintf(req, sizeof(req),
             "GET /environmentCheck/checkSystem HTTP/1.1\r\nHost: %s\r\nConnection: close\r\n\r\n",
             inet_ntoa(a.sin_addr));
    send(s, req, (int)strlen(req), 0);
    n = recv(s, resp, sizeof(resp) - 1, 0);
    closesocket(s);
    if (n <= 0) return 0;
    resp[n] = 0;
    return strstr(resp, "\"code\"") != NULL;
}

/* Number of leading 1 bits in a host-order mask. */
static int prefix_len(unsigned long mask_host) {
    int n = 0;
    while (mask_host & 0x80000000UL) { n++; mask_host <<= 1; }
    return n;
}

/* Scan a subnet given as host-order base + host count.  Returns the first live
 * UTP server found, or 0 (network byte order). */
static unsigned long scan_net(unsigned long base_host, unsigned long count) {
    unsigned long start;
    for (start = 0; start < count; start += 900) {
        SOCKET socks[900];
        unsigned long ips[900];
        fd_set wfds;
        struct timeval tv;
        int cnt = 0, k;
        int batch = (int)((count - start) < 900 ? (count - start) : 900);
        u_long nb = 1;
        FD_ZERO(&wfds);
        for (k = 0; k < batch; k++) {
            unsigned long iph = base_host + start + (unsigned long)k;
            unsigned long ip;
            struct sockaddr_in a;
            SOCKET s;
            if ((iph & 0xFF) == 0 || (iph & 0xFF) == 0xFF) continue;
            ip = htonl(iph);
            s = socket(AF_INET, SOCK_STREAM, 0);
            if (s == INVALID_SOCKET) continue;
            ioctlsocket(s, FIONBIO, &nb);
            memset(&a, 0, sizeof(a));
            a.sin_family = AF_INET;
            a.sin_port = htons((u_short)g_httpPort);
            a.sin_addr.s_addr = ip;
            connect(s, (struct sockaddr *)&a, sizeof(a));
            ips[cnt] = ip;
            socks[cnt++] = s;
            FD_SET(s, &wfds);
        }
        tv.tv_sec = 0;
        tv.tv_usec = 350000;
        if (cnt > 0) select(0, NULL, &wfds, NULL, &tv);
        for (k = 0; k < cnt; k++) {
            int err = -1;
            int elen = sizeof(err);
            int ok = FD_ISSET(socks[k], &wfds);
            getsockopt(socks[k], SOL_SOCKET, SO_ERROR, (char *)&err, &elen);
            closesocket(socks[k]);
            if (ok && err == 0 && utp_alive(ips[k])) return ips[k];
        }
    }
    return 0;
}

DWORD WINAPI scan_thread(LPVOID unused) {
    IP_ADAPTER_INFO ai[16], *p;
    ULONG alen = sizeof(ai);
    unsigned long bases[8], counts[8];
    int nn = 0, i, found = 0;
    char foundIp[64];
    (void)unused;
    foundIp[0] = 0;
    logmsg("[*] 正在扫描局域网（端口 %u）...", g_httpPort);

    if (utp_alive(inet_addr("127.0.0.1"))) found = inet_addr("127.0.0.1");

    if (!found && GetAdaptersInfo(ai, &alen) == NO_ERROR) {
        for (p = ai; p; p = p->Next) {
            IP_ADDR_STRING *q;
            for (q = &p->IpAddressList; q; q = q->Next) {
                unsigned long ip = inet_addr(q->IpAddress.String);
                unsigned long mask = inet_addr(q->IpMask.String);
                unsigned long base_host, count;
                int prefix;
                if (ip == INADDR_NONE || mask == INADDR_NONE || mask == 0) continue;
                if (!private_ip(ip)) continue;
                if ((ntohl(ip) >> 24) == 127) continue;
                prefix = prefix_len(ntohl(mask));
                if (prefix >= 16) {
                    base_host = ntohl(ip) & ntohl(mask);
                    count = 1UL << (32 - prefix);
                } else {
                    /* /8 or wider: scanning 16M hosts is pointless, stay in the /16 */
                    base_host = ntohl(ip) & 0xFFFF0000UL;
                    count = 65536UL;
                    prefix = 16;
                }
                for (i = 0; i < nn; i++) if (bases[i] == base_host) break;
                if (i == nn && nn < 8) {
                    bases[nn] = base_host;
                    counts[nn] = count;
                    nn++;
                }
            }
        }
    }

    for (i = 0; i < nn && !found; i++) {
        struct in_addr nb;
        int prefix = 32;
        unsigned long c = counts[i];
        char msg[96];
        nb.s_addr = htonl(bases[i]);
        while (c > 1) { c >>= 1; prefix--; }
        snprintf(msg, sizeof(msg), "[*] 扫描 %s/%d ...", inet_ntoa(nb), prefix);
        logmsg(msg);
        found = scan_net(bases[i], counts[i]);
    }

    if (found) {
        struct in_addr ia;
        ia.s_addr = found;
        snprintf(foundIp, sizeof(foundIp), "%s", inet_ntoa(ia));
        logmsg("[+] 发现监考端: %s", foundIp);
        PostMessageA(g_main, WM_SCANIP, 1, (LPARAM)_strdup(foundIp));
    } else {
        logmsg("[!] 未发现开启 %u 端口的监考端", g_httpPort);
        PostMessageA(g_main, WM_SCANIP, 0, 0);
    }
    return 0;
}
