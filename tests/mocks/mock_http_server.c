#include "esp_http_server.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include <string.h>
#include <stdio.h>

ESP_EVENT_DEFINE_BASE(WIFI_EVENT);
ESP_EVENT_DEFINE_BASE(IP_EVENT);

mock_http_handler_t g_mock_http_handlers[MOCK_HTTPD_MAX_HANDLERS];
size_t g_mock_http_handler_count = 0;
char g_mock_http_resp_body[MOCK_HTTPD_RESP_BUF_SIZE];
size_t g_mock_http_resp_len = 0;
char g_mock_http_resp_type[64];

static const char *s_current_req_body = NULL;
static size_t s_current_req_body_len = 0;
static size_t s_current_req_body_read_offset = 0;

void mock_http_server_reset(void)
{
    memset(g_mock_http_handlers, 0, sizeof(g_mock_http_handlers));
    g_mock_http_handler_count = 0;
    memset(g_mock_http_resp_body, 0, sizeof(g_mock_http_resp_body));
    g_mock_http_resp_len = 0;
    memset(g_mock_http_resp_type, 0, sizeof(g_mock_http_resp_type));
    s_current_req_body = NULL;
    s_current_req_body_len = 0;
    s_current_req_body_read_offset = 0;
}

esp_err_t httpd_start(httpd_handle_t *handle, const httpd_config_t *config)
{
    (void)config;
    if (handle) {
        *handle = (httpd_handle_t)1;
    }
    return ESP_OK;
}

esp_err_t httpd_stop(httpd_handle_t handle)
{
    (void)handle;
    return ESP_OK;
}

esp_err_t httpd_register_uri_handler(httpd_handle_t handle, const httpd_uri_t *uri_handler)
{
    (void)handle;
    if (!uri_handler || !uri_handler->uri || !uri_handler->handler) {
        return ESP_ERR_INVALID_ARG;
    }
    if (g_mock_http_handler_count < MOCK_HTTPD_MAX_HANDLERS) {
        snprintf(g_mock_http_handlers[g_mock_http_handler_count].uri,
                 sizeof(g_mock_http_handlers[g_mock_http_handler_count].uri),
                 "%s", uri_handler->uri);
        g_mock_http_handlers[g_mock_http_handler_count].method = uri_handler->method;
        g_mock_http_handlers[g_mock_http_handler_count].handler = uri_handler->handler;
        g_mock_http_handler_count++;
        return ESP_OK;
    }
    return ESP_ERR_NO_MEM;
}

esp_err_t httpd_resp_set_type(httpd_req_t *r, const char *type)
{
    (void)r;
    if (type) {
        snprintf(g_mock_http_resp_type, sizeof(g_mock_http_resp_type), "%s", type);
    }
    return ESP_OK;
}

esp_err_t httpd_resp_sendstr(httpd_req_t *r, const char *str)
{
    (void)r;
    if (!str) return ESP_ERR_INVALID_ARG;
    size_t len = strlen(str);
    if (g_mock_http_resp_len + len < MOCK_HTTPD_RESP_BUF_SIZE) {
        memcpy(g_mock_http_resp_body + g_mock_http_resp_len, str, len);
        g_mock_http_resp_len += len;
        g_mock_http_resp_body[g_mock_http_resp_len] = '\0';
        return ESP_OK;
    }
    return ESP_ERR_NO_MEM;
}

esp_err_t httpd_resp_send_chunk(httpd_req_t *r, const char *buf, ssize_t buf_len)
{
    (void)r;
    if (buf == NULL && buf_len == 0) {
        /* End of chunked response */
        return ESP_OK;
    }
    if (buf == NULL) return ESP_ERR_INVALID_ARG;
    size_t len = (buf_len == HTTPD_RESP_USE_STRLEN) ? strlen(buf) : (size_t)buf_len;
    if (g_mock_http_resp_len + len < MOCK_HTTPD_RESP_BUF_SIZE) {
        memcpy(g_mock_http_resp_body + g_mock_http_resp_len, buf, len);
        g_mock_http_resp_len += len;
        g_mock_http_resp_body[g_mock_http_resp_len] = '\0';
        return ESP_OK;
    }
    return ESP_ERR_NO_MEM;
}

int httpd_req_recv(httpd_req_t *r, char *buf, size_t buf_len)
{
    (void)r;
    if (!buf || !s_current_req_body) return -1;
    size_t remaining = s_current_req_body_len - s_current_req_body_read_offset;
    if (remaining == 0) return 0;
    size_t to_read = (buf_len < remaining) ? buf_len : remaining;
    memcpy(buf, s_current_req_body + s_current_req_body_read_offset, to_read);
    s_current_req_body_read_offset += to_read;
    return (int)to_read;
}

esp_err_t mock_http_dispatch(httpd_method_t method, const char *uri, const char *req_body, size_t body_len)
{
    /* Clear response buffer before dispatch */
    memset(g_mock_http_resp_body, 0, sizeof(g_mock_http_resp_body));
    g_mock_http_resp_len = 0;
    memset(g_mock_http_resp_type, 0, sizeof(g_mock_http_resp_type));

    s_current_req_body = req_body;
    s_current_req_body_len = body_len;
    s_current_req_body_read_offset = 0;

    for (size_t i = 0; i < g_mock_http_handler_count; i++) {
        if (strcmp(g_mock_http_handlers[i].uri, uri) == 0 &&
            g_mock_http_handlers[i].method == method) {
            httpd_req_t req;
            memset(&req, 0, sizeof(req));
            req.method = method;
            req.uri = uri;
            req.content_len = body_len;
            return g_mock_http_handlers[i].handler(&req);
        }
    }
    return ESP_ERR_NOT_FOUND;
}
