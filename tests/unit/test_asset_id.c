/**
 * @file test_asset_id.c
 * @brief Offline test: orders and cancels use the asset id of the right network
 *
 * Runs src/trading_api.c and src/client.c with a fake HTTP client that answers
 * the `meta` request and records everything else, so no order leaves the
 * machine. The wallet and the key are artificial.
 */

#include "hyperliquid.h"
#include "hl_internal.h"
#include "hl_http.h"
#include "hl_crypto_internal.h"
#include "hl_msgpack.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WALLET "0x1111111111111111111111111111111111111111"
#define KEY "2222222222222222222222222222222222222222222222222222222222222222"

// The ids differ per network, like on the real exchange
#define MAINNET_META "{\"universe\":[{\"name\":\"BTC\",\"szDecimals\":5},{\"name\":\"ETH\"},{\"name\":\"kPEPE\"}]}"
#define TESTNET_META "{\"universe\":[{\"name\":\"SOL\",\"szDecimals\":2},{\"name\":\"APT\"},{\"name\":\"ETH\"},{\"name\":\"BTC\"}]}"
#define ORDER_OK "{\"status\":\"ok\",\"response\":{\"type\":\"order\",\"data\":{\"statuses\":[{\"resting\":{\"oid\":77}}]}}}"
#define CANCEL_OK "{\"status\":\"ok\",\"response\":{\"type\":\"cancel\",\"data\":{\"statuses\":[\"success\"]}}}"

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
    int unused;
};

static int meta_requests;
static int exchange_requests;
static int other_requests;
static char exchange_url[256];
static char exchange_body[4096];

static lv3_error_t meta_error;
static int meta_status;
static const char *meta_body; // NULL: the list of the network in the address
static lv3_error_t exchange_error;
static int exchange_status;

static void reset(void) {
    meta_requests = exchange_requests = other_requests = 0;
    exchange_url[0] = exchange_body[0] = '\0';
    meta_error = exchange_error = LV3_SUCCESS;
    meta_status = exchange_status = 200;
    meta_body = NULL;
}

http_client_t *http_client_create(void) {
    return calloc(1, sizeof(http_client_t));
}

void http_client_destroy(http_client_t *client) {
    free(client);
}

lv3_error_t http_client_set_timeout(http_client_t *client, int timeout_ms) {
    (void)client;
    (void)timeout_ms;
    return LV3_SUCCESS;
}

static lv3_error_t answer(http_response_t *response, lv3_error_t err, int status, const char *body) {
    memset(response, 0, sizeof(*response));
    if (err == LV3_SUCCESS) {
        response->status_code = status;
        response->body_size = strlen(body);
        response->body = malloc(response->body_size + 1);
        memcpy(response->body, body, response->body_size + 1);
    }
    return err;
}

lv3_error_t http_client_post(http_client_t *client, const char *url, const char *body,
                             const char *header, http_response_t *response) {
    (void)client;
    (void)header;

    if (strstr(url, "/info") && strcmp(body, "{\"type\":\"meta\"}") == 0) {
        meta_requests++;
        const char *list = strstr(url, "testnet") ? TESTNET_META : MAINNET_META;
        return answer(response, meta_error, meta_status, meta_body ? meta_body : list);
    }
    if (strstr(url, "/exchange")) {
        exchange_requests++;
        snprintf(exchange_url, sizeof(exchange_url), "%s", url);
        snprintf(exchange_body, sizeof(exchange_body), "%s", body);
        return answer(response, exchange_error, exchange_status,
                      strstr(body, "\"cancels\"") ? CANCEL_OK : ORDER_OK);
    }
    other_requests++;
    return answer(response, LV3_SUCCESS, 404, "");
}

void http_response_free(http_response_t *response) {
    free(response->body);
    memset(response, 0, sizeof(*response));
}

/* src/client.c needs these two for its market cache, which is not used here */

hl_error_t hl_fetch_markets(hl_client_t *client, hl_markets_t *markets) {
    (void)client;
    (void)markets;
    return HL_ERROR_NOT_IMPLEMENTED;
}

void hl_markets_free(hl_markets_t *markets) {
    (void)markets;
}

/* Helpers */

static hl_error_t place(hl_client_t *client, const char *symbol, hl_order_result_t *result) {
    hl_order_request_t request = {
        .symbol = symbol,
        .side = HL_SIDE_BUY,
        .price = 100.5,
        .quantity = 2
    };
    hl_error_t err = hl_place_order(client, &request, result);
    free(result->order_id);
    result->order_id = NULL;
    return err;
}

static hl_error_t cancel(hl_client_t *client, const char *symbol, hl_cancel_result_t *result) {
    return hl_cancel_order(client, symbol, "77", result);
}

static bool sent_asset(uint32_t asset_id) {
    char expected[32];
    snprintf(expected, sizeof(expected), "[{\"a\":%u,", asset_id);
    return exchange_requests == 1 && strstr(exchange_body, expected) != NULL;
}

// The id inside the signature must be the id in the JSON text
static bool signed_asset(uint32_t asset_id, bool testnet) {
    const char *nonce_text = strstr(exchange_body, "\"nonce\":");
    if (!nonce_text) {
        return false;
    }
    uint64_t nonce = strtoull(nonce_text + 8, NULL, 10);

    hl_wire_order_t order = {
        .a = asset_id, .b = true, .p = "100.5", .s = "2", .limit = {.tif = "Gtc"}
    };
    uint8_t hash[32], signature[65];
    char r[67], expected[80];
    if (hl_build_order_hash(&order, 1, "na", nonce, NULL, hash) != 0 ||
        hl_sign_l1_action(hash, testnet, KEY, signature) != 0) {
        return false;
    }
    bytes_to_hex(signature, 32, r, true);
    snprintf(expected, sizeof(expected), "\"r\":\"%s\"", r);
    return strstr(exchange_body, expected) != NULL;
}

/* Tests */

static void test_id_of_network(void) {
    hl_client_t *mainnet = hl_client_create(WALLET, KEY, false);
    hl_client_t *testnet = hl_client_create(WALLET, KEY, true);
    hl_order_result_t order;
    hl_cancel_result_t cancelled;

    reset();
    check(place(mainnet, "ETH", &order) == HL_SUCCESS && sent_asset(1), "mainnet order: ETH is 1");
    check(signed_asset(1, false), "mainnet order: the same id is signed");
    reset();
    check(place(mainnet, "BTC", &order) == HL_SUCCESS && sent_asset(0), "mainnet order: BTC is 0, a valid id");
    reset();
    check(place(testnet, "BTC", &order) == HL_SUCCESS && sent_asset(3), "testnet order: BTC is 3");
    check(signed_asset(3, true), "testnet order: the same id is signed");
    check(strstr(exchange_url, "testnet") != NULL, "testnet order goes to testnet");
    reset();
    check(place(testnet, "BTC/USDC:USDC", &order) == HL_SUCCESS && sent_asset(3), "full symbol works");
    reset();
    check(cancel(mainnet, "kPEPE", &cancelled) == HL_SUCCESS && sent_asset(2), "mainnet cancel: kPEPE is 2");
    reset();
    check(cancel(testnet, "SOL", &cancelled) == HL_SUCCESS && sent_asset(0), "testnet cancel: SOL is 0");
    check(meta_requests == 0, "the list is requested once per client");

    hl_client_destroy(mainnet);
    hl_client_destroy(testnet);
}

static void test_unknown_symbol(void) {
    static const char *const unknown[] = {
        "NOPE", "", "btc", "BT", "BTCUSDT", "BTC/USDC", "BTC/", "/USDC:USDC", " BTC"
    };
    hl_client_t *client = hl_client_create(WALLET, KEY, false);
    hl_order_result_t order;
    hl_cancel_result_t cancelled;
    char text[96];

    reset();
    for (size_t i = 0; i < sizeof(unknown) / sizeof(unknown[0]); i++) {
        snprintf(text, sizeof(text), "order for \"%s\" is an error", unknown[i]);
        check(place(client, unknown[i], &order) == HL_ERROR_INVALID_SYMBOL && order.error[0], text);
        snprintf(text, sizeof(text), "cancel for \"%s\" is an error", unknown[i]);
        check(cancel(client, unknown[i], &cancelled) == HL_ERROR_INVALID_SYMBOL &&
              !cancelled.cancelled && cancelled.error[0], text);
    }
    check(place(client, NULL, &order) == HL_ERROR_INVALID_PARAMS, "order without a symbol is an error");
    check(exchange_requests == 0, "no order or cancel request is sent");
    check(meta_requests == 1 && other_requests == 0, "only the list was requested, once");

    uint32_t id = 12345;
    check(hl_client_get_asset_id(client, "NOPE", &id) == HL_ERROR_INVALID_SYMBOL && id == 12345,
          "the output is unchanged for an unknown symbol");

    hl_client_destroy(client);
}

static void test_failed_lookup(void) {
    static const struct {
        const char *what;
        lv3_error_t error;
        int status;
        const char *body;
        hl_error_t expected;
    } cases[] = {
        {"network error", LV3_ERROR_NETWORK, 0, NULL, HL_ERROR_NETWORK},
        {"timeout", LV3_ERROR_TIMEOUT, 0, NULL, HL_ERROR_TIMEOUT},
        {"status 500 with a list", LV3_SUCCESS, 500, NULL, HL_ERROR_API},
        {"status 429", LV3_SUCCESS, 429, "null", HL_ERROR_API},
        {"empty answer", LV3_SUCCESS, 200, "", HL_ERROR_PARSE},
        {"not JSON", LV3_SUCCESS, 200, "<html>", HL_ERROR_PARSE},
        {"no list", LV3_SUCCESS, 200, "{\"universe\":1}", HL_ERROR_PARSE},
        {"empty list", LV3_SUCCESS, 200, "{\"universe\":[]}", HL_ERROR_PARSE},
        {"list without names", LV3_SUCCESS, 200, "{\"universe\":[{\"name\":1},null]}", HL_ERROR_INVALID_SYMBOL},
    };
    hl_order_result_t order;
    hl_cancel_result_t cancelled;
    char text[96];

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        hl_client_t *client = hl_client_create(WALLET, KEY, false);
        reset();
        meta_error = cases[i].error;
        meta_status = cases[i].status;
        meta_body = cases[i].body;
        bool failed = place(client, "BTC", &order) == cases[i].expected && order.error[0] &&
                      cancel(client, "BTC", &cancelled) == cases[i].expected && cancelled.error[0];
        snprintf(text, sizeof(text), "%s: error, nothing sent", cases[i].what);
        check(failed && exchange_requests == 0, text);
        hl_client_destroy(client);
    }

    hl_client_t *client = hl_client_create(WALLET, KEY, false);
    reset();
    meta_error = LV3_ERROR_NETWORK;
    place(client, "ETH", &order);
    reset();
    check(place(client, "ETH", &order) == HL_SUCCESS && sent_asset(1) && meta_requests == 1,
          "a failed lookup is repeated by the next order");
    hl_client_destroy(client);
}

static void test_refused_request(void) {
    hl_client_t *client = hl_client_create(WALLET, KEY, false);
    hl_order_result_t order;
    hl_cancel_result_t cancelled;

    reset();
    exchange_status = 500;
    check(place(client, "BTC", &order) == HL_ERROR_API && order.error[0], "order with status 500 is an error");
    check(cancel(client, "BTC", &cancelled) == HL_ERROR_API && !cancelled.cancelled && cancelled.error[0],
          "cancel with status 500 is an error");
    exchange_error = LV3_ERROR_TIMEOUT;
    check(place(client, "BTC", &order) == HL_ERROR_TIMEOUT, "order timeout stays a timeout");
    check(cancel(client, "BTC", &cancelled) == HL_ERROR_TIMEOUT, "cancel timeout stays a timeout");

    hl_client_destroy(client);
}

int main(void) {
    test_id_of_network();
    test_unknown_symbol();
    test_failed_lookup();
    test_refused_request();

    printf("\n%d checks, %d failed\n", checks, failures);
    if (failures) {
        return 1;
    }
    printf("All tests passed\n");
    return 0;
}
