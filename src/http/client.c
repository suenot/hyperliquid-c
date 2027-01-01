/**
 * @file client.c
 * @brief HTTP client of the SDK (libcurl)
 */

#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <curl/curl.h>

#include "hl_http.h"

struct http_client {
    CURL *curl;
};

// Curl write callback
static size_t write_callback(void *contents, size_t size, size_t nmemb, void *userp) {
    size_t realsize = size * nmemb;
    http_response_t *response = (http_response_t *)userp;
    
    char *ptr = realloc(response->body, response->body_size + realsize + 1);
    if (!ptr) {
        return 0;
    }
    
    response->body = ptr;
    memcpy(&(response->body[response->body_size]), contents, realsize);
    response->body_size += realsize;
    response->body[response->body_size] = 0;
    
    return realsize;
}

static void init_curl(void) {
    curl_global_init(CURL_GLOBAL_DEFAULT);
}

/**
 * @brief Create HTTP client
 */
http_client_t* http_client_create(void) {
    static pthread_once_t curl_once = PTHREAD_ONCE_INIT;
    pthread_once(&curl_once, init_curl);
    
    http_client_t *client = calloc(1, sizeof(http_client_t));
    if (!client) {
        return NULL;
    }
    
    client->curl = curl_easy_init();
    if (!client->curl) {
        free(client);
        return NULL;
    }
    
    // Set default options
    curl_easy_setopt(client->curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(client->curl, CURLOPT_SSL_VERIFYHOST, 2L);
    curl_easy_setopt(client->curl, CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(client->curl, CURLOPT_NOSIGNAL, 1L); // no SIGALRM in the caller's process
    curl_easy_setopt(client->curl, CURLOPT_USERAGENT, "Hyperliquid-C-SDK/1.0");
    curl_easy_setopt(client->curl, CURLOPT_WRITEFUNCTION, write_callback);
    http_client_set_timeout(client, HTTP_DEFAULT_TIMEOUT_MS);
    
    return client;
}

/**
 * @brief Destroy HTTP client
 */
void http_client_destroy(http_client_t *client) {
    if (!client) {
        return;
    }
    
    curl_easy_cleanup(client->curl);
    free(client);
}

/**
 * @brief Set the time limit of a whole request
 */
lv3_error_t http_client_set_timeout(http_client_t *client, int timeout_ms) {
    if (!client || timeout_ms <= 0) {
        return LV3_ERROR_INVALID_PARAMS;
    }
    
    long connect_ms = timeout_ms < HTTP_CONNECT_TIMEOUT_MS ? timeout_ms : HTTP_CONNECT_TIMEOUT_MS;
    curl_easy_setopt(client->curl, CURLOPT_TIMEOUT_MS, (long)timeout_ms);
    curl_easy_setopt(client->curl, CURLOPT_CONNECTTIMEOUT_MS, connect_ms);
    
    return LV3_SUCCESS;
}

/**
 * @brief Set proxy
 */
lv3_error_t http_client_set_proxy(http_client_t *client, const char *proxy_url) {
    if (!client) {
        return LV3_ERROR_INVALID_PARAMS;
    }
    
    if (curl_easy_setopt(client->curl, CURLOPT_PROXY, proxy_url) != CURLE_OK) {
        return LV3_ERROR_MEMORY;
    }
    
    return LV3_SUCCESS;
}

/**
 * @brief Run the prepared request and fill the response
 */
static lv3_error_t perform(http_client_t *client, const char *url, http_response_t *response) {
    memset(response, 0, sizeof(http_response_t));
    
    curl_easy_setopt(client->curl, CURLOPT_URL, url);
    curl_easy_setopt(client->curl, CURLOPT_WRITEDATA, response);
    
    CURLcode res = curl_easy_perform(client->curl);
    if (res != CURLE_OK) {
        http_response_free(response);
        switch (res) {
            case CURLE_OPERATION_TIMEDOUT: return LV3_ERROR_TIMEOUT;
            case CURLE_WRITE_ERROR:        // write_callback found no memory
            case CURLE_OUT_OF_MEMORY:      return LV3_ERROR_MEMORY;
            default:                       return LV3_ERROR_NETWORK;
        }
    }
    
    // Callers read the body as a string, so it is never NULL
    if (!response->body) {
        response->body = calloc(1, 1);
        if (!response->body) {
            return LV3_ERROR_MEMORY;
        }
    }
    
    long status_code = 0;
    curl_easy_getinfo(client->curl, CURLINFO_RESPONSE_CODE, &status_code);
    response->status_code = (int)status_code;
    
    return LV3_SUCCESS;
}

/**
 * @brief Make HTTP GET request
 */
lv3_error_t http_client_get(http_client_t *client, const char *url, http_response_t *response) {
    if (!client || !url || !response) {
        return LV3_ERROR_INVALID_PARAMS;
    }
    
    curl_easy_setopt(client->curl, CURLOPT_HTTPGET, 1L);
    
    return perform(client, url, response);
}

/**
 * @brief Make HTTP POST request
 */
lv3_error_t http_client_post(http_client_t *client, const char *url, const char *body,
                             const char *header, http_response_t *response) {
    if (!client || !url || !response) {
        return LV3_ERROR_INVALID_PARAMS;
    }
    
    struct curl_slist *header_list = NULL;
    if (header) {
        header_list = curl_slist_append(NULL, header);
        if (!header_list) {
            return LV3_ERROR_MEMORY;
        }
    }
    
    // With no POSTFIELDS at all, curl would read the body from stdin
    if (!body) {
        body = "";
    }
    curl_easy_setopt(client->curl, CURLOPT_POST, 1L);
    curl_easy_setopt(client->curl, CURLOPT_POSTFIELDSIZE_LARGE, (curl_off_t)strlen(body));
    curl_easy_setopt(client->curl, CURLOPT_POSTFIELDS, body);
    curl_easy_setopt(client->curl, CURLOPT_HTTPHEADER, header_list);
    
    lv3_error_t err = perform(client, url, response);
    
    // curl keeps both pointers, and the memory is the caller's or freed here
    curl_easy_setopt(client->curl, CURLOPT_POSTFIELDS, NULL);
    curl_easy_setopt(client->curl, CURLOPT_HTTPHEADER, NULL);
    curl_slist_free_all(header_list);
    
    return err;
}

/**
 * @brief Free HTTP response
 */
void http_response_free(http_response_t *response) {
    if (!response) {
        return;
    }
    
    free(response->body);
    response->body = NULL;
    response->body_size = 0;
    response->status_code = 0;
}
