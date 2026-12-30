#include "assets.h"
#include "cloudbox.h"
#include <ctype.h>

bool send_all(Sock s, const void *buf, int n) {
    const char *b = buf;
    while (n > 0) {
        int sent = (int)send(s, b, n, 0);
        if (sent <= 0)
            return false;
        b += sent;
        n -= sent;
    }
    return true;
}
bool header(Request *r, int code, const char *type, Id size, const char *extra) {
    char h[4096];
    int n = snprintf(
        h, sizeof h,
        "HTTP/1.1 %d %s\r\nConnection: close\r\nContent-Type: %s\r\nContent-Length: %lld\r\n"
        "Cache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\n"
        "Referrer-Policy: no-referrer\r\nContent-Security-Policy: default-src 'self'; img-src "
        "'self' blob: data:; style-src 'self' 'unsafe-inline'; frame-ancestors 'none'; base-uri "
        "'none'; object-src 'none'\r\n%s\r\n",
        code,
        code == 206  ? "Partial Content"
        : code < 300 ? "OK"
                     : "Error",
        type, (long long)size, extra ? extra : "");
    return n > 0 && n < (int)sizeof h && send_all(r->fd, h, n);
}
void reply(Request *r, int code, const char *json, const char *extra) {
    if (!json) {
        code = 500;
        json = "{\"error\":\"internal\"}";
    }
    int n = (int)strlen(json);
    if (header(r, code, "application/json; charset=utf-8", n, extra))
        send_all(r->fd, json, n);
}
void error_json(Request *r, int code, const char *msg) {
    char b[256];
    snprintf(b, sizeof b, "{\"error\":\"%s\"}", msg);
    reply(r, code, b, NULL);
}
static int hex(char c) {
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}
// Decode only values. Structural delimiters are split before decoding.
static bool decode(char *p) {
    char *out = p;
    for (; *p; p++) {
        if (*p == '%') {
            if (!p[1] || !p[2])
                return false;
            int a = hex(p[1]), b = hex(p[2]);
            if (a < 0 || b < 0 || !(a | b))
                return false;
            *out++ = (char)(a * 16 + b);
            p += 2;
        } else
            *out++ = *p == ' ' ? ' ' : *p == '+' ? ' ' : *p;
    }
    *out = 0;
    return true;
}
char *param(Request *r, const char *key) {
    if (!r->params)
        return "";
    size_t n = strlen(key);
    for (char *p = r->params; *p; p += strlen(p) + 1) {
        if (!strncmp(p, key, n) && p[n] == '=')
            return p + n + 1;
    }
    return "";
}
static bool split_params(Request *r, char *p) {
    if (!p || !*p)
        return true;
    // Repack decoded fields consecutively, terminated by an empty record.
    r->params = p;
    char *dst = p;
    while (p && *p) {
        char *next = strchr(p, '&');
        if (next)
            *next++ = 0;
        char *eq = strchr(p, '=');
        if (!eq || eq == p || !decode(eq + 1))
            return false;
        size_t len = strlen(p) + 1;
        memmove(dst, p, len);
        dst += len;
        p = next;
    }
    *dst = 0;
    return true;
}
Id number(Request *r, const char *key) {
    const char *p = param(r, key);
    if (!*p || p[strspn(p, "0123456789")])
        return -1;
    errno = 0;
    Id n = strtoll(p, NULL, 10);
    return errno ? -1 : n;
}
static bool host_allowed(const char *host, int port) {
    char target[64];
    snprintf(target, sizeof target, "127.0.0.1:%d", port);
    if (!strcmp(host, target))
        return true;
    snprintf(target, sizeof target, "localhost:%d", port);
    return !strcasecmp(host, target);
}
static int parse_request(Request *r) {
    char *end = NULL, *buf = r->head;
    int used = 0;
    while (!end) {
        if (used >= HEADER_MAX)
            return 431;
        int n = (int)recv(r->fd, buf + used, HEADER_MAX - used, 0);
        if (n <= 0)
            return 400;
        used += n;
        buf[used] = 0;
        end = strstr(buf, "\r\n\r\n");
    }
    *end = 0;
    int start = (int)(end + 4 - buf);
    char *line = strstr(buf, "\r\n");
    if (!line)
        return 400;
    *line = 0;
    line += 2;
    r->post = !strncmp(buf, "POST ", 5);
    if (!r->post && strncmp(buf, "GET ", 4))
        return 405;
    r->path = buf + (r->post ? 5 : 4);
    char *ver = strchr(r->path, ' ');
    if (!ver || strcmp(ver, " HTTP/1.1") || *r->path != '/')
        return 400;
    *ver = 0;
    char *query = strchr(r->path, '?');
    if (query)
        *query++ = 0;
    bool csrf = false, has_length = false, host = false;
    while (line) {
        char *next = strstr(line, "\r\n");
        if (next) {
            *next = 0;
            next += 2;
        }
        char *val = strchr(line, ':');
        if (!val)
            return 400;
        *val++ = 0;
        while (*val == ' ' || *val == '\t')
            val++;
        if (!strcasecmp(line, "Host")) {
            if (host || !host_allowed(val, r->port))
                return 403;
            host = true;
        }
        if (!strcasecmp(line, "Origin") &&
            (strncmp(val, "http://", 7) || !host_allowed(val + 7, r->port)))
            return 403;
        if (!strcasecmp(line, "X-CloudBox"))
            csrf = !strcmp(val, "1");
        if (!strcasecmp(line, "Transfer-Encoding"))
            return 400;
        if (!strcasecmp(line, "Cookie"))
            r->cookie = val;
        if (!strcasecmp(line, "Range"))
            r->range = val;
        if (!strcasecmp(line, "Content-Length")) {
            if (has_length || !*val || val[strspn(val, "0123456789")])
                return 400;
            has_length = true;
            long long l = strtoll(val, NULL, 10);
            if (l > CHUNK)
                return 413;
            r->length = (int)l;
        }
        line = next;
    }
    if (!host || (r->post && !csrf))
        return 403;
    if (!r->post && r->length)
        return 400;
    bool binary = !strcmp(r->path, "/api/chunk");
    if (!binary && r->length > 8192)
        return 413;
    if (r->post && !binary && query)
        return 400;
    r->body = calloc(1, (size_t)r->length + 2);
    if (!r->body)
        return 503;
    int got = used - start;
    if (got > r->length)
        return 400;
    memcpy(r->body, buf + start, (size_t)got);
    while (got < r->length) {
        int n = (int)recv(r->fd, (char *)r->body + got, r->length - got, 0);
        if (n <= 0)
            return 400;
        got += n;
    }
    if (!binary && memchr(r->body, 0, r->length))
        return 400;
    if (!split_params(r, r->post && !binary ? (char *)r->body : query))
        return 400;
    return 0;
}
#define ASSET(pathname, mime, data)                                                                \
    if (!strcmp(r->path, pathname)) {                                                              \
        if (header(r, 200, mime, sizeof data, NULL))                                               \
            send_all(r->fd, data, sizeof data);                                                    \
        return;                                                                                    \
    }
void serve(Request *r) {
    int status = parse_request(r);
    if (status) {
        error_json(r, status, "bad_request");
        return;
    }
    if (!r->post) {
        ASSET("/", "text/html; charset=utf-8", index_html)
        ASSET("/app.js", "text/javascript; charset=utf-8", app_js)
        ASSET("/style.css", "text/css; charset=utf-8", style_css)
        if (!strcmp(r->path, "/health")) {
            reply(r, 200, "{\"ok\":true}", NULL);
            return;
        }
    }
    api(r);
}
