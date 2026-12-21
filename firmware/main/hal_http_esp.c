// Firmware implementation of hal/http_client.h on esp_http_client + mbedTLS.
// Server certificates are checked against ESP-IDF's built-in CA bundle.
#include "hal/http_client.h"
#include "hal/platform.h"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "net/line_buffer.h"
#include <stdlib.h>
#include <string.h>

static const char *TAG = "hal_http";

static esp_http_client_method_t parse_method(const char *m)
{
    if (!strcmp(m, "POST"))   return HTTP_METHOD_POST;
    if (!strcmp(m, "PUT"))    return HTTP_METHOD_PUT;
    if (!strcmp(m, "DELETE")) return HTTP_METHOD_DELETE;
    if (!strcmp(m, "PATCH"))  return HTTP_METHOD_PATCH;
    return HTTP_METHOD_GET;
}

int hal_http_request(const char *method, const char *url, const char *bearer_token,
                     const char *content_type, const char *body,
                     char *out, size_t out_len, int timeout_ms)
{
    if (out && out_len) out[0] = '\0';
    /* Before Wi-Fi is up lwIP is not even started: a name lookup then asserts. */
    if (!hal_wifi_connected()) return -1;

    esp_http_client_config_t cfg = {
        .url = url,
        .method = parse_method(method),
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = timeout_ms,
        .user_agent = "Lichess-Tab5",
    };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) return -1;

    if (bearer_token) {
        char auth[640];             /* "Bearer " + a token of up to 600 chars */
        snprintf(auth, sizeof(auth), "Bearer %s", bearer_token);
        esp_http_client_set_header(c, "Authorization", auth);
    }
    if (content_type) esp_http_client_set_header(c, "Content-Type", content_type);

    int body_len = body ? (int)strlen(body) : 0;
    int status = -1;
    esp_err_t err = esp_http_client_open(c, body_len);
    if (err == ESP_OK && body_len > 0 && esp_http_client_write(c, body, body_len) != body_len) {
        err = ESP_FAIL;
    }
    if (err == ESP_OK && esp_http_client_fetch_headers(c) < 0) {
        err = ESP_FAIL;
    }
    if (err == ESP_OK) {
        status = esp_http_client_get_status_code(c);
        size_t len = 0;
        if (out && out_len > 1) {
            int n;
            while (len < out_len - 1 &&
                   (n = esp_http_client_read(c, out + len, (int)(out_len - 1 - len))) > 0) {
                len += (size_t)n;
            }
            out[len] = '\0';
        }
        ESP_LOGI(TAG, "%s %s -> %d (%u bytes kept)", method, url, status, (unsigned)len);
    } else {
        ESP_LOGE(TAG, "%s %s failed: %s", method, url, esp_err_to_name(err));
    }
    esp_http_client_close(c);
    esp_http_client_cleanup(c);
    return status;
}

/* ---- streams ----------------------------------------------------------- */

#define STREAM_LINE_MAX  (16 * 1024)
#define STREAM_READ_MS   250        /* read timeout once connected: the tick period */

typedef struct {
    hal_http_line_cb cb;
    void *user;
} stream_ctx_t;

static bool on_line(const char *line, size_t len, bool truncated, void *user)
{
    stream_ctx_t *ctx = user;
    if (truncated) ESP_LOGW(TAG, "stream line longer than %d bytes, cut", STREAM_LINE_MAX - 1);
    return ctx->cb(line, len, ctx->user);
}

int hal_http_stream_lines(const char *method, const char *url, const char *bearer_token,
                          const char *content_type, const char *body, int idle_timeout_ms,
                          hal_http_line_cb cb, void *user)
{
    if (!hal_wifi_connected()) return -1;   /* lwIP not started yet: see hal_http_request */

    esp_http_client_config_t cfg = {
        .url = url,
        .method = parse_method(method),
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = 15000,        /* connect and TLS handshake */
        .user_agent = "Lichess-Tab5",
        .buffer_size = 2048,
    };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) return -1;
    if (bearer_token) {
        char auth[640];             /* "Bearer " + a token of up to 600 chars */
        snprintf(auth, sizeof(auth), "Bearer %s", bearer_token);
        esp_http_client_set_header(c, "Authorization", auth);
    }
    if (content_type) esp_http_client_set_header(c, "Content-Type", content_type);

    char *line = malloc(STREAM_LINE_MAX);
    char *chunk = malloc(1024);
    int status = -1;
    int body_len = body ? (int)strlen(body) : 0;
    esp_err_t err = (line && chunk) ? esp_http_client_open(c, body_len) : ESP_ERR_NO_MEM;
    if (err == ESP_OK && body_len > 0 && esp_http_client_write(c, body, body_len) != body_len) err = ESP_FAIL;
    if (err == ESP_OK && esp_http_client_fetch_headers(c) < 0) err = ESP_FAIL;
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "%s %s (stream) failed: %s", method, url, esp_err_to_name(err));
    } else {
        status = esp_http_client_get_status_code(c);
        ESP_LOGI(TAG, "%s %s (stream) -> %d", method, url, status);
        esp_http_client_set_timeout_ms(c, STREAM_READ_MS);
        line_buffer_t lb;
        line_buffer_init(&lb, line, STREAM_LINE_MAX);
        stream_ctx_t ctx = { cb, user };
        int idle_ms = 0;
        for (;;) {
            int n = esp_http_client_read(c, chunk, 1024);
            if (n > 0) {
                idle_ms = 0;
                if (!line_buffer_push(&lb, chunk, (size_t)n, on_line, &ctx)) break;   /* caller stops */
            } else if (n == -ESP_ERR_HTTP_EAGAIN) {
                idle_ms += STREAM_READ_MS;
                if (!cb(NULL, 0, user)) break;
                if (idle_ms >= idle_timeout_ms) {
                    ESP_LOGW(TAG, "%s: nothing for %d ms, closing", url, idle_ms);
                    status = HAL_HTTP_IDLE_TIMEOUT;
                    break;
                }
            } else {                                    /* 0: server ended it; < 0: error */
                if (n == 0 || esp_http_client_is_complete_data_received(c)) {
                    line_buffer_finish(&lb, on_line, &ctx);
                } else {
                    ESP_LOGW(TAG, "%s: stream read failed (%d)", url, n);
                    status = -1;
                }
                break;
            }
        }
    }
    free(line);
    free(chunk);
    esp_http_client_close(c);
    esp_http_client_cleanup(c);
    return status;
}
