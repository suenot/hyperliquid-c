/**
 * @file hl_client.h
 * @brief Access to the state of a client
 *
 * hl_client_create() and hl_client_destroy() are in hyperliquid.h. The client
 * is opaque: its only definition is in src/client.c.
 */

#ifndef HL_CLIENT_H
#define HL_CLIENT_H

#include "hl_types.h"
#include "hl_error.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// Forward declarations
typedef struct hl_client hl_client_t;
typedef struct http_client hl_http_client_t; // same type as http_client_t of hl_http.h

/**
 * @brief Get client testnet status
 * @param client Client instance
 * @return true if testnet, false for mainnet or a NULL client
 */
bool hl_client_is_testnet(const hl_client_t* client);

/**
 * @brief Get wallet address
 * @param client Client instance
 * @return Wallet address with the 0x prefix, or NULL for a NULL client
 */
const char* hl_client_get_wallet_address(const hl_client_t* client);

/**
 * @brief Get private key
 * @param client Client instance
 * @return Private key (64 hex characters, no 0x prefix), or NULL for a NULL client
 */
const char* hl_client_get_private_key(const hl_client_t* client);

/**
 * @brief Get the HTTP connection of the client, for example to set a proxy
 *
 * The connection has no lock of its own: do not use it while another thread
 * uses the client. It lives as long as the client.
 *
 * @param client Client instance
 * @return HTTP client, or NULL for a NULL client
 */
hl_http_client_t* hl_client_get_http_client(hl_client_t* client);

/**
 * @brief Fetch the markets and keep them in the client
 *
 * A second call replaces the markets and makes the pointers returned by
 * hl_client_get_markets() and hl_client_get_market() invalid. After an error
 * the client keeps the markets it had.
 *
 * @param client Client instance
 * @return HL_SUCCESS, or the error of hl_fetch_markets()
 */
hl_error_t hl_client_load_markets(hl_client_t* client);

/**
 * @brief Get the markets kept by hl_client_load_markets()
 * @param client Client instance
 * @return Markets or NULL if not loaded
 */
const hl_markets_t* hl_client_get_markets(const hl_client_t* client);

/**
 * @brief Find a loaded market by its unified symbol
 * @param client Client instance
 * @param symbol Unified symbol (e.g., "BTC/USDC:USDC")
 * @return Market or NULL if not found or not loaded
 */
const hl_market_t* hl_client_get_market(const hl_client_t* client, const char* symbol);

#ifdef __cplusplus
}
#endif

#endif // HL_CLIENT_H
