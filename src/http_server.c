#include "http_server.h"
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
    int hlen = snprintf(http->buffer, sizeof(http->buffer),
                        "HTTP/1.1 %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\n"
                        "Cache-Control: no-store\r\nConnection: close\r\n\r\n",
                        status, ctype, blen);
    if (hlen < 0 || (size_t)hlen >= sizeof(http->buffer)) {
        http->response_size = 0;
        return;
    }
    size_t room = sizeof(http->buffer) - (size_t)hlen;
    if (blen > room) blen = room;
    memcpy(http->buffer + hlen, body, blen);
    http->response_size = (size_t)hlen + blen;
}

static void handle_request(PhoneHttp *http, char *line)
{
    char *method = NULL, *path = NULL;
    const char *err = parse_req_line(line, &method, &path);
    char body[3584];
    if (err) {
        size_t n = (size_t)snprintf(body, sizeof(body), "{\"error\":\"%s\"}\n", err);
        send_body(http, err, "application/json", body, n);
        return;
    }

    if (!strcmp(method, "GET") && !strcmp(path, "/status")) {
        size_t n = http->status_cb
                       ? http->status_cb(http->ctx, body, sizeof(body))
                       : (size_t)snprintf(body, sizeof(body), "{\"ok\":true}\n");
        if (n >= sizeof(body)) n = sizeof(body) - 1;
        send_body(http, "200 OK", "application/json", body, n);
        return;
    }
    if (!strcmp(method, "GET") && !strcmp(path, "/phone")) {
        size_t n = http->phone_cb
                       ? http->phone_cb(http->ctx, body, sizeof(body))
                       : (size_t)snprintf(body, sizeof(body), "{\"phone_open\":false}\n");
        if (n >= sizeof(body)) n = sizeof(body) - 1;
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
        if (n >= sizeof(body)) n = sizeof(body) - 1;
        send_body(http, "200 OK", "text/plain", body, n);
        return;
    }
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
            if (klen > 0 && klen < sizeof(cmd) && end != slash + 1 && *end == '\0') {
                memcpy(cmd, key, klen);
                cmd[klen] = '\0';
                if (http->cmd_cb && http->cmd_cb(http->ctx, cmd, (int)val)) {
                    size_t n = http->phone_cb
                                   ? http->phone_cb(http->ctx, body, sizeof(body))
                                   : (size_t)snprintf(body, sizeof(body), "{\"ok\":true}\n");
                    if (n >= sizeof(body)) n = sizeof(body) - 1;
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
        http->ticks_left = 120;
    }

    if (--http->ticks_left <= 0) {
        close_client(http);
        return;
    }

    if (http->response_size == 0) {
        ssize_t n = recv(http->client, http->buffer + http->received,
                         sizeof(http->buffer) - 1 - http->received, 0);
        if (n > 0) {
            http->received += (size_t)n;
            http->buffer[http->received] = '\0';
            char *eol = strstr(http->buffer, "\r\n");
            if (!eol) eol = strchr(http->buffer, '\n');
            if (eol) {
                *eol = '\0';
                handle_request(http, http->buffer);
            } else if (http->received >= sizeof(http->buffer) - 1) {
                send_body(http, "400 Bad Request", "application/json", "{\"error\":\"too long\"}\n", 21);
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

bool phone_http_loopback_req(uint16_t port, const char *method, const char *path,
                             int timeout_ms, char *body_out, size_t body_cap)
{
    if (body_out && body_cap > 0)
        body_out[0] = '\0';
    if (!method || !path || timeout_ms <= 0)
        return false;

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return false;
    if (!set_nonblocking(fd)) {
        close(fd);
        return false;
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
        return false;
    }

    struct pollfd pfd = { .fd = fd, .events = POLLOUT, .revents = 0 };
    if (rc < 0) {
        if (poll(&pfd, 1, timeout_ms) <= 0 || (pfd.revents & (POLLERR | POLLHUP | POLLNVAL))) {
            close(fd);
            return false;
        }
        int soerr = 0;
        socklen_t slen = sizeof(soerr);
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &soerr, &slen) != 0 || soerr != 0) {
            close(fd);
            return false;
        }
    }

    char req[256];
    int rlen = snprintf(req, sizeof(req), "%s %s HTTP/1.0\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n",
                        method, path);
    if (rlen <= 0 || (size_t)rlen >= sizeof(req)) {
        close(fd);
        return false;
    }

    size_t off = 0;
    while (off < (size_t)rlen) {
        pfd.events = POLLOUT;
        pfd.revents = 0;
        if (poll(&pfd, 1, timeout_ms) <= 0) {
            close(fd);
            return false;
        }
        ssize_t w = send(fd, req + off, (size_t)rlen - off, 0);
        if (w <= 0) {
            close(fd);
            return false;
        }
        off += (size_t)w;
    }

    char resp[2048];
    size_t got = 0;
    while (got + 1 < sizeof(resp)) {
        pfd.events = POLLIN;
        pfd.revents = 0;
        int pr = poll(&pfd, 1, timeout_ms);
        if (pr <= 0)
            break;
        ssize_t r = recv(fd, resp + got, sizeof(resp) - 1 - got, 0);
        if (r <= 0)
            break;
        got += (size_t)r;
    }
    close(fd);
    resp[got] = '\0';

    if (strncmp(resp, "HTTP/1.", 7) != 0 || !strstr(resp, " 200 "))
        return false;

    const char *hdr_end = strstr(resp, "\r\n\r\n");
    if (!hdr_end)
        return false;
    const char *body = hdr_end + 4;
    if (body_out && body_cap > 0) {
        size_t blen = strlen(body);
        if (blen >= body_cap) blen = body_cap - 1;
        memcpy(body_out, body, blen);
        body_out[blen] = '\0';
    }
    return true;
}
