/**
 * @file test_client_handle.c
 * @brief Offline test of src/client.c
 *
 * The HTTP client and the market functions are replaced by the fakes below, so
 * no request leaves the machine. The wallet and the key are artificial.
 */

#define _POSIX_C_SOURCE 200809L

#include "hyperliquid.h"
#include "hl_internal.h"
#include "hl_http.h"
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define WALLET "0x1111111111111111111111111111111111111111"
#define KEY "2222222222222222222222222222222222222222222222222222222222222222"

static int checks;
static int failures;

static void check(bool ok, const char *what) {
    checks++;
    if (!ok) {
        failures++;
    }
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
}

/* Fake HTTP client */

struct http_client {
    int timeout_ms;
};

static int live_http_clients;
static int live_bodies;
static bool create_fails;
static int posts;
static char last_url[256];
static char last_body[256];
static char last_header[128];
static lv3_error_t next_error;
static int next_status;
static hl_client_t *lock_owner; // checked during a request when not NULL
static bool locked_during_post;

static void *try_lock(void *mutex) {
    if (pthread_mutex_trylock(mutex) == 0) {
        pthread_mutex_unlock(mutex);
        return NULL;
    }
    return mutex; // busy
}

static bool locked_for_other_threads(hl_client_t *client) {
    pthread_t thread;
    void *busy = NULL;
    if (pthread_create(&thread, NULL, try_lock, hl_client_get_mutex(client)) != 0) {
        return false;
    }
    pthread_join(thread, &busy);
    return busy != NULL;
}

http_client_t *http_client_create(void) {
    if (create_fails) {
        return NULL;
    }
    live_http_clients++;
    return calloc(1, sizeof(http_client_t));
}

void http_client_destroy(http_client_t *client) {
    if (client) {
        live_http_clients--;
        free(client);
    }
}

lv3_error_t http_client_set_timeout(http_client_t *client, int timeout_ms) {
    client->timeout_ms = timeout_ms;
    return LV3_SUCCESS;
}

lv3_error_t http_client_post(http_client_t *client, const char *url, const char *body,
                             const char *header, http_response_t *response) {
    (void)client;
    posts++;
    snprintf(last_url, sizeof(last_url), "%s", url);
    snprintf(last_body, sizeof(last_body), "%s", body);
    snprintf(last_header, sizeof(last_header), "%s", header);
    if (lock_owner) {
        locked_during_post = locked_for_other_threads(lock_owner);
    }

    memset(response, 0, sizeof(*response));
    if (next_error == LV3_SUCCESS) {
        response->status_code = next_status;
        response->body = calloc(1, 1);
        live_bodies++;
    }
    return next_error;
}

void http_response_free(http_response_t *response) {
    if (response && response->body) {
        live_bodies--;
        free(response->body);
        memset(response, 0, sizeof(*response));
    }
}

/* Fake market functions */

static hl_error_t next_markets_error;
static const char *next_market;
static int live_markets;

hl_error_t hl_fetch_markets(hl_client_t *client, hl_markets_t *markets) {
    (void)client;
    if (next_markets_error != HL_SUCCESS) {
        return next_markets_error;
    }
    markets->markets = calloc(1, sizeof(hl_market_t));
    markets->count = 1;
    snprintf(markets->markets[0].symbol, sizeof(markets->markets[0].symbol), "%s", next_market);
    live_markets++;
    return HL_SUCCESS;
}

void hl_markets_free(hl_markets_t *markets) {
    if (markets->markets) {
        live_markets--;
    }
    free(markets->markets);
    markets->markets = NULL;
    markets->count = 0;
}

/* Tests */

static bool refused(const char *wallet, const char *key) {
    hl_client_t *client = hl_client_create(wallet, key, true);
    hl_client_destroy(client);
    return client == NULL;
}

static void test_create(void) {
    check(refused(NULL, KEY), "no wallet is refused");
    check(refused(WALLET, NULL), "no key is refused");
    check(refused("0x123", KEY), "a short wallet is refused");
    check(refused(WALLET "1", KEY), "a long wallet is refused");
    check(refused("1111111111111111111111111111111111111111", KEY), "a wallet without 0x is refused");
    check(refused("0xg111111111111111111111111111111111111111", KEY), "a wallet that is not hex is refused");
    check(refused(WALLET, "123"), "a short key is refused");
    check(refused(WALLET, KEY "2"), "a long key is refused");
    check(refused(WALLET, "g222222222222222222222222222222222222222222222222222222222222222"),
          "a key that is not hex is refused");

    create_fails = true;
    check(refused(WALLET, KEY), "no client without an HTTP client");
    create_fails = false;

    hl_client_t *client = hl_client_create(WALLET, "0x" KEY, true);
    check(client != NULL, "client is created");
    check(live_http_clients == 1, "client owns one HTTP client");
    check(hl_client_get_http_client(client) != NULL, "HTTP client is readable");
    check(strcmp(hl_client_get_wallet_address(client), WALLET) == 0, "wallet keeps its 0x");
    check(strcmp(hl_client_get_private_key(client), KEY) == 0, "key has no 0x");
    check(hl_client_is_testnet(client), "testnet flag is kept");
    hl_client_destroy(client);
    check(live_http_clients == 0, "destroy frees the HTTP client");

    client = hl_client_create(WALLET, KEY, false);
    check(client && !hl_client_is_testnet(client), "mainnet flag is kept");
    hl_client_destroy(client);
}

static void test_null_client(void) {
    http_response_t response = {0};

    posts = 0;
    hl_client_destroy(NULL);
    hl_set_timeout(NULL, 1000);
    hl_client_set_ws_extension(NULL, &response);
    check(!hl_client_get_wallet_address(NULL) && !hl_client_get_private_key(NULL) &&
              !hl_client_get_http_client(NULL) && !hl_client_get_mutex(NULL) &&
              !hl_client_get_ws_extension(NULL) && !hl_client_is_testnet(NULL),
          "getters accept a NULL client");
    check(!hl_client_get_markets(NULL) && !hl_client_get_market(NULL, "BTC"),
          "market getters accept a NULL client");
    check(hl_client_load_markets(NULL) == HL_ERROR_INVALID_PARAMS, "NULL client loads no markets");
    check(!hl_test_connection(NULL), "NULL client is not connected");
    check(hl_client_post(NULL, "/info", "{}", &response) == LV3_ERROR_INVALID_PARAMS && posts == 0,
          "NULL client sends nothing");
}

static void test_post(void) {
    http_response_t response = {0};
    hl_client_t *client = hl_client_create(WALLET, KEY, true);

    next_error = LV3_SUCCESS;
    next_status = 500;
    lock_owner = client;
    check(hl_client_post(client, "/info", "{\"a\":1}", &response) == LV3_SUCCESS &&
              response.status_code == 500,
          "answer comes back with its status");
    http_response_free(&response);
    check(strcmp(last_url, "https://api.hyperliquid-testnet.xyz/info") == 0, "testnet address");
    check(strcmp(last_body, "{\"a\":1}") == 0, "body is sent unchanged");
    check(strcmp(last_header, "Content-Type: application/json") == 0, "content type is JSON");
    check(locked_during_post, "lock is held during the request");
    check(!locked_for_other_threads(client), "lock is released after the request");

    // Order functions hold the lock while they post
    alarm(10);
    pthread_mutex_lock(hl_client_get_mutex(client));
    check(hl_client_post(client, "/exchange", "{}", &response) == LV3_SUCCESS,
          "post works while the caller holds the lock");
    check(locked_for_other_threads(client), "the caller still holds the lock after it");
    pthread_mutex_unlock(hl_client_get_mutex(client));
    alarm(0);
    http_response_free(&response);

    next_error = LV3_ERROR_TIMEOUT;
    check(hl_client_post(client, "/info", "{}", &response) == LV3_ERROR_TIMEOUT, "HTTP error comes back");
    check(!locked_for_other_threads(client), "lock is released after an error");
    lock_owner = NULL;

    posts = 0;
    check(hl_client_post(client, NULL, "{}", &response) == LV3_ERROR_INVALID_PARAMS &&
              hl_client_post(client, "/info", NULL, &response) == LV3_ERROR_INVALID_PARAMS &&
              hl_client_post(client, "/info", "{}", NULL) == LV3_ERROR_INVALID_PARAMS && posts == 0,
          "missing arguments send nothing");
    hl_client_destroy(client);

    next_error = LV3_SUCCESS;
    client = hl_client_create(WALLET, KEY, false);
    hl_client_post(client, "/exchange", "{}", &response);
    http_response_free(&response);
    check(strcmp(last_url, "https://api.hyperliquid.xyz/exchange") == 0, "mainnet address");
    hl_client_destroy(client);
}

static void test_connection(void) {
    hl_client_t *client = hl_client_create(WALLET, KEY, true);

    posts = 0;
    next_error = LV3_SUCCESS;
    next_status = 200;
    check(hl_test_connection(client), "connected after status 200");
    check(posts == 1 && strcmp(last_body, "{\"type\":\"meta\"}") == 0 &&
              strcmp(last_url, "https://api.hyperliquid-testnet.xyz/info") == 0,
          "connection test is one public info request");
    next_status = 500;
    check(!hl_test_connection(client), "not connected after status 500");
    next_error = LV3_ERROR_NETWORK;
    check(!hl_test_connection(client), "not connected after a network error");
    check(live_bodies == 0, "no answer is leaked");
    hl_client_destroy(client);
}

static void test_settings(void) {
    hl_client_t *client = hl_client_create(WALLET, KEY, true);
    http_client_t *http = hl_client_get_http_client(client);
    int extension = 0;

    hl_set_timeout(client, 1500);
    check(http->timeout_ms == 1500, "timeout reaches the HTTP client");
    hl_set_timeout(client, (uint32_t)INT_MAX + 1);
    check(http->timeout_ms == 1500, "timeout above INT_MAX is ignored");

    hl_client_set_ws_extension(client, &extension);
    check(hl_client_get_ws_extension(client) == &extension, "WebSocket state is kept");
    hl_client_destroy(client);

    bool named = true;
    for (int error = HL_ERROR_PARSE; error <= HL_SUCCESS; error++) {
        named = named && strcmp(hl_error_string((hl_error_t)error), "Unknown error") != 0;
    }
    check(named, "every error code has a text");
    check(strcmp(hl_version(), HL_VERSION_STRING) == 0, "version is the one of the header");
}

static void test_markets(void) {
    hl_client_t *client = hl_client_create(WALLET, KEY, true);

    check(!hl_client_get_markets(client) && !hl_client_get_market(client, "A"), "no markets before loading");
    next_markets_error = HL_ERROR_NETWORK;
    check(hl_client_load_markets(client) == HL_ERROR_NETWORK && !hl_client_get_markets(client),
          "failed loading is an error");

    next_markets_error = HL_SUCCESS;
    next_market = "A";
    check(hl_client_load_markets(client) == HL_SUCCESS && hl_client_get_market(client, "A"),
          "loaded market is found");
    check(!hl_client_get_market(client, "B") && !hl_client_get_market(client, NULL),
          "unknown market is not found");

    next_market = "B";
    check(hl_client_load_markets(client) == HL_SUCCESS && hl_client_get_market(client, "B") &&
              !hl_client_get_market(client, "A") && live_markets == 1,
          "second loading replaces the markets");
    next_markets_error = HL_ERROR_JSON;
    check(hl_client_load_markets(client) == HL_ERROR_JSON && hl_client_get_market(client, "B"),
          "failed loading keeps the markets");
    check(!locked_for_other_threads(client), "loading releases the lock");

    hl_client_destroy(client);
    check(live_markets == 0, "destroy frees the markets");
}

int main(void) {
    test_create();
    test_null_client();
    test_post();
    test_connection();
    test_settings();
    test_markets();

    if (failures) {
        printf("%d of %d checks failed\n", failures, checks);
        return 1;
    }
    printf("All tests passed\n");
    return 0;
}
