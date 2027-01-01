/**
 * @file test_signing_vectors.c
 * @brief Action hashes and signatures against the official Python SDK
 *
 * Offline. The vectors are in signing_vectors.h, made by
 * generate_signing_vectors.py. The key in them is artificial.
 *
 * Run: make -f Makefile.test test_signing
 */

#include <math.h>
#include <stdio.h>
#include <string.h>
#include "hl_crypto_internal.h"
#include "hl_msgpack.h"

#define MAX_ORDERS 4
#define COUNT(array) (sizeof(array) / sizeof((array)[0]))

typedef struct {
    uint32_t asset;
    bool is_buy;
    double price;
    double size;
    const char *wire_price;
    const char *wire_size;
    bool reduce_only;
    const char *tif;
} order_input_t;

typedef struct {
    const char *name;
    const order_input_t *orders;
    size_t orders_count;
    const hl_wire_cancel_t *cancels;
    size_t cancels_count;
    uint64_t nonce;
    const char *vault;
    const char *hash;
    const char *mainnet;  /* r, s, v */
    const char *testnet;
} signing_vector_t;

typedef struct {
    double value;
    const char *wire;  /* NULL: must be rejected */
} number_vector_t;

#include "signing_vectors.h"

static int failures = 0;

static void check(const char *name, const char *what, const char *actual, const char *expected) {
    if (strcmp(actual, expected) != 0) {
        printf("FAIL  %s: %s\n      got      %s\n      expected %s\n", name, what, actual, expected);
        failures++;
    }
}

static int build_hash(const signing_vector_t *vector, uint8_t hash[32]) {
    if (vector->cancels) {
        return hl_build_cancel_hash(vector->cancels, vector->cancels_count,
                                    vector->nonce, vector->vault, hash);
    }

    hl_wire_order_t orders[MAX_ORDERS];
    char prices[MAX_ORDERS][32], sizes[MAX_ORDERS][32];
    if (vector->orders_count > MAX_ORDERS) {
        return -1;
    }
    for (size_t i = 0; i < vector->orders_count; i++) {
        const order_input_t *input = &vector->orders[i];
        if (hl_format_wire_number(input->price, prices[i], sizeof(prices[i])) != 0 ||
            hl_format_wire_number(input->size, sizes[i], sizeof(sizes[i])) != 0) {
            return -1;
        }
        check(vector->name, "price", prices[i], input->wire_price);
        check(vector->name, "size", sizes[i], input->wire_size);
        orders[i] = (hl_wire_order_t){
            .a = input->asset,
            .b = input->is_buy,
            .p = prices[i],
            .s = sizes[i],
            .r = input->reduce_only,
            .limit = {.tif = input->tif}
        };
    }
    return hl_build_order_hash(orders, vector->orders_count, "na",
                               vector->nonce, vector->vault, hash);
}

static void test_vector(const signing_vector_t *vector) {
    uint8_t hash[32], signature[65];
    char hex[131];
    int failures_before = failures;

    if (build_hash(vector, hash) != 0) {
        printf("FAIL  %s: no hash\n", vector->name);
        failures++;
        return;
    }
    bytes_to_hex(hash, sizeof(hash), hex, false);
    check(vector->name, "hash", hex, vector->hash);

    for (int testnet = 0; testnet <= 1; testnet++) {
        const char *network = testnet ? "testnet signature" : "mainnet signature";
        if (hl_sign_l1_action(hash, testnet, TEST_KEY, signature) != 0) {
            printf("FAIL  %s: no %s\n", vector->name, network);
            failures++;
            continue;
        }
        bytes_to_hex(signature, sizeof(signature), hex, false);
        check(vector->name, network, hex, testnet ? vector->testnet : vector->mainnet);
    }

    if (failures == failures_before) {
        printf("ok    %s\n", vector->name);
    }
}

static void test_numbers(void) {
    char out[32], name[32];
    int failures_before = failures;

    for (size_t i = 0; i < COUNT(NUMBERS); i++) {
        int result = hl_format_wire_number(NUMBERS[i].value, out, sizeof(out));
        snprintf(name, sizeof(name), "%.17g", NUMBERS[i].value);
        check(name, "wire number", result == 0 ? out : "rejected",
              NUMBERS[i].wire ? NUMBERS[i].wire : "rejected");
    }
    if (hl_format_wire_number(NAN, out, sizeof(out)) == 0 ||
        hl_format_wire_number(INFINITY, out, sizeof(out)) == 0 ||
        hl_format_wire_number(1e300, out, sizeof(out)) == 0) {
        printf("FAIL  nan, infinity or a number longer than the buffer is accepted\n");
        failures++;
    }

    if (failures == failures_before) {
        printf("ok    wire numbers\n");
    }
}

int main(void) {
    for (size_t i = 0; i < COUNT(VECTORS); i++) {
        test_vector(&VECTORS[i]);
    }
    test_numbers();

    if (failures > 0) {
        printf("%d check(s) failed\n", failures);
        return 1;
    }
    printf("All tests passed\n");
    return 0;
}
