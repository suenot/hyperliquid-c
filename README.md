# Hyperliquid C SDK

A C SDK for the [Hyperliquid](https://hyperliquid.xyz) exchange: EIP-712 signing, market data, account data, orders and WebSocket.

> **Status: unfinished draft.** The library does not build and it is not tested. Do not use it with real money.

## Where it stands

Checked on 2027-01-01:

| Part | State |
| --- | --- |
| Signing of order and cancel actions (Keccak, msgpack, EIP-712) | compiles; hash and signature match the official Python SDK 0.24.1 byte by byte, mainnet and testnet |
| Types | compile |
| HTTP client | one implementation, tested offline: TLS check, timeouts, no redirects |
| Client handle (`hl_client_create`, settings, connection test) | one implementation, tested offline; the connection test works on mainnet and testnet |
| Place and cancel a limit order (`hl_place_order`, `hl_cancel_order`) | compiles; the asset id comes from the API, an unknown symbol is an error, tested offline; never tried on the exchange |
| Market data, account data, other order functions | code exists, does not compile |
| WebSocket | placeholder, no connection is opened |
| Tests | `make -f Makefile.test test_minimal test_signing test_http test_client test_asset_id` passes; no other test target builds |
| CI | red: the Linux jobs stop at the first file that does not compile, the Windows job fails in its setup |

## Contribute

Help is welcome, also with your own AI agent.

1. Read the [roadmap](https://github.com/suenot/hyperliquid-c/issues/23): all the work, in order, with dependencies.
2. Take an issue. Good places to start: [#18](https://github.com/suenot/hyperliquid-c/issues/18), [#22](https://github.com/suenot/hyperliquid-c/issues/22).
3. Follow [CONTRIBUTING.md](CONTRIBUTING.md).

## Set up

Dependencies: libcurl, OpenSSL, cJSON, msgpack-c, libsecp256k1 and a C11 compiler.

```sh
# macOS
brew install curl openssl cjson msgpack secp256k1

# Debian, Ubuntu
sudo apt-get install build-essential libcurl4-openssl-dev libssl-dev libcjson-dev libmsgpack-dev libsecp256k1-dev
```

`make` fails today (see [#7](https://github.com/suenot/hyperliquid-c/issues/7)). To check one file:

```sh
# macOS; on Linux drop the two Homebrew include paths
cc -std=c11 -fsyntax-only -Iinclude -I/opt/homebrew/include -I/opt/homebrew/opt/openssl/include src/types.c
```

## Layout

- `include/`: public headers, the intended API
- `src/`: library code
- `tests/`: unit and integration tests
- `examples/`: usage examples (most do not compile yet)

Other documents in the repository are old work reports. Their claims are not reliable; [#22](https://github.com/suenot/hyperliquid-c/issues/22) removes them.

## License

[MIT](LICENSE)
