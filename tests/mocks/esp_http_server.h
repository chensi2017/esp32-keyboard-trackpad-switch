#pragma once

#include "esp_err.h"
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef void *httpd_handle_t;

typedef enum {
    HTTP_GET = 1,
    HTTP_POST = 2,
    HTTP_DELETE = 3,
    HTTP_PUT = 4,
} httpd_method_t;

#define HTTPD_RESP_USE_STRLEN -1

typedef struct httpd_req {
    void *handle;
    int method;
    const char *uri;
    size_t content_len;
    void *aux;
    void *user_ctx;
} httpd_req_t;

typedef esp_err_t (*httpd_uri_func_t)(httpd_req_t *r);

typedef struct httpd_uri {
    const char *uri;
    httpd_method_t method;
    httpd_uri_func_t handler;
    void *user_ctx;
} httpd_uri_t;

typedef struct httpd_config {
    unsigned stack_size;
    unsigned max_uri_handlers;
} httpd_config_t;

#define HTTPD_DEFAULT_CONFIG() { .stack_size = 4096, .max_uri_handlers = 16 }

/* Mock HTTP server dispatch & inspection helpers */
#define MOCK_HTTPD_MAX_HANDLERS 20
#define MOCK_HTTPD_RESP_BUF_SIZE 4096

typedef struct {
    char uri[64];
    httpd_method_t method;
    httpd_uri_func_t handler;
} mock_http_handler_t;

extern mock_http_handler_t g_mock_http_handlers[MOCK_HTTPD_MAX_HANDLERS];
extern size_t g_mock_http_handler_count;
extern char g_mock_http_resp_body[MOCK_HTTPD_RESP_BUF_SIZE];
extern size_t g_mock_http_resp_len;
extern char g_mock_http_resp_type[64];

void mock_http_server_reset(void);
esp_err_t mock_http_dispatch(httpd_method_t method, const char *uri, const char *req_body, size_t body_len);

esp_err_t httpd_start(httpd_handle_t *handle, const httpd_config_t *config);
esp_err_t httpd_stop(httpd_handle_t handle);
esp_err_t httpd_register_uri_handler(httpd_handle_t handle, const httpd_uri_t *uri_handler);

esp_err_t httpd_resp_set_type(httpd_req_t *r, const char *type);
esp_err_t httpd_resp_sendstr(httpd_req_t *r, const char *str);
esp_err_t httpd_resp_send_chunk(httpd_req_t *r, const char *buf, ssize_t buf_len);
int httpd_req_recv(httpd_req_t *r, char *buf, size_t buf_len);

#ifdef __cplusplus
}
#endif
