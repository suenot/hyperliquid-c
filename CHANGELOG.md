# Changelog

The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/). No version is released yet: the library does not build (see the [roadmap](https://github.com/suenot/hyperliquid-c/issues/23)).

## [Unreleased]

### Changed
- The msgpack wire types have their own names, `hl_wire_order_t`, `hl_wire_cancel_t`, `hl_wire_limit_t`, `hl_wire_order_action_t` and `hl_wire_cancel_action_t`, so they no longer collide with the public order types (#8).
- `hl_order_request_api_t` is now `hl_order_request_t`, the name that the docs, the examples and the code already used (#8).
- README and CONTRIBUTING state the real state of the SDK and point to the roadmap (2026-12-29).

### Fixed
- `src/msgpack/serialize.c` and `src/trading_api.c` compile (#8).
- Order prices and sizes keep all their digits. They go out with up to 8 decimals and without an exponent, like in the official Python SDK; a value that needs more decimals is an error (#29).

### Added
- Signing tests: 12 vectors from the official Python SDK 0.24.1, order and cancel actions on mainnet and testnet, hash and signature compared byte by byte (#15).
- `tests/test_minimal.c`, an offline smoke test of Keccak-256 and of the action hash, checked against the official Python SDK (#8).
- Draft code, built from the git history (2025-10-06 and 2025-10-07):
  - EIP-712 signing, Keccak and msgpack serialization.
  - Functions for market data, account data, orders, leverage, margin and transfers. Most of them do not compile yet.
  - A WebSocket placeholder.
  - Unit and integration tests, examples and CI workflows. None of them work yet.
