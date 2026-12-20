// HAL web server on the Tab5: esp_http_server on port 80, every path to one
// handler (hal/web_server.h).
#include "hal/web_server.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include <stdlib.h>
#include <string.h>

static const char *TAG = "hal_web";
static httpd_handle_t s_server;
static hal_web_handler s_handler;
static void *s_user;

static const char *status_line(int status)
{
    switch (status) {
    case 200: return "200 OK";
    case 400: return "400 Bad Request";
    case 403: return "403 Forbidden";
    case 404: return "404 Not Found";
    case 409: return "409 Conflict";
    case 413: return "413 Payload Too Large";
    case 429: return "429 Too Many Requests";
    case 503: return "503 Service Unavailable";
    default:  return "500 Internal Server Error";
    }
}

static esp_err_t on_request(httpd_req_t *req)
{
    char *body = calloc(1, HAL_WEB_BODY_MAX + 1);
    char *out = malloc(HAL_WEB_REPLY_MAX);
    if (!body || !out) {
        free(body);
        free(out);
        return httpd_resp_send_500(req);
    }
    int status;
    const char *type = "text/plain";
    if (req->content_len > HAL_WEB_BODY_MAX) {
        snprintf(out, HAL_WEB_REPLY_MAX, "Too long.");
        status = 413;
    } else {
        size_t got = 0;
        while (got < req->content_len) {
            int n = httpd_req_recv(req, body + got, req->content_len - got);
            if (n == HTTPD_SOCK_ERR_TIMEOUT) continue;
            if (n <= 0) break;
            got += (size_t)n;
        }
        body[got] = '\0';
        char path[64];
        size_t plen = strcspn(req->uri, "?");
        if (plen >= sizeof(path)) plen = sizeof(path) - 1;
        memcpy(path, req->uri, plen);
        path[plen] = '\0';
        out[0] = '\0';
        status = s_handler(req->method == HTTP_POST ? "POST" : "GET", path, body, out, HAL_WEB_REPLY_MAX, &type,
                           s_user);
        ESP_LOGI(TAG, "%s %s -> %d", req->method == HTTP_POST ? "POST" : "GET", path, status);
    }
    httpd_resp_set_status(req, status_line(status));
    httpd_resp_set_type(req, type);
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    esp_err_t err = httpd_resp_send(req, out, HTTPD_RESP_USE_STRLEN);
    memset(body, 0, HAL_WEB_BODY_MAX + 1);       /* it held the token */
    free(body);
    free(out);
    return err;
}

int hal_web_start(hal_web_handler handler, void *user)
{
    if (s_server) hal_web_stop();
    s_handler = handler;
    s_user = user;
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.uri_match_fn = httpd_uri_match_wildcard;
    cfg.stack_size = 16 * 1024;                  /* the handler may do a TLS handshake */
    cfg.max_open_sockets = 3;
    cfg.lru_purge_enable = true;
    if (httpd_start(&s_server, &cfg) != ESP_OK) {
        ESP_LOGE(TAG, "httpd_start failed");
        s_server = NULL;
        return -1;
    }
    static const httpd_uri_t get = { .uri = "/*", .method = HTTP_GET, .handler = on_request };
    static const httpd_uri_t post = { .uri = "/*", .method = HTTP_POST, .handler = on_request };
    httpd_register_uri_handler(s_server, &get);
    httpd_register_uri_handler(s_server, &post);
    return 80;
}

void hal_web_stop(void)
{
    if (!s_server) return;
    httpd_stop(s_server);
    s_server = NULL;
}
