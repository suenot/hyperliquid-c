/**
 * @file client.c
 * @brief Client handle: credentials, HTTP connection, lock, asset ids and market cache
 */

// pthread_mutexattr_settype() is hidden by glibc with -std=c11
#define _POSIX_C_SOURCE 200809L

#include "hyperliquid.h"
#include "hl_internal.h"
#include "hl_http.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include <stdatomic.h>
#include <pthread.h>
#include <cjson/cJSON.h>

#define META_REQUEST "{\"type\":\"meta\"}"

#define MAINNET_URL "https://api.hyperliquid.xyz"
#define TESTNET_URL "https://api.hyperliquid-testnet.xyz"

#define WALLET_HEX_LEN 40
#define KEY_HEX_LEN 64

/**
 * @brief The only definition of the client; other files use the accessors
 */
struct hl_client {
    char wallet_address[2 + WALLET_HEX_LEN + 1]; // with 0x, as the API expects it
    char private_key[KEY_HEX_LEN + 1];           // without 0x
    bool testnet;
    http_client_t *http;
    pthread_mutex_t mutex;
    cJSON *meta;                                 // answer to META_REQUEST, source of asset ids
    hl_markets_t markets;                        // filled by hl_client_load_markets()
    bool markets_loaded;
    void *ws_extension;                          // owned by websocket.c
};

static atomic_bool debug_enabled;

static bool is_hex(const char *text, size_t length) {
    return strlen(text) == length &&
           strspn(text, "0123456789abcdefABCDEF") == length;
}

// A plain memset() before free() may be removed by the compiler
static void wipe(char *data, size_t size) {
    volatile char *bytes = data;
    while (size--) {
        *bytes++ = 0;
    }
}

hl_client_t* hl_client_create(const char *wallet_address,
                               const char *private_key,
                               bool testnet) {
    if (!wallet_address || !private_key) {
        return NULL;
    }
    
    if (strncmp(wallet_address, "0x", 2) != 0 ||
        !is_hex(wallet_address + 2, WALLET_HEX_LEN)) {
        return NULL;
    }
    
    const char *key = strncmp(private_key, "0x", 2) == 0 ? private_key + 2 : private_key;
    if (!is_hex(key, KEY_HEX_LEN)) {
        return NULL;
    }
    
    hl_client_t *client = calloc(1, sizeof(*client));
    if (!client) {
        return NULL;
    }
    
    memcpy(client->wallet_address, wallet_address, sizeof(client->wallet_address));
    memcpy(client->private_key, key, sizeof(client->private_key));
    client->testnet = testnet;
    
    // Recursive, because order functions hold the lock while they call
    // hl_client_post(), which takes it too
    pthread_mutexattr_t attr;
    int mutex_err = pthread_mutexattr_init(&attr);
    if (mutex_err == 0) {
        pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
        mutex_err = pthread_mutex_init(&client->mutex, &attr);
        pthread_mutexattr_destroy(&attr);
    }
    if (mutex_err != 0) {
        wipe(client->private_key, sizeof(client->private_key));
        free(client);
        return NULL;
    }
    
    client->http = http_client_create();
    if (!client->http) {
        hl_client_destroy(client);
        return NULL;
    }
    
    return client;
}

void hl_client_destroy(hl_client_t *client) {
    if (!client) {
        return;
    }
    
    http_client_destroy(client->http);
    cJSON_Delete(client->meta);
    if (client->markets_loaded) {
        hl_markets_free(&client->markets);
    }
    wipe(client->private_key, sizeof(client->private_key));
    pthread_mutex_destroy(&client->mutex);
    free(client);
}

bool hl_test_connection(hl_client_t *client) {
    http_response_t response = {0};
    lv3_error_t err = hl_client_post(client, "/info", META_REQUEST, &response);
    bool connected = (err == LV3_SUCCESS && response.status_code == 200);
    
    http_response_free(&response);
    return connected;
}

lv3_error_t hl_client_post(hl_client_t *client, const char *path, const char *body,
                           http_response_t *response) {
    if (!client || !path || !body || !response) {
        return LV3_ERROR_INVALID_PARAMS;
    }
    
    char url[256];
    snprintf(url, sizeof(url), "%s%s", client->testnet ? TESTNET_URL : MAINNET_URL, path);
    
    pthread_mutex_lock(&client->mutex);
    lv3_error_t err = http_client_post(client->http, url, body,
                                       "Content-Type: application/json", response);
    pthread_mutex_unlock(&client->mutex);
    
    if (atomic_load(&debug_enabled)) {
        // The body is left out: on /exchange it holds a signature
        fprintf(stderr, "[DEBUG] POST %s: error %d, status %ld\n", url, (int)err,
                err == LV3_SUCCESS ? (long)response->status_code : 0L);
    }
    
    return err;
}

void hl_set_timeout(hl_client_t *client, uint32_t timeout_ms) {
    if (!client || timeout_ms > INT_MAX) {
        return;
    }
    
    pthread_mutex_lock(&client->mutex);
    http_client_set_timeout(client->http, (int)timeout_ms);
    pthread_mutex_unlock(&client->mutex);
}

void hl_set_debug(bool enabled) {
    atomic_store(&debug_enabled, enabled);
}

hl_error_t hl_asset_id_from_meta(const cJSON *meta, const char *symbol, uint32_t *asset_id) {
    if (!symbol || !asset_id) {
        return HL_ERROR_INVALID_PARAMS;
    }
    
    const cJSON *universe = cJSON_GetObjectItemCaseSensitive(meta, "universe");
    if (!cJSON_IsArray(universe)) {
        return HL_ERROR_PARSE;
    }
    
    // "BTC" or "BTC/USDC:USDC". "BTC/USDC" is a spot pair, another market.
    size_t coin_len = strcspn(symbol, "/");
    if (symbol[coin_len] != '\0' && strcmp(symbol + coin_len, "/USDC:USDC") != 0) {
        return HL_ERROR_INVALID_SYMBOL;
    }
    
    uint32_t index = 0;
    const cJSON *asset;
    cJSON_ArrayForEach(asset, universe) {
        const char *name = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(asset, "name"));
        if (name && strlen(name) == coin_len && memcmp(name, symbol, coin_len) == 0) {
            *asset_id = index;
            return HL_SUCCESS;
        }
        index++;
    }
    return HL_ERROR_INVALID_SYMBOL;
}

static hl_error_t load_meta(hl_client_t *client) {
    http_response_t response = {0};
    lv3_error_t err = hl_client_post(client, "/info", META_REQUEST, &response);
    hl_error_t result = lv3_to_hl_error(err);
    
    if (result == HL_SUCCESS && response.status_code != 200) {
        result = HL_ERROR_API;
    }
    if (result == HL_SUCCESS) {
        cJSON *meta = cJSON_Parse(response.body);
        // An empty list is not kept: it would make every symbol unknown for good
        if (cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(meta, "universe")) > 0) {
            client->meta = meta;
        } else {
            cJSON_Delete(meta);
            result = HL_ERROR_PARSE;
        }
    }
    
    http_response_free(&response);
    return result;
}

hl_error_t hl_client_get_asset_id(hl_client_t *client, const char *symbol, uint32_t *asset_id) {
    if (!client || !symbol || !asset_id) {
        return HL_ERROR_INVALID_PARAMS;
    }
    
    pthread_mutex_lock(&client->mutex);
    hl_error_t err = client->meta ? HL_SUCCESS : load_meta(client);
    if (err == HL_SUCCESS) {
        err = hl_asset_id_from_meta(client->meta, symbol, asset_id);
    }
    pthread_mutex_unlock(&client->mutex);
    
    return err;
}

hl_error_t hl_client_load_markets(hl_client_t *client) {
    if (!client) {
        return HL_ERROR_INVALID_PARAMS;
    }
    
    hl_markets_t markets = {0};
    
    pthread_mutex_lock(&client->mutex);
    hl_error_t err = hl_fetch_markets(client, &markets);
    if (err == HL_SUCCESS) {
        if (client->markets_loaded) {
            hl_markets_free(&client->markets);
        }
        client->markets = markets;
        client->markets_loaded = true;
    }
    pthread_mutex_unlock(&client->mutex);
    
    return err;
}

const hl_markets_t* hl_client_get_markets(const hl_client_t *client) {
    return client && client->markets_loaded ? &client->markets : NULL;
}

const hl_market_t* hl_client_get_market(const hl_client_t *client, const char *symbol) {
    const hl_markets_t *markets = hl_client_get_markets(client);
    if (!markets || !symbol) {
        return NULL;
    }
    
    for (size_t i = 0; i < markets->count; i++) {
        if (strcmp(markets->markets[i].symbol, symbol) == 0) {
            return &markets->markets[i];
        }
    }
    return NULL;
}

const char* hl_client_get_wallet_address(const hl_client_t *client) {
    return client ? client->wallet_address : NULL;
}

bool hl_client_is_testnet(const hl_client_t *client) {
    return client ? client->testnet : false;
}

hl_http_client_t* hl_client_get_http_client(hl_client_t *client) {
    return client ? client->http : NULL;
}

const char* hl_client_get_private_key(const hl_client_t *client) {
    return client ? client->private_key : NULL;
}

pthread_mutex_t* hl_client_get_mutex(hl_client_t *client) {
    return client ? &client->mutex : NULL;
}

void* hl_client_get_ws_extension(const hl_client_t *client) {
    return client ? client->ws_extension : NULL;
}

void hl_client_set_ws_extension(hl_client_t *client, void *extension) {
    if (client) {
        client->ws_extension = extension;
    }
}

const char* hl_error_string(hl_error_t error) {
    switch (error) {
        case HL_SUCCESS: return "Success";
        case HL_ERROR_INVALID_PARAMS: return "Invalid parameters";
        case HL_ERROR_NETWORK: return "Network error";
        case HL_ERROR_API: return "API error";
        case HL_ERROR_AUTH: return "Authentication error";
        case HL_ERROR_INSUFFICIENT_BALANCE: return "Insufficient balance";
        case HL_ERROR_INVALID_SYMBOL: return "Invalid symbol";
        case HL_ERROR_ORDER_REJECTED: return "Order rejected";
        case HL_ERROR_SIGNATURE: return "Signature error";
        case HL_ERROR_MSGPACK: return "MessagePack error";
        case HL_ERROR_JSON: return "JSON error";
        case HL_ERROR_MEMORY: return "Memory allocation failed";
        case HL_ERROR_TIMEOUT: return "Operation timed out";
        case HL_ERROR_NOT_IMPLEMENTED: return "Not implemented";
        case HL_ERROR_NOT_FOUND: return "Not found";
        case HL_ERROR_PARSE: return "Parse error";
        default: return "Unknown error";
    }
}

const char* hl_version(void) {
    return HL_VERSION_STRING;
}
