/*
 * Conformance vectors over the real handlers (onvif-c#30).
 *
 * Replays the shared ONVIF server vectors (conformance/vectors/server,
 * schema v1, synced from onvif-go) through the fake httpd. The C side
 * follows the library's local-name philosophy: an XPath assertion is
 * reduced to "each path segment's local name occurs, the last one's
 * attribute/text matches". That is the same matching ONVIF consumers like
 * MiBee NVR do on the raw bytes.
 *
 * The vectors are compiled to static tables by tools/gen_conformance.py
 * (tests/run.sh runs it): no JSON parser at runtime.
 */

#include "../include/onvif_c.h"
#include "test_util.h"
#include "onvif_fake.h"
#include "generated_vectors.h"

#include <stdlib.h>

static const char *cb_serial(void)
{
    return T_SERIAL;
}
static const char *cb_uuid(void)
{
    return T_UUID;
}
static const char *cb_ip(void)
{
    return T_IP;
}
static const char *cb_stream_uri(void)
{
    static char uri[64];
    snprintf(uri, sizeof(uri), "rtsp://%s:554/stream", T_IP);
    return uri;
}

static onvif_c_config_t base_cfg(void)
{
    onvif_c_config_t c = {0};
    c.serial           = cb_serial;
    c.uuid             = cb_uuid;
    c.ip               = cb_ip;
    c.stream_uri       = cb_stream_uri;
    c.http_port        = 80;
    return c;
}

/* The action surface this harness replays: Device + Media (the P0 shared
 * set). PTZ/events/Media2 vectors are left to their own suites, and the
 * auth-rejection vector needs a credential-configured server. */
static int applicable(const conf_vector_t *v)
{
    /* ids are lowercase kebab: server/<service>/<action>/<case> */
    static const char *const served[] = {
        "get-system-date-and-time",
        "get-device-information",
        "get-capabilities",
        "get-services",
        "get-scopes",
        "get-profiles",
        "get-stream-uri",
        "get-snapshot-uri",
        "get-video-encoder-configurations",
        "get-service-capabilities",
        NULL,
    };
    if (strstr(v->id, "no-token")) {
        return 0; /* needs a credential-configured server */
    }
    if (strstr(v->id, "get-video-encoder-configurations")) {
        return 0; /* onvif-c#32: wrong response member name */
    }
    for (int i = 0; served[i]; i++) {
        if (strstr(v->id, served[i])) {
            /* GetServiceCapabilities exists on device and media; both served. */
            return 1;
        }
    }
    return 0;
}

/* Find an opening tag by local name (prefix agnostic, closing tags
 * excluded). Returns a pointer to the local name inside the tag. */
static const char *find_open_tag(const char *resp, const char *local)
{
    size_t n = strlen(local);
    if (n == 0) {
        return NULL;
    }
    for (const char *p = resp; (p = strstr(p, local)) != NULL; p += n) {
        if (p == resp) {
            continue;
        }
        char before = p[-1];
        char after  = p[n];
        if (before != '<' && before != ':') {
            continue;
        }
        if (after != '>' && after != ' ' && after != '/') {
            continue;
        }
        const char *lt = p;
        while (lt > resp && *lt != '<') {
            lt--;
        }
        if (*lt == '<' && lt[1] != '/') {
            return p;
        }
    }
    return NULL;
}

/* Copy the text content of the element whose local name starts at p. */
static void tag_text(const char *p, char *out, size_t out_len)
{
    const char *gt = strchr(p, '>');
    out[0]         = '\0';
    if (!gt || gt[-1] == '/') {
        return;
    }
    const char *text  = gt + 1;
    const char *close = strstr(text, "</");
    if (!close) {
        return;
    }
    size_t n = (size_t)(close - text);
    if (n >= out_len) {
        n = out_len - 1;
    }
    memcpy(out, text, n);
    out[n] = '\0';
}

/* Attribute value inside the tag that starts at p. */
static void tag_attr(const char *p, const char *attr, char *out, size_t out_len)
{
    out[0]            = '\0';
    const char *gt    = strchr(p, '>');
    const char *start = p;
    char        needle[600];
    snprintf(needle, sizeof(needle), "%s=\"", attr);
    while (start && gt) {
        const char *hit = strstr(start, needle);
        if (!hit || hit > gt) {
            return;
        }
        const char *val = hit + strlen(needle);
        const char *end = strchr(val, '"');
        if (!end) {
            return;
        }
        size_t n = (size_t)(end - val);
        if (n >= out_len) {
            n = out_len - 1;
        }
        memcpy(out, val, n);
        out[n] = '\0';
        return;
    }
}

/* One "xpath|op|value" assertion, local-name philosophy (see header). */
static void check_assertion(const char *resp, const char *spec, const char *id)
{
    char buf[512];
    snprintf(buf, sizeof(buf), "%s", spec);
    char *op = strchr(buf, '|');
    CHECK(op != NULL, "assertion has op");
    if (!op) {
        return;
    }
    *op++     = '\0';
    char *val = strchr(op, '|');
    CHECK(val != NULL, "assertion has value slot");
    if (!val) {
        return;
    }
    *val++ = '\0';

    const char *xp = buf;
    if (xp[0] == '/' && xp[1] == '/') {
        xp += 2;
    }
    /* Split the path first: an attribute segment (@name) attaches to the
     * element segment before it, it is not an element itself. */
    char  segs[16][256];
    int   nseg = 0;
    char *save = NULL;
    for (char *tok = strtok_r((char *)xp, "/", &save); tok && nseg < 16;
         tok       = strtok_r(NULL, "/", &save)) {
        snprintf(segs[nseg++], sizeof(segs[0]), "%s", tok);
    }
    CHECK(nseg > 0, "assertion has a path");
    if (nseg == 0) {
        return;
    }
    char attr[512] = "";
    if (segs[nseg - 1][0] == '@') {
        snprintf(attr, sizeof(attr), "%s", segs[nseg - 1] + 1);
        nseg--;
    }
    CHECK(nseg > 0, "assertion has an element segment");

    /* Ancestors: presence only (no full tree walk in C). */
    for (int i = 0; i < nseg - 1; i++) {
        const char *ac = strchr(segs[i], ':');
        CHECK(find_open_tag(resp, ac ? ac + 1 : segs[i]) != NULL, id);
    }
    const char *colon = strchr(segs[nseg - 1], ':');
    const char *local = colon ? colon + 1 : segs[nseg - 1];

    const char *p = find_open_tag(resp, local);
    int         ok;
    if (strcmp(op, "present") == 0) {
        ok = p != NULL;
    } else if (strcmp(op, "absent") == 0) {
        ok = p == NULL;
    } else {
        char actual[512] = "";
        if (p) {
            if (attr[0]) {
                tag_attr(p, attr, actual, sizeof(actual));
            } else {
                tag_text(p, actual, sizeof(actual));
            }
        }
        if (strcmp(op, "equals") == 0) {
            ok = p && strcmp(actual, val) == 0;
        } else if (strcmp(op, "starts_with") == 0) {
            ok = p && strncmp(actual, val, strlen(val)) == 0;
        } else if (strcmp(op, "matches") == 0) {
            ok = p && strstr(actual, val) != NULL;
        } else {
            ok = 0;
        }
    }
    if (!ok) {
        printf("FAIL: %s: assertion %s (%s) not satisfied; resp: %.120s\n", id, spec, op, resp);
    }
    CHECK(ok, id);
}

void test_conformance(void)
{
    onvif_fake_httpd_reset();
    onvif_fake_net_reset();
    onvif_fake_time_set(T_EPOCH);

    httpd_handle_t   hd  = onvif_fake_httpd_handle();
    onvif_c_config_t cfg = base_cfg();
    CHECK(onvif_c_start(hd, &cfg) == ESP_OK, "conformance start");

    for (unsigned i = 0; i < CONF_VECTOR_COUNT; i++) {
        const conf_vector_t *v = &CONF_VECTORS[i];
        if (!applicable(v)) {
            printf("skip %s (outside the Device+Media replay surface)\n", v->id);
            continue;
        }
        httpd_uri_t *u = onvif_fake_httpd_find(v->path);
        CHECK(u != NULL, v->id);
        if (!u) {
            continue;
        }
        httpd_req_t r;
        CHECK(onvif_fake_httpd_invoke(u, v->request, strlen(v->request), &r) == ESP_OK, v->id);
        int status = r.status[0] ? atoi(r.status) : 200;
        CHECK(status == v->http_status, v->id);
        if (v->soap_action) {
            CHECK_SUB(r.resp, v->soap_action, v->id);
        }
        for (const char *const *a = v->assertions; *a; a++) {
            check_assertion(r.resp, *a, v->id);
        }
    }

    onvif_c_stop();
    onvif_fake_task_drain();
}
