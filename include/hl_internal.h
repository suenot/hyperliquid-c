/**
 * @file hl_internal.h
 * @brief Internal APIs for Hyperliquid SDK modules
 * 
 * This header is NOT part of the public API.
 * It provides internal functions for communication between modules.
 */

#ifndef HL_INTERNAL_H
#define HL_INTERNAL_H

#include "hyperliquid.h"
#include "hl_http.h"
#include <pthread.h>
#include <string.h>
#include <stdlib.h>
#include <sys/time.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Forward declarations for internal structures
struct cJSON;
typedef struct exchange_trader exchange_trader_t;

// Exchange trader structure (for bridging old code)
struct exchange_trader {
    char exchange_name[32];
    void *exchange_data;
    
    // Function pointers (old API - for internal use only)
    lv3_error_t (*execute_trade)(exchange_trader_t *trader, const char *symbol,
                                 const char *direction, double usdt_amount,
                                 int leverage, double tp_percent, double sl_percent,
                                 void *result);
    bool (*test_connection)(exchange_trader_t *trader);
    lv3_error_t (*calculate_quantity)(exchange_trader_t *trader, const char *symbol,
                                      double price, double usdt_amount, int leverage,
                                      char *quantity_out, size_t quantity_size);
    lv3_error_t (*get_market_price)(exchange_trader_t *trader, const char *symbol, double *price_out);
    lv3_error_t (*place_limit_order)(exchange_trader_t *trader, const char *symbol,
                                     bool is_buy, double price, double quantity,
                                     char *order_id_out, size_t order_id_size);
    lv3_error_t (*cancel_order)(exchange_trader_t *trader, const char *symbol, const char *order_id);
    lv3_error_t (*get_balance)(exchange_trader_t *trader, double *balance_out);
    lv3_error_t (*get_positions)(exchange_trader_t *trader, char **positions_json_out);
    lv3_error_t (*get_trade_history)(exchange_trader_t *trader, const char *symbol, char **history_json_out);
};

// Internal client accessors (used by trading/account/market modules)
// The other accessors are public, see hl_client.h

/** Recursive lock of the client, or NULL for a NULL client */
pthread_mutex_t* hl_client_get_mutex(hl_client_t *client);

/** State of websocket.c: set by hl_ws_init_client(), freed by hl_ws_cleanup_client() */
void* hl_client_get_ws_extension(const hl_client_t *client);
void hl_client_set_ws_extension(hl_client_t *client, void *extension);

/**
 * @brief POST a JSON body to the API of the client's network
 *
 * Every API call goes through this function: it picks the mainnet or testnet
 * address and holds the client's lock during the request.
 *
 * @param client Client handle
 * @param path "/info" or "/exchange"
 * @param body JSON text
 * @param response Response to fill; free it with http_response_free()
 * @return LV3_SUCCESS when the server answered (check status_code too), or an error code
 */
lv3_error_t hl_client_post(hl_client_t *client, const char *path, const char *body,
                           http_response_t *response);

/**
 * @brief Asset id of a perpetual market, for actions sent to /exchange
 *
 * The id is the position of the coin in the `meta` response of the client's
 * network. Mainnet and testnet have different ids. The response is requested
 * once and kept for the life of the client, so a coin listed later needs a new
 * client. There is no default id: on an error do not send the action.
 *
 * @param client Client handle
 * @param symbol "BTC" or "BTC/USDC:USDC"
 * @param asset_id Result, unchanged on error. 0 is a valid id.
 * @return HL_SUCCESS, HL_ERROR_INVALID_SYMBOL for an unknown symbol, or the
 *         error of the request
 */
hl_error_t hl_client_get_asset_id(hl_client_t *client, const char *symbol, uint32_t *asset_id);

/** The same lookup in a parsed `meta` response */
hl_error_t hl_asset_id_from_meta(const struct cJSON *meta, const char *symbol, uint32_t *asset_id);

/** Error of the public API for an error of the HTTP client */
static inline hl_error_t lv3_to_hl_error(lv3_error_t err) {
    switch (err) {
        case LV3_SUCCESS:
            return HL_SUCCESS;
        case LV3_ERROR_INVALID_PARAMS:
            return HL_ERROR_INVALID_PARAMS;
        case LV3_ERROR_NETWORK:
            return HL_ERROR_NETWORK;
        case LV3_ERROR_JSON:
            return HL_ERROR_JSON;
        case LV3_ERROR_MEMORY:
            return HL_ERROR_MEMORY;
        case LV3_ERROR_TIMEOUT:
            return HL_ERROR_TIMEOUT;
        default:
            return HL_ERROR_API;
    }
}

// Utility functions
static inline void lv3_string_copy(char *dest, const char *src, size_t dest_size) {
    if (!dest || !src || dest_size == 0) return;
    strncpy(dest, src, dest_size - 1);
    dest[dest_size - 1] = '\0';
}

// Memory management wrappers
static inline void* lv3_calloc(size_t count, size_t size) {
    return calloc(count, size);
}

static inline void* lv3_realloc(void* ptr, size_t size) {
    return realloc(ptr, size);
}

static inline void lv3_free(void* ptr) {
    free(ptr);
}

// Time utilities
static inline int64_t lv3_current_time_ms(void) {
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (int64_t)tv.tv_sec * 1000 + (int64_t)tv.tv_usec / 1000;
}

#ifdef __cplusplus
}
#endif

#endif // HL_INTERNAL_H

