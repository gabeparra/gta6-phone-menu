#ifndef __PROSPERO__
#define _POSIX_C_SOURCE 200809L
#endif
#include "http_server.h"
#include "vanilla_cheats.h"
#include "vehicles.h"
#include <time.h>
#include <strings.h>
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

enum {
    CLIENT_TICKS = 120,
    MAX_STATS_TICKS = 3000 // about 12 s at the 4 ms game loop, longer than the job's own deadline
};

static bool set_nonblocking(int fd)
{
    int flags = fcntl(fd, F_GETFL, 0);
    return flags >= 0 && fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
}

bool phone_http_open(PhoneHttp *http, uint32_t address, uint16_t port)
{
    if (!http || http->listener >= 0)
        return false;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return false;
    struct sockaddr_in ep;
    memset(&ep, 0, sizeof(ep));
#ifdef __PROSPERO__
    ep.sin_len = sizeof(ep);
#endif
    ep.sin_family = AF_INET;
    ep.sin_addr.s_addr = htonl(address);
    ep.sin_port = htons(port);
    int yes = 1;
    if (setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes)) < 0 ||
        !set_nonblocking(fd) ||
        bind(fd, (struct sockaddr *)&ep, sizeof(ep)) < 0 ||
        listen(fd, 4) < 0) {
        int err = errno;
        close(fd);
        errno = err;
        return false;
    }
    http->listener = fd;
    return true;
}

static void close_client(PhoneHttp *http)
{
    if (http->client >= 0)
        close(http->client);
    http->client = -1;
    http->received = http->response_size = http->sent = 0;
    http->max_stats_pending = false;
}

void phone_http_close(PhoneHttp *http)
{
    if (!http)
        return;
    close_client(http);
    if (http->listener >= 0)
        close(http->listener);
    *http = PHONE_HTTP_CLOSED;
}

static const char *parse_req_line(char *line, char **out_method, char **out_path)
{
    char *path = strchr(line, ' ');
    if (!path) return "400 Bad Request";
    *path++ = '\0';
    char *ver = strchr(path, ' ');
    if (!ver) return "400 Bad Request";
    *ver++ = '\0';
    if (strcmp(ver, "HTTP/1.0") && strcmp(ver, "HTTP/1.1"))
        return "400 Bad Request";
    *out_method = line;
    *out_path = path;
    return NULL;
}

static void send_body(PhoneHttp *http, const char *status, const char *ctype, const char *body, size_t blen)
{
    if (blen >= HTTP_BODY_MAX) {
        status = "500 Internal Server Error";
        ctype = "application/json";
        body = "{\"error\":\"response too large\"}\n";
        blen = strlen(body);
    }
    int hlen = snprintf(http->buffer, sizeof(http->buffer),
                        "HTTP/1.1 %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\n"
                        "Cache-Control: no-store\r\nConnection: close\r\n\r\n",
                        status, ctype, blen);
    if (hlen < 0 || (size_t)hlen >= sizeof(http->buffer)) {
        http->response_size = 0;
        return;
    }

    memcpy(http->buffer + hlen, body, blen);
    http->response_size = (size_t)hlen + blen;
}

static void poll_max_stats(PhoneHttp *http, bool start)
{
    char body[HTTP_BODY_MAX];
    size_t n = http->max_stats_cb(http->ctx, start, body, sizeof(body));
    http->max_stats_pending = (n == 0);
    http->ticks_left = n == 0 ? (start ? MAX_STATS_TICKS : http->ticks_left) : CLIENT_TICKS;
    if (n > 0)
        send_body(http, "200 OK", "application/json", body, n);
}

static bool valid_command(const char *cmd, long value)
{
    if (!strcmp(cmd, "vehicle"))
        return value >= 1 && value <= vehicle_count();
    if (!strcmp(cmd, "cheat"))
        return value >= 1 && value <= vanilla_cheat_total_count();
    if (!strcmp(cmd, "font"))
        return value >= 0 && value <= 40;
    return (!strcmp(cmd, "open") || !strcmp(cmd, "saveguard") || !strcmp(cmd, "cheatunlock")) &&
           (value == 0 || value == 1);
}

static bool pin_matches(const char *required, const char *value, size_t len)
{
    if (len != 6 || strlen(required) != len) return false;
    // Accumulate every byte even when the first digit differs.
    volatile unsigned diff = 0;
    for (size_t i = 0; i < len; ++i)
        diff |= (unsigned char)required[i] ^ (unsigned char)value[i];
    return diff == 0;
}

static bool valid_pin_header(const char *headers, const char *required)
{
    static const char pin_header[] = "X-GiftBridge-Pin:";
    static const char auth_header[] = "Authorization:";
    const char *value = NULL;
    size_t len = 0;
    for (const char *p = headers; *p && *p != '\r' && *p != '\n'; ) {
        const char *eol = strchr(p, '\n');
        if (!eol) return false;
        bool auth = !strncasecmp(p, auth_header, sizeof(auth_header) - 1);
        if (auth || !strncasecmp(p, pin_header, sizeof(pin_header) - 1)) {
            if (value) return false; // Reject duplicate or conflicting credentials.
            value = p + (auth ? sizeof(auth_header) : sizeof(pin_header)) - 1;
            value += strspn(value, " \t");
            if (auth) {
                if (strncasecmp(value, "Bearer", 6) || (value[6] != ' ' && value[6] != '\t'))
                    return false;
                value += 6;
                value += strspn(value, " \t");
            }
            const char *end = eol;
            if (end > value && end[-1] == '\r') --end;
            while (end > value && (end[-1] == ' ' || end[-1] == '\t')) --end;
            len = (size_t)(end - value);
        }
        p = eol + 1;
    }
    return value && pin_matches(required, value, len);
}

// Keep the desktop client's JSON and browser-origin checks even after pairing.
static bool desktop_json(const char *headers)
{
    bool json = false;
    const char *p = headers;
    while (*p && *p != '\r' && *p != '\n') {
        const char *end = strchr(p, '\n');
        if (!end || !strncasecmp(p, "Origin:", 7) || !strncasecmp(p, "Transfer-Encoding:", 18))
            return false;
        if (!strncasecmp(p, "Content-Type:", 13)) {
            p += 13;
            while (*p == ' ' || *p == '\t') ++p;
            if (json || strncasecmp(p, "application/json", 16)) return false;
            p += 16;
            if (*p != '\r' && *p != '\n' && *p != ';') return false;
            json = true;
        }
        p = end + 1;
    }
    return json;
}

static int parse_content_length(const char *headers, const char *hdr_end, size_t *out_len)
{
    bool found = false;
    size_t len = 0;
    const char *p = headers;
    while (p < hdr_end) {
        const char *eol = memchr(p, '\n', (size_t)(hdr_end - p));
        const char *line_end = eol ? eol : hdr_end;
        if ((size_t)(line_end - p) >= 15u && !strncasecmp(p, "Content-Length:", 15)) {
            if (found) return -1;
            const char *v = p + 15;
            while (v < line_end && (*v == ' ' || *v == '\t')) ++v;
            if (v >= line_end || *v < '0' || *v > '9') return -1;
            size_t acc = 0;
            while (v < line_end && *v >= '0' && *v <= '9') {
                acc = acc * 10u + (size_t)(*v - '0');
                if (acc > 4096u) return -2;
                ++v;
            }
            while (v < line_end && (*v == ' ' || *v == '\t' || *v == '\r')) ++v;
            if (v != line_end) return -1;
            len = acc;
            found = true;
        }
        if (!eol) break;
        p = eol + 1;
    }
    *out_len = len;
    return 0;
}

static void handle_request(PhoneHttp *http, char *line, const char *headers, const char *req_body)
{
    char *method = NULL, *path = NULL;
    const char *err = parse_req_line(line, &method, &path);
    char body[HTTP_BODY_MAX];
    if (err) {
        size_t n = (size_t)snprintf(body, sizeof(body), "{\"error\":\"%s\"}\n", err);
        send_body(http, err, "application/json", body, n);
        return;
    }

    bool pin_required = http->required_pin && http->required_pin[0];
    bool status = !strcmp(method, "GET") && !strcmp(path, "/status");
    bool public_route = status;
#ifdef PHONE_DEBUG_HTTP
    // Only the QA snapshot is public. Debug subroutes can change state.
    public_route = public_route || (!strcmp(method, "GET") && !strcmp(path, "/debug"));
#endif
    if (pin_required && !public_route && !valid_pin_header(headers, http->required_pin)) {
        const char *msg = "{\"error\":\"pin required or invalid\",\"pin_required\":true}\n";
        send_body(http, "401 Unauthorized", "application/json", msg, strlen(msg));
        return;
    }
    if (status) {
        size_t n = http->status_cb
                       ? http->status_cb(http->ctx, body, sizeof(body))
                       : (size_t)snprintf(body, sizeof(body), "{\"ok\":true,\"pin_required\":%s,\"active_effects\":[]}\n",
                                          pin_required ? "true" : "false");
        // A failed bounded formatter must never send a partial JSON document.
        send_body(http, "200 OK", "application/json", body, n ? n : HTTP_BODY_MAX);
        return;
    }
    if (http->addon_cb && (!strncmp(path, "/flight/", 8) || !strncmp(path, "/physique/", 10))) {
        body[0] = 0;
        int code = http->addon_cb(http->ctx, method, path, body, sizeof(body));
        const char *result = code == 200 ? "200 OK" : code == 400 ? "400 Bad Request" :
                             code == 404 ? "404 Not Found" : code == 405 ? "405 Method Not Allowed" :
                             code == 409 ? "409 Conflict" : code == 503 ? "503 Service Unavailable" :
                             "500 Internal Server Error";
        if (!body[0] || code == 500 || code == 503)
            snprintf(body, sizeof(body), "{\"error\":\"%s\"}\n", result);
        send_body(http, result, "application/json", body, strlen(body));
        return;
    }
    if (!strcmp(method, "GET") && !strcmp(path, "/trigger/actions") && http->trigger_catalog_cb) {
        size_t n = http->trigger_catalog_cb(http->ctx, body, sizeof(body));
        if (n && n < sizeof(body)) {
            send_body(http, "200 OK", "application/json", body, n);
        } else {
            const char *msg = "{\"error\":\"stream control off or unavailable\"}\n";
            send_body(http, "409 Conflict", "application/json", msg, strlen(msg));
        }
        return;
    }
    if (!strcmp(method, "POST") && !strcmp(path, "/trigger") && http->trigger_cb) {
        if (!desktop_json(headers)) {
            const char *msg = "{\"error\":\"use the desktop client\"}\n";
            send_body(http, "403 Forbidden", "application/json", msg, strlen(msg));
            return;
        }
        size_t n = http->trigger_cb(http->ctx, req_body ? req_body : "", body, sizeof(body));
        if (n) {
            send_body(http, "200 OK", "application/json", body, n);
        } else {
            const char *msg = "{\"error\":\"trigger refused, stream control off or unavailable\"}\n";
            send_body(http, "409 Conflict", "application/json", msg, strlen(msg));
        }
        return;
    }

    bool catalog = !strcmp(method, "GET") && !strcmp(path, "/actions");
    bool run = !strcmp(method, "POST") && !strncmp(path, "/actions/", 9) && path[9];
    if ((catalog || run) && http->stream_cb) {
        if (run && !desktop_json(headers)) {
            const char *msg = "{\"error\":\"use the desktop client\"}\n";
            send_body(http, "403 Forbidden", "application/json", msg, strlen(msg));
            return;
        }
        size_t n = http->stream_cb(http->ctx, catalog ? "" : path + 9, body, sizeof(body));
        if (n) {
            send_body(http, "200 OK", "application/json", body, n);
        } else {
            const char *msg = "{\"error\":\"stream control off, busy or unavailable\"}\n";
            send_body(http, "409 Conflict", "application/json", msg, strlen(msg));
        }
        return;
    }

    if (!strcmp(method, "GET") && !strcmp(path, "/phone")) {
        size_t n = http->phone_cb
                       ? http->phone_cb(http->ctx, body, sizeof(body))
                       : (size_t)snprintf(body, sizeof(body), "{\"phone_open\":false}\n");
        send_body(http, "200 OK", "application/json", body, n);
        return;
    }
    if (!strcmp(method, "GET") && !strcmp(path, "/log")) {
        const char *txt = (http->log_ring && http->log_ring_len > 0) ? http->log_ring : "(empty)\n";
        size_t n = (http->log_ring && http->log_ring_len > 0) ? http->log_ring_len : strlen(txt);
        if (n > 3584u) n = 3584u;
        send_body(http, "200 OK", "text/plain", txt, n);
        return;
    }
    if (!strcmp(method, "GET") && !strcmp(path, "/ui")) {
        size_t n = http->ui_dump_cb
                       ? http->ui_dump_cb(http->ctx, body, sizeof(body))
                       : (size_t)snprintf(body, sizeof(body), "(not attached)\n");
        send_body(http, "200 OK", "text/plain", body, n);
        return;
    }
    if (!strcmp(method, "GET") && !strcmp(path, "/stats") && http->stats_cb) {
        size_t n = http->stats_cb(http->ctx, body, sizeof(body));
        send_body(http, "200 OK", "application/json", body, n);
        return;
    }
    if (!strcmp(method, "POST") && !strcmp(path, "/stats/max") && http->max_stats_cb) {
        poll_max_stats(http, true);
        return;
    }
#ifdef PHONE_DEBUG_HTTP
    if (!strcmp(method, "GET") && !strncmp(path, "/debug", 6) && (!path[6] || path[6] == '/') && http->debug_cb) {
        size_t n = http->debug_cb(http->ctx, path[6] ? path + 7 : "", body, sizeof(body));
        if (n && n < sizeof(body)) {
            send_body(http, "200 OK", "application/json", body, n);
        } else {
            const char *msg = "{\"error\":\"debug data unavailable\"}\n";
            send_body(http, "409 Conflict", "application/json", msg, strlen(msg));
        }
        return;
    }
#endif
    if (!strcmp(method, "PUT") && !strcmp(path, "/shutdown")) {
        http->shutdown_requested = true;
        size_t n = (size_t)snprintf(body, sizeof(body), "{\"shutdown\":true}\n");
        send_body(http, "200 OK", "application/json", body, n);
        return;
    }
    if (!strcmp(method, "PUT") && !strncmp(path, "/phone/", 7)) {
        const char *key = path + 7;
        const char *slash = strchr(key, '/');
        if (slash) {
            size_t klen = (size_t)(slash - key);
            char *end = NULL;
            long val = strtol(slash + 1, &end, 10);
            char cmd[16];
            if (klen > 0 && klen < sizeof(cmd) && slash[1] >= '0' && slash[1] <= '9' && *end == '\0') {
                memcpy(cmd, key, klen);
                cmd[klen] = '\0';
                if (http->cmd_cb && valid_command(cmd, val)) {
                    if (!http->cmd_cb(http->ctx, cmd, (int)val)) {
                        const char *msg = "{\"error\":\"command unavailable or busy\"}\n";
                        send_body(http, "409 Conflict", "application/json", msg, strlen(msg));
                        return;
                    }
                    size_t n = http->phone_cb
                                   ? http->phone_cb(http->ctx, body, sizeof(body))
                                   : (size_t)snprintf(body, sizeof(body), "{\"ok\":true}\n");
                    send_body(http, "200 OK", "application/json", body, n);
                    return;
                }
            }
        }
        size_t n = (size_t)snprintf(body, sizeof(body), "{\"error\":\"400 Bad Request\"}\n");
        send_body(http, "400 Bad Request", "application/json", body, n);
        return;
    }

    size_t n = (size_t)snprintf(body, sizeof(body), "{\"error\":\"404 Not Found\"}\n");
    send_body(http, "404 Not Found", "application/json", body, n);
}

void phone_http_tick(PhoneHttp *http)
{
    if (!http || http->listener < 0)
        return;

    if (http->client < 0) {
        int fd = accept(http->listener, NULL, NULL);
        if (fd < 0)
            return;
        if (!set_nonblocking(fd)) {
            close(fd);
            return;
        }
        http->client = fd;
        http->received = http->response_size = http->sent = 0;
        http->ticks_left = CLIENT_TICKS;
    }

    if (--http->ticks_left <= 0) {
        if (!http->max_stats_pending) {
            close_client(http);
            return;
        }
        http->max_stats_pending = false;
        http->ticks_left = CLIENT_TICKS;
        const char *msg = "{\"ok\":false,\"error\":\"stats timeout\"}\n";
        send_body(http, "504 Gateway Timeout", "application/json", msg, strlen(msg));
    }

    if (http->max_stats_pending) {
        poll_max_stats(http, false);
    } else if (http->response_size == 0) {
        ssize_t n = recv(http->client, http->buffer + http->received,
                         HTTP_REQUEST_MAX - 1 - http->received, 0);
        if (n > 0) {
            http->received += (size_t)n;
            http->buffer[http->received] = '\0';
            // Wait for the entire header and optional Content-Length body before dispatching.
            char *eol = strchr(http->buffer, '\n');
            char *sep = strstr(http->buffer, "\r\n\r\n");
            size_t sep_len = 4u;
            if (!sep) {
                sep = strstr(http->buffer, "\n\n");
                sep_len = 2u;
            }
            if (memchr(http->buffer, '\0', http->received)) {
                const char *msg = "{\"error\":\"invalid request\"}\n";
                send_body(http, "400 Bad Request", "application/json", msg, strlen(msg));
            } else if (eol && sep) {
                const char *headers = eol + 1;
                size_t body_off = (size_t)(sep - http->buffer) + sep_len;
                size_t content_len = 0u;
                int cl_rc = headers < sep ? parse_content_length(headers, sep, &content_len) : 0;
                if (cl_rc == -2 || body_off + content_len >= HTTP_REQUEST_MAX) {
                    const char *msg = "{\"error\":\"payload too large\"}\n";
                    send_body(http, "413 Payload Too Large", "application/json", msg, strlen(msg));
                } else if (cl_rc < 0) {
                    const char *msg = "{\"error\":\"invalid content-length\"}\n";
                    send_body(http, "400 Bad Request", "application/json", msg, strlen(msg));
                } else if (http->received >= body_off + content_len) {
                    char *req_body = http->buffer + body_off;
                    req_body[content_len] = '\0';
                    if (eol != http->buffer && eol[-1] == '\r') --eol;
                    *eol = '\0';
                    handle_request(http, http->buffer, headers, req_body);
                }
            } else if (http->received >= HTTP_REQUEST_MAX - 1) {
                const char *msg = "{\"error\":\"too long\"}\n";
                send_body(http, "400 Bad Request", "application/json", msg, strlen(msg));
            }
        } else if (n == 0 || (errno != EAGAIN && errno != EWOULDBLOCK)) {
            close_client(http);
            return;
        }
    }

    if (http->response_size > 0) {
        ssize_t n = send(http->client, http->buffer + http->sent,
                         http->response_size - http->sent, 0);
        if (n > 0) {
            http->sent += (size_t)n;
            if (http->sent >= http->response_size)
                close_client(http);
        } else if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK) {
            close_client(http);
        }
    }
}

static int64_t monotonic_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

// A trickle of reply bytes should not extend the frame stall indefinitely.
static bool wait_fd(int fd, short events, int64_t deadline)
{
    struct pollfd pfd = { .fd = fd, .events = events };
    for (;;) {
        int64_t remaining = deadline - monotonic_ms();
        if (remaining <= 0) return false;
        int rc = poll(&pfd, 1, (int)remaining);
        if (rc < 0 && errno == EINTR) continue;
        return rc > 0 && (pfd.revents & events) != 0;
    }
}

// Both companions send a length and close the connection. For older builds
// without a length, require EOF. Never treat a timeout or a full buffer as EOF.
static bool copy_response(char *resp, size_t got, bool eof, char *out, size_t cap)
{
    if ((strncmp(resp, "HTTP/1.0 200 ", 13) && strncmp(resp, "HTTP/1.1 200 ", 13) &&
         strncmp(resp, "HTTP/1.0 409 ", 13) && strncmp(resp, "HTTP/1.1 409 ", 13)) ||
        memchr(resp, '\0', got))
        return false;
    const char *end = strstr(resp, "\r\n\r\n");
    if (!end) return false;
    const char *body = end + 4;
    size_t len = got - (size_t)(body - resp);
    bool have_length = false;
    for (const char *line = strstr(resp, "\r\n"); line < end; ) {
        line += 2;
        const char *next = strstr(line, "\r\n");
        if (!strncasecmp(line, "Transfer-Encoding:", 18)) return false;
        if (!strncasecmp(line, "Content-Length:", 15)) {
            const char *v = line + 15;
            while (*v == ' ' || *v == '\t') ++v;
            char *tail;
            unsigned long expected = strtoul(v, &tail, 10);
            if (have_length || *v < '0' || *v > '9' || tail != next || expected != len)
                return false;
            have_length = true;
        }
        line = next;
    }
    if (!have_length && !eof) return false;
    if (out) {
        if (len >= cap) return false;
        memcpy(out, body, len + 1);
    }
    return true;
}

PhoneReply phone_http_loopback_result(uint16_t port, const char *method, const char *path,
                                      int timeout_ms, char *body_out, size_t body_cap)
{
    if (body_out && body_cap > 0)
        body_out[0] = '\0';
    if (!method || !path || timeout_ms <= 0)
        return PHONE_REPLY_IO;

    int64_t deadline = monotonic_ms() + timeout_ms;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return PHONE_REPLY_IO;
    if (!set_nonblocking(fd)) {
        close(fd);
        return PHONE_REPLY_IO;
    }

    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
#ifdef __PROSPERO__
    sa.sin_len = sizeof(sa);
#endif
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

    int rc = connect(fd, (struct sockaddr *)&sa, sizeof(sa));
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return PHONE_REPLY_UNREACHABLE;
    }

    if (rc < 0) {
        if (!wait_fd(fd, POLLOUT, deadline)) {
            close(fd);
            return monotonic_ms() >= deadline ? PHONE_REPLY_TIMEOUT : PHONE_REPLY_UNREACHABLE;
        }
        int soerr = 0;
        socklen_t slen = sizeof(soerr);
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &soerr, &slen) != 0 || soerr != 0) {
            close(fd);
            return PHONE_REPLY_UNREACHABLE;
        }
    }

    char req[256];
    int rlen = snprintf(req, sizeof(req), "%s %s HTTP/1.0\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n",
                        method, path);
    if (rlen <= 0 || (size_t)rlen >= sizeof(req)) {
        close(fd);
        return PHONE_REPLY_IO;
    }

    size_t off = 0;
    while (off < (size_t)rlen) {
        if (!wait_fd(fd, POLLOUT, deadline)) {
            close(fd);
            return monotonic_ms() >= deadline ? PHONE_REPLY_TIMEOUT : PHONE_REPLY_IO;
        }
        ssize_t w = send(fd, req + off, (size_t)rlen - off, MSG_NOSIGNAL);
        if (w < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) continue;
        if (w <= 0) {
            close(fd);
            return PHONE_REPLY_IO;
        }
        off += (size_t)w;
    }

    char resp[HTTP_REQUEST_MAX];
    size_t got = 0;
    PhoneReply result = PHONE_REPLY_IO;
    while (got + 1 < sizeof(resp) && wait_fd(fd, POLLIN, deadline)) {
        ssize_t r = recv(fd, resp + got, sizeof(resp) - 1 - got, 0);
        if (r < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR))
            continue;
        if (r < 0) break;
        got += (size_t)r;
        resp[got] = '\0';
        if (copy_response(resp, got, r == 0, body_out, body_cap)) {
            result = resp[9] == '2' ? PHONE_REPLY_OK : PHONE_REPLY_DECLINED;
            break;
        }
        if (r == 0 || got + 1 == sizeof(resp)) {
            result = PHONE_REPLY_INVALID;
            break;
        }
    }
    close(fd);
    if (result == PHONE_REPLY_IO && monotonic_ms() >= deadline) return PHONE_REPLY_TIMEOUT;
    return result;
}

bool phone_http_loopback_req(uint16_t port, const char *method, const char *path,
                             int timeout_ms, char *body_out, size_t body_cap)
{
    PhoneReply result = phone_http_loopback_result(port, method, path, timeout_ms, body_out, body_cap);
    if (result != PHONE_REPLY_OK && body_out && body_cap) body_out[0] = '\0';
    return result == PHONE_REPLY_OK;
}
