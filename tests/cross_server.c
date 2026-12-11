/*
 * Host-only cross-conformance server (P2): the real onvif-c SOAP handlers
 * over a plain TCP socket, so a foreign ONVIF client (the Go or Rust
 * sibling) can drive them. Not part of the library or the firmware build;
 * the cross-matrix runner compiles it with the host stubs:
 *
 *   cc -D_DEFAULT_SOURCE -DONVIF_C_ENABLE_DISCOVERY=0 \
 *      -Itests/host_stubs -Iinclude -Icore -Iesp_idf \
 *      tests/cross_server.c core/*.c esp_idf/*.c \
 *      tests/host_stubs/onvif_fake.c -lpthread -o c_server
 *
 * Usage: c_server [port]   (default 18445; WS-Security password is the
 * shared conformance one, user "admin")
 */

#include <arpa/inet.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "onvif_c.h"

/* The few fake-httpd controls this shim needs, declared here instead of
 * including onvif_fake.h: that header pulls the lwip socket stubs, which
 * redefine struct sockaddr et al. next to the real TCP socket API. */
void           onvif_fake_httpd_reset(void);
httpd_handle_t onvif_fake_httpd_handle(void);
httpd_uri_t   *onvif_fake_httpd_find(const char *uri);
esp_err_t      onvif_fake_httpd_invoke(httpd_uri_t *u, const char *body, size_t content_len,
                                       httpd_req_t *out_req);

#define CROSS_PORT_DEFAULT 18445
#define CROSS_BUF_MAX      16384
#define CROSS_AUTH_USER    "admin"
#define CROSS_AUTH_PASS    "conformance-password"

static const char *cross_serial(void)
{
    return "CROSS-SN-1";
}

static const char *cross_uuid(void)
{
    return "f472b01e-0000-1000-8000-aabbccddeeff";
}

static const char *cross_ip(void)
{
    return "127.0.0.1";
}

static const char *cross_stream_uri(void)
{
    return "rtsp://127.0.0.1:8554/stream";
}

static const char *cross_auth_password(void)
{
    return CROSS_AUTH_PASS;
}

/* Read one complete HTTP request (headers + Content-Length body).
 * Returns the total length, or -1 on a short/error read. */
static int read_request(int fd, char *buf, size_t cap)
{
    size_t used = 0;
    while (used < cap - 1) {
        ssize_t n = recv(fd, buf + used, cap - 1 - used, 0);
        if (n <= 0) {
            return -1;
        }
        used += (size_t)n;
        buf[used]     = '\0';
        char *hdr_end = strstr(buf, "\r\n\r\n");
        if (!hdr_end) {
            continue;
        }
        size_t content_len = 0;
        char  *cl          = strstr(buf, "Content-Length:");
        if (cl) {
            content_len = (size_t)strtoul(cl + strlen("Content-Length:"), NULL, 10);
        }
        size_t header_len = (size_t)(hdr_end + 4 - buf);
        if (header_len + content_len >= cap) {
            return -1;
        }
        while (used - header_len < content_len) {
            n = recv(fd, buf + used, cap - 1 - used, 0);
            if (n <= 0) {
                return -1;
            }
            used += (size_t)n;
        }
        buf[header_len + content_len] = '\0';
        return (int)(header_len + content_len);
    }
    return -1;
}

static void handle_connection(int fd)
{
    static char buf[CROSS_BUF_MAX];
    int         len = read_request(fd, buf, sizeof buf);
    if (len < 0) {
        return;
    }
    char method[8] = {0};
    char path[256] = {0};
    if (sscanf(buf, "%7s %255s", method, path) != 2) {
        return;
    }
    char *query = strchr(path, '?');
    if (query) {
        *query = '\0';
    }
    char *body      = strstr(buf, "\r\n\r\n");
    body            = body ? body + 4 : buf + len;
    size_t body_len = (size_t)(buf + len - body);

    httpd_uri_t *handler = onvif_fake_httpd_find(path);
    if (!handler) {
        static const char not_found[] =
            "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
        (void)!send(fd, not_found, sizeof not_found - 1, 0);
        return;
    }

    httpd_req_t req;
    onvif_fake_httpd_invoke(handler, body, body_len, &req);

    char header[512];
    int  hlen = snprintf(header, sizeof header,
                         "HTTP/1.1 %s\r\n"
                         "Content-Type: %s\r\n"
                         "Content-Length: %zu\r\n"
                         "Connection: close\r\n\r\n",
                         req.status[0] ? req.status : "200 OK",
                         req.resp_type[0] ? req.resp_type : "application/soap+xml", req.resp_len);
    (void)!send(fd, header, (size_t)hlen, 0);
    if (req.resp_len > 0) {
        (void)!send(fd, req.resp, req.resp_len, 0);
    }
}

int main(int argc, char **argv)
{
    int port = argc > 1 ? atoi(argv[1]) : CROSS_PORT_DEFAULT;

    signal(SIGPIPE, SIG_IGN);

    onvif_fake_httpd_reset();
    onvif_c_config_t cfg = {
        .serial         = cross_serial,
        .uuid           = cross_uuid,
        .ip             = cross_ip,
        .stream_uri     = cross_stream_uri,
        .auth_password  = cross_auth_password,
        .auth_username  = CROSS_AUTH_USER,
        .http_port      = (uint16_t)port,
        .events_enabled = NULL,
        .mdns_hostname  = NULL,
    };
    if (onvif_c_start(onvif_fake_httpd_handle(), &cfg) != ESP_OK) {
        fprintf(stderr, "onvif_c_start failed\n");
        return 1;
    }

    int srv = socket(AF_INET, SOCK_STREAM, 0);
    if (srv < 0) {
        perror("socket");
        return 1;
    }
    int one = 1;
    setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in addr = {
        .sin_family      = AF_INET,
        .sin_addr.s_addr = htonl(INADDR_LOOPBACK),
        .sin_port        = htons((uint16_t)port),
    };
    if (bind(srv, (struct sockaddr *)&addr, sizeof addr) != 0) {
        perror("bind");
        return 1;
    }
    listen(srv, 8);
    printf("READY http://127.0.0.1:%d/onvif/device_service user=%s\n", port, CROSS_AUTH_USER);
    fflush(stdout);

    for (;;) {
        int fd = accept(srv, NULL, NULL);
        if (fd < 0) {
            continue;
        }
        handle_connection(fd);
        close(fd);
    }
}
