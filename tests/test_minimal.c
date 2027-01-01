/**
 * @file test_minimal.c
 * @brief Smoke test of the hashing core: Keccak-256 and the action hash
 *
 * Build and run: make -f Makefile.test test_minimal
 *
 * Runs offline. The order hash is the one from the signing tests of the
 * official hyperliquid-python-sdk, the cancel hashes come from its
 * action_hash() (version 0.24.1).
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* Both headers in one file on purpose: the public order types and the wire
 * types must be usable side by side. */
#include "hyperliquid.h"
#include "hl_msgpack.h"
#include "hl_crypto_internal.h"

static int failures = 0;

static void check_hash(const char *name, int rc, const uint8_t hash[32], const char *expected) {
    char hex[65];
    bytes_to_hex(hash, 32, hex, false);

    if (rc == 0 && strcmp(hex, expected) == 0) {
        printf("ok    %s\n", name);
        return;
    }
    printf("FAIL  %s: rc %d\n      got      %s\n      expected %s\n", name, rc, hex, expected);
    failures++;
}

static void test_keccak256(void) {
    uint8_t hash[32] = {0};
    int rc = keccak256((const uint8_t *)"abc", 3, hash);
    check_hash("keccak256(\"abc\")", rc, hash,
               "4e03657aea45a94fc7d47ba826c8d667c0d1e6e33a64a036ec44f58fa12d6c45");
}

static void test_order_hash(void) {
    const hl_wire_order_t order = {
        .a = 4, .b = true, .p = "1670.1", .s = "0.0147", .r = false,
        .limit = { .tif = "Ioc" }
    };
    uint8_t hash[32] = {0};
    int rc = hl_build_order_hash(&order, 1, "na", 1677777606040ULL, NULL, hash);
    check_hash("order action hash", rc, hash,
               "0fcbeda5ae3c4950a548021552a4fea2226858c4453571bf3f24ba017eac2908");
}

static void test_cancel_hash(void) {
    const hl_wire_cancel_t cancel = { .a = 4, .o = 82382 };
    uint8_t hash[32] = {0};
    int rc = hl_build_cancel_hash(&cancel, 1, 1677777606040ULL, NULL, hash);
    check_hash("cancel action hash", rc, hash,
               "d2c10ef707a2773cc9ee2e6227e68ba48de6149d74ddc58559c766146a133916");
}

static void test_cancel_hash_vault(void) {
    /* An order id above 32 bits and a vault address */
    const hl_wire_cancel_t cancel = { .a = 10107, .o = 5000000000ULL };
    uint8_t hash[32] = {0};
    int rc = hl_build_cancel_hash(&cancel, 1, 1700000000123ULL,
                                  "0x1719884eb866cb12b2287399b15f7db5e7d775ea", hash);
    check_hash("cancel action hash with a vault", rc, hash,
               "6d0c6eec3494bd3e30e7222a705669120132d7a2b07d7768b354e8203866ce40");
}

static void test_public_types(void) {
    const hl_order_request_t request = {
        .symbol = "ETH", .side = HL_SIDE_BUY, .price = 1670.1, .quantity = 0.0147,
        .order_type = HL_ORDER_TYPE_LIMIT, .time_in_force = HL_TIF_IOC
    };
    hl_order_t returned = { .symbol = "ETH", .side = "buy" };

    if (strcmp(request.symbol, returned.symbol) != 0 || request.side != HL_SIDE_BUY) {
        printf("FAIL  public order types\n");
        failures++;
        return;
    }
    printf("ok    public order types next to the wire types\n");
}

int main(void) {
    test_keccak256();
    test_order_hash();
    test_cancel_hash();
    test_cancel_hash_vault();
    test_public_types();

    printf("%s\n", failures == 0 ? "All tests passed" : "Some tests failed");
    return failures == 0 ? 0 : 1;
}
