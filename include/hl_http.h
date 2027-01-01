/**
 * @file hl_http.h
 * @brief The HTTP client of the SDK (libcurl)
 *
 * One client keeps one connection alive between requests. TLS certificates and
 * host names are always checked; there is no option to turn this off. Redirects
 * are not followed: a 3xx answer comes back as its status code, so a signed
 * request never goes to another address.
 *
 * A client is not thread-safe: two threads must not use the same client at the
 * same time. Code that has an hl_client_t uses hl_client_post() from
 * hl_internal.h, which takes the lock.
 */

#ifndef HL_HTTP_H
#define HL_HTTP_H

#include <stddef.h>

/** Time limit for a whole request, connecting included, in milliseconds */
#define HTTP_DEFAULT_TIMEOUT_MS 30000

/** Time limit for connecting, in milliseconds (never more than the whole limit) */
#define HTTP_CONNECT_TIMEOUT_MS 10000

/** HTTP client, created by http_client_create() */
typedef struct http_client http_client_t;

// Error codes (compatibility with lv3_error_t)
typedef enum {
    LV3_SUCCESS = 0,
    LV3_ERROR_INVALID_PARAMS = -1,
    LV3_ERROR_NETWORK = -2,
    LV3_ERROR_HTTP = -3,
    LV3_ERROR_JSON = -4,
    LV3_ERROR_EXCHANGE = -5,
    LV3_ERROR_MEMORY = -6,
    LV3_ERROR_TIMEOUT = -7,
} lv3_error_t;

/**
 * @brief HTTP response
 *
 * After LV3_SUCCESS `body` is a null-terminated string, empty when the server
 * sent no body. After an error all fields are zero.
 */
typedef struct {
    int status_code;            /**< HTTP status code */
    char *body;                 /**< Body, freed by http_response_free() */
    size_t body_size;           /**< Body length without the final null */
} http_response_t;

/**
 * @brief Create HTTP client instance
 *
 * @return HTTP client handle, or NULL on failure
 */
http_client_t* http_client_create(void);

/**
 * @brief Destroy HTTP client and cleanup resources
 *
 * @param client Client to destroy (can be NULL)
 */
void http_client_destroy(http_client_t *client);

/**
 * @brief Set the time limit of a whole request
 *
 * @param client HTTP client instance
 * @param timeout_ms Limit in milliseconds, above 0 (there is no "no limit")
 * @return LV3_SUCCESS, or LV3_ERROR_INVALID_PARAMS and the old limit stays
 */
lv3_error_t http_client_set_timeout(http_client_t *client, int timeout_ms);

/**
 * @brief Set proxy for HTTP client
 *
 * @param client HTTP client instance
 * @param proxy_url Proxy URL (NULL for the libcurl default, the proxy environment variables)
 * @return LV3_SUCCESS on success, error code on failure
 */
lv3_error_t http_client_set_proxy(http_client_t *client, const char *proxy_url);

/**
 * @brief Make HTTP GET request
 *
 * LV3_SUCCESS means that the server answered. Check `status_code` too.
 *
 * @param client HTTP client instance
 * @param url URL to request
 * @param response Response to fill; free it with http_response_free()
 * @return LV3_SUCCESS, LV3_ERROR_TIMEOUT, LV3_ERROR_NETWORK (also a refused
 *         certificate), LV3_ERROR_MEMORY or LV3_ERROR_INVALID_PARAMS
 */
lv3_error_t http_client_get(http_client_t *client, const char *url, http_response_t *response);

/**
 * @brief Make HTTP POST request
 *
 * @param client HTTP client instance
 * @param url URL to request
 * @param body Request body (NULL sends an empty body)
 * @param header One header line, such as "Content-Type: application/json" (can be NULL)
 * @param response Response to fill; free it with http_response_free()
 * @return Same as http_client_get()
 */
lv3_error_t http_client_post(http_client_t *client, const char *url, const char *body,
                             const char *header, http_response_t *response);

/**
 * @brief Free HTTP response memory
 *
 * @param response Response to free (can be NULL); safe to call twice
 */
void http_response_free(http_response_t *response);

#endif // HL_HTTP_H
