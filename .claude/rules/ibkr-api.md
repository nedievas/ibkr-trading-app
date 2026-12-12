# IB API Rules

## TWS API Location
- Sources: `vendor/twsapi/IBJts/source/cppclient/client/`
- Version: 10.53.01 (see `vendor/TWSAPI_VERSION`; upgrade steps there - IB ships an install4j installer now, no zip)

## Known API Quirks — Never Get These Wrong

- Contract field is `primaryExchange` — NOT `primaryExch`
- `EWrapper::historicalData` Bar override must use `::Bar&` (global namespace) — NOT `core::Bar`
- `IBKRClient.h` includes the IB API headers, so `::Bar` is visible inside the `core::services` namespace
- Connection readiness is signaled by `nextValidId()` — NOT `connectAck()`
- `EReader` registers itself with the socket, and both `eDisconnect()` and `~EReader` join its thread. Before destroying the reader call `registerEReader(nullptr)` so the thread is joined once (`IBKRClient::Disconnect`); `eConnect()` leaves a dangling registration that `Connect` clears

- IB's EARLY session (US stocks, 20:00-21:00 ET) is the order flag `includeEarly`, not a TIF. The API refuses an order carrying it when the Gateway reports server version < 228 (`UNIFIED_VERSION_EARLY_SESSION`), so `PlaceOrder` sends it only when `SupportsIncludeEarly()`; the server version is logged at connect (`[ib] server version N`)
- `EClientSocket::serverVersion(int, const char*)` hides the base getter: call `m_client->EClient::serverVersion()`

## Connection Ports

| Mode | Gateway | TWS |
|---|---|---|
| Live | 4001 | 7496 |
| Paper | 4002 | 7497 |

IB Gateway or TWS must be running with API enabled before connecting.

## IBKRClient Bridge Pattern
- `IBKRClient.{h,cpp}` implements `EWrapper` and bridges callbacks → UI thread via `std::variant` message queue
- UI thread polls the queue each frame — never call ImGui from EWrapper callbacks directly

## Protobuf
- System protobuf: 3.21.12
- `protobufUnix/*.pb.{h,cc}` are git-ignored and must match the local `libprotobuf`. CI regenerates them with `protoc` before each build (`.github/workflows/build.yml`); CMake has no protoc step, so a fresh local checkout needs the same `protoc --proto_path=... --cpp_out=...` command run by hand once
- Proto sources: `vendor/twsapi/IBJts/source/proto/`

## bid_stubs
- `src/bid_stubs/bid_stubs.c` provides Intel BID64 double bit-cast stubs required by ibapi-lib
- Must be compiled as C (not C++) — requires `C` in CMake project languages
