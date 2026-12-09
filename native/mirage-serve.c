/*
 * mirage-serve: a tiny localhost HTTP server around Cactus's native engine,
 * so the Mirage Cam web page can run Mirage at native speed on the phone.
 *
 *   ./mirage-serve mirage.cact [port] [threads]   (defaults: 8787, 0 = automatic)
 *
 * Endpoints (loopback only, CORS + Private Network Access headers set):
 *   GET  /health    -> {"ok":true,"engine":"cactus-native","models":N}
 *   POST /describe  body = packed RGB bytes (width*height*3)
 *                   headers X-Width, X-Height (required)
 *                           X-Options, X-Language, X-Keywords (percent-encoded, optional)
 *                   -> Mirage JSON; header X-Ms = inference milliseconds
 *
 * Build (Termux):  clang -O2 -c mirage-serve.c && clang++ mirage-serve.o libcactus.a -o mirage-serve -lm
 */
#include <arpa/inet.h>
#include <ctype.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#include "cactus.h"

/* Newer engines export this (0 = automatic); the v4.0.0 android-arm64 build does not.
   Weak, so it links either way and is called only when present. */
void cactus_set_threads(int threads) __attribute__((weak));

#define OUT_CAP (16 * 1024 * 1024)
#define HDR_MAX 32768
#define MAX_SIDE 1024

static char *out_buf;

static double now_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}

static int send_all(int fd, const char *p, size_t n) {
    while (n) {
        ssize_t k = send(fd, p, n, MSG_NOSIGNAL);
        if (k <= 0) return -1;
        p += k; n -= (size_t)k;
    }
    return 0;
}

static void reply(int fd, int code, const char *status, const char *extra, const char *body, size_t len) {
    char h[1024];
    int n = snprintf(h, sizeof h,
        "HTTP/1.1 %d %s\r\n"
        "Content-Type: application/json; charset=utf-8\r\n"
        "Content-Length: %zu\r\n"
        "Access-Control-Allow-Origin: *\r\n"
        "Access-Control-Allow-Methods: GET, POST, OPTIONS\r\n"
        "Access-Control-Allow-Headers: Content-Type, X-Width, X-Height, X-Options, X-Language, X-Keywords\r\n"
        "Access-Control-Allow-Private-Network: true\r\n"
        "Access-Control-Expose-Headers: X-Ms\r\n"
        "Access-Control-Max-Age: 600\r\n"
        "Cache-Control: no-store\r\n"
        "Connection: close\r\n%s\r\n", code, status, len, extra ? extra : "");
    if (send_all(fd, h, (size_t)n) == 0 && len) send_all(fd, body, len);
}

static void reply_error(int fd, int code, const char *status, const char *msg) {
    char b[1200], esc[1024];
    size_t j = 0;
    for (const char *s = msg; *s && j < sizeof esc - 2; s++) {
        if (*s == '"' || *s == '\\') esc[j++] = '\\';
        esc[j++] = (*s == '\n' || *s == '\r') ? ' ' : *s;
    }
    esc[j] = 0;
    int n = snprintf(b, sizeof b, "{\"error\":\"%s\"}", esc);
    reply(fd, code, status, NULL, b, (size_t)n);
}

/* Find a header value (case-insensitive name) in the raw header block; copies into dst. */
static int header(const char *hdrs, const char *name, char *dst, size_t cap) {
    size_t nl = strlen(name);
    for (const char *p = hdrs; (p = strstr(p, "\r\n")); ) {
        p += 2;
        if (!strncasecmp(p, name, nl) && p[nl] == ':') {
            p += nl + 1;
            while (*p == ' ' || *p == '\t') p++;
            size_t i = 0;
            while (*p && *p != '\r' && i < cap - 1) dst[i++] = *p++;
            dst[i] = 0;
            return 1;
        }
    }
    return 0;
}

static void pct_decode(char *s) {
    char *o = s;
    for (; *s; s++) {
        if (*s == '%' && isxdigit((unsigned char)s[1]) && isxdigit((unsigned char)s[2])) {
            char hx[3] = {s[1], s[2], 0};
            *o++ = (char)strtol(hx, NULL, 16);
            s += 2;
        } else *o++ = *s;
    }
    *o = 0;
}

static void handle(int fd) {
    static char hdr[HDR_MAX + 1];
    size_t got = 0;
    char *end = NULL;
    while (!end) {
        if (got >= HDR_MAX) { reply_error(fd, 431, "Request Header Fields Too Large", "headers too large"); return; }
        ssize_t k = recv(fd, hdr + got, HDR_MAX - got, 0);
        if (k <= 0) return;
        got += (size_t)k;
        hdr[got] = 0;
        end = strstr(hdr, "\r\n\r\n");
    }
    size_t head_len = (size_t)(end - hdr) + 4;
    char method[8] = {0}, path[256] = {0};
    sscanf(hdr, "%7s %255s", method, path);
    char *q = strchr(path, '?');
    if (q) *q = 0;

    if (!strcmp(method, "OPTIONS")) { reply(fd, 204, "No Content", NULL, "", 0); return; }
    if (!strcmp(method, "GET") && !strcmp(path, "/health")) {
        char b[128];
        int n = snprintf(b, sizeof b, "{\"ok\":true,\"engine\":\"cactus-native\",\"models\":%d}", cactus_models());
        reply(fd, 200, "OK", NULL, b, (size_t)n);
        return;
    }
    if (strcmp(method, "POST") || strcmp(path, "/describe")) { reply_error(fd, 404, "Not Found", "use GET /health or POST /describe"); return; }

    char v[8192], options[8192] = "", language[64] = "en", keywords[2048] = "";
    long width = 0, height = 0, clen = -1;
    if (header(hdr, "Content-Length", v, sizeof v)) clen = atol(v);
    if (header(hdr, "X-Width", v, sizeof v)) width = atol(v);
    if (header(hdr, "X-Height", v, sizeof v)) height = atol(v);
    if (header(hdr, "X-Options", options, sizeof options)) pct_decode(options);
    if (header(hdr, "X-Language", language, sizeof language)) pct_decode(language);
    if (header(hdr, "X-Keywords", keywords, sizeof keywords)) pct_decode(keywords);
    if (width <= 0 || height <= 0 || width > MAX_SIDE || height > MAX_SIDE) { reply_error(fd, 400, "Bad Request", "X-Width/X-Height must be 1..1024"); return; }
    size_t need = (size_t)width * (size_t)height * 3;
    if (clen != (long)need) { reply_error(fd, 400, "Bad Request", "body must be width*height*3 RGB bytes"); return; }

    unsigned char *rgb = malloc(need);
    if (!rgb) { reply_error(fd, 500, "Internal Server Error", "out of memory"); return; }
    size_t have = got - head_len;
    if (have > need) have = need;
    memcpy(rgb, hdr + head_len, have);
    while (have < need) {
        ssize_t k = recv(fd, rgb + have, need - have, 0);
        if (k <= 0) { free(rgb); return; }
        have += (size_t)k;
    }

    double t0 = now_ms();
    int code = cactus_describe(rgb, (int)width, (int)height, options[0] ? options : "{}",
                               language[0] ? language : NULL, keywords[0] ? keywords : NULL,
                               out_buf, OUT_CAP);
    double ms = now_ms() - t0;
    free(rgb);
    if (code < 0) {
        const char *e = cactus_last_error();
        reply_error(fd, 500, "Internal Server Error", e && *e ? e : "describe failed");
        return;
    }
    char extra[64];
    snprintf(extra, sizeof extra, "X-Ms: %.1f\r\n", ms);
    reply(fd, 200, "OK", extra, out_buf, strlen(out_buf));
    fprintf(stderr, "describe %ldx%ld  %.0f ms\n", width, height, ms);
}

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: %s mirage.cact [port] [threads]\n", argv[0]); return 2; }
    int port = argc > 2 ? atoi(argv[2]) : 8787;
    int threads = argc > 3 ? atoi(argv[3]) : 0;
    signal(SIGPIPE, SIG_IGN);

    FILE *f = fopen(argv[1], "rb");
    if (!f) { perror(argv[1]); return 1; }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    rewind(f);
    unsigned char *w = malloc((size_t)n);
    if (!w || fread(w, 1, (size_t)n, f) != (size_t)n) { fprintf(stderr, "could not read %s\n", argv[1]); return 1; }
    fclose(f);
    double t0 = now_ms();
    if (cactus_load(w, (unsigned long long)n) < 0) { fprintf(stderr, "cactus_load failed: %s\n", cactus_last_error()); return 1; }
    if (cactus_set_threads) cactus_set_threads(threads);
    else if (threads) fprintf(stderr, "note: this engine build has no thread control; using its default\n");
    if (!(cactus_models() & 4)) { fprintf(stderr, "%s is not a Mirage vision model\n", argv[1]); return 1; }
    out_buf = malloc(OUT_CAP);
    if (!out_buf) { fprintf(stderr, "out of memory\n"); return 1; }

    int s = socket(AF_INET, SOCK_STREAM, 0), one = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a = {0};
    a.sin_family = AF_INET;
    a.sin_port = htons((unsigned short)port);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK); /* loopback only: nothing on the network can reach it */
    if (bind(s, (struct sockaddr *)&a, sizeof a) || listen(s, 8)) { perror("bind/listen"); return 1; }
    fprintf(stderr, "Mirage loaded in %.0f ms. Serving on http://127.0.0.1:%d  (Ctrl+C to stop)\n", now_ms() - t0, port);

    for (;;) {
        int c = accept(s, NULL, NULL);
        if (c < 0) continue;
        struct timeval tv = {30, 0};
        setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        handle(c);
        close(c);
    }
}
