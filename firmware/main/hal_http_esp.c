// Firmware implementation of hal/http_client.h on esp_http_client + mbedTLS.
// Server certificates are checked against ESP-IDF's built-in CA bundle.
#include "hal/http_client.h"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"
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
        char auth[256];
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

int hal_http_stream_lines(const char *url, const char *bearer_token,
                          hal_http_line_cb cb, void *user)
{
    /* Not needed until M3/M4 (lichess event and game streams). */
    (void)url; (void)bearer_token; (void)cb; (void)user;
    return -1;
}
