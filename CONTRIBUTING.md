# Contributing

Thank you for helping. The library does not build yet, so almost any fix from the roadmap is useful.

## Take a task

1. Open the [roadmap](https://github.com/suenot/hyperliquid-c/issues/23) and pick an issue whose dependencies are done.
2. Check that nobody has it: open pull requests, assignees, comments.
3. Claim it: comment on the issue, or open a draft pull request right away.

## Make the change

- One issue per pull request. Write `Closes #N` in the description.
- C11, follow the style of the file you edit.
- Public declarations live in `include/`. Do not declare the same function twice.
- AI agents are welcome. Read and check what they write before you open the pull request.

## Check it

Quick start: install the dependencies from the [README](README.md#set-up), then build and run the offline tests of hashing, signing, HTTP, the client and orders:

```sh
make -f Makefile.test test_minimal test_signing test_http test_client test_asset_id
```

Each must end with `All tests passed`. The other targets do not build yet.

`test_signing` compares with vectors from the official Python SDK. When it fails, fix the C code, never the vector. To add a vector, edit `tests/unit/generate_signing_vectors.py` and follow its header.

Every file you touch must compile:

```sh
# macOS; on Linux drop the two Homebrew include paths
cc -std=c11 -fsyntax-only -Iinclude -I/opt/homebrew/include -I/opt/homebrew/opt/openssl/include src/<file>.c
```

There is no working CI yet, so put the commands you ran and their output in the pull request.

## Safety

- Never commit keys, `.env` files or account data.
- Tests must run without real keys and must not send real orders.
- Report a security problem privately, not in a public issue.
