# tdlib-cat

A patched build of [TDLib](https://github.com/tdlib/td) that talks to **Cat
Messenger (CatGram)** instead of Telegram's data centres.

This repository is not a vendored fork. It pins one upstream commit and carries
the whole difference as a patch, so moving to a newer TDLib is a commit bump and
a re-run of CI, not a merge of two diverging trees.

| | |
|---|---|
| Upstream | [`tdlib/td`](https://github.com/tdlib/td) at `105481a3da3668e68ee12973dc60541ec013036a` |
| TDLib version | 1.8.67 |
| `MTPROTO_LAYER` | 230 |
| Difference | [`patch/tdlib-selfhosted.patch`](patch/tdlib-selfhosted.patch) — 6 files, ~120 lines |
| License | Boost Software License 1.0 — see [LICENSE](LICENSE) and [NOTICE](NOTICE) |

## Why a patch instead of a fork

The official TDLib hardcodes Telegram's data centres, their ports, and their
four RSA public keys, and it asks `help.getConfig` which DCs exist. A
self-hosted MTProto server needs none of that: it advertises exactly one DC, uses
its own RSA key, and validates its own `api_id`.

Keeping that as a patch means the upstream project stays a single pinned commit.
A full fork would need a conflict-resolution pass on every upstream release for
six files that change almost never.

## What the patch changes

| File | Change |
|---|---|
| `CMakeLists.txt` | Five cache variables (`SELF_HOSTED_DC_HOST/PORT/ID`, `SELF_HOSTED_API_ID/API_HASH`) and a `configure_file` that writes the header below |
| `td/telegram/net/SelfHostedServer.h.in` | Template for the compiled-in server address |
| `td/telegram/net/ConnectionCreator.cpp` | `get_default_dc_options` returns only the self-hosted DC and skips Telegram's `help.getConfig` DC list |
| `td/telegram/net/PublicRsaKeySharedMain.cpp` | Hands TDLib our server's public RSA key instead of Telegram's four production keys |
| `td/telegram/Td.cpp` | Falls back to the compiled-in `api_id`/`api_hash` when the client passes none |
| `td/telegram/net/NetQueryDispatcher.h` | `main_dc_id_` starts at `SELF_HOSTED_DC_ID` — stock is `1`, ours is DC `2` |

That last one is the one that bites. Without it every query goes to DC 1, the
session never reaches the server, and the client just spins with no error.

## Baked configuration

The defaults are compiled in when the library is configured:

| Variable | Default |
|---|---|
| `SELF_HOSTED_DC_HOST` | `62.220.127.238` |
| `SELF_HOSTED_DC_PORT` | `30001` |
| `SELF_HOSTED_DC_ID` | `2` |
| `SELF_HOSTED_API_ID` | `2040` |
| `SELF_HOSTED_API_HASH` | `b18441a1ff607e10a989891a5462e627` |

The RSA public key in the patch mirrors `server_rsa.pem` on that host.

There is no runtime way to point a built library somewhere else — the address is
compiled in on purpose, so a shipped client cannot be redirected at a different
server. To target another deployment, rebuild with `-D` flags (the build script
also reads them from the environment):

```bash
SELF_HOSTED_DC_HOST=127.0.0.1 SELF_HOSTED_DC_PORT=2399 \
  ./scripts/build-tdlib.sh
```

## Prebuilt releases

Each release carries `libtdjson` per platform plus `SHA256SUMS`:

```
libtdjson-1.8.67-layer230-macos-arm64.dylib
libtdjson-1.8.67-layer230-macos-x86_64.dylib
libtdjson-1.8.67-layer230-linux-x86_64.so
libtdjson-1.8.67-layer230-linux-aarch64.so
```

They are built by [`.github/workflows/build.yml`](.github/workflows/build.yml)
on every tag matching `v*`. The name records the TDLib version, protocol layer
and platform so a downloaded binary can always be traced back to the patch that
produced it.

## Build from source

Requirements:

- CMake 3.10+, a C++17 compiler, `git`, `php`, OpenSSL, zlib, `gperf`
- Ubuntu: `sudo apt-get install cmake g++ gperf libssl-dev zlib1g-dev php-cli`
- macOS: `brew install cmake gperf openssl php`

```bash
./scripts/build-tdlib.sh            # libtdjson only
./scripts/build-tdlib.sh --static   # plus the static archives
```

The first build compiles the full tree; later runs reuse the source in
`build/td` and the CMake cache in `build/td-build`.

On macOS, point CMake at Homebrew's OpenSSL:

```bash
CMAKE_ARGS="-DOPENSSL_ROOT_DIR=$(brew --prefix openssl)" ./scripts/build-tdlib.sh
```

To collect a library into `artifacts/` with versioned names and checksums:

```bash
./scripts/pack-artifacts.sh --tag linux-x86_64
```

## Using the library

`libtdjson` speaks TDLib's [JSON interface](https://core.telegram.org/tdlib/docs/td__json__client_8h.html).
Pass an empty `api_id` and `api_hash` — or omit them — and the compiled-in
values are used. If you pass values of your own, the server has to know them;
Cat Messenger currently accepts `2040`.

```json
{"@type":"setTdlibParameters",
 "database_directory":"/tmp/tdlib-cat",
 "files_directory":"/tmp/tdlib-cat/files",
 "api_id":0,
 "api_hash":"",
 "system_language_code":"en",
 "device_model":"tdlib-cat",
 "use_message_database":true,
 "use_secret_chats":true}
```

Then drive the ordinary login flow. See
[`examples/tdjson-probe.c`](examples/tdjson-probe.c) for a dependency-free C
client that loads the library, logs in, and prints each authorisation step —
compile it with `cc -O2 -o probe examples/tdjson-probe.c -ldl` and run
`./probe ./libtdjson.so +989...`.

A successful smoke test stops at `authorizationStateWaitCode`. That proves the
DC, port, RSA key and `api_id` are all correct. To go further, use a real
account — the login code is bound to the `phone_code_hash` of the running
process, so it must be typed into that process.

## Updating TDLib

1. Pick a new upstream commit and change `TD_COMMIT` (and `TD_LAYER`, if it
   changed) in `scripts/build-tdlib.sh`.
2. Re-apply the patch. If upstream touched one of the six files, the patch
   needs a rebase; the build script refuses a tree whose `MTPROTO_LAYER` does
   not match.
3. Build and run the smoke test above.
4. Tag the release; CI rebuilds every platform.

## License and trademarks

TDLib is distributed under the Boost Software License 1.0. This repository
distributes a patch and build scripts under the same license; upstream source is
not vendored. See [NOTICE](NOTICE) for the modification statement.

This build connects only to Cat Messenger. It is not affiliated with, endorsed
by, or connected to Telegram Messenger LLP.
