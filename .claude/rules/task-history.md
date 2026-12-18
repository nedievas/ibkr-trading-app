# Task History

All planned tasks are complete through Phase 14. Phase 11 (Auto Technical Analysis) is fully landed — Tasks #52–#55 done; plan at `.claude/plans/auto-analysis.md`. Phase 12 (Setup Suggestions + Position Safety) Tasks A/B/C of the plan landed as Tasks #56–#58; plan at `.claude/plans/setup-suggestions.md`. Phase 13 (Trading-Style Modes + VWAP companion) plans at `.claude/plans/trading-styles.md` and `.claude/plans/vwap.md`; VWAP Tasks A/B landed as Tasks #59–#60, Trading-Styles Tasks A/B/C/D landed as Tasks #61–#64 (Task E = docs, this file). Phase 15 (Order Flow Insights — ChartWindow only) plan at `.claude/plans/order-flow-insights.md`; Task A (Volume Profile / CW-1) landed as Task #74. Tasks B/C (CVD sub-pane, divergence detector) landed in 1.6.39. Phase 16 (Notifications — per-event tones + voice + in-app toasts) plan at `.claude/plans/notifications.md`; all five tasks A–E landed as Tasks #75–#77 (with Tasks A/B already shipped, C/D/E shipped together). Phase 17 (Comprehensive State Persistence) plan at `.claude/plans/state-persistence.md`; all 9 tasks landed as Tasks #78–#85. Task 7 confirmed a no-op (ImGui TabItem).

## Phase 1: Infrastructure
- [x] **Task #1** — CMake configuration with dependency validation
- [x] **Task #2** — ImGui base with dockable window system

## Phase 2: Core Features
- [x] **Task #3** — Login window (paper and live accounts) → `RenderLoginWindow()` in `main.cpp`
- [x] **Task #4** — Candlestick chart window with indicators → `src/ui/windows/ChartWindow.{h,cpp}`

## Phase 3: Data Feeds
- [x] **Task #5** — News window (Market / Portfolio / Stock tabs) → `src/ui/windows/NewsWindow.{h,cpp}`
- [x] **Task #6** — Trading window (order book + execution) → `src/ui/windows/TradingWindow.{h,cpp}`

## Phase 4: Advanced Features
- [x] **Task #7** — Market scanner → `src/ui/windows/ScannerWindow.{h,cpp}` + `src/core/models/ScannerData.h`
- [x] **Task #8** — Portfolio dashboard → `src/ui/windows/PortfolioWindow.{h,cpp}` + `src/core/models/PortfolioData.h`

## Phase 5: Multi-Instance & Group Sync
- [x] **Task #9** — Window reopen from menu — all 6 windows togglable via Windows menu (`bool& open()` on every window)
- [x] **Task #10** — Window groups (`src/core/models/WindowGroup.h`) — `GroupState`, `WindowPreset`, `DrawGroupPicker`; `BroadcastGroupSymbol` + `g_groupSyncInProgress` guard in `main.cpp`; presets menu (Trading Focus, Research, Full Desk)
- [x] **Task #11** — Multi-instance windows — up to 4 simultaneous Chart, Order Book, and Scanner windows; `ChartEntry`/`TradingEntry`/`ScannerEntry` structs with per-entry reqId allocation; `SpawnChartWindow`/`SpawnTradingWindow`/`SpawnScannerWindow`; "+ New" buttons in Windows menu
- [x] **Task #12** — Group sync fix — `ApplyTradingSymbol` helper so group broadcast re-subscribes IB market data + depth (not just display); reqId collision audit (TradingDepth moved to 120+, ScannerBase moved to 1000+)
- [x] **Task #13** — Group picker visibility fix — replaced Unicode glyphs with ASCII `G1`/`G-` labels, moved picker to leftmost toolbar position in all windows, raised button alpha
- [x] **Task #14** — Default group assignment — instance N auto-assigned to group N on spawn; NewsWindow defaults to group 1

## Phase 6: UX Polish & Resilience
- [x] **Task #15** — Current price line — dashed grey horizontal line at last close price; right-aligned price tag inside the chart clip rect (`DrawOverlays()` in `ChartWindow.cpp`); uses `pMax.x` (actual pixel boundary) for correct placement
- [x] **Task #16** — Disconnection badge — `LostConnection` added to `ConnectionState` enum; on unexpected disconnect keeps trading UI alive (nulls client, doesn't destroy windows); orange `DISCONNECTED` badge with background rect rendered left of `[LIVE]`/`[PAPER]` in menu bar
- [x] **Task #17** — Auto-reconnect — `StartSilentReconnect()` in `main.cpp`; `g_reconnectNextAttempt` timer (5s interval) polled each frame when `LostConnection && !g_IBClient`; on reconnect success re-subscribes each chart/trading window with its current symbol+timeframe instead of recreating windows; `getTimeframe()` added to `ChartWindow`, `getSymbol()` added to `TradingWindow`

## Phase 7: Testing Infrastructure
- [x] **Task #18** — Extract `ParseStatus` / `ParseIBTime` to `src/core/services/IBKRUtils.h` as inline free functions; move `IBKRClient::Push()` from `private` to `protected`; remove private static declarations from `IBKRClient.h`
- [x] **Task #19** — `tests/CMakeLists.txt` — Catch2 v3.7.1 via FetchContent; `tests-core` (no IB API dep) and `tests-ibkr` (links ibapi-lib) targets; `IBKR_SANITIZE` option applies ASan+UBSan to `tests-core`
- [x] **Task #20** — `tests/test_market_data.cpp` — 20+ cases: all Timeframe label/seconds/barsize/duration helpers; `IsUSDST` DST boundary cases (March/November 2024); `BarSession` session classification at all transition boundaries (EDT and EST)
- [x] **Task #21** — `tests/test_models.cpp` — enum string helpers (`OrderSideStr`, `OrderTypeStr`, `TIFStr`, `OrderStatusStr`, `ScanPresetLabel`, `AssetClassLabel`); struct default-value assertions for `Order`, `Fill`, `DepthLevel`, `ScanResult`, `ScanFilter`, `Position`, `AccountValues`, `Bar`
- [x] **Task #22** — `tests/test_ibkr_utils.cpp` — `ParseStatus` all IB string variants including case-sensitivity; `ParseIBTime` for 8-digit date (noon UTC mapping), Unix timestamp round-trips, calendar correctness across multiple dates
- [x] **Task #23** — `tests/test_ibkr_queue.cpp` — `TestableIBKRClient` subclass; dispatch tests for all major `IBMessage` variants; null-callback safety; ordering; queue-drain idempotency
- [x] **Task #24** — CI: all three platform jobs (`build-linux`, `build-macos`, `build-windows`) now configure with `-DIBKR_BUILD_TESTS=ON` and run `ctest`; FetchContent dep cache added; new `sanitize-linux` job runs `tests-core` under ASan + UBSan

## Phase 8: UX Redesign & Responsiveness
- [x] **Task #25** — MSVC NOMINMAX fix — `$<$<CXX_COMPILER_ID:MSVC>:NOMINMAX>` added to `target_compile_definitions` in `CMakeLists.txt`; resolves C2589 `min`/`max` macro conflict on Windows CI
- [x] **Task #26** — Windows menu restructure — `Windows → IBKR → ...` submenu hierarchy; `ImGuiItemFlags_AutoClosePopups = false` keeps submenu open while toggling windows; `kMaxMultiWin` raised from 4 to 10 for Chart, Order Book, Scanner, and News
- [x] **Task #27** — Dynamic window title labels — all windows display `"<Type> <Symbol> <Group>###stable_id"` (e.g. "Chart AAPL G1") in both the IBKR submenu and the window title bar; uses `###id` triple-hash for stable ImGui window identity; `ImGuiWindowFlags_NoFocusOnAppearing` prevents newly opened windows from stealing focus and closing the menu
- [x] **Task #28** — News feed multi-instance — `NewsEntry` struct with per-instance reqId ranges (2000–3699); `SpawnNewsWindow(idx)` wires per-instance callbacks; market news broadcasts to all instances; per-instance stock/portfolio/article routing by reqId range; default group = instance index
- [x] **Task #29** — Settings panel — floating `RenderSettingsWindow()` with Small / Medium / Large font size radio buttons; `io.FontGlobalScale` (0.85 / 1.0 / 1.5) drives scaling; `g_baseStyle` saved once after style setup and restored before each `ScaleAllSizes()` call to prevent compounding
- [x] **Task #30** — `src/ui/UiScale.h` — `em(px)` converts design-time pixel values (authored at 13 px base) to font-scale-aware sizes; `FlexRow` struct implements CSS `flex-wrap: wrap` for ImGui toolbars — calls `SameLine()` only when the next item fits on the current line; static helpers `buttonW`, `checkboxW`, `textW` estimate item widths
- [x] **Task #31** — FlexRow applied to all toolbars — `ChartWindow::DrawToolbar()` (group picker, symbol input, quick symbols, timeframe, zoom, intraday toggles, 7 indicator checkboxes), `DrawAnalysisToolbar()`, `TradingWindow` order-book header, `NewsWindow::DrawToolbar()`, `ScannerWindow::DrawToolbar()`; all `SetNextItemWidth(N)` calls converted to `SetNextItemWidth(em(N))`
- [x] **Task #32** — Chart window inner rows responsive — `DrawTradePanel()` (Trade label, Qty, order type, trail, session, TIF, BUY/SELL, armed hint), `DrawInfoBar()` (symbol/date, O/H/L/C, change, VWAP, PnL), `DrawPositionStrip()` (Position, Entry, Last, Unreal P&L, Comm, Net) all use `FlexRow`; `DrawPositionStrip` child window height is now dynamic (2 × lineHeight) to accommodate wrapped content
- [x] **Task #33** — TradingWindow resizable panels — `m_topHeightRatio` (default 0.65) and `m_bookWidthRatio` (default 0.54) stored as member variables; draggable 4px splitter bars between left/right top panels (`ImGuiMouseCursor_ResizeEW`) and top/bottom panels (`ImGuiMouseCursor_ResizeNS`); splitters highlight on hover/drag; NBBO bar uses `FlexRow`; Order Entry symbol row uses `FlexRow`; form label column uses `SameLine(em(75))` to scale with font; BUY/SELL and submit buttons scale with `em()`

## Phase 9: Order Type Expansion
- [x] **Task #34** — `src/core/models/OrderData.h` — `OrderType` enum expanded to 13 values (Market, Limit, Stop, StopLimit, Trail, TrailLimit, MOC, LOC, MTL, MIT, LIT, Midprice, Relative); `Order` struct gains 5 fields (`auxPrice`, `trailingPercent`, `trailStopPrice`, `lmtPriceOffset`, `outsideRth`); `OrderTypeStr()` extended to cover all 13 types; `tests/test_models.cpp` updated with new enum string assertions and struct default checks
- [x] **Task #35** — `IBKRClient::PlaceOrder` redesigned to accept `const core::Order&` (replaces 9-param string API); `TradingWindow::OnOrderSubmit` callback simplified to `std::function<void(const core::Order&)>`; `main.cpp` `SpawnTradingWindow` lambda and both `SpawnChartWindow` lambdas (`OnOrderSubmit`, `OnModifyOrder`) updated to use struct-based API; all 13 order types mapped to correct IB `::Order` fields in `PlaceOrder` switch
- [x] **Task #36** — `TradingWindow` order entry expanded to 13 types; per-type conditional field rendering (trail $/% toggle + stop cap, trigger price, lmt offset, peg offset, price cap); `ValidateOrder()` per-type switch; `SubmitOrder()` populates full `core::Order` via explicit `kTypeMap[]`; `DrawConfirmationPopup()` shows correct price fields per type; `PlaceDomOrder` updated to new callback signature; TIF combo locked to DAY for MOC/LOC; Outside RTH disabled for close orders; submit button label and Open Orders price column show correct values for all 13 types via `priceSummary` helper and per-type switch
- [x] **Task #37** — `ChartWindow` order type expansion — `OnOrderSubmit` callback changed to `std::function<void(const core::Order&)>`; `OrderTypeDef` struct extended with `coreType`, `firstIsAux`, `tifLocked`, `noRth` flags; `kOrderTypes[]` replaced with 13-entry table matching TradingWindow types (removed "Adjustable Stop" duplicate, fixed LIT to dual-price with `firstIsAux=true` trigger→limit two-click, fixed MIT to single trigger-price click); `DrawTradePanel()` gains $/% toggle for Trail, lmt offset input for Trail Limit, peg offset for Relative, TIF lock + session disable for MOC/LOC; `fireOrder` lambda and all three `OnOrderSubmit` call sites (ctrl+click popup, single-price phase 1, dual-price phase 2) rewritten to build `core::Order` directly; LIT pending order overlay draws two legs (TRIG + LMT); `main.cpp` `SpawnChartWindow` `OnOrderSubmit` lambda simplified to copy-and-stamp; `UpdateChartPendingOrders` extended for LIT, LOC, MIT order types
- [x] **Task #38** — Expanded order blotter columns — `TradingWindow::DrawOpenOrders()` expanded from 9 to 14 columns (added Aux price, TIF, separate Filled/Avg$ columns, Comm, Time); `OrdersWindow` Open and History tabs expanded from 10 to 15 columns (added Aux price, TIF, Ext RTH, Comm in open tab, Time, Reject reason column in history); per-type Price/Aux rendering covers all 13 order types; horizontal scroll (`ImGuiTableFlags_ScrollX`) on all three tables; row tint added to `DrawOrderRow`
- [x] **Task #39** — Chart window order confirmation popup — `DrawConfirmPopup()` modal in `ChartWindow.cpp`; "Transmit Instantly" checkbox (default ON) in `DrawTradePanel()`; when OFF every order path (BUY/SELL buttons, single chart click, dual-price second click) stages the order in `m_pendingConfirmOrder` and opens the modal instead of firing; Ctrl+click always forces the modal regardless of the toggle; popup shows all fields editable per type (Limit, Stop, StopLimit, Trail $/%, TrailLimit with lmt-offset + stop-cap, MIT trigger, LIT trigger+limit, Midprice cap, Relative offset+cap, Market/MOC/MTL display-only); TIF, Outside RTH, and estimated value shown; Confirm fires `OnOrderSubmit`, Cancel/Escape disarms the chart-click state; hint text updates to reflect current mode

## Phase 10: API Depth & Cross-App Integration

**ReqId allocations for Phase 10 (no overlaps with existing layout):**
- Watchlist contract details (transient, one per instance in-flight): 6900–6909
- Watchlist market data: 7000–7999 (watchlistIdx × 100 + symbolSlot; 10 instances × 100 symbols)
- Tick-by-tick: 130–139 (one per TradingWindow instance, extends 110–129 mkt/depth block)
- Symbol search: 8000 (single in-flight; cancel-before-reissue pattern)
- Execution history filter: 8001
- WSH meta: 8010; WSH events per chart instance: 8020–8029
- Multi-position reqId: 8030; Multi-account-update reqIds: 8031–8040
- Smart components per TradingWindow instance: 8050–8059
- Display group query: 8060; Display group subscriptions G1–G4: 8061–8064
- P&L account-wide: 9000; P&L single per-position: 9001–9999

- [x] **Task #40** — Real-time P&L — `MsgPnL { double daily, unrealized, realized }` and `MsgPnLSingle { int reqId, long pos, double daily, unrealized, realized, value }` variants added to `IBMessage`; `IBKRClient` wires `pnl()` / `pnlSingle()` EWrapper callbacks and exposes `reqPnL(reqId, account, modelCode)` / `cancelPnL` / `reqPnLSingle(reqId, account, modelCode, conId)` / `cancelPnLSingle`; `PortfolioData.h` gains `PnLData` struct; `PortfolioWindow` subscribes on open and shows account-level daily/unrealized/realized P&L in a header bar + per-position daily P&L column in the positions table; reqId 9000 for account-wide, 9001–9999 per position

- [x] **Task #41** — Symbol search / autocomplete — `MsgSymbolSamples { int reqId; std::vector<ContractDesc> results }` (`ContractDesc`: symbol, secType, primaryExch, currency); `IBKRClient` wires `symbolSamples()` and exposes `reqMatchingSymbols(reqId, pattern)`; `src/ui/SymbolSearch.h` provides reusable `DrawSymbolInput(label, buf, bufSize, reqMatchFn)` — debounces 300 ms, opens a tooltip-style popup with up to 10 results, arrow-key + Enter to select; applied to ChartWindow toolbar, TradingWindow order entry symbol field, ScannerWindow symbol filter, NewsWindow toolbar; reqId 8000 (cancel-before-reissue). **Validation added:** `SymbolSearchState` tracks `lastConfirmed` and `searchedQuery`; on empty IB results buf reverts to `lastConfirmed`; on focus-lost without confirm reverts to `lastConfirmed` — prevents non-existent symbols from loading data or reaching order submission.

- [x] **Task #42** — Execution history filter — `IBKRClient` exposes `reqExecutions(reqId, ExecutionFilter)` (EWrapper callbacks `execDetails` / `commissionAndFeesReport` already wired; only the call-side is missing); `OrdersWindow` History tab gains a filter toolbar (date-from input, symbol input, side combo, "Load" button) that triggers `reqExecutions`; results append to history list without replacing live-session fills; queried fills shown with a subtle tint to distinguish from live captures; reqId 8001

- [x] **Task #43** — Tick-by-tick data / real Time & Sales — `MsgTickByTick { int reqId; std::string type; double price; long size; std::time_t time; std::string exchange, specialConds }`; `IBKRClient` wires `tickByTickAllLast()`, `tickByTickBidAsk()`, `tickByTickMidPoint()` and exposes `reqTickByTickData` / `cancelTickByTickData`; `TradingWindow` Time & Sales tab replaced with a real tape: ring-buffer (2000 ticks), scrollable table with Time / Price / Size / Exchange / Conditions columns, green/red/grey row tint for uptick/downtick/neutral, size histogram bar column scaled to the max size visible in the current view; reqId range 130–139 (one per TradingWindow instance)

- [x] **Task #44** — WSH Economic Calendar — `MsgWshEvent { int reqId; std::string data }` (IB returns a JSON blob per event); `IBKRClient` wires `wshMetaData()` / `wshEventData()` callbacks and exposes `reqWshMetaData(reqId)` / `cancelWshMetaData` / `reqWshEventData(reqId, filter)` / `cancelWshEventData`; `WshData.h` defines `WshEvent { int conId; std::string date, type, description, importance }` with lightweight hand-rolled JSON field extraction (no external dep); `ChartWindow` populates `m_wshEvents` once conId is known (from existing `contractDetails` flow) and draws vertical dashed markers on the price chart at each event date, colour-coded by type (earnings = yellow, dividend = cyan, split = purple), with a hover tooltip showing type + description; reqId: WSH meta 8010, WSH events per chart instance 8020–8029

- [x] **Task #45** — Multi-account support — `MsgManagedAccts { std::vector<std::string> accounts }`, `MsgPositionMulti { std::string account, modelCode; core::Position pos }`, `MsgAccountUpdateMulti { std::string account, key, val, currency }` added to `IBMessage`; `IBKRClient` wires `managedAccounts()`, `positionMulti()` / `positionMultiEnd()`, `accountUpdateMulti()` / `accountUpdateMultiEnd()` and exposes `reqManagedAccts()`, `reqPositionsMulti` / `cancelPositionsMulti`, `reqAccountUpdatesMulti` / `cancelAccountUpdatesMulti`; `main.cpp` stores `g_managedAccounts`/`g_selectedAccount`; new `ConnectionState::SelectingAccount` defers `FinishConnect()` until account chosen; `RenderAccountSelectorUI()` modal shown during initial connect on multi-account live sessions; single-account sessions auto-select; account shown in menu bar right of DISCONNECTED badge (label for single, clickable dropdown for multi); all placed orders stamped with `order.account = g_selectedAccount` in `PlaceOrder`; `ACCT_SUMMARY_TAGS` expanded to include all financial tags (NetLiquidation, TotalCashValue, BuyingPower, UnrealizedPnL, RealizedPnL) routed to `PortfolioWindow::OnAccountValue`

- [x] **Task #46** — Smart components / exchange routing — `MsgSmartComponents { std::string bboExchange; std::map<int, std::pair<std::string,char>> components }` (bitNumber → exchange + exchange-letter code); `IBKRClient` wires `smartComponents()` and exposes `reqSmartComponents(reqId, bboExchange)`; `SmartRouting.h` defines `SmartRoute { int bit; std::string exchange; char letter; }` and a `g_smartComponents` cache map (bboExchange → vector of SmartRoute) stored in `main.cpp` and refreshed per symbol; `TradingWindow` order entry gains an "Exchange" combo populated from smart components for the current symbol's bboExchange (derived from `tickString` data already flowing in), defaulting to "SMART" then listing IB's actual smart-routing destinations; selected exchange stamped onto `core::Order.exchange`; reqId range 8050–8059

- [x] **Task #47** — IB Display Group sync — `MsgDisplayGroupList { int reqId; std::string groups }` and `MsgDisplayGroupUpdated { int reqId; std::string contractInfo }` (format `"symbol:secType:exchange:conId"`) added to `IBMessage`; `IBKRClient` wires `displayGroupList()` / `displayGroupUpdated()` and exposes `queryDisplayGroups(reqId)`, `subscribeToGroupEvents(reqId, groupId)`, `updateDisplayGroup(reqId, contractInfo)`, `unsubscribeFromGroupEvents(reqId)`; Settings panel gains a "Sync with TWS Display Groups" toggle — when ON, issues `subscribeToGroupEvents` for IB groups 1–4 mapping to our G1–G4; on `displayGroupUpdated`: parse the contractInfo string to extract symbol → call `BroadcastGroupSymbol(groupId, symbol)` (protected by the existing `g_groupSyncInProgress` guard to prevent echo loops); when our own `BroadcastGroupSymbol` fires and sync is ON: call `updateDisplayGroup` on the matching IB group to push the new symbol into linked TWS windows; reqId: query 8060, group subscriptions 8061–8064

- [x] **Task #48b** (unplanned) — Watchlist defaults + saved presets — `WatchlistWindow` opens with Mag 7 (AAPL, MSFT, NVDA, AMZN, GOOGL, META, TSLA) pre-loaded from a built-in "Mag 7" `SavedPreset`; `SpawnWatchlistWindow` calls `AddDefaultsIfEmpty()` after wiring callbacks so subscriptions fire immediately on connect; description enrichment queue (`m_cdQueue` + `m_cdEnrichPending`) requests `reqContractDetails` one per frame to fill in Company column without blocking; static `WatchlistWindow::s_presets` shared across all instances persisted to `~/.config/ibkr-trading-app/watchlist-presets.cfg` (atomic write via `.tmp` + `rename`); preset toolbar row: combo showing active preset name / "Custom", "Save As" button opens modal with name input (updates existing on name match, appends new), "Delete" button removes active preset; `SwitchToPreset(idx)` cancels current subscriptions, loads preset watchlists, re-subscribes, queues enrichment; file format extends existing CSV with `<description>` as col 5 (backward-compatible with zero-col files)

- [x] **Task #48** — Watchlist window — `WatchlistData.h` defines `WatchlistItem { std::string symbol, description, secType, primaryExch, currency; int conId, reqId; double last, bid, ask, change, changePct, volume, bidSize, askSize, lastSize, prevClose, avgVolume, high52w, low52w, high, low, open; bool subscribed; }` and `Watchlist { std::string name; std::vector<WatchlistItem> items; }`; `src/ui/windows/WatchlistWindow.{h,cpp}` multi-instance (up to 10); each instance holds multiple named watchlists accessed via tabs; up to 100 symbols per watchlist; toolbar has group picker (leftmost), named watchlist tabs with + / × buttons to add/rename/remove tabs, "Add Symbol" button, "Columns" button; "Columns" button opens a popup with checkboxes for all 22 columns — Symbol (locked), Company, Last, Chg, %Chg, Bid, Ask, Bid Sz, Ask Sz, Last Sz, Spread, Volume, Avg Vol, High, Low, Open, Prev Cls, 52W Hi, 52W Lo, Type, Exchange, Currency — defaults: first 11 on; `kColDefs[]` table drives column names, widths, defaults; `m_colEnabled[22]` per-instance state; table rebuilds dynamically with only enabled columns; sort maps table column index → kColDefs index so sort works across any visible subset; tick handlers: `OnTickPrice` fields 1,2,4,6,7,9,14,72,73; `OnTickSize` fields 0,3,5,8,21; search popup: `InputText` triggers `reqMatchingSymbols` (debounced 300 ms); on symbol add: `reqContractDetails` then `reqMktData` with genericTicks `"165,233"`; green/red row tint; right-click context menu (Open Chart, Open Order Book, Remove); double-click → `SpawnChartWindow`; reqId layout: contract details 6900–6909; market data 7000–7999 (watchlistIdx × 100 + symbolSlot)

- [x] **Task #49a** (unplanned) — Order status & history improvements — `OrderStatus::PendingCancel` added to enum with `"CANCELLING"` string; `IBKRUtils.h` `ParseStatus` maps IB `"PendingCancel"` to the new value; `onError` handler guards against marking `PendingCancel` orders as Rejected (IB error 10148/10149); `FinishConnect()` now calls `ReqAllOpenOrders()` (fetches orders from all client IDs including previous sessions) and `ReqExecutions(8001)` (fetches today's full fill history) on both initial-connect and reconnect paths; `tests/test_models.cpp` updated with `PendingCancel` → `"CANCELLING"` assertion

- [x] **Task #49** — Watchlist persistence — `main.cpp` gains `WatchlistsFilePath()`, `SaveWatchlistsFile()`, `LoadWatchlistsFromFile()`, `WatchlistSaveBlock` struct; file: `~/.config/ibkr-trading-app/watchlists.cfg` (hand-rolled, no external dep); format per instance block: `INSTANCE:<id>` / `GROUP:<groupId>` / `WATCH:<tabName>` / `<symbol>,<secType>,<primaryExch>,<currency>,<conId>,<description>` CSV rows; `SaveWatchlistsFile()` called at the top of `DestroyTradingWindows()` — guards with `g_watchlistEntries.empty()` so first-connect destroy (before `CreateTradingWindows`) is a no-op; covers disconnect path and app-exit path; `FinishConnect(false)` loads saved blocks after `CreateTradingWindows()`, calls `LoadWatchlists()` on existing window 0 (overriding Mag 7 defaults), spawns additional instances up to `kMaxMultiWin`, restores group assignment via `setGroupId()`; `WatchlistWindow::serialize()` / `LoadWatchlists()` / `CancelAll()` already existed — only `main.cpp` wiring was added

- [x] **Task #50** — TIF expansion

- [x] (unplanned) — `doc-reminder.sh` hook expanded — `PostToolUse` hook now reminds to update root `README.md` for changes to `src/core/services/`, `src/core/models/`, `src/ui/UiScale.h`, `src/ui/windows/`, `src/main.cpp`, and `CMakeLists.txt`; `.claude/rules/task-history.md` added to reminders for `src/core/services/`, `src/core/models/`, `src/ui/windows/`, and `src/main.cpp` (was already on `tests/`)

- [x] **Task #51** — WSH Calendar window — `src/ui/windows/WshCalendarWindow.{h,cpp}` singleton (`g_WshCalendarWindow` in `main.cpp`); `WshCalendarEntry { int conId; std::string symbol, date, type, description, importance; }`; `m_subs` map (conId → `{reqId, symbol}`) with 130-slot bool array for reqId 8070–8199; `SubscribeConId(conId, symbol)` idempotent — called from `onPortfolioUpdate` and `onPositionData` for each position and from chart `contractDetails` handler; `OnWshEvent(reqId, json)` parses with `WshData::ParseWshEvent`, deduplicates by `{conId, type, date}`, appends to `m_events`; `CancelAll()` called by destructor; filter toolbar: symbol `InputText`, From/To popup calendar date pickers (`DrawDatePicker` — button showing "From: YYYY-MM-DD" / "From: Any", popup with prev/next month arrows, 7-col day grid, Clear button; nav state `m_calNavYear[2]`/`m_calNavMonth[2]`), Type combo (All/Earnings/Dividend/Split/Other), Importance combo (All/High/Medium/Low); table: Date | Symbol | Type | Importance | Description — `ImGuiTableFlags_Sortable`, sorted ascending by Date by default; `TypeColor()`: yellow=Earnings, cyan=Dividend, purple=Split, grey=Other; row click → `BroadcastGroupSymbol(1, symbol)`; `onWshEvent` in `main.cpp` routes reqIds 8070–8199 to calendar window alongside existing chart routing (8020–8029); created/destroyed in `CreateTradingWindows`/`DestroyTradingWindows`; added to Windows → IBKR menu and `RenderMainUI`; `WshData.h` is at `src/ui/WshData.h` (not `src/core/services/`)

## Phase 11: Auto Technical Analysis on ChartWindow

Plan lives at `.claude/plans/auto-analysis.md`.

- [x] **Task #52** — Auto S/R detection (Task A of the plan) — `src/core/services/ChartAnalysis.h` introduces pure free functions `FindSwings(highs, lows, k, scanCap=0) -> SwingResult`, `ATR(highs, lows, closes, period) -> vector<double>`, `ClusterLevels(swings, tol) -> vector<Level>`, `KeepTopN(clusters, currentPrice, side, minTouches, maxLevels) -> vector<Level>` with `Swing`, `Level{price,touches,firstIdx,lastIdx}`, `LevelSide{Above,Below}`. `ChartWindow.h` adds `AutoAnalysisSettings` struct (toggles for supports/resistances/trend/donchian/keltner/autoFib/pivotPoints/breakouts plus params swingK=3, trendLookback=50, donchianLen=20, maxLevels=3, minTouches=2, scanCap=1000, trendChannel=false), `using AutoLevel = core::services::Level`, member fields `m_auto`, `m_atr14`, `m_autoSupports`, `m_autoResistances`, and method decls `DetectStructure`, `DrawAutoSupportResistance`, `DrawAutoSettingsPopup`. `ChartWindow.cpp`: `DetectStructure()` runs at the tail of `ComputeIndicators()` so every existing recompute trigger refreshes auto-analysis (early-out if `m_closes.size() < 30`); `tol = max(0.3% * lastClose, 0.5 * ATR14)`; `DrawAnalysisToolbar()` gains an "Auto:" sub-section after the drawing-tool buttons with `Sup`/`Res`/`AutoTrend` checkboxes (toggling Sup/Res calls `DetectStructure()` directly) and an `Auto...` small-button that opens `DrawAutoSettingsPopup()` (`InputInt` for swingK 1–20, minTouches 1–10, maxLevels 1–10, scanCap ≥ 0; any change re-runs detection); `DrawAutoSupportResistance()` is invoked from `DrawOverlays()` between the current-price line and the user drawings — red dashed h-lines (alpha = `min(255, 140 + touches*25)`) for resistance, green for support, **left-edge** price tag formatted ` R 187.42 (3×) ` (UTF-8 multiplication sign) so it doesn't collide with the right-edge current-price tag. `tests/test_chart_analysis.cpp` (16 cases / 58 assertions) covers `FindSwings` (V/W/flat-top/scanCap), `ATR` (constant TR, too-small input), `ClusterLevels` (empty, within/outside tol, ascending order), `KeepTopN` (side+touches filter, recency tie-break, no-cap mode), and an end-to-end V-shape pipeline assertion. Added to `tests-core` source list. AutoTrend toggle is wired but rendering is deferred to Task #53 (Task B in the plan).

- [x] **Task #53** — Auto trend line (Task B of the plan) — `core::services::LinearRegression(closes, lookback) → TrendFit{valid, slope, intercept, sigma, firstIdx, lastIdx}` added as inline free function (closed-form OLS using bar idx as x; sigma is population residual stdev). `ChartWindow.h` aliases `using AutoTrend = core::services::TrendFit;` and gains `m_autoTrend` plus the `DrawAutoTrend()` decl. `DetectStructure()` populates `m_autoTrend` whenever `m_auto.trend` is on (using `min(trendLookback, n)` so short series still fit). `DrawAutoTrend()` is invoked from `DrawOverlays()` after S/R rendering: solid segment from `(firstIdx, y(firstIdx))` to `(lastIdx, y(lastIdx))` plus a faded (60% alpha) `L/4`-bar forward projection; colour reflects slope direction (green if `slope > +ε`, red if `< −ε`, grey otherwise) with `ε = 0.05·sigma/L`; when `m_auto.trendChannel` is on, ±2σ parallel lines render on both segments at 50% alpha (and fainter on the projection); a right-edge ` trend +0.123/bar ` label tags the projection endpoint. `DrawAnalysisToolbar()` `AutoTrend` checkbox now triggers `DetectStructure()`; `DrawAutoSettingsPopup()` gains `Trend lookback` (5–500) and `Show ±2σ channel` controls. `tests/test_chart_analysis.cpp` adds 5 cases / 22 assertions covering exact recovery on `y = 2x + 5`, flat line slope=0, lookback < n trailing-window selection, period-4 unbiased noise (slope=1, sigma=1), and too-small/empty input → `valid=false` (now 22 cases / 98 assertions in `[analysis]`).

- [x] **Task #54** — Supply/demand zones + imminent-breakout signal (Task D of the plan) — `core::services::Level` extended with `minPrice`/`maxPrice` (lowest/highest constituent swing price). `ClusterLevels` now populates them as it sweeps the sorted swings. `ChartWindow::AutoAnalysisSettings` gains `bool zones = false`; `enum class BreakoutDirection { None, LongSetup, ShortSetup }` plus members `m_breakoutSignal`/`m_breakoutZoneTop`/`m_breakoutZoneBot`/`m_breakoutFromSupply` track the active signal. `ComputeBreakoutSignal()` runs at the tail of `DetectStructure()` when `zones` is on (after S/R detection): walks supply zones first then demand zones, finds the one whose `[minPrice − 0.5·ATR, maxPrice + 0.5·ATR]` interval contains `closes[n−1]`, then requires Bollinger-Band compression (`bbWidth[n-1] < 0.7 × avg(bbWidth[n-50..n-1])` with ≥20 valid samples) AND directional momentum (`closes[n-1] - mean(closes[n-6..n-2])` exceeds ±0.1·ATR). `LongSetup` when `last > midZone` and bullish; `ShortSetup` when `last < midZone` and bearish. `DetectStructure()` updated to populate the S/R clusters whenever `zones` is on, even if the individual `supports`/`resistances` toggles are off. `DrawAutoZones()` invoked from `DrawOverlays()` between the current-price line and `DrawAutoSupportResistance()` so dashed S/R lines render on top of the rectangles: translucent red rectangle + thin red border for supply zones, translucent green for demand. When a signal is active, draws a coloured triangle on the right edge inside the plot rect at `midZone` y-coordinate (▲ green for long, ▼ red for short) with a ` LONG SETUP ` / ` SHORT SETUP ` label tag to its left. `DrawAnalysisToolbar()` gains a `Zones` checkbox in the Auto: row (default OFF; toggling re-runs `DetectStructure()`). `tests/test_chart_analysis.cpp` extended (now 17 cases / 76 assertions) with new cases for `minPrice`/`maxPrice` from mixed-input swings, single-swing min==max==price invariant, and the V-shape end-to-end test now asserts every cluster's min/max agrees with its actual swing constituents.

- [x] **Task #55** — Five extras (Task C of the plan) — Donchian + Keltner + auto-Fibonacci + classic daily pivots + breakout markers, all toggleable from the chart's Auto: toolbar row (defaults OFF). `core::services::ChartAnalysis.h` gains four pure helpers: `DonchianBands(highs, lows, N) → DonchianResult{hi, lo}` (rolling N-bar max/min, 0-prefix before period); `LargestSwingSpan(swingHighs, swingLows, window) → AutoFibSpan{valid, hiIdx, hiPrice, loIdx, loPrice}` (picks the max-span pair among the last `window` swings of each list — auto-fib anchor); `ClassicPivots(prevH, prevL, prevC) → DailyPivot{valid, p, r1-r3, s1-s3}` (P=(H+L+C)/3, R/S formulas); `FindBreakouts(resistances, supports, highs, lows, closes, atr, lookback, minTouches) → vector<BreakoutMark{idx, y, up}>` (walks last `lookback` bars; up mark when `close[i-1] <= R.price < close[i]`, mirror for support; uses cluster.firstIdx as causality guard; minTouches filter rejects weak levels). `ChartWindow.h` aliases `AutoFibSpan`/`DailyPivot`/`BreakoutMark` from `core::services` and adds members `m_donchHi`/`m_donchLo`/`m_keltUpper`/`m_keltLower`/`m_autoFib`/`m_pivots`/`m_pivotsTodayStart`/`m_pivotsTodayEnd`/`m_breakouts`. `AutoAnalysisSettings` already had `donchian`/`keltner`/`autoFib`/`pivotPoints`/`breakouts` toggles. `DetectStructure()` extended: clears all new fields up-front; populates Donchian/Keltner unconditionally when their toggles are on (Keltner reuses `m_ema` which `ComputeIndicators` always computes regardless of the EMA20 indicator toggle); calls new private helper `ComputeDailyPivots()` (walks `m_xs` backwards using `localtime` to find the previous trading day's OHLC, computes pivots, pins today's idx range) when `pivotPoints && IsIntraday(m_timeframe)`; runs `FindSwings` once for any of S/R/zones/autoFib/breakouts; populates `m_autoFib` via `LargestSwingSpan(sw.highs, sw.lows, 30)` and `m_breakouts` via `FindBreakouts(highClusters, lowClusters, ...)` reusing the unfiltered cluster output. Rendering: `DrawDonchian()` and `DrawKeltner()` plot two ImPlot lines each (faded yellow / faded cyan, named `Donch Hi`/`Donch Lo`/`Kelt Hi`/`Kelt Lo` for the legend), invoked from `DrawCandleChart()` before candlesticks; `DrawBreakoutMarks()` uses two `ImPlot::PlotScatter` calls with `ImPlotMarker_Up`/`ImPlotMarker_Down` after candlesticks/overlays; `DrawAutoFib()` and `DrawAutoPivots()` invoked from `DrawOverlays()` after S/R + trend, before user drawings — fib uses faded `kFibColors` and left-edge labels (so it doesn't collide with the right-edge current-price tag), pivot levels are 7 dashed lines spanning `[m_pivotsTodayStart, m_pivotsTodayEnd]` with right-aligned label tags inside today's range. `DrawAnalysisToolbar()` gains five new checkboxes (`Donch`, `Kelt`, `AutoFib`, `Pivots`, `Breakouts`) in the Auto: row; the Pivots checkbox is wrapped in `BeginDisabled()`/`EndDisabled()` on D1/W1/MN with an `AllowWhenDisabled` tooltip ("Intraday only — pivots use the prior day's OHLC."). `DrawAutoSettingsPopup()` gains a Donchian section with a `Donchian length` `InputInt` (2–200, default 20). `tests/test_chart_analysis.cpp` adds 15 new cases / 100 new assertions across `[donchian]`/`[autofib]`/`[pivots]`/`[breakout]` tags (now 37 cases / 176 assertions in `[analysis]`).

## Phase 12: Setup Suggestions & Position Safety on ChartWindow / TradingWindow

Plan lives at `.claude/plans/setup-suggestions.md`. Two related additions on top of the Phase 11 auto-analysis layer: a structure-based **setup overlay** that surfaces an entry/stop/target reference plan when the existing `m_breakoutSignal` fires, and an always-on **unguarded-position guard** that warns when the user holds a position with no protective Stop/StopLimit/Trail/TrailLimit on the same symbol. Both reuse the same SL-hunter defenses (padding past the structural anchor, longest-wick anchoring via `Level.minPrice`/`maxPrice`, round-number avoidance, Stop-Limit offset). All trade-staging paths (entry leg from "Use suggestion", protective stop from "Place stop") route through the existing per-window confirmation modals — never bypass confirmation regardless of any "Transmit Instantly" toggle.

- [x] **Task #56** — Pure helpers + tests (Task A of the plan) — `core::services::ChartAnalysis.h` gains four inline free functions: `AvoidRoundNumber(price, pad, pushDown) → double` (snap a price away from the nearest .00/.25/.50/.75/1.00 mark by at least `pad`; `pushDown=true` for stops below entry, false for stops above); `SuggestSetup(side, zoneTop, zoneBot, anchor, opposingLevel, atr, last, atrPad, roundPad, stopOffset, rrMin, equity, riskPct) → SetupPlan{valid, side, entry, stop, stopLmt, target, rr, shares, refLevelIdx}` (long path uses `last` as entry when past the supply zone or zone midpoint inside, then `rawStop = anchor − atrPad·atr` snapped via `AvoidRoundNumber(roundPad, pushDown=true)`, target = nearest opposing level, R:R must clear `rrMin` else `valid=false`; short mirrors with anchor=`Level.maxPrice`, `pushDown=false`, target=nearest support); `SuggestStopForPosition(isLong, entry, levels, atr, atrPad, roundPad, stopOffset) → PositionStop{valid, stop, stopLmt, pctRisk}` (filters levels by side+`touches≥2`, picks the one closest to entry, anchors at its `minPrice`/`maxPrice`, applies the same padding+round-snap pipeline); `PositionSizeShares(equity, riskPct, entry, stop) → int` (`floor(riskPct/100 × equity / |entry-stop|)`; 0 on degenerate input). The `anchor` parameter to `SuggestSetup` was renamed from the originally-spec'd `anchorMin` so a single name covers both sides — caller passes `Level.minPrice` for long, `Level.maxPrice` for short. Added `<limits>` include for the `numeric_limits` use in `AvoidRoundNumber`. `tests/test_chart_analysis.cpp` adds 13 new cases / 55 assertions under the `[setup]` tag covering: `AvoidRoundNumber` (already-safe prices, push down/up at $10.00 and $187.50, near-1.00 cross-integer push, degenerate `pad≤0` / `price≤pad` / sub-cent pad), `SuggestSetup` long inside-zone (entry=mid=186, stop=183.43 snapped past .50, R:R≈2.34, shares=0 when equity=0) and `last>zoneTop` (entry clamps to last=188, shares=218 with $100k×1%), R:R rejection (opposingLevel=187.5 → reward 1.5 < 2.57 risk → `valid=false`), short mirror (anchor=`zone.maxPrice`=190.5, stop=191.57, target=180, R:R≈3.5), degenerate input (atr=0, zoneTop≤zoneBot, side=2) → invalid, `SuggestStopForPosition` long picks closer cluster, single-touch/empty-list/no-qualifying-level rejection, short mirror (picks 185-cluster as nearest resistance), `PositionSizeShares` basic math (1% of $100k / $3 risk → 333; 0.5% of $50k / $2.50 → 100) and degenerate (zero/negative equity, zero risk%, entry==stop) → 0. `[setup]` tag: 13 cases / 55 assertions; `[analysis]` umbrella tag (setup + analysis combined): 50 cases / 231 assertions; tests-core overall 100/100 cases pass.

- [x] **Task #57** — Setup overlay + Use suggestion button (Task B of the plan) — `ChartWindow.h` gains `SetupSettings { overlay=false, rrMin=2.0, atrPad=0.5, roundPad=0.07, stopOffset=0.10, riskPct=1.0, useStopLmt=true }`, `core::services::SetupPlan m_setup` (aliased as `SetupPlan`), and `m_breakoutLevelIdx` (idx into `m_autoSupports`/`m_autoResistances` for the active zone — needed because the existing breakout signal only stored the buffered top/bottom of the active zone, not which `Level` produced it; `ComputeSetupPlan()` needs the underlying `Level` to read its `minPrice`/`maxPrice` for the structural anchor). New decls: `ComputeSetupPlan`, `DrawSetupOverlay`, `DrawSetupSettingsPopup`. New public accessor `AutoLevelSnapshot getAutoLevels() const` returning `{m_autoSupports, m_autoResistances, m_atr14.empty() ? 0.0 : m_atr14.back()}` so main.cpp can build per-chart position-stop suggestions in Task #58. `ChartWindow.cpp`: forward-declares `extern double GetSelectedAccountEquity()`; `ComputeBreakoutSignal()` now records `m_breakoutLevelIdx`; `ComputeSetupPlan()` invoked at the tail of `DetectStructure()` when `m_setupSettings.overlay && m_breakoutSignal != None` — picks the right anchor side (long → demand zone `minPrice`, short → supply zone `maxPrice`), finds the nearest opposing level by walking `m_autoResistances`/`m_autoSupports`, fetches equity, calls `SuggestSetup()`. `DetectStructure()` resets `m_setup = SetupPlan{}` and `m_breakoutLevelIdx = -1` up-front so toggling the overlay off cleanly clears state. `DrawOverlays()` invokes `DrawSetupOverlay()` between `DrawAutoSupportResistance()` and `DrawAutoTrend()` — three dashed h-lines (entry cyan ` ENTRY 187.42 x N sh `, stop red ` STOP 184.97 (-1.31%) `, target green ` TGT 192.10 (R:R 2.1) `, all right-edge labels so they don't collide with left-edge S/R tags). Faint stop-limit companion line rendered when `m_setupSettings.useStopLmt`. `DrawAnalysisToolbar()` gains a `Setup` checkbox after `Breakouts` in the Auto: row (default OFF). `DrawAutoSettingsPopup()` appends `DrawSetupSettingsPopup()` after the Donchian section: R:R minimum (1.0–5.0), ATR padding (0.1–2.0), Round-number pad ($) (0.0–0.50), Stop-limit offset ($) (0.0–1.0), Risk per trade (%) (0.1–5.0), `Use Stop-Limit (off = plain Stop)` checkbox; any change re-runs `DetectStructure()`. `DrawTradePanel()`: when `m_setupSettings.overlay && m_setup.valid`, a blue `[Use suggestion]` button renders right after the SELL button — click forces `m_orderTypeIdx = 1` (Limit), adopts `m_setup.shares` as the qty when known, builds a Limit order via the existing `buildOrder()` lambda, sets `o.limitPrice = m_setup.entry`, stages it in `m_pendingConfirmOrder`, and opens `DrawConfirmPopup()` regardless of the Transmit Instantly toggle. Tooltip explains "Reference plan, not advice." `PortfolioWindow.h` gains `[[nodiscard]] double netLiquidation() const`; `main.cpp` adds free function `double GetSelectedAccountEquity()` returning `g_PortfolioWindow ? g_PortfolioWindow->netLiquidation() : 0.0`. Wiring-only — no new pure-logic test cases (the helpers under `[setup]` were already covered in Task #56).

- [x] **Task #58** — Unguarded-position guard (Task C of the plan) — `main.cpp` adds `struct UnguardedPosition { string symbol; long conId; double qty, avgCost; }` and `static std::vector<UnguardedPosition> g_unguarded`. `RecomputeUnguardedPositions()` walks `g_positions × g_liveOrders` matching by `(symbol, opposite side, live status, protective type, qty>0)` — protective types are `Stop`/`StopLimit`/`Trail`/`TrailLimit`; live statuses are `Pending`/`Working`/`PartialFill`/`PendingCancel`. Wired into `onPositionData` (line 1671), `onPortfolioUpdate` (line 1698), `onOpenOrder` (line 1706), `onOrderStatusChanged` (line 1727); each adds the call after the existing logic — re-entrant-safe, no IB calls. `onPositionData` also mirrors `pos` into `g_positions` so the guard sees the same single source of truth `onPortfolioUpdate` populates (quantity-zero erases the entry so the warning self-clears on flat). `PushUnguardedHintsToWindows()` is called once per frame from `RenderTradingUI()` right before window `Render()` calls — for each chart, builds the hint from its own `getAutoLevels()` + `SuggestStopForPosition()` (using fixed defaults `atrPad=0.5`, `roundPad=0.07`, `stopOffset=0.10` — the per-chart `SetupSettings` knobs are reserved for the overlay path; the warning uses safe constants so all charts agree); for each trading window, borrows S/R from the *first* chart on the same symbol — falls back to `active=false` (no warning) when no chart instance is open for the symbol (v1 behaviour per plan §3f). Cleared hints (`active=false`) are sent to all non-matching windows so stale strips clear automatically. Both `ChartWindow` and `TradingWindow` gain an identical `UnguardedHint { active, symbol, qty, avgCost, stopTrig, stopLmt, pctRisk }` struct (declared independently to avoid header coupling), `m_unguarded`/`m_dismissedUnguarded` (`std::unordered_set<std::string>` of dismissed symbols)/`m_lastWarnedQty` private state, `SetUnguardedSuggestion(const UnguardedHint&)` slot (quantity-change resets the per-symbol dismissal so the strip re-appears after the user trims/adds), and `DrawUnguardedStrip()` rendering a yellow strip with FlexRow toolbar — early-out on `!active`, symbol mismatch, dismissed symbol, or `stopTrig <= 0` so partially-populated hints self-suppress. `ChartWindow::DrawUnguardedStrip()` "Place stop" stages a `core::Order` (StopLimit if `m_setupSettings.useStopLmt`, else plain Stop) on the opposite side of the position, full quantity, DAY/RTH-only, routed through `DrawConfirmPopup()` — never bypasses confirmation. `TradingWindow::DrawUnguardedStrip()` pre-fills the order-entry buffers (`m_sideIdx`, `m_typeIdx=3`, `m_tifIdx=0`, `m_outsideRth=false`, `m_qtyBuf`, `m_stpBuf`, `m_lmtBuf`) and triggers `m_showConfirm = true` so the existing `DrawConfirmationPopup()` reads the right values. The strip is rendered as a `BeginChild`-wrapped band (`ImGuiChildFlags_Borders`) above `DrawInfoBar()`/`DrawPositionStrip()`/`DrawCandleChart()` on chart, and inside `##entry_panel` above `DrawOrderEntry()` on TradingWindow. Build clean, 116/116 tests pass; live IB smoke-test deferred (manual). Live-IB acceptance steps documented in `.claude/plans/setup-suggestions.md` Task C section.

- [x] (unplanned, 2026-04-27) — **IB error 110 regression fix** for Tasks #56 / #58. `Place stop` was rejected by IB with error 110 ("price does not conform to the minimum price variation for this contract") because `AvoidRoundNumber`'s `floor + (nearest - pad)` arithmetic leaks ULP-level FP drift on inputs like `0.07` (e.g. `184 - 0.07 = 183.92999999…`), and the same drift propagates into `stopLmt = stop ± offset`. Fixed by adding `core::services::RoundToTick(price, tick=0.01)` to `ChartAnalysis.h` (`std::round(price/tick) * tick`; `tick<=0` is a no-op) and applying it to every output price in `SuggestSetup` (entry/stop/stopLmt/target) and `SuggestStopForPosition` (stop/stopLmt) before stamping into the result struct. `pctRisk` in `SuggestStopForPosition` is now computed against the rounded stop so the displayed % matches the submitted price exactly. `tests/test_chart_analysis.cpp` adds 4 new cases / 25 new assertions under `[setup]`: `RoundToTick` basic ($0.01 grid), custom ticks ($0.05 / $0.0001), `tick<=0` no-op, and a regression case `SuggestStopForPosition: outputs are tick-clean (regression for IB error 110)` that exercises both long and short paths through the AvoidRoundNumber drift case and asserts `value*100 == round(value*100)` for stop / stopLmt / entry / target. `[setup]` tag now: 17 cases / 80 assertions; `tests-core` overall 120/120 pass.

## Phase 13: Trading-Style Modes + VWAP Bands on ChartWindow

Plans live at `.claude/plans/trading-styles.md` and `.claude/plans/vwap.md`. Two coupled additions: (1) extract VWAP into a pure helper and add ±1σ/±2σ volume-weighted bands; (2) replace the "TF combo + free-floating settings" model with four curated **Trading Style** presets (Scalping / Day Trading / Swing / Investment) that hard-bind {timeframe + history horizon + auto-analysis params + setup-overlay params + indicator/setup defaults} so the auto S/R, breakout signal, setup overlay, and unguarded-stop guard stay coherent within a session. The two plans share fields: `StylePreset.indVwap` and `StylePreset.indVwapBands` feed the per-mode VWAP defaults, so they ship together.

- [x] **Task #59** — VWAP primitive + ±σ bands tests (Task A of `vwap.md`) — `core::services::ChartAnalysis.h` gains `VwapResult { vwap, sd1Up, sd1Dn, sd2Up, sd2Dn }` and `SessionVwap(highs, lows, closes, volumes, sessionStarts) → VwapResult` as inline free function. Single-pass closed-form `Var[X] = E[X²] − E[X]²` formulation: tracks running `cumTPV`/`cumVol`/`cumTPV2`, resets on every index in `sessionStarts` (and at `i==0`); zero-volume bars carry the previous values forward; first-bar zero-volume falls back to `closes[0]`. `tests/test_chart_analysis.cpp` adds 6 new cases / 84 assertions under the `[vwap]` tag covering: known volume-weighted average across three bars (typical=`{100,102,101}`, vol=`{1k,2k,3k}` → vwap[2]≈101.166); single-bar input → vwap==typical / bands collapsed; session reset wipes carry-over; zero-volume bar carry-forward; empty / mismatched-length input → zero-filled / no crash; and band-ordering invariant (`sd2Dn ≤ sd1Dn ≤ vwap ≤ sd1Up ≤ sd2Up` element-wise on a varying series).

- [x] **Task #60** — VWAP bands ChartWindow integration (Task B of `vwap.md`) — `IndicatorSettings::vwapBands` (default false) added next to `vwap`. New member vectors `m_vwapSd1Up`/`m_vwapSd1Dn`/`m_vwapSd2Up`/`m_vwapSd2Dn` populated alongside `m_vwap`. `ChartWindow::CalcVWAP` static removed — `ComputeIndicators()` now builds `sessionStarts` from `m_xs` (intraday: detect ET-day boundary via `localtime`; daily/weekly/monthly: empty list = single cumulative run from index 0) and calls `core::services::SessionVwap(...)`. `DrawCandleChart()` renders four faded-gold band lines (`VWAP+1σ`, `VWAP-1σ` at alpha=0.30; `VWAP+2σ`, `VWAP-2σ` at alpha=0.18) when `m_ind.vwap && m_ind.vwapBands && m_vwapSd2Up.size() == n`; legend entries match. `DrawToolbar()` appends a compact `±σ` checkbox right after the existing `VWAP` checkbox, gated on `m_ind.vwap` (only renders when VWAP is on); tooltip "Show ±1σ and ±2σ volume-weighted bands around VWAP." `RequestNewData()` and `setTradingStyle()` clear all five vectors so a TF / mode switch starts from scratch. Build clean, manual smoke-test deferred to live IB session.

- [x] **Task #61** — TradingStyle presets + ApplyPreset + tests (Task A of `trading-styles.md`) — `src/core/services/TradingStyle.h` (new file) declares `enum class TradingStyle : int { Scalping=0, DayTrading=1, Swing=2, Investment=3 }`, label helpers `TradingStyleLabel` (full name with space) / `TradingStyleShort` (single-word badge), `StylePreset` POD struct bundling `{timeframe, historyDuration, <auto>, indVwap/indVwapBands, <setup>}`, `GetPreset(s)` returning the four canonical presets (Scalping = M1 / 2 D / scalper params; Day Trading = M15 / 20 D / VWAP+bands ON; Swing = D1 / 1 Y / autoFib ON; Investment = W1 / 5 Y / wide pad / no zones), and a templated `ApplyPreset(preset, ind, a, s, tf)` helper that stamps every overridable field onto caller-supplied settings structs (templated so tests can instantiate with hand-rolled stub structs that have the same field names — keeps `TradingStyle.h` free of `ChartWindow.h` dependency). `tests/test_chart_analysis.cpp` adds 7 new cases / 114 assertions under the `[style]` tag: label/short coverage, full field-by-field assertions on each of the four presets (timeframe / historyDuration / `swingK` / `setupOverlay` / `riskPct` / `useStopLmt` / `indVwap` / `indVwapBands`), full `ApplyPreset` stub-struct stamping, and a round-trip case proving Scalping → Investment leaves no carry-over field. Total `[analysis]` umbrella: 67 cases / 454 assertions; tests-core overall 117 cases / 688 assertions.

- [x] **Task #62** — ChartWindow trading-style integration (Task B of `trading-styles.md`) — `ChartWindow.h` gains `#include "core/services/TradingStyle.h"`, `core::services::TradingStyle m_tradingStyle = ::Swing;` member, `tradingStyle() const` accessor, `setTradingStyle(s, silent=false)` mutator, and `OnStyleChange(style, historyDuration, useRTH)` callback. `ChartWindow.cpp` `setTradingStyle()`: applies preset via `ApplyPreset`, wipes every derived buffer (`m_xs`/`m_idxs`/`m_opens`/`m_highs`/`m_lows`/`m_closes`/`m_volumes`/`m_sma1/2`/`m_ema`/`m_bbMid/Upper/Lower`/`m_rsi`/`m_vwap`+bands/`m_atr14`/`m_autoSupports/Resistances`/`m_autoTrend`/`m_donchHi/Lo`/`m_keltUpper/Lower`/`m_autoFib`/`m_pivots`/`m_breakouts`/`m_breakoutSignal`/`m_setup`/`m_unguarded`/`m_drawings`), sets `m_loading=true`/`m_hasRealData=false`/`m_viewInitialized=false`, fires `OnStyleChange(s, preset.historyDuration, m_useRTH)` unless `silent=true`. `DrawToolbar()` adds a Style combo before the timeframe display (the TF combo is now read-only — set via Style); `±σ` checkbox added next to VWAP. `silent=true` is used by the chart-modes.cfg load path so connect doesn't enqueue N redundant IB requests.

- [x] **Task #63** — main.cpp mode-switch queue + duration override (Task C of `trading-styles.md`) — `main.cpp` adds `<deque>` include; `struct PendingStyleSwitch { int chartIdx; TradingStyle style; std::string historyDuration; bool useRTH; }` with `static std::deque<PendingStyleSwitch> g_pendingStyleSwitches;`, `g_nextStyleSwitchAllowed = 0.0`, `kStyleSwitchThrottleSec = 1.0`. `ReqChartData()` gains a `const std::string& durationOverride = ""` parameter — empty falls back to `core::TimeframeIBDuration(tf)` (existing behaviour); non-empty passes through to `ReqHistoricalData`. New `DrainStyleSwitchQueue()` pops at most one entry per second from the FIFO, cancels the chart's in-flight `extId` extend-history request (so older bars from the previous TF can't land into the new series), reads symbol/useRTH at drain time (not enqueue time, so a symbol change between click and drain doesn't strand the wrong contract), and re-issues `ReqChartData(...)` with the preset's duration. `SpawnChartWindow()` wires `e.win->OnStyleChange = [idx](style, historyDuration, useRTH) { drop any prior queue entry for this chartIdx (latest-wins so spamming the combo doesn't walk through every intermediate mode); push the new entry; mark g_chartModesDirty }`. `RenderTradingUI()` calls `DrainStyleSwitchQueue()` once per frame next to `PushUnguardedHintsToWindows()`. Throttle math: 1 req/sec × 10 charts = 10 s spacing on bulk-mode-switch, well under IB's 60-req/10-min/contract pacing limit.

- [x] **Task #64** — chart-modes.cfg persistence (Task D of `trading-styles.md`) — `main.cpp` adds `ChartModesFilePath()` returning `~/.config/ibkr-trading-app/chart-modes.cfg` (mirrors `WatchlistsFilePath()`); `ChartModeBlock { instanceIdx, symbol, style }`; `g_chartModesDirty` (set in `OnStyleChange`) and `g_lastChartModesSave` flag-pair declared up-front so the lambda can capture them without forward-declaration tricks. `SaveChartModesFile()` (atomic `.tmp` + `rename`) walks `g_chartEntries` and writes one block per chart with a non-empty symbol: `INSTANCE:<idx>` / `SYMBOL:<sym>` / `STYLE:<int>`. `LoadChartModesFromFile()` parses the same format. `RenderTradingUI()` flushes once per second when `g_chartModesDirty`. `DestroyTradingWindows()` flushes synchronously when dirty (covers disconnect / app-exit). `FinishConnect(false)` post-`CreateTradingWindows()`, post-watchlist-load: walks each saved block, calls `setTradingStyle(style, silent=true)` (clears state without enqueueing through the throttle queue), then `SetSymbol(b.symbol)`, then `ReqChartData(... preset.historyDuration)` with `useRTH = !isIntraday(preset.timeframe)` matching the m_useRTH=false default for fresh charts; tracks restored chart indices in `restoredCharts[]` so the AAPL D1 fallback seed for chart 0 is gated on `!restoredCharts[0]`. Style serialization uses the integer enum value (most robust to label changes); `LoadChartModesFromFile()` clamps to `[0, Investment]` to reject corrupt data. `g_chartModesDirty=false` after load (loading from disk is not a user-initiated change). Build clean, 117/117 tests pass; live kill-and-restart smoke-test deferred (manual).

- [x] **Task #65** — Free trading-style mode (unplanned, 2026-05-01) — `core::services::TradingStyle::Free = 4` added to the enum, with matching `TradingStyleLabel`/`TradingStyleShort` cases (`"Free"` / `"FREE"`). `GetPreset(Free)` returns the construction-default baseline of `IndicatorSettings`/`AutoAnalysisSettings`/`SetupSettings` (placeholder `Timeframe::D1` + `"6 M"` duration). `ChartWindow::setTradingStyle(Free, silent)` saves `m_timeframe` before `ApplyPreset` and restores it afterward (Free's whole purpose is to let the user pick any TF), and the `OnStyleChange` duration is computed dynamically from the preserved TF via `core::TimeframeIBDuration` rather than the static preset value. New public `setTimeframeFree(tf, silent=false)` method updates `m_timeframe`, wipes data buffers + derived analysis state but **preserves user settings** (`m_ind`/`m_auto`/`m_setupSettings`/`m_drawings`), and fires `OnStyleChange(Free, TimeframeIBDuration(tf), m_useRTH)`. `ChartWindow::DrawToolbar()` style combo gains `"Free"` as the 5th entry; the timeframe widget conditionally renders an editable Combo (populated from `kAllTimeframes[]`) when `m_tradingStyle == Free`, otherwise stays as the disabled `[%s]` label. `main.cpp` `DrainStyleSwitchQueue()` recomputes `duration = TimeframeIBDuration(getTimeframe())` for Free-mode entries at drain time so a TF change between enqueue and drain can't strand the wrong duration. `chart-modes.cfg` format gains an optional `TF:<int>` line written only when `STYLE==Free`; `LoadChartModesFromFile` parses it (clamps to `[M1, MN]`), the load path applies it via `setTimeframeFree(savedTF, silent=true)` after `setTradingStyle(Free, silent=true)`, then issues `ReqChartData` with `tf` + `TimeframeIBDuration(tf)` and `useRTH = !isIntraday(tf)`; old configs without `TF:` lines remain compatible (default `timeframe = -1` = use preset's TF). `LoadChartModesFromFile` `STYLE` clamp widened from `[0, Investment]` to `[0, Free]`. `tests/test_chart_analysis.cpp` adds 3 new cases under `[style]` (TradingStyleLabel/Short Free coverage merged into the existing five-modes case; new `GetPreset(Free)` field-by-field assertions matching `IndicatorSettings`/`AutoAnalysisSettings`/`SetupSettings` defaults; new `ApplyPreset(Free)` round-trip from Investment proving every overridable field is overwritten back to baseline). 135/135 tests pass.

- [x] **Task #66** — Order Impact — side-intent badge + PnL preview (plan at `.claude/plans/order-impact.md`) — `core::services::ChartAnalysis.h` gains `OrderImpactKind` enum (OpenLong/OpenShort/AddToLong/AddToShort/ReduceLong/ReduceShort/CloseLong/CloseShort/FlipToShort/FlipToLong/Invalid), `OrderImpact` struct, `StopTargetPreview` struct, and two pure inline helpers: `ComputeOrderImpact(posQty, avgCost, commissionPerShare, isBuy, orderQty, fillPrice) → OrderImpact` and `PreviewStopTarget(target, stop) → StopTargetPreview`. `ChartWindow` and `TradingWindow` each gain a `DrawOrderImpactBadge()` private method rendering a colored `BeginChild` strip below the order form — blue for Open/AddTo, green/red for Reduce/Close (profit/loss), orange for Flip. Second-line target/stop preview with R:R ratio when the Phase 12 setup overlay is active. Fill-price derivation is per order type (last/limitPrice/stopPrice/trail estimate/peg estimate). Existing closing-leg PnL lambdas in ChartWindow (`calcOrderPnL`, `calcArmedPnL`) refactored to call `ComputeOrderImpact` (de-duplicates the PnL formula and fixes commission to per-share). `TradingWindow.cpp` gains `#include "core/services/ChartAnalysis.h"`. `tests/test_chart_analysis.cpp` adds 17 new cases / 74 assertions under `[order-impact]` tag. Architecture, testing, and task-history docs updated. Build clean, 136/136 tests pass; live IB smoke-test deferred (manual).

- [x] (unplanned, 2026-05-02) — **Multi-viewport modal freeze fix** in `WatchlistWindow`. With `ImGuiConfigFlags_ViewportsEnable` on, dragging the Watchlist out of the dockspace and past the main GLFW window's edges spawns a separate OS-level GLFW window via `ImGui_ImplGlfw_CreateWindow`. The `Save Preset##wlsavepop` modal at `WatchlistWindow.cpp:693` lacked an explicit `SetNextWindowPos`, so on `Save As` it defaulted to the **main viewport's** centre — invisible to a user looking at the undocked window — while still capturing all ImGui input as a popup-modal does. Symptom: the undocked watchlist (and every other window) appeared frozen, couldn't be clicked, dragged, or closed until the user re-focused the main GLFW window and dismissed the hidden modal. Fix mirrors the pattern already documented at `TradingWindow.cpp:1454-1458` and applied at `ChartWindow.cpp:1772-1774`: `ImGui::SetNextWindowPos(ImGui::GetWindowViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5, 0.5))` + `SetNextWindowSize(ImVec2(em(260), 0), ImGuiCond_Always)` immediately before the `BeginPopupModal` call, so the modal opens centred on whichever viewport the watchlist itself currently lives in. `ChartWindow` and `TradingWindow` modals were already viewport-aware; these are the only three `BeginPopupModal` call sites in the codebase, so all three now share the same protection.

- [x] (unplanned, 2026-05-02) — **Edge-resize cross-viewport fix** in `HandleWindowResize` (`main.cpp`).

## Phase 14: Replay Window — Pre / Intra / Post-Market Playback

Plan at `.claude/plans/replay.md`. All tasks A–H shipped May 2026.

- [x] **Task #67** — ReplayData model (`src/core/models/ReplayData.h`) — `TickType` enum (Trades/BidAsk/Midpoint), `HistoricalTick` POD (per-stream fields), `HistoricalDay` struct (symbol, date, bars, ticks, userFills).

- [x] **Task #68** — ReplayEngine pure-logic core + tests (Task A) — `src/core/services/ReplayEngine.h` (720 lines, header-only): `ReplaySession` enum + labels, `ReplayClock` + `Tick`/`StepBars`/`SeekToBar`/`SeekToTime`/`SnapCursorToNearestBar`, `BarRangeForSession`, `SimulatedAccount`/`SimulatedPosition`/`SimulatedFill` + `Equity`/`UnrealizedPnL`/`ApplyFill`/`Reset`, `SimulatedOrderBook` + `WorkingOrder` (trail state, stopTriggered flag), `EvaluateBar` (all 13 OrderTypes, outsideRth, TIF DAY cancel), `EvaluateTick` (hybrid TRADES/BID_ASK/MIDPOINT path). `tests/test_replay.cpp` — 207 cases / 987 assertions under `[replay]` tag covering all order types, clock, account math, tick evaluator, session boundaries.

- [x] **Task #69** — IBKRClient historical tick hooks (Task B) — `MsgHistoricalTick` variant with `std::vector<core::HistoricalTick>`, `onHistoricalTicks` callback, `ReqHistoricalTicks(symbol, whatToShow, ...)` method, 3 EWrapper overrides converting IB-native `HistoricalTick`/`HistoricalTickBidAsk`/`HistoricalTickLast` → `core::HistoricalTick` batches, dispatch in `ProcessMessages`. 3 new dispatch tests in `test_ibkr_queue.cpp` (226 total).

- [x] **Task #70** — ReplayWindow shell + main.cpp wiring (Task C) — `src/ui/windows/ReplayWindow.{h,cpp}` (~670 lines): toolbar (symbol/date/session/TF/Load/playback/speed/mode/equity/Reset + PAPER badge), ImPlot candlestick chart with cursor line and fill markers, scrubber with time label, status bar, mode-switching (Analysis/Operate), order entry placeholder. `main.cpp`: `ReplayEntry` struct, `SpawnReplayWindow(idx)`, `CreateTradingWindows`/`DestroyTradingWindows` wiring, Windows → IBKR → Replay menu with "+ New Replay" button, `Render()` loop call. `CMakeLists.txt` updated.

- [x] **Task #71** — Engine wiring + order entry + group sync (Task D) — Per-frame `ApplyEngineTick()` advances clock and evaluates crossed bars via `EvaluateBar`. `OnCursorMove` callback fires `BroadcastReplayCursor()` with 100ms throttle per group. Order entry expanded to 13 types with conditional fields, confirmation popup. Equity input, tick-fills stub, working orders list with cancel buttons.

- [x] **Task #72** — Bottom tabs + AI placeholder + persistence (Tasks E/F/G) — Tab bar: Actual Trades (double-click to scrub), Simulated Orders (Operate mode only), Stats (real/sim PnL, equity, win rate), AI Analysis (Copy day summary to clipboard → Markdown, greyed-out provider buttons for Anthropic/OpenAI/DeepSeek). `replay-windows.cfg` persistence with atomic `.tmp`+`rename`, per-second flush, restore on `FinishConnect`.

- [x] (unplanned, 2026-05-04) — **ReplayWindow sandbox trading port** — replaced the combo-form `DrawOrderEntry` with a ChartWindow-style trade UI: inline `DrawTradePanel()` (Qty + 13-type combo + per-type fields ($/% trail toggle, lmt offset, peg offset) + DAY/GTC TIF + green/red BUY / SELL buttons + Transmit-Instantly checkbox), `DrawPositionStrip()` (qty / entry / last / unreal P&L from `m_account.positions[m_symbol]`; uses cursor-bar close as last-price), `DrawOrderImpactBadge()` (mirrors `core::services::ComputeOrderImpact` against the simulated account — OPEN/ADD/REDUCE/CLOSE/FLIP coloured strip), `DrawWorkingOrders()` (dashed h-lines on the chart for every entry in `m_book` with side-coloured side-tag — STP+LMT legs for StopLimit/LIT, Trail uses live `wo.trailStop`), `DrawArmedLineAndHandleClick()` (chart-click arming for needsPrice types; single-price → fire on click; dual-price StopLimit/LIT → first click locks trigger/stop, second click sets limit; Esc disarms; Ctrl+click forces confirm even when Transmit-Instantly is on), and `DrawConfirmPopup()` (modal viewport-centred, full per-type field readout, PAPER badge, Confirm/Cancel/Esc). New `m_orderQty` / `m_orderTypeIdx` / `m_tifIdx` / `m_transmitInstantly` / trail+peg knobs / `m_limitArmed` / `m_limitSide` / `m_firstPricePlaced` / `m_firstPrice` / `m_liveCursorPrice` / `m_pendingConfirmOrder` / `m_showConfirmPopup` members on `ReplayWindow`. Render order: toolbar → scrubber → unguarded strip → (Operate-only) trade panel → (Operate-only) position strip → chart (with working-order overlay + armed-line click-handler inside `BeginPlot`/`EndPlot`) → status bar → bottom tabs → confirm popup. Submit path: every fire path stages a `core::Order`, calls `OnPaperOrderSubmit(o)` → returns localId, then pushes `core::services::WorkingOrder { localId, order, placedAt = m_xs[cursor] }` into `m_book` so `EvaluateBar` (per-frame in `ApplyEngineTick`) can fill it as the clock crosses each bar. File-local `kOrderTypes[]` table mirrors ChartWindow's; file-local `DrawDashedHLine` helper avoids exposing the ChartWindow static. `outsideRth` is forced ON for replay (the bar evaluator already filters by `BarSession`, and replay covers all sessions). Build clean, 226/226 tests pass; live IB smoke deferred (manual).

- [x] **Task #73** — Documentation (Task H) — This file. The main GLFW window is borderless (`GLFW_DECORATED=GLFW_FALSE`) so the app implements its own edge-resize via `glfwGetCursorPos(g_AppWindow, ...)` + edge-zone math. With `ImGuiConfigFlags_ViewportsEnable` on, an undocked window becomes a separate OS-level GLFW window that can sit over (or past) the main window's borders. `glfwGetCursorPos` still returns coordinates relative to the main window in that case, so `mx > ww - kEdge` / `mx < kEdge` / `my > wh - kEdge` would all evaluate true when the cursor is on a floating viewport at the edge — and `glfwSetWindowPos/Size(g_AppWindow, ...)` would resize the main window every frame the user dragged the floating window. Fix: gate the edge-detection block behind `glfwGetWindowAttrib(g_AppWindow, GLFW_HOVERED)` (false when another window is between the cursor and the main window's content), with an `s_resizing` exemption so a resize started on a real main-window edge can drag past the edge without snapping back. The static drag-state declarations (`s_resizing`, `s_edge`, `s_startMX/MY/WX/WY/WW/WH`) were hoisted to the top of the function so the early-return can consult `s_resizing` before any of the other math runs; the cursor is reset to `nullptr` on the early-return path so a stale resize cursor doesn't linger when the cursor re-enters the main window.

## Phase 15: Order Flow Insights — ChartWindow

Plan at `.claude/plans/order-flow-insights.md`. Three additions on top of the auto-analysis layer to help the trader read **why** price is moving — Volume Profile (CW-1), CVD sub-pane (CW-3), and price/CVD divergence detector (CW-4). ChartWindow only this phase; TradingWindow widgets and footprint chart deferred.

- [x] (unplanned, 2026-05-06) — **Bracket order TP leg + OCA pairing + live STP/TP P&L preview** — extended ChartWindow's existing two-click Bracket (entry LMT + stop-loss STP) into a true IB-style three-leg bracket (entry + STP stop-loss + TP take-profit, OCA-linked) with click order **Entry → STP → TP** so the cursor bubbles for the STP and TP placement phases can show live projected dollar loss / gain, percentage move from the locked entry, and live R:R as the user positions each leg. `core::Order` gains `std::string ocaGroup` and `int ocaType` fields; `IBKRClient::PlaceOrder` propagates both to IB's `::Order` when `ocaGroup` is non-empty (defaulting `ocaType` to 1 = cancel-with-block). `ChartWindow::PendingBracketStop` extended with `double tpPrice = 0.0` (0 = legacy stop-only bracket — backward-compatible); new `m_secondPrice` / `m_secondPricePlaced` / `m_bracketTpPrice` members.

`drawArmedLine` extended with optional `pct` (NaN default) and `extra` (nullptr default — free-form trailing string like `"R:R 2.34"`) parameters; bubble + right-edge label share the same composer so format is consistent. New per-leg helpers `bracketLegPnL(price, entry)` / `bracketLegPct(price, entry)` (sign-aware so longs and shorts both render losses negative / gains positive).

The dual-price click handler split into:
  - **Phase 1 (Entry)**: cursor draws orange ENTRY line with cost label; click stores `m_firstPrice = cursorPrice`.
  - **Phase 2 (STP)**: locked orange ENTRY (with cost label) + red/blue STOP cursor showing ` STOP $X  -$Y (-Z%) `. BUY rejects STP at-or-above entry; SELL mirrors. Click stores `m_secondPrice = cursorPrice` (does NOT fire).
  - **Phase 3 (TP)**: locked ENTRY + locked STP (with frozen ` STOP $X  -$Y (-Z%) ` label) + green TP cursor showing ` TP $X  +$Y (+Z%)  R:R W `. BUY rejects TP at-or-below entry; SELL mirrors. Click fires the entry LMT and stuffs `{symbol, stopSide=opposite, qty, stopPrice=m_secondPrice, tpPrice=cursor}` into `g_pendingBracketStops`.
  - Non-bracket dual-price (StopLimit / LIT) keeps the existing two-click fire behaviour.

`DrawConfirmPopup()` renders all three legs with computed R:R when `m_isBracketConfirm`; type display reads `"BRACKET (LMT entry + STP + TP)"`. Toolbar hint cycles through `"Click chart to set ENTRY (LMT)"` → `"... STOP-LOSS"` → `"... TAKE-PROFIT"`. `DrawOrderImpactBadge()` uses `m_firstPrice` (locked entry) as the fill-price proxy from phase 2 onward so the position-impact strip reflects the open-position impact, not a future closing leg.

`main.cpp` `onFillReceived` for bracket entry submits STP and (when `tpPrice > 0`) TP as a pair sharing `ocaGroup = "BRK_<entryId>"` and `ocaType = 1` — IB cancels the survivor when one fills. All armed-state reset sites (`SetSymbol`, type-combo change, `fireOrder` re-arm, `Use suggestion`, Esc in trade panel, popup Confirm/Cancel/Esc) clear `m_secondPrice` / `m_secondPricePlaced` / `m_bracketTpPrice` alongside the existing first-price reset. Pending-order overlay format prints `BUY BRK ENTRY $... STP $... TP $...` once phase 3 is reached, or `BUY BRK ENTRY $... STP $...` mid-phase-2. Build clean, 288/288 ctest tests pass; live IB smoke-test deferred (manual).

- [x] (unplanned, 2026-05-06) — **Stale-tick contamination fix on chart symbol change** — `main.cpp` `ReqChartData` was cancelling the old market-data subscription and immediately re-issuing on the *same* `mktId` for the new symbol. IB keeps streaming ticks for a few ms after `CancelMarketData`, so a stale e.g. TSLA HIGH at 398.55 would arrive after `g_tickerSymbols[mktId]` had already been overwritten to the new symbol — passing the dispatcher's `tickerId == ce.mktId && sym == ce.win->getSymbol()` validation and corrupting OHLC on the new chart (visible as a candle high far above the symbol's actual range). Fix: rotating mktId pool. Added `inline int AllocChartMktId()` (1000-slot pool 10000–10999, wraps). `ChartEntry::mktId` is now allocated from `ChartMktId(idx)` (100-109) only as the initial placeholder; `ReqChartData` is refactored to take `ChartEntry&` by reference, and on every symbol change it calls `CancelMarketData(ce.mktId)` → `g_tickerSymbols.erase(ce.mktId)` → `ce.mktId = AllocChartMktId()` → `g_tickerSymbols[ce.mktId] = sym` → `ReqMarketData(ce.mktId, sym, ...)`. Stale ticks from the old subscription land with the previous reqId, fail the `tickerId == ce.mktId` check at the dispatcher (lines 2162/2189/2195/2201), and are silently dropped. All four call sites updated: `OnDataRequest` lambda (line 952), Scanner `OnSymbolSelected` chart-broadcast loop (line 1109), chart-modes restore (line 1830), and `DrainStyleSwitchQueue` (line 933). `DestroyTradingWindows()` cleanup also updated to `g_tickerSymbols.erase(e.mktId)` on each entry before clearing the vectors (the old static-range loop only knew about ChartMktId(i) initial slots and would leak rotated entries). Build clean, 288/288 ctest tests pass; live IB smoke-test deferred (manual). The same cancel→update→resubscribe pattern exists on TradingWindow paths (lines 808-812, 1117-1120) and is theoretically vulnerable to the same race; not changed in this fix since the user reported only the chart symptom.

- [x] (unplanned, 2026-05-06) — **Bracket modify-in-place fix for OCA pairing** — When the user dragged a STP or TP leg of a live bracket order to a new price, the chart's `OnModifyOrder` callback (main.cpp:1042) was doing **cancel + re-place with a new `orderId`**. Both legs were submitted in `onFillReceived` with `ocaGroup = "BRK_<entryId>"` and `ocaType = 1` (cancel-with-block); cancelling one OCA member breaks the pairing and IB cancels the survivor (or refuses to re-pair the new leg since OCA group membership is locked at submission time). User reported: "if I move STP, it cancels TP". Fix: switch the lambda to **modify in place** — re-issue `PlaceOrder` with the *same* `orderId` (IB API treats `placeOrder` with an existing orderId as an order modification). The OCA pairing remains intact, neither sibling gets cancelled. `g_liveOrders[orderId]` is updated in place (no erase + reinsert with new id), `g_nextOrderId` is no longer bumped, `SetNextOrderId` broadcast on trading windows is removed (no new orderId allocated), and `status`/`submittedAt`/`filledQty`/`avgFillPrice` are no longer reset (those are server-tracked and would mis-render the order's actual state otherwise). Per-type field updates unchanged (Limit→limitPrice, Stop→stopPrice, StopLimit→both). **Follow-up**: initial in-place modify rejected by IB with error 10327 ("OCA group type revision is not allowed"). First attempted fix (strip `ocaGroup`/`ocaType` from the wire copy before `PlaceOrder`) **did not resolve it** — 10327 fires whenever the resent OCA membership *differs from* IB's server-side state, and dropping the fields counts as "going from member → non-member" = revision. **Actual root cause**: `IBKRClient::openOrder` (services/IBKRClient.cpp:966) was not copying `ocaGroup` / `ocaType` / `parentId` / `account` / `exchange` / `transmit` from IB's `::Order` into `core::Order`. The `onOpenOrder` handler in main.cpp (line 2371) does `g_liveOrders[order.orderId] = order;`, so every IB ack of our bracket STP/TP **clobbered** the in-memory OCA fields back to defaults (`ocaGroup=""`, `ocaType=0`, `transmit=true`). When the user dragged a leg, `OnModifyOrder` then resent `ocaGroup=""` while IB still had `BRK_<entryId>` server-side → 10327. Real fix: extend `IBKRClient::openOrder` to populate all six fields from IB's `::Order` (and `c.exchange` from the contract) so `g_liveOrders` mirrors server state. With that in place, the modify resends matching values and IB accepts the price update without breaking the OCA pairing. Wire-strip in `OnModifyOrder` reverted — `PlaceOrder(rep)` now sends the full order including OCA fields. Build clean.

- [x] (unplanned, 2026-05-07) — **ChartWindow defense-in-depth on symbol switch** (follow-up to histId rotation, same user report). Three additions in `src/ui/windows/ChartWindow.cpp`: (1) `SetHistoricalData` drops bars whose `series.symbol` doesn't match `m_symbol` — backstops the histId rotation against any other path that could deliver stale bars from a previous symbol; (2) `RequestNewData` now fully clears every indicator/auto-analysis array (`m_idxs`, `m_sma1/2`, `m_ema`, `m_bb*`, `m_rsi`, `m_atr14`, `m_autoSupports/Resistances`, `m_autoTrend`, `m_donchHi/Lo`, `m_keltUpper/Lower`, `m_breakouts`, `m_setup`, `m_breakoutSignal`, `m_breakoutLevelIdx`) and resets `m_priceMin/m_priceMax` to 0 — prevents a render between `RequestNewData` and the next `ComputeIndicators` from plotting stale values from the previous symbol or fitting a stale Y-axis range; (3) `InitViewRange` skips zero/sentinel OHLC values when computing `pMin/pMax` and falls back to a ±1% range around the last close (or 1.0) when every bar in the window has zero OHLC — prevents the linked `[0, 0]` Y-axis collapse where SMA/VWAP plot as a single horizontal line while candles/volume/RSI render invisible because every value falls on the same y-coordinate. Build clean, 288/288 ctest tests pass.

- [x] (unplanned, 2026-05-07) — **Stale-historical-bar contamination fix on chart symbol/TF change** (futures group regression). User report: "I open 3 chart groups with normal stock and then I add the future over those 3 — at some moment I can't see the candles, maybe they're shrunk." Root cause: the stale-data race fixed for market-data ticks via `AllocChartMktId()` rotation (entry above) was **also present on the historical-bar path** (`ce.histId`) and the pan-left extend path (`ce.extId`), which were never rotated. When a chart switches from AAPL (~$200) to /ES (~$5500), `ReqChartData` cancels and immediately re-issues `ReqHistoricalData` on the same `ce.histId`. IB keeps streaming bars for a few ms after `CancelHistoricalData`, so stale AAPL bars arrive on `histId` after `pendingBars` has been cleared and re-tagged for `/ES`, get appended, and `SetHistoricalData` accepts a corrupted mix. `InitViewRange` then computes `pMin/pMax` over the last 100 bars (which include both AAPL ~$200 and /ES ~$5500 entries), fits the Y-axis from $200 to $5500, and every candle renders as a 1-pixel sliver — visually "candles disappear / shrunk". With three charts in a group all switching simultaneously the symptom is more reliable since IB's response interleave is wider. Fix mirrors the established mktId pattern: added `inline int AllocChartHistId()` (1000-slot pool 12000–12999, wraps) and `inline int AllocChartExtId()` (1000-slot pool 13000–13999). `ReqChartData` now rotates `ce.histId` and `ce.extId` on every cancel→reissue cycle (not gated on `symbolChanged` — TF changes via `DrainStyleSwitchQueue` produce the same race for the same-symbol-different-TF case). `ce.pendingExtBars` is also reset in the same block so a previously in-flight extend doesn't merge stale bars from an earlier symbol/TF into the new prepend. Static-range `ChartHistId(idx)` / `ChartExtId(idx)` (1-19 / 2-20) remain as initial slots only — the dispatcher (lines 2002, 2012) routes by `reqId == ce.histId`/`ce.extId` so rotated ids work without dispatcher changes; stale bars on the old id match no chart entry and are silently dropped by virtue of the for-loop fall-through. Build clean, 288/288 ctest tests pass; live IB smoke-test deferred (manual).

- [x] **Task #74** — Volume Profile primitive + ChartWindow integration (Task A of the plan, 2026-05-06) — `core::services::ChartAnalysis.h` gains `VolumeBin` / `VolumeProfile` structs and `ComputeVolumeProfile(highs, lows, volumes, priceLo, priceHi, numBins=50) → VolumeProfile{bins, pocIdx, maxVolume, totalVol, valueAreaLoIdx, valueAreaHiIdx}` as inline free function. Each bar's volume is distributed *uniformly across the bar's [low, high] range*, normalised against the bar's *full* range (so a partially-clipped bar contributes only `visibleRng / fullRng` of its volume) — this matches TradingView / IB convention and avoids the "POC sits at one big bar's close" artefact of pure-typical-price profiles. POC = `argmax(bins.volume)`. Value Area (~70% of total volume) computed by expanding outward from POC, picking whichever side has the larger neighbouring bin (right-bias on ties). `numBins` is clamped to `[10, 200]`; degenerate inputs (`priceHi <= priceLo`, mismatched lengths, empty bars) yield empty profile / `pocIdx = -1`. `tests/test_chart_analysis.cpp` adds 12 cases / 72 assertions under the `[volume-profile]` tag covering single-bar uniform distribution, POC concentration, out-of-range bars (above + below), partial overlap proportional contribution, empty input, degenerate range, mismatched length, `numBins` clamping, zero-volume bars skipped, value-area expansion (synthetic profile [10,20,50,20,10] → POC=4, VA=[3,5]), and the clamped `numBins=4` path produces a valid value area. `ChartWindow.h` adds `IndicatorSettings::volumeProfile = false` + `vpBins = 50`, `using VolumeProfile = core::services::VolumeProfile`, member `m_vp` (re-bucketed every frame from `ImPlot::GetPlotLimits()` Y-range), and `DrawVolumeProfile()` decl. `ChartWindow.cpp` `DrawVolumeProfile()` is invoked from `DrawCandleChart()` between candlesticks and overlays, gated on `m_ind.volumeProfile`: it fetches the visible Y-range, calls `ComputeVolumeProfile`, then draws translucent right-anchored horizontal bars via the plot drawlist (not `PlotBarsH`, so it doesn't interact with the X-axis or auto-fit). Histogram occupies the rightmost ~25% of the plot at the POC; bins scale proportionally against `m_vp.maxVolume`. Three alphas: ~18% normal, ~29% value-area, ~43% POC + thin gold POC border. `DrawAnalysisToolbar()` Auto: row gains `VP` checkbox after `Setup`. `DrawAutoSettingsPopup()` gains a Volume Profile section with `VP bins` `InputInt` (10–200). `core::services::TradingStyle.h` `StylePreset` gains `indVolumeProfile` field; per-mode defaults: Scalping=false (visual noise on M1), Day Trading=true, Swing=true, Investment=false (weekly bars don't need it), Free=false (construction baseline). `ApplyPreset(...)` stamps the field onto the caller's `IndicatorSettings`. `[style]` test cases extended on all 5 presets + the ApplyPreset round-trip case + the Free baseline case (verifies a DayTrading→Free round-trip clears `volumeProfile` back to `false`). 287 cases / 1322 assertions pass; build clean, all 275 ctest tests pass. Live IB smoke-test deferred (manual).

- [x] (unplanned, 2026-05-08) — **Stale-bar contamination: stream-active gates + histId/extId rotation completion** — Completed the Phase 15 stale-data fixes with two additions: (1) `DrainStyleSwitchQueue` now sets `ce.extStreamActive = false` alongside the extId cancel, closing a micro-window where stale extend completions could leak through; (2) reconnect path in `FinishConnect` now clears `ce.pendingBars.bars`, cancels in-flight extId, and resets `ce.extStreamActive`/`ce.pendingExtBars` before re-subscribing — prevents pre-disconnect bars from merging into reconnected data.

- [x] (unplanned, 2026-05-08) — **`ShouldReplaceHistoricalBars` ratchet + tests** — Extracted the `SetHistoricalData` rejection logic into `core::services::ShouldReplaceHistoricalBars(existingCount, existingSymbol, newSymbol, newCount) → bool` in `ChartAnalysis.h`. Three guards: empty completion on existing data → reject; symbol mismatch (except for fresh charts with empty existing symbol) → reject; data-loss ratchet (existing ≥50, new ≤5) → reject. Wired into `ChartWindow::SetHistoricalData`. `tests/test_chart_analysis.cpp` adds 6 cases / 16 assertions.

- [x] (unplanned, 2026-05-08) — **`PendingBracketStop` moved to `OrderData.h` + default-value test** — Struct moved from `ChartWindow.h` to `core/models/OrderData.h` so it can be unit-tested. `ChartWindow.h` now aliases `using PendingBracketStop = core::PendingBracketStop;`. `tests/test_models.cpp` adds `[bracket][defaults]` test covering all 7 fields.

- [x] (unplanned, 2026-05-08) — **Futures market health BID/ASK fix** — `ChartWindow::OnFuturesTick` was treating BID (field 1) and ASK (field 2) as equivalent to LAST (field 4) for the displayed price. For /NQ with a ~10-point spread, the values oscillated between bid/ask/last, showing different prices on different charts. Fix: only LAST (field 4) updates the displayed price. `DrawFuturesItem` now shows price-only when prevClose hasn't arrived (avoids bogus `+29158.75 (0.00%)`).

- [x] (unplanned, 2026-05-08) — **Group system: 4→10 groups + out-of-bounds crash fix** — `kNumGroups` raised from 4 to 10 in `WindowGroup.h`, matching `kMaxMultiWin`. `Spawn*` functions wrap with `(idx % kNumGroups) + 1`. `BroadcastGroupSymbol` upper-bound check added. GDB backtrace revealed segfault at `BroadcastGroupSymbol(groupId=5)` accessing `g_groups[4]` past end of 4-element array, corrupting `g_selectedAccount`'s string buffer. `DrawGroupPicker` popup now dynamically shows G1–G10. TWS display group sync still guards `groupId <= 4`.

- [x] (unplanned, 2026-05-08) — **Bracket after-hours guard** — During extended hours, IB does not trigger STOP orders. Bracket submission now detects session via `BarSession(std::time(nullptr))`. Outside RTH: confirmation popup shows orange warning; stop type auto-switches from STP to STP LMT; limit price computed with 0.1% offset rounded to penny grid via `RoundToTick` (prevents IB error 110); `outsideRth=false` on stop leg, `true` on TP leg. During RTH, behavior unchanged. `core::PendingBracketStop` extended with `outsideRth`/`useStopLmt` bool fields.

- [x] (unplanned, 2026-05-08) — **TradingWindow DOM: click-to-trade on price, last-price highlight, legend** — Click-to-trade moved from full-row `MouseClicked[0]` to proper `InvisibleButton` overlaid on price column with `PushID(rowSeq++)/PopID()` (fixes ID conflict with multi-venue L2). `m_lastPrice` updated from `OnTick`/`OnTickByTick`, DOM row within ±$0.005 renders in gold with `*` suffix. Ladder legend (green=Bid depth, red=Ask depth, blue=Executed volume) added below submit button. `OnFuturesTick` no longer accepts BID/ASK for price display.

- [x] (unplanned, 2026-05-08) — **Chart sub-plot splitters + legend toggle** — Two draggable splitter bars (TradingWindow-style: grey→white-grey `AddRectFilled`, ↕ cursor, `ImGuiButtonFlags_MouseButtonLeft`, 5px, std::clamp) between Price↔Volume (adjusts `m_volumeHeightRatio` 5%–50%) and Volume↔RSI (adjusts `m_rsiHeightRatio` 5%–40%). Heights pre-computed in `DrawCandleChart()` and stored in `m_cachedVolumeH`/`m_cachedRsiH`. "Legend" checkbox in toolbar toggles `ImPlotFlags_NoLegend` on the main price chart.

- [x] (unplanned, 2026-05-09) — **Custom title bar made non-dockable** — `RenderCustomTitleBar()`'s `##titlebar` `Begin()` call was missing `ImGuiWindowFlags_NoDocking`, so the IBKR TRADING TERMINAL header at the top of the main window could be picked up by ImGui's drag-to-dock logic and docked into the dockspace beneath it. Added the flag alongside the existing `NoDecoration | NoMove | NoScrollbar | NoSavedSettings | NoBringToFrontOnFocus | NoNav` set. Build clean.

- [x] (unplanned, 2026-05-09) — **Edge-resize spurious start during docking drag** — Follow-up to the multi-viewport docking fix below. When a floating viewport was dragged toward a screen edge, the OS/window manager clamps the floating window at the edge while the cursor keeps moving — the cursor then exits the floating viewport and lands on the main app's edge zone. `HandleWindowResize` (`main.cpp:3383`) was guarding the start-of-resize on `IsMouseDown(Left)`, which is true throughout a drag, not only on the click frame. So the function would interpret "LMB still held + cursor now in edge zone" as a fresh resize gesture, set `s_resizing=true`, and start calling `glfwSetWindowPos`/`glfwSetWindowSize` on the main window every frame — the dockspace then shrinks/grows under the cursor, the drop-target rectangles slide out from where the user is aiming, and the window is hard to drop. **Fix**: split the LMB read into `lmb = IsMouseDown` (used for the on-release reset of `s_resizing`/`s_edge`) and `lmbClicked = IsMouseClicked` (used as the start-resize gate). A new resize can only kick off on the click frame, never mid-drag from an unrelated LMB hold. Existing edge-resize behaviour is preserved (clicking on an edge still works) because `IsMouseClicked` fires on that frame; subsequent frames keep resizing through the `s_resizing=true` path. Build clean.

- [x] (unplanned, 2026-05-11) — **Bracket STP/STP LMT outsideRth fix + IB hold-reason plumbing** — User report: after-hours bracket placed via ChartWindow showed the STP LMT leg in IB's Open Orders panel but the stop never triggered during pre-market price moves. Two coupled root causes addressed:

  1. **Bracket stop leg honoured `outsideRth=false` even when the bracket itself was placed outside RTH** (`main.cpp` `onFillReceived` bracket handler, line 2719). The original code hardcoded `stop.outsideRth = false` with the comment "stop condition only triggers during RTH regardless" — this was wrong. For stocks with extended-hours trading IB *does* evaluate stop triggers in pre/after-market, but only when the flag is set on the order. With it false IB parked the STP LMT until the next RTH open, leaving the position unguarded for the entire ext-hours session. **Fix**: changed to `stop.outsideRth = p.outsideRth;` — `PendingBracketStop.outsideRth` is already set to `true` outside RTH and `false` during RTH by both bracket fire sites in `ChartWindow.cpp` (popup confirm path line 2423, transmit-instantly path line 3232). The TP leg already used `p.outsideRth` (line 2740) so this only required the stop-leg flip.

  2. **No UI surface for IB's "this order is being held" warnings.** IB emits `error()` callbacks with informational codes (399 = order message warning, 404 = held until market open, 2109 = outside-RTH attribute ignored, 2148 = order held: routed but not yet eligible, 10311 = order has constraint but not rejected) when an order is accepted but parked. Previously these arrived at `main.cpp`'s `onError` lambda and either got swallowed (no order found) or — for known orderIds — were treated as rejections (`status = Rejected` + `rejectReason = msg`), which was visibly wrong because the order was still live in IB's blotter. **Fix**: added `core::Order::holdReason` (informational warning text; distinct from `rejectReason`) and `core::services::PendingOrderLine::holdReason`. Routed the five hold-warning codes through a new branch at the top of `onError` that stamps `g_liveOrders[id].holdReason`, broadcasts to `OrdersWindow::OnOpenOrder` (which now merges non-empty `holdReason` into existing records — see `OrdersWindow.cpp:OnOpenOrder` change), calls `UpdateAllChartPendingOrders()` so the chart overlay picks it up, fires a Warning-severity notification, and `return`s before the rejection path runs. `PendingOrderLine` propagation added in `main.cpp::UpdateChartPendingOrders`.

  UI surface:
   - **OrdersWindow** status column (`DrawOrderRow` col 13): when `!holdReason.empty() && !IsTerminal(status)`, appends a yellow `HELD` chip after the status text with a hover tooltip showing the full `[code] message`. Cleared automatically once the order transitions to Filled/Cancelled/Rejected.
   - **ChartWindow pending-order overlay** (`drawOrderLeg`): held orders override the leg's normal side colour (blue for BUY, red for SELL) and the aux-leg orange with an amber palette (line `IM_COL32(220,170,40,210)`, label bg `IM_COL32(90,60,0,255)`); the row label gets a ` ⚠ HELD ` suffix on the main leg only (aux is the limit twin of the same order and would just duplicate the tag). The suffix is appended once at the end of the label-build pipeline so it survives the existing dragging / P&L rebuilds.
   - **TradingWindow** blotter intentionally not wired — its `m_openOrders` only tracks locally-submitted orders, so the bracket case (where stop/TP legs are submitted by `main.cpp` on entry fill) wouldn't surface there anyway. OrdersWindow is the global view.

  `tests/test_models.cpp` already asserts the new `Order::holdReason` defaults (covered by the existing `o.rejectReason.empty()` assertion sibling — no test edit needed since `holdReason` is just another `std::string` defaulting to empty). Build clean; 311/311 ctest tests pass. Live IB smoke-test deferred (manual): place an after-hours bracket on a liquid stock and confirm (a) STP LMT carries `outsideRth=true` in IB's API logs, (b) ext-hours triggers fire when price crosses the stop, (c) when IB still holds the order (futures or non-eligible stock), the OrdersWindow row shows a yellow `HELD` chip and the chart leg goes amber with `⚠ HELD`.

  **Follow-up (same session): notifications for Working / Working-Held transitions.** Per user request the toast/sound stack now fires when an order goes live, not just when it fills, rejects, or cancels. Added two events to `core::services::NotificationEvent` (appended after `Test` to preserve existing integer values for any persisted state): `OrderWorking` and `OrderHeld`. Matching `kEventMeta` rows added in `NotificationService.cpp` (`"order_working"` / `"order_held"`). `tools/gen_tones.cpp` extended with two new tone generators (`buildOrderWorking` — short sine ping at 720 Hz, neutral; `buildOrderHeld` — two-tone descending 540→420 Hz, "warning-but-not-error" cadence). In `main.cpp::onOrderStatusChanged` the lambda now snapshots the previous `status` from `g_liveOrders` before overwriting it; when the transition is **Pending → Working** AND `g_liveOrders[orderId]` exists, fires `OrderWorking` (Info severity, body `"<sym> <type> <qty> @ live"`) — or `OrderHeld` (Warning severity, body includes `holdReason`) when `holdReason` is already populated. Dedupe-by-prev-state means repeat `Submitted`/`PreSubmitted` updates (price modifies, OCA group changes, partial-fill re-emit) don't re-toast. The `onError` hold-warning path was also switched from emitting `IbError` to `OrderHeld` so the toast event matches what the row chip shows and the per-event mute/sound knobs line up. Missing WAVs degrade gracefully (`ma_engine_play_sound` returns non-success and the audio backend just logs to stderr); regenerate via `./build/tools/gen_tones --force assets/sounds/tones/`. Build clean; 311/311 tests pass.

  **Follow-up (same session): duplicate "IB error 202" toast on cancel.** User report: every cancel raised a second Error-severity toast titled `"IB error 202"` with body `"Order Canceled - Reason: -"` on top of the expected `"Order cancelled"` Warning toast. Root cause: IB emits both `orderStatus(Cancelled)` AND `error(code=202, "Order Canceled - Reason: ...")` for every cancel. The orderStatus path already fires `OrderCancelled` (with `g_userCancelled` dedup so a user-initiated cancel stays quiet); the curated IB-error allowlist in `onError` then also surfaced code 202 as a generic `IbError` toast — that's the duplicate. The `alreadyRejected` guard only checked `OrderStatus::Rejected`, not `Cancelled`. Fix in `main.cpp::onError`: (a) removed `code == 202` from the surface allowlist with a comment explaining why (the orderStatus path is the authoritative cancel notification, and 202 carries no extra info); (b) widened the dedup guard from `alreadyRejected` to `alreadyHandled` covering both `Rejected` and `Cancelled` terminal states, so any remaining allowlist code (110/201/321/354/10148/10149) that arrives after a cancel/reject also stays quiet. The 10148/10149 codes are still filtered upstream in `IBKRClient::error` and shouldn't reach this path, but the guard is now correct if they ever did. Build clean; 311/311 tests pass.

  **Follow-up (same session): user-initiated cancels were silent.** After dropping code 202 from the IbError surface, the user reported the `OrderCancelled` toast wasn't firing on user-initiated cancels — they only saw it before because the (now-removed) `IB error 202` toast happened to fire. Root cause: the existing `onOrderStatusChanged` cancel-toast block had a `g_userCancelled` dedup set that deliberately suppressed the toast when the user clicked Cancel themselves (assumption was "user knows they cancelled, no need to toast"). Combined with the 202 removal that left every user-initiated cancel completely silent. Fix: removed the `g_userCancelled` dedup entirely. Three cancel-button handlers in `main.cpp` (ChartWindow's `OnCancelOrder` at line ~1146, TradingWindow's `OnOrderCancel` at line ~1205, OrdersWindow's `OnCancelOrder` at line ~1870) no longer `.insert(orderId)`; the static declaration at line 147 is gone; the suppression check in the cancel-toast block is gone. Every `orderStatus(Cancelled)` now fires `OrderCancelled` (Warning severity, body `"<sym> <type>"`) regardless of origin — the toast acts as confirmation that IB actually processed the cancel request, which is what the user wants. Build clean; 311/311 tests pass.

  **Follow-up (same session): OrderWorking / OrderHeld toasts never fired.** User report: tone, voice, and toast for the new working/held events weren't firing on any order placement. Root cause: the transition check in `onOrderStatusChanged` was `prevStatus == Pending && status == Working`, but IB *always* fires `openOrder` (status `Submitted` → parsed as `Working`) **before** `orderStatusChanged`. The main.cpp `onOpenOrder` lambda did `g_liveOrders[order.orderId] = order;` which clobbered the locally-set `Pending` to `Working`, so by the time `onOrderStatusChanged` snapshot ran, `prevStatus` was already `Working` and the transition check could never match. Secondary failure mode: on connect, `reqAllOpenOrders` fans out `onOpenOrder` for every existing IB order — even if we'd fired on `onOpenOrder` directly, we'd toast every pre-existing order every reconnect.

  **Fix**: replaced the prev-status check with a `g_pendingLocalAccept` set tracking orderIds that we've just placed locally and haven't yet observed accepted at IB. Set declared at line ~148 (placement chosen so it sits next to `g_NotificationService`). New static helper `MaybeNotifyOrderAccepted(int orderId)` fires the `OrderWorking` (Info) or `OrderHeld` (Warning, when `holdReason` already populated) toast the first time the order is observed in `Working` or `PartialFill` status; idempotent via the set membership check + erase-on-fire. Wired into both `onOpenOrder` (so we don't miss IB's first ack) and `onOrderStatusChanged` (so we still toast if `orderStatus` somehow arrives before `openOrder`). Four order-submission sites now insert into the set right before `PlaceOrder()`: ChartWindow `OnOrderSubmit` (`main.cpp` line ~1144), TradingWindow `OnOrderSubmit` (line ~1200), bracket STP leg in `onFillReceived` (line ~2805), bracket TP leg (line ~2826). `onOrderStatusChanged` also erases the id from the set on terminal status (Filled / Cancelled / Rejected) so an instantly-rejected order doesn't leak the slot. `OnModifyOrder` does NOT insert (it's a modification of an existing live order, not a new submission). On connect, `g_pendingLocalAccept` is empty, so the `onOpenOrder` fan-out from `reqAllOpenOrders` correctly toasts nothing — pre-existing orders stay quiet. If IB sends `error(code=404, "held until open")` between `openOrder` and `orderStatusChanged`, `holdReason` is set first → `MaybeNotifyOrderAccepted` then fires `OrderHeld` instead of `OrderWorking`. If the error arrives *after* the accept toast (rare but possible), the held-side error path in `onError` still fires its own `OrderHeld` Warning toast, so the user always sees the held state surface at least once. Build clean; 311/311 tests pass.

  **Follow-up (same session): tone + voice WAVs missed by initial fix.** User reported toast now firing but tone and voice silent. Root cause: the `Notify()` call was correct, but the asset files referenced by the new events (`assets/sounds/tones/order_working.wav` / `order_held.wav` and the matching `voice/` paths) didn't exist on disk. miniaudio's `ma_engine_play_sound` returns non-success on missing files and just logs to stderr — so toast appeared but audio was silent. Generated all four WAVs: (a) re-enabled `IBKR_BUILD_TOOLS=ON`, built the updated `gen_tones` target (now 13 entries including `buildOrderWorking` / `buildOrderHeld`), ran it against `assets/sounds/tones/` — wrote the two missing files, skipped the 11 existing committed ones. (b) Added `order_working | Order working` and `order_held | Order held` to `tools/voice_phrases.txt` (single source of truth keyed off `EventName()`); ran `./tools/gen_voice.sh` (piper + sox pipeline) — wrote the two missing voice files. Both directories now contain 13 WAVs each (11 original + 2 new). `tools/gen_voice.sh` header comment updated to drop the hardcoded "11" count. WAV files are committed alongside the source change so other developers don't have to regenerate.

  **Follow-up (same session): ship sounds with the release artifact.** User report: "is CI prepared to ship voices and etc with the executable?" — diagnosis: no, three gaps. (a) All three platform jobs in `.github/workflows/build.yml` uploaded only `build/ibkr-trading-app` (or `.exe`), no assets dir — a downloaded artifact got a lone binary with no sound files. (b) `CMakeLists.txt` had `install(TARGETS ibkr-trading-app RUNTIME DESTINATION bin)` but no companion `install(DIRECTORY assets …)` — `cmake --install` wouldn't help either. (c) The runtime asset resolver in `main.cpp` used `/proc/self/exe` unconditionally, which only exists on Linux — on macOS / Windows the canonical-path call threw and the resolver fell through to `current_path() / "assets" / "sounds"`, breaking audio for any user who launched the binary from anywhere other than its own directory.

  Fixes:
  - **Cross-platform exe-dir lookup** in `main.cpp` notification-init block: `GetModuleFileNameW(nullptr, buf, 32768)` on Windows (32K-wide for long-path safety), two-call `_NSGetExecutablePath(nullptr, &bufSize)` size-query + alloc on macOS, `canonical("/proc/self/exe")` retained for Linux/BSD-with-procfs. Falls through to empty path on failure → resolver only tries CWD. Platform-conditional `#include <windows.h>` / `#include <mach-o/dyld.h>` added near the top of the include block.
  - **CMake install layout** at `CMakeLists.txt:342`: `RUNTIME DESTINATION` changed from `bin` to `.` so the binary sits at the install-prefix root, with `install(DIRECTORY assets DESTINATION .)` placing `assets/sounds/{tones,voice}/*.wav` as a sibling. The first resolver candidate (`<exeDir>/assets/sounds`) then hits directly — verified locally by `cmake --install build --prefix /tmp/ibkr-dist-test` followed by running the installed binary, which logged `[notify] assets: /tmp/ibkr-dist-test/assets/sounds` as expected.
  - **CI workflow** at `.github/workflows/build.yml`: added an `Install (binary + assets/) to dist/` step after `Run tests` for all three platform jobs (Windows uses `--config Release` because MSVC is a multi-config generator). The `upload-artifact` step changed from `path: build/ibkr-trading-app` (single file) to `path: dist/` (directory) for all three platforms. Users now download a single zip with the binary at the root and `assets/sounds/...` as a sibling — no setup or PATH/CWD adjustments needed for tone + voice playback to work out of the box. The `sanitize-linux` job is unchanged (doesn't ship).

  Docs: `.claude/rules/build.md` gains an "Install / Shipping Layout" section explaining the install rules + CI release pipeline; `.claude/rules/testing.md` CI Jobs table updated with the install/upload columns and a note about self-contained release artifacts. Build clean; 311/311 tests pass.

- [x] (unplanned, 2026-05-12) — **Overnight session shading visually distinct from Pre/After-Hours on ChartWindow** — `DrawSessionBands` (`ChartWindow.cpp`) had PreMarket `(40,80,140,38)` and Overnight `(80,40,140,38)` — both dark blue-purple at ~15% alpha — which blended into the same band on dark chart backgrounds, so users couldn't tell where the after-hours session ended and the overnight quiet period began. Hues moved to non-overlapping families: PreMarket → cleaner blue `(40,110,210,50)`, AfterHours → cleaner orange `(210,130,40,50)`, Overnight → dim charcoal-grey `(60,60,75,90)` with slightly higher alpha so the "lights out" band reads as a darker, neutral block instead of a muddy purple. Legend swatches updated to match (full alpha) so the legend dot for each session matches its band hue. Equity charts rarely contain overnight bars (IB filters them at the source unless ext-hours requested), but on futures (/ES, /NQ) where Globex runs through the night, the band now reads correctly. Build clean.

- [x] (unplanned, 2026-05-12) — **TradingWindow DOM S/R labels now respect live price** — On the order book, `R` / `S` tags came from `m_supportPrices` / `m_resistancePrices` which are computed against the chart's last close. Once the live tape moved through one of those levels, a row above the live price could still render as `S` (or vice versa), so the tags no longer matched the ladder's price ordering. Fix in `TradingWindow.cpp` `DrawOrderBook` `srTag` lambda: collapse the two-pass iteration into a single nearest-level search (smallest `|price - level|` within `tol`), then classify by position relative to a live `refPrice` (preferring `m_lastPrice`, then `m_midPrice`, then `(m_nbboBid + m_nbboAsk)/2`) — `level ≥ refPrice → "R"`, `level < refPrice → "S"`. When no live reference exists yet (fresh symbol switch before the first tick), falls back to the original "source list wins" behaviour. Build clean.

- [x] (unplanned, 2026-05-12) — **Futures chart candles disappear after pan-left history extend** — User report: "futures on chart window — data of the candles disappears suddenly and then continues printing again new candles." Root cause: `ChartWindow::PrependHistoricalData` (`ChartWindow.cpp:316`) shifts `m_xMin` / `m_xMax` right by the **raw** count of older bars returned by IB, but `RebuildFlatArrays()` (called immediately after the merge) then drops bars that fall in filtered sessions (Overnight when `m_showOvernight=false`; anything non-Regular when `m_useRTH=true`). For stocks during RTH the filter discards ~0 bars and the bug is invisible; for /ES intraday with `useRTH=false` + `showOvernight=false` the filter drops the entire 20:00-04:00 ET Overnight block (~8 hours / trading day). With several days of pan-left data that easily means hundreds of dropped bars. The over-shift pushed every previously-visible candle off-screen to the left ("candles disappear suddenly"); new live bars continued to land at the actual filtered tail but couldn't trigger `UpdateLiveBar`'s `newIdx >= m_xMax - 0.5` auto-scroll until enough of them accumulated to close the over-shift gap, at which point the view finally snapped to the new tail ("continues printing again new candles"). **Fix**: snapshot `m_idxs.size()` before the rebuild, compare to size after, shift by the delta — `filteredPrependCount = filteredAfter - filteredBefore`. The shift now matches the actual change in the filtered-array indexing so previously-visible candles stay anchored at their on-screen position regardless of how aggressively the session filter trims the merged bars. Stderr diagnostic prints when `filteredPrependCount != rawPrependCount` so any future regression is visible in logs. Build clean.

- [x] (unplanned, 2026-05-13) — **Clean cancel-all-subscriptions before IB Gateway disconnect.** User report: IB Gateway logs `[ERR] Can't write, socket client{1} is closing` after disconnecting / closing the app. Symptom is benign during the session (everything works normally — IB Gateway cleans up server-side state when the TCP socket drops) but the noise pollutes logs and can mask real errors. Root cause: both shutdown paths (`Disconnect()` menu click and the main-loop cleanup at app exit) called `g_IBClient->Disconnect()` (which stops the send thread + calls `eDisconnect()`) without first cancelling the per-instance subscriptions held by chart / trading / watchlist / WSH-calendar windows and the four `/ES` + `/NQ` futures market-health feeds. IB Gateway had queued outbound depth / market-data ticks for those still-active reqIds, tried to write them to our closing socket, and logged the failure. Account-level subscriptions (`ReqAccountUpdates(false)`, `CancelPnL`, `CancelPnLSingle`) were already explicitly cancelled, but per-window streams weren't. **Fix**: new `CancelAllSubscriptions()` helper in `main.cpp` (next to `DestroyTradingWindows`) walks every entry vector and queues cancels: `ChartEntry → CancelMarketData(mktId)` + `CancelHistoricalData(histId)` + `CancelHistoricalData(extId)` (only if `extStreamActive`); `TradingEntry → CancelMarketData(mktId)` + `CancelMktDepth(depthId, useL2())` + `CancelTickByTickData(tickId)`; loop 140–143 for the four futures market-health feeds; calls existing `WatchlistWindow::CancelAll()` on every entry and `WshCalendarWindow::CancelAll()`. Called from both `Disconnect()` (before the account-level cancels) and the app-exit cleanup block (before `g_IBClient->Disconnect()`). The send thread drains the queued cancels before `eDisconnect()` closes the socket, so IB Gateway sees orderly per-subscription cancels rather than a slammed TCP close with pending writes. Build clean.

- [x] (unplanned, 2026-05-13) — **TradingWindow DOM "Levels" dropdown ignored — only 25 rows render regardless of selection.** User report: "trading window I can't see the full levels — I can only see 25 levels on bid and 25 on ask but levels on the dropdown are assigned to 300." Root cause: `TradingWindow::setNumDepthRows()` (`TradingWindow.cpp:294`) was firing `OnDepthModeChanged(m_useL2)` to re-subscribe with the new row count. That callback is wired in `main.cpp` to cancel with `!useL2` (`main.cpp:1281`) — correct logic for the L1↔L2 toggle path (where `m_useL2` was just flipped, so `!useL2` gives the OLD mode's `isSmartDepth` flag). But `setNumDepthRows` doesn't flip the mode, so `!useL2` is the WRONG `isSmartDepth` flag — `cancelMktDepth(reqId, !useL2)` doesn't match the active subscription's flag, IB silently drops it, and the new `ReqMktDepth(numRows=300)` collides with the still-alive 25-row subscription on the same reqId. The new request is rejected and the original 25-row stream keeps flowing. **Fix**: split the callbacks. Added `std::function<void()> OnDepthRowsChanged` to `TradingWindow.h`; `setNumDepthRows()` now fires `OnDepthRowsChanged()` instead. The new lambda in `main.cpp` cancels with the **current** `useL2` (no flip) and re-subscribes with the new row count, so IB cleanly drops the old subscription and the user sees the full 300 levels. The toggle path (`OnDepthModeChanged`) is unchanged. Build clean; live IB smoke-test deferred (manual). 311/311 tests pass.

- [x] (unplanned, 2026-05-13) — **Futures chart candles disappear on live bar append** (follow-up to the 2026-05-12 pan-left fix, same root pathology in a different code path). User report: "futures chart window dissappear the data randomly in some moment and a new candle appears normally again — only happening with /ES and /NQ." The 2026-05-12 entry above fixed `PrependHistoricalData` but missed `UpdateLiveBar` (`ChartWindow.cpp:396`). `RebuildFlatArrays()` builds `m_idxs` as a **sequential filtered index** (`idx++` only on bars that pass the session filter) — for /ES futures with `useRTH=false` + `showOvernight=false` it drops the ~8-hour Overnight block per trading day, so the raw `m_series.bars.size()` is much larger than the filtered count. `UpdateLiveBar`'s new-bar branch was pushing `(n - 1)` to `m_idxs` where `n = m_series.bars.size()` (raw count), creating a huge gap in `m_idxs` (e.g. `[0, 1, ..., k-1, n-1]` with `n >> k`). The chart plots candles at those X coordinates, the auto-scroll `m_xMax = newIdx + 1` / `m_xMin = m_xMax - span` shifts the view to `[n-span, n]` — every previously-visible candle in `[k-span..k-1]` slides off-screen ("candles disappear randomly") and only the lone new bar at index `n-1` renders. The next full `RebuildFlatArrays` triggered by zoom, pan, or settings toggle renormalises the indices, candles snap back ("new candle appears normally again"). For stocks during RTH the filter drops ~0 bars and the bug is invisible. **Fix**: push `(double)m_idxs.size()` instead of `(n - 1)` — matches the sequential filtered indexing `RebuildFlatArrays` uses. `EnsureTodayBar` (line 459) already does the right thing (uses `m_xs.size()`, which equals the filtered count). Build clean; live IB smoke-test on /ES + /NQ during a session with several days of intraday data deferred (manual).

## Phase 17: Comprehensive State Persistence

Plan at `.claude/plans/state-persistence.md`. Goal: when the user shuts the app down and starts it again, every UI configuration (window layout, indicator toggles, auto-analysis settings, setup settings, L2/L1 mode, ladder rows, scanner filters, font size, etc.) comes back — not just content (watchlists, chart symbols, replay state) like the pre-Phase-17 era.

- [x] **Task #78** — `state-io.h` shared persistence helpers + tests (Task 1 of the plan, 2026-05-13) — `src/core/services/state-io.h` is a header-only library exposing `EnsureConfigDir()` (cross-platform `~/.config/ibkr-trading-app` resolution with `USERPROFILE` fallback on Windows), `ConfigFilePath(filename)`, `AtomicWriteText(path, contents)` (writes `<path>.tmp` then `std::filesystem::rename` over `<path>`; copy+remove fallback for cross-device-rename edge cases), `ReadTextFile(path, &exists)` (sets `*exists=false` for missing files — first launch isn't an error), `ParseStateBlocks(contents)` / `FormatStateBlocks(blocks)` (line-based parser/formatter for the established `INSTANCE:N + KEY:value` format used by `watchlists.cfg` / `chart-modes.cfg` / `replay-windows.cfg`), and typed accessors `GetBool/GetInt/GetDouble/GetString(block, key, dflt, [lo, hi])` with range clamping + NaN/Inf rejection. Comments (`#…`), blank lines, and malformed lines (no colon) are skipped; values containing colons round-trip (parser splits on first colon only — `BASE_URL:https://api.anthropic.com/v1` works). Keys sorted alphabetically per block in `FormatStateBlocks` for deterministic diffs. No IB API / ImGui dependency. `tests/test_state_io.cpp` adds 19 cases / 77 assertions under the `[state-io]` tag: parser edge cases (empty / comment-only / blank-line / single block with no INSTANCE / multiple INSTANCE blocks / comments + blanks interspersed / malformed-line skipping / colon-in-value preserved / whitespace trim / bad INSTANCE value → -1), `Format → Parse` round-trip with mixed-type fields, typed-accessor coverage (bool variants 1/0/true/false/yes/no, int parse/range, double NaN/Inf rejection, string defaults), filesystem helpers via a per-test `HomeOverride` RAII fixture that redirects `$HOME` to a temp dir and cleans up after. `tests-core` overall 311 cases / 1503 assertions; build clean.

- [x] **Task #83** — `scanner-settings.cfg` (Task 6 of the plan, 2026-05-13) — Per-ScannerWindow UI settings persistence covering asset class (Stocks/Indexes/ETFs/Futures), preset index into `kPresets[10]` (Top Gainers / Top Losers / Volume Leaders / Most Active / New 52-Wk Highs / New 52-Wk Lows / RSI Overbought / RSI Oversold / Near Earnings / Custom), filter bar expanded flag, all `ScanFilter` numeric ranges (price/%chg/volume/mktCap/RSI min+max), string filters (sector, exchange), filter-input char buffers (persisted alongside the parsed ranges so the input fields look identical across restart — accounts for the case where the user typed something valid that hasn't yet been applied to the range, or typed something invalid that the range parser ignored), 14 column-visibility toggles, sort column (clamped to the 16-value `ScanColumn` enum) + direction, and auto-refresh settings (toggle + 5–3600s interval clamp). `ScannerWindow.h` forward-declares `core::services::StateBlock` and adds public `SerializeSettings(StateBlock&) const` / `ApplySettings(const StateBlock&)`. All numeric fields clamped on apply: prices `[0, 1e9]`, %chg `[-1000, 1000]`, volumes `[0, 1e12]`, mkt cap `[0, 1e9]`, RSI `[0, 100]`, preset idx `[0, kNumPresets-1]`, sort col `[0, 15]`, refresh interval `[5, 3600]`. `ScannerWindow.cpp` includes `core/services/state-io.h` and implements both methods right after `getPresetLabel`. main.cpp gains `g_lastScannerSettingsHash` + `BuildScannerSettingsText` / `SaveScannerSettingsFile` / `LoadScannerSettingsFromFile` using the same hash-diff pattern as Tasks #81/#82. Per-second flush in `RenderTradingUI` (after trading-settings); sync flush in `DestroyTradingWindows`; load in `FinishConnect(false)` immediately after `LoadTradingSettingsFromFile`. No scan side effects on apply — `RunScan` is user-initiated; the user clicking "Scan" picks up the restored asset-class + preset + filter ranges. Build clean; 311/311 tests pass.

- [x] **Task #84** — `singleton-settings.cfg` (Task 8 of the plan, 2026-05-14) — Per-singleton-window UI settings persistence covering three windows in a single file: **Portfolio** (sort column clamped to `PositionColumn` 0–12, sort ascending, 7 column-visibility toggles for Description/AvgCost/CostBasis/RealP&L/DayP&L/DayChg/Weight, trade-history filter symbol buffer; `SortPositions()` called on apply so the restored sort takes effect immediately), **Orders** (history-tab filter symbol buffer, filter side 0–2, filter date buffer), **WshCalendar** (filter symbol, date-from/to strings, filter type 0–4, filter importance 0–3, sort column 0–4, sort ascending). Active-tab state on Portfolio and Orders is deliberately NOT included — both use ImGui `TabItem` which ImGui's `imgui.ini` already persists via the stable `io.IniFilename` path wired in Task #79 (confirmed during Task 7 investigation). Calendar-picker nav state on WshCalendar also excluded (ephemeral; closes between sessions). `state-io.h` extended: `StateBlock` gains `std::string windowName` field; `ParseStateBlocks` treats `WINDOW:<name>` lines as block delimiters (flushes the current block, sets `windowName`) alongside the existing `INSTANCE:<n>` delimiter; `FormatStateBlocks` emits `WINDOW:<name>` for blocks with non-empty `windowName` (takes precedence over `INSTANCE:<n>`). `tests/test_state_io.cpp` extended with 3 new cases / 22 assertions: `WINDOW:name` single-block parsing, multiple `WINDOW` blocks, and `INSTANCE` + `WINDOW` intermixed; the round-trip test now includes a `WINDOW:portfolio` block alongside `INSTANCE:0`/`INSTANCE:1` blocks. All three windows (`PortfolioWindow`, `OrdersWindow`, `WshCalendarWindow`) forward-declare `core::services::StateBlock`, add public `SerializeSettings`/`ApplySettings` methods, and include `core/services/state-io.h` in their .cpp files. main.cpp gains `g_lastSingletonSettingsHash` + `BuildSingletonSettingsText` / `SaveSingletonSettingsFile` / `LoadSingletonSettingsFromFile` using the same hash-diff pattern. Per-second flush in `RenderTradingUI` (after scanner-settings); sync flush in `DestroyTradingWindows` (after scanner-settings); load in `FinishConnect(false)` immediately after `LoadScannerSettingsFromFile`. Build clean; 314/314 tests pass (1525 assertions).

- [x] **Task #85** — Dirty-flag flush wiring (Task 9 of the plan, 2026-05-14) — Verified all save/load hooks across the seven `.cfg` files + `imgui.ini`. Each `Save*File()` uses hash-diff gating (`std::hash<std::string>{}(text)` vs last-written hash) so the per-second `RenderTradingUI` flushes are no-ops when nothing changed — no per-window dirty-flag plumbing needed across the 40+ toolbar/popup mutation sites. Per-second flushes: chart-settings, trading-settings, scanner-settings, singleton-settings (hash-diff'd) + chart-modes, watchlists, replay-windows (dirty-gated). Sync flush in `DestroyTradingWindows`: all seven files written before entries are cleared. Immediate save: app-prefs on every Settings UI change (font, default style, TWS sync toggle). Load order in `FinishConnect(false)`: watchlists → chart-modes → chart-settings → trading-settings → scanner-settings → singleton-settings → replay-windows → account data fan-out. `imgui.ini` via `io.IniFilename` set once in `main()` (Task #79) — ImGui handles its own flushing. Build clean, 314/314 tests pass.

- [x] (unplanned, 2026-09-01) — **News + WSH Calendar closed-state now persists across restart** — User report (live Linux + Windows): "I close News and WSH Calendar windows but they reload every time I restart the app." Root cause: window open/closed state (`m_open`) was never persisted for these two — both default `m_open = true` and are recreated fresh on every connect (`CreateTradingWindows()` unconditionally does `SpawnNewsWindow(0)` + `new WshCalendarWindow`). Task #86's closed-window guard only covered chart/trading/scanner/replay (whose per-instance `.cfg` save builders skip `!win->open()` entries so a closed instance doesn't respawn); News and WSH had no visibility persistence at all. Fix — **WSH** (true singleton): added `WSH_OPEN` to `WshCalendarWindow::SerializeSettings`/`ApplySettings`, so it rides the existing `singleton-settings.cfg` WSH block (per-second hash-diff flush + `DestroyTradingWindows` sync flush + `LoadSingletonSettingsFromFile` in `FinishConnect`, all already wired). **News** (multi-instance, but only instance 0 is ever recreated on restart — there is no news restore loop): added a `NEWS_OPEN` field to `app-prefs.cfg`. `main.cpp` gains `g_newsOpenPref` (staged from disk in `LoadAppPrefsFromFile`, applied to `g_newsEntries[0].win->open()` in `FinishConnect` right after `LoadSingletonSettingsFromFile`). `SaveAppPrefsFile` writes the live window's `open()` when it exists, else the staged value; `DestroyTradingWindows` snapshots `g_newsOpenPref` from the live window before deleting it so an exit-after-disconnect still records the close. Missing keys default to open, so upgrading users keep both windows on first launch and only stay-closed after they explicitly close them. Build clean.

- [x] (unplanned, 2026-09-01) — **Blank new chart windows now persist across restart** — User report: opening "+ New Chart" then exiting/restarting lost the chart, while a new Order Book came back (correctly re-assigned G+1). Root cause: chart instances are respawned on restore only by the `chart-modes.cfg` restore, which is **symbol-gated** (`SaveChartModesFile` skips charts with an empty symbol) — so a freshly-opened, still-blank chart at the highest index was never recreated. `LoadTradingSettingsFromFile` / `LoadScannerSettingsFromFile` have a spawn pre-pass (compute `maxInst` from saved blocks, `SpawnXWindow` up to it) but `LoadChartSettingsFromFile` did not — it only applied blocks to already-spawned charts. Fix: added the same spawn pre-pass to `LoadChartSettingsFromFile`; `chart-settings.cfg` has a block for every open chart (not symbol-gated), so the blank chart is now respawned and its settings/group applied. No double-spawn — the `while (maxInst >= size)` loop is a no-op for indices chart-modes already filled. Build clean.

- [x] (unplanned, 2026-09-01) — **News group + Notifications visibility now persist** — News window had no group persistence (it's multi-instance with no per-instance cfg; only instance 0 is recreated on restart) and the Notifications history window (a true singleton created in `main()`, default `m_open=false`) never saved its open state, so opening it and restarting lost it. Both added to `app-prefs.cfg`: `NEWS_GROUP` (staged in `g_newsGroupPref`, applied to `g_newsEntries[0]` in `FinishConnect` beside `NEWS_OPEN`, and snapshotted in `DestroyTradingWindows`) and `NOTIF_OPEN` (staged in `g_notifOpenPref`, applied to `g_NotificationsWindow->open()` right after it's `new`'d in `main()`). `SaveAppPrefsFile` reads the live windows when present, else the staged values; it already fires at app-exit before either window is destroyed. Build clean.

- [x] (unplanned, 2026-09-01) — **Flattened the Windows menu** — removed the intermediate `Windows → IBKR → …` submenu so the window list (Chart / Order Book / Scanner / News / Watchlist / Replay / Orders / Portfolio / WSH Calendar / Notifications + the "+ New" spawners) sits directly under `Windows`. The `ImGuiItemFlags_AutoClosePopups=false` push/pop now wraps the whole `Windows` menu body (previously scoped to the inner IBKR submenu). Build clean.

- [x] (unplanned, 2026-09-01) — **Portfolio window is now a group symbol source** — User request: clicking a position symbol should load that symbol into the chart / order book (DOM) / replay in the same group. `PortfolioWindow` gains a symbol-sync group like the other windows: `m_groupId` (default G1), `setGroupId`/`groupId`, and a `std::function<void(const std::string&)> OnBroadcastSymbol` callback. A `core::DrawGroupPicker(m_groupId, "##port_grp")` renders at the head of the positions-table toolbar (with a tooltip); clicking a position's Symbol `Selectable` fires `OnBroadcastSymbol(symbol)` in addition to setting `m_selectedPos`. `main.cpp` wires the callback in `CreateTradingWindows` to `BroadcastGroupSymbol(g_PortfolioWindow->groupId(), sym)` — which already fans out to chart (`SetSymbol`), trading (`ApplyTradingSymbol` → re-subscribes mkt data + depth), news, and replay (`SetSymbol`) windows in the group, so no new broadcast plumbing was needed. Group id persists via `PORT_GROUP` in the Portfolio block of `singleton-settings.cfg` (clamped `[1, kNumGroups]`). Build clean.

- [x] (unplanned, 2026-09-01) — **Chart / DOM / Replay / Scanner group selection now persists across restart** (follow-up: Portfolio + Watchlist already did, these three reset to G1). Root cause: group was never serialized for these windows, and the two dirty-flag-gated config files (`chart-modes.cfg`, `replay-windows.cfg`) don't flush on a *bare* group change (no symbol/style/load edit sets their dirty flag). Fixes: **Chart** — `GROUP` added to `ChartWindow::SerializeSettings`/`ApplySettings` so it rides the **hash-diff** `chart-settings.cfg` (auto-writes within 1 s of any serialized change; chart-modes was deliberately not used for exactly the dirty-flag reason). **DOM** — `TW_GROUP` added to `TradingWindow::SerializeSettings`/`ApplySettings` (hash-diff `trading-settings.cfg`). **Replay** — `replay-windows.cfg` already saves `GROUP:` and restores it via `setGroupId`, but only flushes on its dirty flag; added a per-frame group-change detector in `RenderTradingUI` (`ReplayEntry::lastGroupId`, seeded to −1 so no spurious connect-time save) that sets `g_replayWindowsDirty` when a replay window's group changes. **Scanner** — `SCAN_GROUP` added to `ScannerWindow::SerializeSettings`/`ApplySettings` (hash-diff `scanner-settings.cfg`). All clamp to `[1, kNumGroups]` on load. Build clean.

- [x] (unplanned, 2026-09-01) — **Skip data requests for unused features** (follow-up to the News/WSH persistence fix). Two gates so a non-entitled or feature-unused session stops issuing dead requests (which otherwise spam IB error 10276 "News feed is not allowed" for WSH and burn request-pacing budget): **(1) WSH Calendar deferred subscription** — `WshCalendarWindow::SubscribeConId` now queues `{conId, symbol}` in `m_pendingSubs` and issues no `reqWshEventData` while `m_open == false`; `FlushPendingSubs()` drains the queue on the closed→open transition detected at the top of `Render()` (`m_open && !m_wasOpen`). A WSH window that's never opened (or restored closed via `WSH_OPEN:0`) issues zero WSH requests; opening it backfills everything seen while hidden. Existing subscriptions are not cancelled on re-close (v1 — dominant win is the never-opened case). **(2) Scanner fundamentals column gate** — `ScannerWindow::wantsFundamentals()` returns `m_showMktCap || m_showPE`; `main.cpp`'s scan-completion handler skips the per-row generic-tick-258 (Reuters fundamental ratios) requests when both columns are hidden, in addition to the existing `g_scannerFundDisabled` (post-10358) gate. **(3) Benign-code log filter** — `main.cpp`'s `onError` no longer prints codes IB sends purely to acknowledge a cancel or an already-torn-down subscription (162 scanner-cancelled, 300 no EId, 310 no depth sub, 365 no scanner sub, 366 no hist query); the handling logic below the print is unchanged, only the stderr line is suppressed so the log stays signal-only. Version bumped to 1.1.15. Build clean.

- [x] **Task #86** — Multi-instance restoration + closed-window fix (2026-05-14) — Two coupled bugs fixed: **(1) Closed windows reappeared on next session** because every save builder (`SaveChartModesFile`, `BuildChartSettingsText`, `BuildTradingSettingsText`, `BuildScannerSettingsText`, replay save) iterated entries with `if (!win) continue` — closed windows (`m_open=false`) were still in the vector and got saved. Added `|| !win->open()` to every save-builder guard so closed windows don't reach disk. **(2) G2/G3 settings not restored because instances weren't spawned.** `CreateTradingWindows()` spawns only instance 0; the bounds check `b.instance >= g_XXXEntries.size()` in all four loaders silently skipped blocks for higher instances. Added pre-pass spawn loops: chart-modes restore computes `maxIdx` from saved blocks and calls `SpawnChartWindow` in a `while` loop to fill the vector; `LoadTradingSettingsFromFile` and `LoadScannerSettingsFromFile` do the same with their respective spawn functions. `restoredCharts` declaration hoisted out of the inner scope (before the spawn block) so the AAPL-seed gate below still sees it. Build clean, 314/314 tests pass.

- [x] **Task #82** — `trading-settings.cfg` (Task 5 of the plan, 2026-05-13) — Per-TradingWindow UI settings persistence: L2 mode toggle, exchange filter (saved by **name** so it survives the dynamic per-symbol smart-component list refresh — saving by index would point at the wrong exchange after the list rebuilds), depth row count, ladder-rows combo index, top-height + book-width splitter ratios, click-to-trade toggle, expand-spread toggle, and order-entry defaults (qty char buffer, side, order type clamped to all 13 `OrderType` variants, TIF, outside-RTH). `TradingWindow.h` forward-declares `core::services::StateBlock` and adds public `SerializeSettings(StateBlock&) const` / `ApplySettings(const StateBlock&)`. **Crucial**: `ApplySettings` sets fields directly (no setter calls like `setNumDepthRows`) so loading before any depth subscription exists doesn't fire `OnDepthRowsChanged` / `OnDepthModeChanged` spuriously — the spurious-cancel race we hit in Task #82-precursor (the depth-rows-fix from earlier this session). All numeric fields clamped on apply: `NUM_DEPTH_ROWS` to `[5, kDepthLevels=300]`, `LADDER_ROWS_IDX` to `[0, 13]`, splitter ratios to `[0.15, 0.85]`, `DEFAULT_TYPE` to `[0, 12]` (13 OrderType variants), `DEFAULT_TIF` to `[0, 6]`. Saved exchange filter name → looked up in current `m_exchangeList`; falls back to index 0 ("All") when name absent (initial load before smart-component fan-out arrives). `LADDER_ROWS_IDX` apply also re-derives `m_ladderRows` from the static `kLadderOptions[]` table to keep the two in sync. `TradingWindow.cpp` includes `core/services/state-io.h` and implements both methods between `setNumDepthRows` and `Render()`. main.cpp gains `g_lastTradingSettingsHash` + `BuildTradingSettingsText` / `SaveTradingSettingsFile` / `LoadTradingSettingsFromFile` using the same hash-diff pattern as Task #81. Per-second flush in `RenderTradingUI` (after the chart-settings flush); sync flush in `DestroyTradingWindows`; load in `FinishConnect(false)` immediately after `LoadChartSettingsFromFile`. No subscription side effects because `TradingWindow` doesn't auto-subscribe on connect — the user-typed-symbol path (`ApplyTradingSymbol`) later reads `numDepthRows()` / `useL2()` and issues the depth subscription with the restored values. Build clean; 311/311 tests pass.

- [x] **Task #81** — `chart-settings.cfg` (Task 4 of the plan, 2026-05-13) — Per-chart UI settings persistence covering every field on `IndicatorSettings` (10 toggles + 7 numeric params: SMA1/2 periods, EMA period, BB period+sigma, RSI period, VP bins), `AutoAnalysisSettings` (9 toggles + 7 params: swingK, trendLookback, donchianLen, maxLevels, minTouches, scanCap, trendChannel), `SetupSettings` (1 master + 6 numeric + 7 confluence + 2 advanced), and the splitter-level fields `m_useRTH` / `m_showOvernight` / `m_showLegend` / `m_volumeHeightRatio` / `m_rsiHeightRatio`. `ChartWindow.h` forward-declares `core::services::StateBlock` (avoids pulling `state-io.h` into every TU that includes `ChartWindow.h`) and adds two public methods `SerializeSettings(StateBlock&) const` / `ApplySettings(const StateBlock&)`. Both pure: no IB calls, no rendering side effects. All numeric fields are clamped on apply via `GetInt`/`GetDouble` bounds so a corrupted file can't break invariants (e.g. `SMA1_PERIOD` clamped to `[2, 500]`, `VP_BINS` to `[10, 200]`, `RR_MIN` to `[1.0, 10.0]`). `ChartWindow.cpp` includes `core/services/state-io.h` and implements both methods at the top of the file (just below `setInstanceId`, before `setTradingStyle`). main.cpp gains `g_lastChartSettingsHash` plus `BuildChartSettingsText()` / `SaveChartSettingsFile()` / `LoadChartSettingsFromFile()`. **Hash-diff persistence**: `SaveChartSettingsFile` formats all chart blocks, computes `std::hash<std::string>{}(text)`, and skips the write entirely when the hash matches the last-written value — so the per-second flush in `RenderTradingUI` is a no-op when nothing changed, eliminating the need for dirty-flag plumbing across the 40+ toolbar/popup mutation sites in `ChartWindow.cpp`. Sync flush in `DestroyTradingWindows` (after the existing chart-modes flush). Load order in `FinishConnect(false)`: `CreateTradingWindows()` → chart-modes restore block (sets style+symbol, fires `ReqChartData` with preset history horizon) → `LoadChartSettingsFromFile()` (layers user customisations on top of preset defaults that `setTradingStyle` just stamped). `m_useRTH` loaded *after* the chart-modes `ReqChartData` issued — the (rare) mismatch where the user's saved useRTH differs from `!isIntraday` just means a few extra bars get filtered at render time, not a correctness bug. `LoadChartSettingsFromFile` also stashes the on-disk hash so the immediately-following per-second flush is a no-op until the user changes something. Build clean; 311/311 tests pass.

- [x] **Task #80** — `app-prefs.cfg` (Task 3 of the plan, 2026-05-13) — Singleton-block persistence file for app-wide UI preferences. Three fields: `FONT_SIZE` (0=Small / 1=Medium / 2=Large), `DEFAULT_TRADING_STYLE` (int enum value 0=Scalping..4=Free), `SYNC_TWS_DISPLAY_GROUPS` (bool). `main.cpp` gains `SaveAppPrefsFile()` / `LoadAppPrefsFromFile()` / `ApplyAppPrefsToStyle()` and a new `g_defaultTradingStyle` global (default `Swing`). Load fires in `main()` immediately after `g_baseStyle = ImGui::GetStyle()` snapshot — before `ImGui_ImplGlfw_InitForVulkan` and the main loop, so the login window renders at the user's preferred font size on first frame. `ApplyAppPrefsToStyle()` sets `io.FontGlobalScale = kFontScales[fs]`, copies the baseline style, calls `ScaleAllSizes(kFontScales[fs])` — the same three-line sequence the existing Settings font-radio handler used inline (now factored out and shared). `g_twsGroupSync` is staged on load; the actual `SubscribeToGroupEvents` fan-out is left to the existing post-connect block in `FinishConnect` (line ~2238) which already inspects the global. Save fires immediately on every Settings UI change (font radio click, default-style combo, TWS toggle) — no per-second debounce since the writes are tiny and the Settings UI is rarely touched. Settings panel gains a "Default Trading Style (new charts)" combo populated from `TradingStyleLabel(Scalping..Free)`; selection writes the new global + saves. `SpawnChartWindow` calls `e.win->setTradingStyle(g_defaultTradingStyle, /*silent=*/true)` after construction when the default differs from Swing — silent so it doesn't enqueue an IB request, and `chart-modes.cfg` restore later overrides this for known charts. Construction defaults are unchanged so first launch (no `app-prefs.cfg`) keeps the existing behaviour (Medium font, Swing default, TWS sync off). 311/311 tests pass; build clean.

- [x] **Task #79** — ImGui `IniFilename` wired to config dir (Task 2 of the plan, 2026-05-13) — `main.cpp` sets `io.IniFilename = core::services::ConfigFilePath("imgui.ini").c_str()` immediately after `ImGui::CreateContext()` / `ImPlot::CreateContext()` and after the existing `ConfigFlags` setup. Pointer must outlive the ImGui context — backed by `static const std::string g_imguiIniPath` declared at the same scope. Before the fix, ImGui defaulted to `imgui.ini` in the binary's CWD, so window positions / sizes / dock arrangement / splitter regions / table column widths landed in different files depending on whether the user launched from a terminal vs the desktop vs an IDE — visible as "the workspace looks different every time I open the app." After the fix the file lives at a stable absolute path (`~/.config/ibkr-trading-app/imgui.ini`) and the layout is consistent across launches. `EnsureConfigDir()` returning empty (no `$HOME` / mkdir failed — extremely rare) is handled by leaving `io.IniFilename` at its default; ImGui still works, just without persistence. `#include "core/services/state-io.h"` added to main.cpp. Build clean.

- [x] (unplanned, 2026-05-09) — **Docking drop-target alignment fix on multi-viewport drag-and-dock** — Dragging a window already-floating in its own OS-level viewport back into the main app's dockspace produced misaligned blue drop-target highlights: the highlight tracked the wrong viewport, slid as the dragged window moved, and the window snapped to a dock node other than the one under the cursor. Root cause: ImGui's GLFW backend (`imgui_impl_glfw.cpp:743`) sets `ImGuiBackendFlags_HasMouseHoveredViewport` and reports the dragged viewport itself as the cursor's hovered viewport — when ImGui flags a dragged-for-docking window with `ImGuiViewportFlags_NoInputs`, the backend is supposed to make OS hit-test pass through it, but on Linux GLFW < 3.4 there's no `GLFW_MOUSE_PASSTHROUGH` (`imgui_impl_glfw.cpp:204-207`, `GLFW_HAS_MOUSE_PASSTHROUGH=0`) and on Win32 the WndProc hook is incomplete; on every OS the backend can end up reporting the dragged viewport as hovered, so `mouse_viewport_id = viewport->ID` (`imgui_impl_glfw.cpp:980-981`) ends up pointing at the dragged window instead of the dock target underneath. ImGui then trusts that report (`imgui.cpp:2013`) and routes drop-target detection to the wrong viewport — the dragged window itself — making the drop highlight visibly drift. **Fix**: clear `io.BackendFlags &= ~ImGuiBackendFlags_HasMouseHoveredViewport` immediately after `ImGui_ImplGlfw_InitForVulkan(...)` in `main.cpp`. With the flag cleared, ImGui ignores the backend value and falls back to `FindHoveredViewportFromPlatformWindowStack()` (`imgui.cpp:16654-16663`), which iterates viewports in z-order and explicitly **skips `ImGuiViewportFlags_NoInputs` viewports** before returning the topmost match — exactly what's needed during a docking drag. Build clean; live multi-viewport docking smoke-test deferred (manual).

## Phase 18: Options Chain Window

Plan at `.claude/plans/options-chain.md`. Singleton window for an underlying's
expirations × strikes with single-leg order tickets. Scope: stocks/ETFs only,
visible-row streaming, verticals planned (Task F, not yet landed). Branch
`feature/options-chain`, versions 1.3.0–1.3.3.

- [x] **Task A** — `core::Order` carries a non-stock contract. `ContractSpec`
  gains strike/right/tradingClass; `MakeContractFromSpec` gains an OPT branch;
  `PlaceOrder` uses spec-or-stock fallback (empty secType = legacy stock path,
  byte-identical). Unblocks every option order. `ContractSpec` moved to its own
  header (pure move) so `OrderData.h` need not depend on `ScannerData.h`.
- [x] **Task B** — IB service surface: `ReqSecDefOptParams` + four EWrapper
  overrides (`securityDefinitionOptionalParameter`/`…End`,
  `tickOptionComputation`, `tickGeneric` — the last two did not previously
  exist), four `IBMessage` variants + dispatch. `TickType` spelled `::TickType`
  to avoid the `core::TickType` (ReplayData.h) shadow. 4 dispatch tests.
- [x] **Task C** — `OptionData.h` (POD) + `OptionChain.h` (pure logic):
  MergeChainDefinition, FindAtmIndex/ClassifyMoneyness/StrikeRangeAroundAtm,
  DiffSubscriptions, SpreadNetPrice/QuoteMid. Deviation from plan §4:
  OptionChainMeta holds flat expirations + strikes (IB delivers two independent
  sets, not the pairing).
- [x] **Task D1** — window shell matching the design sketch: G-pill/symbol/
  strikes/cols/auto toolbar, underlying strip, expiry tabs with DTE, mirrored
  Calls|Strike|Puts table with ITM shading + ATM highlight + spot/±σ rules,
  legend. Singleton lifecycle + `Options Chain G<n>` Windows-menu entry +
  `WINDOW:optionschain` persistence block.
- [x] **Task D2** — live quotes via visible-row streaming (see architecture.md).
- [x] **Task E** — single-leg order tickets: click bid/ask (ask buys, bid
  sells) → ticket with qty/limit/TIF + live stats strip (ComputeStrategyMetrics)
  → confirm popup → PlaceOrder. Transmit-Instantly off by default.
- [x] **Task F** — vertical spreads (1.3.19). Two-click on the chain builds a
  vertical: click a strike's bid/ask (leg 1), then a different strike of the
  same expiry + right with the opposite action (leg 2). `core::ContractSpec`
  gains `std::vector<ComboLegSpec> comboLegs`; `MakeContractFromSpec` builds a
  `secType="BAG"` contract with the two `ComboLeg`s; `PlaceOrder`'s empty-secType
  fallback keeps the stock path byte-identical. Leg conIds are resolved with a
  `reqContractDetails` round-trip (reqIds 21004/21005 → `onContractDetailsFull`
  → `OnLegConId`, matched by expiry/strike/right), and the Send button is gated
  until both land. The order buys the combo at a signed net limit (positive =
  debit, negative = credit — the `limitPrice > 0` gate is relaxed for spreads),
  each leg carrying its own BUY/SELL. Net debit/credit shown live from the leg
  mids; the confirm popup renders both legs. Per-leg fills list separately in
  the blotter (v1). Pure net-price math (`SpreadNetPrice`, credit case) already
  covered under `[options][spread]`. Same branch / PR as single-leg.
- [x] **Task G** — docs (this entry + architecture.md + testing.md).
- [x] (unplanned, 2026-09-05) — **Order-ticket visual pass + resizable chain
  columns (1.3.23)**, all in `OptionsChainWindow.{h,cpp}` — no pure-logic
  changes, so no new tests. (1) **Selection outline**: `DrawChainTable`'s
  `priceCell` draws a 2px `AddRect` around a clicked bid/ask cell — green
  (`IM_COL32(64,200,96)`) for a buy leg, red (`IM_COL32(224,72,72)`) for a
  sell leg. A `stagedLeg(strike, right, isAsk)` lambda matches the staged
  `m_ticketKey`/`m_leg2Key` (buy ⇒ ask cell, sell ⇒ bid cell); works for both
  legs of a vertical. (2) **Two-column ticket band**: `DrawOrderTicket` split
  into a left child (`##opt_ticket_legs_col`, fixed `em(486)`) holding the
  legs table — `Leg | Symbol | Action | Expiry | Strike | Side | Bid | Ask`,
  one row per leg — and a right child (`##opt_ticket_order_col`, width 0 =
  right-justified to the window edge) after an `em(20)` gutter, holding the
  order controls. A spread now grows sideways instead of pushing Send/Clear
  off the bottom. `kTicketBandHeight()` changed from `static` to a non-static
  `const` method returning 7 line-heights for a spread, 5 for a single leg.
  (3) **Clickable price anchors**: single-leg shows `bid (opp) | mid |
  ask (nat)` as `SmallButton`s (labels swap with buy/sell — the marketable
  side is `nat`), each click snaps the tick-rounded value into the Limit
  field. (4) **Synthetic spread quote**: for a vertical, a `Spread` row under
  the legs shows net-bid (`Σ buy·bid − sell·ask`, passive) and net-ask
  (`Σ buy·ask − sell·bid`, marketable), both clickable into the Net field,
  signed `+`debit/`−`credit; the `net mid` button below completes a
  `net bid | mid | ask` set matching the single-leg layout. (5) **Right-column
  order**: stats strip (EXT / Delta / Theta / Max Prof / Max Loss) moved
  above the Qty/Limit/TIF row; actions row reordered to `Review & Send |
  Clear | Transmit Instantly` with an `Indent(em(16))` leading gutter, an
  `em(8)` vertical gap above the buttons (mirrors ChartWindow's trade panel),
  and an `em(24)` gap before the Transmit checkbox. (6) **Resizable chain
  columns**: `ImGuiTableFlags_Resizable` added to the `##optchain` table so
  every calls/puts greek/price column (and the Strike divider) is drag-sizable;
  widths persist via ImGui's per-table settings in `imgui.ini`. Build clean;
  committed `32c65a0`, pushed to PR #1; live smoke-test deferred (market
  closed at commit time).

- [x] (unplanned, 2026-09-05) — **Chain overlay/marker fixes + expiry tabs
  (1.3.24)**, all in `OptionsChainWindow.{h,cpp}`. (1) **Overlay-rect bug**:
  `DrawChainTable` read `GetItemRectMin/Max` *before* `EndTable`, so it captured
  the last cell (a sliver) instead of the table — the spot/σ rule guard rejected
  every rule and no lines ever drew. Moved the reads after `EndTable`; the
  spot/±SD overlays now span the table. (2) **`sigma`→`SD`** relabel on the rule
  labels + legend. (3) **ITM badges** (tastytrade-style): amber `^ ITM` on the
  calls side (row above the AT-M line) and `v ITM` on the puts side (row below),
  anchored to the captured spot-crossing y and the strike **cell** x-bounds
  (cursor + `GetContentRegionAvail`, not the text rect, so the puts badge sits
  past the cell). (4) **Spot marker**: the full-width spot line is replaced by a
  red `<` chevron at the strike cell's right border (no label). (5) **Strike
  column centered** — cell values, the `STRIKE` group label, and the `price`
  sub-header (rendered as centered text since `TableHeader` forces left-align).
  (6) **Auto-fit columns**: every greek/price column set to width 0 under
  `SizingFixedFit` (content auto-fit, still resizable); `STRIKE` pinned
  `WidthFixed | NoResize` so the mirror axis never drifts. (7) **Expiry tabs**:
  `DrawExpiryTabs` rebuilt as GFIS-style two-line tabs (`Oct 16 '26` over
  `42 DTE`) with an azure underline on the selected one, hover brighten + hand
  cursor. Default wraps to rows; a `▼`/`▲` toggle at the far-right of the
  underlying strip (`m_expirySingleRow`, persisted as `OPT_EXP_1ROW`) collapses
  to a single **drag-scrollable** strip (`BeginChild` + `SetScrollX`; a >6px
  left-drag pans and suppresses tab selection) with slim, semi-transparent,
  vertically-centered `<`/`>` chevrons. Tab text uses the current window's draw
  list so scrolled-out tabs clip to the strip. (8) **Legend removed** (ITM + SD
  now shown by the badges/lines; reclaimed the reserved line). No pure-logic
  changes, so no new tests. Build clean; live smoke-test deferred (market
  closed at commit time).

- [x] (unplanned, 2026-09-05) — **Close-to-unsubscribe + remove the "Auto"
  toggle (1.3.25)**, `OptionsChainWindow.{h,cpp}`. Closing the window used to
  leave its ~60 option market-data subscriptions streaming (Render early-returns
  on `!m_open` and never cancelled) — a market-data-line leak. `Render` now calls
  `CancelAll()` on the open→closed transition (guarded by `!m_quotes.empty()`);
  reopening re-subscribes the visible rows since the chain stays loaded. With
  closing as the real stop, the "Auto ON/OFF" button was redundant (it was a
  workaround for the stream never stopping), so `m_autoRefresh`, its
  `SyncSubscriptions` gate, the toolbar button, and the `OPT_AUTO` persistence
  were removed. Streaming is now simply: Load Chain + window open = stream;
  close = stop. Build clean (one transient GCC ICE on the version-bump full
  rebuild, passed on retry); live smoke-test deferred.

- [x] (unplanned, 2026-09-05) — **UI consistency pass + underlying strip
  overhaul (1.3.26)**. (1) **Column popups unified**: button `Cols` + popup
  header `Visible Columns` across Scanner/Portfolio (already so), Watchlist
  (`Columns`→`Cols`, `Show / Hide Columns`→`Visible Columns`), and Options Chain
  (`Cols [+]`→`Cols`, added the header). (2) **Options Chain subheaders
  capitalized**: `Vega Theta Gamma IV OI Vol Last Delta Bid Ask Price`
  (IV/OI all-caps). (3) **Chart** `Sup`→`Supp`. (4) **Windows menu**: Options
  Chain (singleton) moved directly under Order Book, bracketed by separators;
  no `+ New`. (5) **Underlying strip** rebuilt as one inline line with dim
  `label:` prefixes — `SYM last  Chg: x  Chg%: x  Bid: x  Ask: x  Vol: x
  IVX: x  Exp Move: x (…)`; underlying **bid (field 1) / ask (2) / volume (8)**
  now captured (`OnUnderlyingTick`/`OnUnderlyingSize` replace the last-only
  `OnUnderlyingPrice`; the dead `OnUnderlyingChange` is gone — change is
  computed from last vs prev close); Bid green / Ask red per the DOM legend
  convention; Vol human-formatted. main.cpp routes reqId 21002 price ticks
  (1/2/4/9) and size ticks (8) to the window. (6) **ITM boundary**: a yellow
  ATM line runs across the calls half (under `^ITM`) and puts half (over
  `▼ITM`), gapped at the strike column where the red `<` spot marker sits.
  (A merged CALLS/PUTS band overlay was attempted and reverted — the band
  stays per-cell tinted.) No pure-logic changes; build clean.

- [x] (unplanned, 2026-09-08) — **Chain overlay/label refinements, stretch
  layout, OI fix + multi-leg position fixes (1.3.27)**. OptionsChain: ±SD rule
  lines recoloured amber→azure; centered every value cell + subheader; SD/ITM
  labels rendered as bold inverse-text pills/badges (SD 75%, ITM 100%) in their
  own fixed columns sized to hug the pill (SD, call-ITM, put-ITM, plus a trailing
  END margin = SD); ATM/±SD rule lines trimmed to the data columns only (off the
  SD + END margins); ATM row gold shading removed. Layout switched from
  `ScrollX` + auto-fit to **stretch-to-fill**: data columns are `WidthStretch`
  (equal weight → symmetric calls/puts widening on resize), SD/ITM/STRIKE/END
  stay `WidthFixed`, so the table's right edge always snaps to the window edge
  with no bare extension. Table id bumped to `##optchain2` to shed stale
  `imgui.ini` column state. **OI fix**: IB sends BOTH tick 27 (call OI) and 28
  (put OI) to every option contract with the non-matching side reporting 0;
  `OnOptionSize` now takes field 27 only for `right=='C'` and 28 only for
  `right=='P'` (22 = generic, right-agnostic) so the trailing 0 can't clobber the
  real value — previously call OI was zeroed by the 28=0 tick. **Portfolio
  multi-leg fixes**: `OnPositionUpdate` matched by `symbol` only, so an option
  spread's legs (same underlying symbol) collapsed into one row — now matches by
  `conId` (fallback: full option identity); `OnPnLSingle` re-keyed from symbol to
  `conId` (new `g_pnlReqIdToConId` map in main.cpp) so each leg gets its own
  real-time daily P&L. Build clean.

- [x] (unplanned, 2026-09-09) — **Portfolio option-strategy grouping — Phase 1
  of 3 (1.3.28)**. New pure classifier `src/core/services/OptionStrategy.h`
  (`ClassifyStrategies(positions, ungroupedConIds={}) → vector<StrategyGroup>`,
  `[strategy]` tag, 30 cases). Non-OPT positions pass through as Single groups;
  OPT legs bucket by underlying and the bucket is named from its leg signature
  (Vertical/Bull-Bear × Call-Put, Calendar, Diagonal, Straddle, Strangle, Iron
  Condor, Iron Butterfly, Condor, Butterfly, Ratio). **Decomposition**: a >2-leg
  bucket that isn't a named 3/4-leg pattern is split into its constituent
  verticals (rank-pairing sorted long/short strikes per expiry+right) + leftover
  singles — so "3 short verticals (6 puts)" show as three Bull Put rows, not one
  "6 legs" blob; a partition that can't be cleanly paired (unequal counts/qty)
  stays Custom. IBKR-style labels ("SPX Sep09 7640/7650 Bear Call"); rollups
  (net cost / market value / unrealized / daily P&L) + combo qty (gcd of |leg
  qty|). **Ambiguity handling**: post-fill IB gives only net positions, so any
  heuristic pairing is a guess (6 nakeds look identical to 3 spreads — a real
  risk-misrepresentation hazard). Each group carries a `GroupSource`
  (Actual/Inferred/Manual); inferred multi-leg groups render with a leading "~"
  + tooltip and are never presented as authoritative. Manual **override**:
  right-click a strategy → *Ungroup legs* pins those conIds flat (they drop out
  of pairing, the rest re-decomposes); right-click a pinned leg → *Re-group*
  restores the set. Persisted in `singleton-settings.cfg`'s Portfolio block as
  `PORT_UNGROUP:conId-conId|…` (a few bytes/set; dead/expired conIds pruned on
  save). `PortfolioWindow::DrawPositions` now renders grouped: a collapsible
  `TreeNodeEx` parent per strategy with aggregate columns, legs nested +
  indented (existing per-row body extracted verbatim into `DrawPositionRow(i)`);
  a `Group` toggle (persisted `PORT_GROUP_STRATEGIES`) falls back to the flat
  list. Phase 2 (chain qty pills) and Phase 3 (close/roll from pill/portfolio +
  authoritative combo-linkage recording at submit time, superseding the
  heuristic for in-app trades) pending. 392/392 tests pass; build clean.

- [x] (unplanned, 2026-09-09) — **Options chain held-position qty pills —
  Phase 2 of 3 (1.3.29)**. Each strike row now shows a signed qty pill for a
  held leg in its ITM gutter column (call pill left of STRIKE, put pill right):
  green `+N` for a long leg, red `-N` for a short leg, with a hover tooltip
  (`Long 2 @ $3.40`) surfacing avg cost so the user can see "what to close and
  at what qty" at a glance. `OptionsChainWindow::SetOptionPositions(vector<Position>)`
  rebuilds an internal `m_positions` map keyed "expiry|strike|right" (DeadKey
  format) → `{qty, avgCost, conId}` (conId/avgCost retained for the Phase 3
  close/roll actions); `HeldFor(expiry, strike, right)` looks up the leg for a
  row. `drawQtyPill` renders the pill in-cell via the window draw list (clips
  with scroll) plus an `InvisibleButton` for the tooltip (unique id salted by
  strike index × 2 + side). Data path: main.cpp keeps a **conId-keyed**
  `g_optionPositions` map (option legs share an underlying symbol, so a symbol
  key would collide) updated from both `onPositionData` and `onPortfolioUpdate`
  (erased on flat); `PushOptionPositionsToChain()` filters it to the chain's
  current underlying and pushes the snapshot on every position-feed change and
  on a bare chain-symbol switch (per-frame guard in `RenderTradingUI`). Full
  snapshot replace each call means a leg that went flat simply drops out — no
  per-leg flat bookkeeping in the window. No pure-logic changes (UI wiring), so
  no new tests; 418/418 pass, build clean.

- [x] (design, 2026-09-10) — **Phase 3 closing — done via netting (no code)**.
  Decision after review: closing an option position is not a distinct feature —
  it is an emergent property of IB's netting. The user stages the *opposite*
  legs through the existing single-leg / vertical order ticket (the Phase 2
  pills show what is held and at what qty), and IB nets them: legs that offset an
  open position close it, non-matching legs add. Example: holding a SPY Sep10
  760/761 **bear call** (short 760C / long 761C), staging BUY 760C + SELL 761C in
  the normal vertical ticket nets against and closes the spread. So the dedicated
  pill-click-to-close and portfolio right-click-close mechanisms from the
  original plan were dropped entirely — no loss of capability. The optional
  ticket safety-polish (qty-aware default to the held size, "Close N" labeling,
  realized-P&L on the stats strip, flip-past-flat warning) was considered and
  **declined** — closing via the plain form is enough for now.
  **Deferred to a future multi-leg strategy phase** (iron condors / strategy
  builder): (a) **rolling** — "close this vertical + open another" as one N-leg
  cross-expiry BAG, which needs the combo ticket generalized beyond the current
  same-expiry/same-right vertical; (b) **authoritative combo linkage** —
  recording the combo at submit so in-app strategies group with certainty
  (dropping the `~` inferred marker) + a "merge arbitrary legs" manual override
  completing the Phase 1 ungroup/regroup pair. For today's verticals the
  heuristic grouping + manual Ungroup already covers the portfolio, so nothing is
  blocked. Options-chain strategy work (Phases 1–3) is complete at this scope.

- [x] (unplanned, 2026-09-09) — **Chain collapses to a single adjusted strike
  for one expiry (TSLA Oct16 → only 311) (1.3.30)**. `MergeChainDefinition` took
  `tradingClass` from the *first* secDefOptParams callback and never let a later
  one override it. After a corporate action IB lists an *adjusted* class
  (`TSLA1`, …) on some exchange whose callback can arrive first; when it won,
  `OnStrikeEnum`'s per-expiry filter (`tradingClass == meta.tradingClass`) kept
  only the adjusted strikes for whichever expiry lists them (a lone 311) and
  hid the real chain — other expirations fell back to the union (adjusted class
  has no listings there) so only the affected expiry broke, and SPY (no adjusted
  class) was fine. The "blink then one row" was the enumeration landing and
  `RebuildActiveStrikes` swapping the union for the filtered [311]. Fix: the
  merge now prefers the **standard** class (`tradingClass == meta.symbol`) —
  fills from the first callback, but a later root-symbol-matching class takes
  over an established non-standard one, and once standard it sticks; degrades to
  the old first-wins rule when `meta.symbol` is unset. Regression test added
  (`[options][chain]`, both callback orders). Pre-existing since the 1.3.24
  strike filter; unrelated to the Phase 2 pills. 393/393 tests-core pass.

- [x] (unplanned, 2026-09-10) — **Portfolio: single option leg showed the bare
  underlying ("TSLA" instead of "TSLA 16OCT26 320P") (1.3.32)**.
  `DrawPositionRow` already labels via `OptionDisplayLabel`, but IB does not
  populate the discrete strike/right/expiry on every position callback, and the
  cross-feed merge in `OnPositionUpdate` could keep a blank from one feed over a
  good value from the other — so a lone leg fell back to the underlying. Two
  fixes: (1) the merge now retains option identity (strike/right/expiry/
  multiplier/**localSymbol**) across `position()` ↔ `updatePortfolio()` — a blank
  never overwrites a populated field; (2) new pure `core::OptionLabelFromLocalSymbol`
  (OrderData.h) parses the OSI local symbol IB reliably delivers
  ("TSLA  261016P00320000" → "TSLA 16OCT26 320P", parsed from the right so root
  padding is irrelevant), used as a fallback in `DrawPositionRow` when the
  discrete fields are absent. `[option-label]` tests cover both helpers (OSI
  round-trip, fractional strike, non-OSI/empty/bad-right → empty; passthrough).
  395/395 tests-core pass; build clean.

- [x] (unplanned, 2026-09-10) — **Option leg label reworded to
  "TSLA Oct16'26 320 Put" (1.3.33)**. `OptionDisplayLabel` now emits title-case
  month + day + `'YY` and a spelled-out `Call`/`Put` (was "TSLA 16OCT26 320P").
  Shared by portfolio rows, orders/history, single-leg + calendar strategy
  labels, and the OSI-localSymbol fallback. Vertical/butterfly labels keep their
  compact `ExpiryShort` `200/210` form (unchanged). `[option-label]` +
  `[strategy]` test expectations updated. 395/395 tests-core pass; build clean.

- [x] (unplanned, 2026-09-10) — **DOM click-to-trade dead on L1 symbols
  (1.3.35)**. With "Click-to-Trade" on, clicking the ladder did nothing for a
  symbol without an L2 depth subscription (e.g. TSLA on L1). Root cause: the DOM
  has two render paths — the full **L2** ladder (`m_asks`/`m_bids`), which wired
  `PriceClickCell`, and the **NBBO/L1 fallback** ladder (virtual asks, best ask,
  best bid, virtual bids), which never did — so none of its rows were clickable.
  The feature had only ever been smoke-tested against L2 data. Fix: wire
  `PriceClickCell` into all four NBBO row types (ask side → BUY, bid side →
  SELL), matching the L2 convention. Spread/mid rows stay non-clickable in both
  paths (no inherent side), unchanged. Build clean.

- [x] (unplanned, 2026-09-10) — **Two-sided DOM ladder — BUY/SELL at any price
  (1.3.36)**. The DOM was single-sided: the price column fired BUY on ask rows /
  SELL on bid rows, so you couldn't rest a buy below the market or a sell above
  it. Reworked click-to-trade into a proper two-sided ladder: the **left (Bid)
  column places a BUY** at that row's price, the **right (Ask) column a SELL** —
  every price is tradable on either side. Implementation folds the two click
  zones into `RowOverlay` (called at col 0 by every row, so one central change
  covers all L2, NBBO-fallback, and spread rows), with each invisible button in
  its own column (table clip keeps it in-cell) and a monotonic seq for
  table-wide-unique ids; a green (buy) / red (sell) hover tint shows which side
  a click hits. Removed the old single-column `PriceClickCell` helper and its 6
  per-row col-2 calls. Checkbox tooltip updated. Build clean; 395/395 tests-core
  pass (UI-only, no test change).

- [x] (unplanned, 2026-09-10) — **DOM columns: show/hide + reorder (1.3.37)**.
  The Order Book ladder gained user-configurable columns via ImGui's built-in
  table machinery: added `Reorderable | Hideable | ContextMenuInBody` to the
  `##dom` table so headers drag to reorder and a right-click (header *or* body)
  toggles visibility. Layout (order / visibility / widths) persists per table id
  in `imgui.ini` (config-dir path already wired), so no custom persistence.
  Chose the built-in path over the app's manual "Cols"-popup pattern because it
  also delivers drag-reorder (which the popup pattern can't) and needs no
  column-order-agnostic rewrite of the per-column DOM rendering (setup indices
  stay fixed; reorder only remaps display, so the two-sided click-zones follow
  their Bid/Ask columns wherever dragged). Bid Sz (BUY zone), Ask Sz (SELL zone)
  and Price (spine) are marked `NoHide` so the ladder stays tradable; Cum
  Bid/Ask, P&L and the volume Bar are freely toggleable. Build clean.

- [x] (unplanned, 2026-09-10) — **Built-in column show/hide + reorder rolled out
  to Scanner; manual "Cols" popup removed (1.3.38)**. Following the DOM (1.3.37),
  the Scanner results table now uses ImGui's own column machinery for
  visibility + ordering. All 16 columns are always set up (default-off ones —
  P/E, 52W Hi/Lo, MACD, ATR — carry `DefaultHide`; Symbol is `NoHide`); flags
  gained `Reorderable | ContextMenuInBody` (Hideable was already on). Right-click
  a header or the results body to show/hide/reorder; layout persists per table
  id in `imgui.ini`. Removed: the manual `Cols` button + `DrawColumnChooserPopup`,
  the 14 `m_show*` bools, and their `COL_*` entries in `scanner-settings.cfg`
  Serialize/Apply (ImGui owns that state now — old cfg keys are simply ignored).
  Row rendering rewritten from `if (m_showX) TableSetColumnIndex(col++)` to fixed
  setup indices guarded by `if (ImGui::TableSetColumnIndex(i))` (skips hidden
  cells); sort mapping simplified to a fixed `ColumnIndex → ScanColumn` array
  (stable under reorder). `wantsFundamentals()` (gates the tick-258 request in
  main.cpp) now reads live column visibility via `TableGetColumnFlags(MktCap|PE)`
  cached each render instead of the removed bools. OptionsChain deliberately kept
  its manual popup — its mirrored Calls│Strike│Puts layout + SD/ITM overlay math
  assume fixed symmetric positions that independent reorder/hide would break.
  Build clean. (Watchlist next; Portfolio to follow with care for its grouped
  strategy rows.)

- [x] (unplanned, 2026-09-10) — **Built-in column show/hide + reorder for
  Watchlist; manual "Cols" popup removed (1.3.39)**. Same conversion as Scanner,
  applied to the `##wltbl` table (22 columns). All columns always set up from
  `kColDefs` (default-off ones get `DefaultHide`; Symbol `NoHide`); added
  `Reorderable | Hideable | ContextMenuInBody`. The render loop switched from
  `for tc in numCols { c = colMap[tc]; TableSetColumnIndex(tc) }` to
  `for c in kNumCols { if (TableSetColumnIndex(c)) … }` (kept the existing
  `switch(c)` cell bodies); the `colMap`/`numCols` visible-subset mapping is
  gone, and the sort spec's `ColumnIndex` now maps directly to the kColDefs
  index. Removed the `Cols##wlcols` button + `##wlcolspop` checkbox popup, the
  `m_colEnabled[kNumCols]` array + `m_colPopupOpen`, the ctor seed, and the
  `COL_%02d` entries in `watchlist`'s Serialize/Apply (ImGui owns column state;
  old cfg keys ignored). `SORT_COL`/`SORT_ASC`/`ACTIVE_TAB` still persist as
  before. Build clean.

- [x] (unplanned, 2026-09-10) — **Built-in column show/hide + reorder for
  Portfolio; manual "Cols" popup removed (1.3.40)**. Completes the rollout
  (Scanner/Watchlist done). The `##positions` table now sets up all 13 columns
  in fixed `core::PositionColumn` order (Description + Cost Basis default-hidden;
  Symbol `NoHide`) with `Reorderable | Hideable | ContextMenuInBody`. Both render
  paths were made column-order-agnostic: the grouped-strategy **aggregate row**
  and `DrawPositionRow` (the flat/leg body) switched from `if (m_showX)
  TableSetColumnIndex(col++)` to fixed `if (ImGui::TableSetColumnIndex(idx))`
  guards, so hiding/reordering keeps the strategy parent's aggregates aligned
  with its legs. Sort simplified to `m_sortCol = (PositionColumn)ColumnIndex`
  (the enum matches setup order 1:1). Removed the `Cols` button +
  `DrawColumnChooserPopup`, the 7 `m_show*` bools, and the `PORT_COL_*` entries
  in `singleton-settings.cfg` Serialize/Apply (ImGui owns column state; old keys
  ignored); `PORT_SORT_COL/ASC`, `PORT_GROUP_STRATEGIES`, `PORT_UNGROUP`,
  `PORT_GROUP`, `PORT_FILTER_SYMBOL` still persist. 395/395 tests pass; build
  clean. OptionsChain remains on its manual popup by design (mirrored layout).

- [x] (unplanned, 2026-09-11) — **Inline order-modify in the Order Book +
  Orders open-order blotters (1.3.41)**. A unified, click-to-edit modify flow
  across both live open-order tables (TradingWindow `##orders` and OrdersWindow
  `##open`): click a working order's **Qty / Price / Aux / TIF** cell and the
  row's editable cells turn into inputs (numeric `InputText` for the price legs,
  a TIF combo), the cursor shows a hand on hover, and the Action-column
  **Cancel** button becomes a green **Update** + a small **x** (discard). Update
  commits; x reverts with no change. New pure helper
  `core/services/OrderEdit.h` (`OrderEditFields(type) → {qty, tif, primary,
  secondary}` + `Get/SetOrderPriceField`) maps, per order type, which
  `core::Order` price field each column edits: Limit/LOC→limit; Stop→stop;
  StopLimit→stop+limit; MIT→aux trigger; LIT→aux trigger+limit; Relative→aux
  offset; Midprice→limit cap. Market/MOC/MTL and Trail/TrailLimit expose only
  qty+TIF (no unambiguous inline price; use cancel/replace for a trail amount).
  Both windows share the flow via a new
  `std::function<void(const core::Order& edited)> OnModifyOrderFull` callback;
  each window applies the edit to its own local copy immediately and fires the
  callback. main.cpp's new `ApplyOrderModification(edited)` merges the edited
  fields (quantity / limit / stop / aux / TIF) onto the authoritative
  `g_liveOrders` mirror — preserving OCA / parent / account — stamps the
  account, re-issues `PlaceOrder` with the same orderId (IB treats a re-place on
  an existing id as a modification, keeping any OCA pairing; same 10327-safe
  path as the chart drag-modify), refreshes OrdersWindow + chart overlays. The
  Action column widened 58→96 / 52→96 to fit Update+x. Editing only enabled on
  active (Working/Pending/PartialFill) rows; history rows never editable. Side
  and order type are not editable (IB requires cancel/replace). New
  `[order-edit]` tests (2 cases) cover the field mapping + get/set round-trip;
  423/423 tests pass, build clean; live IB smoke-test deferred (manual).

- [x] (unplanned, 2026-09-11) — **Order Book blotter now shows all live orders
  for its streamed symbol (1.3.43)**. User report: an AAPL open order (id 37192)
  appeared in Orders/Open but not in the Order Book's Open Orders tab, even
  though the DOM streamed AAPL. Root cause: `TradingWindow::m_openOrders` was
  populated *only* by that window's own `SubmitOrder` (local push_back) — it
  never received the global open-order stream, so orders placed from the chart,
  a prior session (fetched via `reqAllOpenOrders` at connect), or another window
  were invisible in the DOM blotter (and thus not inline-modifiable there). Fix:
  new `TradingWindow::OnOpenOrder(order)` upsert — filters to the window's
  **stock** symbol (`order.symbol == m_symbol` and `spec.secType` empty/STK, so
  option/combo legs stay in the Orders / Options Chain windows), merges IB's
  descriptive + modifiable fields onto an existing row while preserving
  fill/commission progress, and adds a new row only when non-terminal. main.cpp
  `onOpenOrder` now fans out to every `g_tradingEntries` window (each self-
  filters), so `reqAllOpenOrders` at connect and any later submit surface in the
  matching DOM. New `ClearOpenOrders()` + a re-seed loop in `ApplyTradingSymbol`
  rebuild the blotter from `g_liveOrders` on symbol change (also clears any
  in-progress inline edit). Local-submit orderId already equals IB's (window
  stamps from the shared `g_nextOrderId`), so the upsert matches by id with no
  duplicate row. 423/423 tests pass; build clean; live IB smoke-test deferred.

- [x] (unplanned, 2026-09-11) — **DOM auto-follow pauses on manual scroll
  (1.3.44)**. User request: the ladder auto-centers on the spread every frame,
  which made it impossible to scroll down and click a lower bid/ask size — the
  next frame snapped it back. Now a mouse-wheel scroll or scrollbar drag over
  the ladder (detected right after `BeginTable` via
  `IsWindowHovered(ChildWindows)` + `io.MouseWheel` / LMB-drag) sets
  `m_followResumeAt = GetTime() + 4s`; the `anchorSpread` re-center is skipped
  while `GetTime() < m_followResumeAt`, so the user's scroll position holds for
  ~4 s to click, then auto-follow resumes on its own. A fill (`m_snapPending`)
  still overrides the pause and snaps back to the spread. No effect when
  auto-follow is off. UI-only; build clean.

- [x] (unplanned, 2026-09-11) — **DOM: mark the current position on the ladder
  (1.3.45)**. User request: open orders shade their rows, but the held position
  (size + entry price) wasn't shown on the ladder. Added a position marker in
  `RowOverlay` (the same central per-row hook the order-tint uses): the row
  nearest the average entry (`|rowPrice − RoundTick(avgEntry)| < ½ tick`) gets a
  full-row **band** + a bright **left accent** — teal for long, orange for short,
  deliberately distinct from the amber working-order tint and the bid/ask
  red/green — plus a right-edge **pill** `"+100 @ 198.50"` (signed size @ avg
  price) drawn on the foreground draw list, clipped to the ladder rect so it sits
  on top of the volume bar without obscuring the sizes/price and never leaks when
  scrolled out. Reuses existing `m_positionQty` / `m_avgEntryPrice` (already fed
  via `SetPosition` + `OnFill`); the per-row P&L column continues to show uPnL at
  each price. Limitation (v1): the marker only appears when the entry price is
  within the rendered ladder range — an edge indicator for out-of-range entries
  is a possible follow-up. UI-only; build clean.

- [x] (unplanned, 2026-09-11) — **Complex option strategies — Phase A: N-leg
  cart builder, same-expiry (1.4.0)**. Generalized the OptionsChain order ticket
  from "1 leg or a hardwired 2-leg vertical" into an **N-leg cart** (up to
  `kMaxLegs`=6, all sharing one expiry). Click a chain bid/ask cell to add a leg;
  click the same (strike,right,side) again to **toggle** it off; each cart row
  has an editable **per-leg ratio** stepper + an `x` remove. 1 leg = single OPT
  order (per-contract limit); ≥2 = a **BAG combo** priced at a signed net
  (debit+/credit−). The synthetic net-bid/net-ask quote row, the stats strip
  (EXT/Δ/Θ/MaxProf/MaxLoss via `ComputeStrategyMetrics`), the chain-cell
  selection outlines, and the confirm popup all generalized to loop the cart.
  Unlocks straddle, strangle, butterfly (ratios 1/−2/1), condor, iron condor,
  iron butterfly, ratio spreads — **no new payoff math** (engine was already
  N-leg). Data model: `m_ticketKey/m_leg2Key/…` replaced by
  `std::vector<TicketLeg>{key, buy, ratio, conId}`; `StageTicket/StageSpreadLeg`
  → `AddOrToggleLeg`; `SpreadNetMid` → `NetMid`; `ResolveSpreadConIds` →
  `ResolveLegConIds` (per-leg reqId `kLegConIdBase`+idx, replacing 21004/21005 →
  21010–21015); Send gated until every combo leg's conId resolves. Same-expiry +
  max-legs guards surface on the status line. `MakeContractFromSpec` /
  `PlaceOrder` already built N-leg BAGs, so no service-layer change; post-fill
  `ClassifyStrategies` names these in the Portfolio. No new pure logic (UI wiring
  on N-leg-ready helpers), so no new tests; 423/423 pass, build clean. Deferred:
  templates/auto-strikes (Phase B), cross-expiry calendars/diagonals (C),
  stock-leg combos + detection parity (D).

- [x] (unplanned, 2026-09-11) — **Combo blotter label leg-count fix (1.4.1)**. A
  freshly-sent 4-leg combo showed "SPY spread" in Orders/Open, then
  "SPY combo (4 legs)" after reload. Root cause: the label counted commas in
  `spec.comboLegsDescrip`, which IB only fills on the openOrder ack (reload);
  the locally-built order carries `spec.comboLegs` instead. Fix: count
  `comboLegs.size()` first, fall back to the descrip — consistent pre/post
  reload. (Portfolio strategy *grouping* of the resulting positions — "9 legs"
  vs "3 verticals + 1 butterfly" — deferred: it's the post-fill net-position
  inference ambiguity; the robust fix is authoritative combo linkage at submit,
  a later task per user's call to prioritise adding strategies first.)

- [x] (unplanned, 2026-09-11) — **Complex option strategies — Phase D: stock-leg
  combos (1.4.2)**. Added the underlying **equity leg** to the OptionsChain
  order cart, unlocking covered call, married/protective put, and collar as one
  BAG order (cash-secured put needed nothing — it's a plain short put from Phase
  A). `TicketLeg` gains `bool stock`; `+Buy 100` / `+Sell 100` buttons on the
  underlying strip add/toggle the equity leg (100 shares/contract, editable
  ratio, its own BUY/SELL), using the already-resolved `m_underlyingConId` (no
  reqContractDetails) and exempt from the same-expiry guard. The BAG build loops
  the cart generically so the stock `ComboLeg{underlyingConId, shares, BUY/SELL}`
  rides alongside the option legs; a lone equity leg can't be sent (needs ≥1
  option leg). `NetMid` / the synthetic net-quote row now price **per-share**:
  the equity leg's ratio is normalised by the option multiplier so 100 shares ==
  one contract, matching TWS's buy-write net (debit+/credit−). The cart row,
  confirm popup (`BUY 100 shares`), and Send gate handle stock legs. The
  option-only `ComputeStrategyMetrics` can't model a stock leg's linear P&L yet,
  so for stock combos the stats strip shows "Payoff n/a — combo includes a stock
  leg" instead of a wrong number (stock-aware payoff = follow-up). 423/423 tests
  pass; build clean. **Live paper check before trusting real orders**: verify
  the per-share combo net price/scale against TWS for a covered call + collar
  (the one convention that must be confirmed on a live Gateway).

- [x] (unplanned, 2026-09-12) — **Stock-aware payoff for stock-leg combos
  (1.4.4)**. `ComputeStrategyMetrics` (`OptionChain.h`) now models an equity leg
  so covered call / married put / collar show real Max Profit/Loss instead of
  the "Payoff n/a — combo includes a stock leg" placeholder from 1.4.2.
  `StrategyLeg` gains `bool stock` (ratio then means *shares*, not contracts).
  In the payoff a stock leg is linear — its value at expiry `S` is
  `(ratio / multiplier)·S`, normalising 100 shares to one contract-equivalent so
  the trailing ×multiplier still yields dollars and the per-share net convention
  (from `NetMid`) lines up. Stock legs add no strike breakpoint (a pure-equity
  cart falls back to spot/0 for the probe range); the upside-slope test that
  decides unboundedness now includes the stock leg's `ratio/multiplier`, so a
  covered call's long stock exactly cancels the short call's slope → profit
  correctly caps at the strike (not "unlimited"), while a married put keeps
  unbounded upside + defined downside. Greeks: an equity leg contributes
  `ratio` share-equivalents of delta (delta 1.0/share, ratio already in shares),
  no theta, no extrinsic. `OptionsChainWindow::RecomputeTicketMetrics` drops its
  `cartHasStock()` early-return and stamps `leg.stock` on equity legs; the stats
  strip's n/a branch and the now-orphaned `cartHasStock()` helper were removed.
  `tests/test_option_chain.cpp` adds a `STOCK(shares)` helper + 4 cases under
  `[options][metrics][stock]` (covered call capped profit + net delta 130,
  married put defined loss / unbounded profit, collar defined-risk both sides,
  lone short stock unbounded loss via the pure-equity fallback). 401 cases /
  1831 assertions pass; build clean. Still pending from 1.4.2: the live paper
  net-price/scale check (this task doesn't touch order submission, only the
  displayed payoff).

- [x] (unplanned, 2026-09-12) — **Strategy analysis P&L graph — AG-1: expiry
  payoff curve (1.4.6)**. New singleton `ui::StrategyAnalysisWindow`
  (`src/ui/windows/StrategyAnalysisWindow.{h,cpp}`, `g_StrategyAnalysisWindow`),
  opened by an **Analysis** button on the OptionsChain order ticket. Renders the
  payoff-at-expiry graph from the reference screenshot: the orange expiry line,
  green-profit / red-loss shading against the zero axis, strike gridlines
  (`PlotInfLines`), a dashed spot marker, break-even triangles + labels, and a
  stats strip (Max Profit/Loss with the unbounded flags, break-evens, EXT, net
  Δ/Θ) with a Total ↔ Per-contract toggle. Holds **no** `IBKRClient` — like
  ReplayWindow it renders only from a `StrategyAnalysisWindow::Input` snapshot
  pushed by main.cpp each frame while it's open; `OptionsChainWindow::
  BuildAnalysisInput` builds that snapshot with the exact same leg vector + net
  convention `RecomputeTicketMetrics` uses, so the graph and the ticket strip
  can't disagree. **Shared pure helpers** (so the window and the strip use one
  source of truth): `ComputeStrategyMetrics`'s internal payoff evaluator was
  extracted to `core::services::PayoffAtExpiry(legs, netPrice, multiplier, S)`
  (which `ComputeStrategyMetrics` now calls), and `BreakevensAtExpiry(...)`
  finds the zero-crossings by linear interpolation between the sorted strike
  breakpoints. Both are stock-aware (reuse the 1.4.4 equity-leg treatment).
  Persisted open/closed via `ANALYSIS_OPEN` in `app-prefs.cfg` (staged in
  `g_analysisOpenPref`, applied in `CreateTradingWindows`, snapshotted in
  `DestroyTradingWindows`); Windows menu entry under Options Chain. `[options]
  [payoff]` tests: `PayoffAtExpiry` matches `ComputeStrategyMetrics` extremes +
  break-even zero + degenerate-multiplier no-op; `BreakevensAtExpiry` for a bear
  put spread (1 B/E), long straddle (2), covered call (1, stock-aware), and
  degenerate input (none). 432 ctest tests pass; build clean. AG-2 (theoretical
  P/L-today curve via Black-Scholes) and AG-3 (probability overlay + POP/P50
  estimates) still planned — see options-chain.md §12.

- [x] (unplanned, 2026-09-13) — **Strategy analysis graph — AG-2: theoretical
  "P/L today" curve (1.4.10)**. Adds the smooth mark-to-model curve (the blue
  line in the reference screenshot) under the orange expiry line in
  `StrategyAnalysisWindow`. New pure `core::services::BlackScholesPrice`
  (`src/core/services/OptionPricing.h`, European, no-dividend, `NormCdf` via
  `erfc`; returns intrinsic at `t≤0`/`iv≤0`) + `TheoreticalPnL(legs, netPrice,
  multiplier, S, daysElapsed, r)` in `OptionChain.h` — reprices each option leg
  at its remaining time (`leg.dte − daysElapsed`, floored) with its per-leg IV,
  keeps stock legs linear, and at `daysElapsed ≥ dte` collapses to
  `PayoffAtExpiry` (tested continuity). `StrategyLeg` gains `iv`/`dte` (defaulted;
  `BuildAnalysisInput` fills them from the leg quote's `impliedVol` +
  `DaysToExpiry`). The window samples the theoretical curve alongside the expiry
  curve, folds it into the Y-range, and draws it in blue; a new stats-strip row
  adds a colour key (blue "Today" / orange "At expiry"), an **Evaluate at date**
  day-slider (0 … maxDTE), a **Today** reset, and a "N DTE left" readout — the
  curve morphs toward the expiry line as the eval date advances. A fixed
  `kRiskFreeRate = 0.04` stands in for the absent rate feed (documented). Tests:
  `[options][pricing]` (ATM 1y reference ≈ 7.9656, put-call parity at r=0,
  degenerate→intrinsic) + `[options][theo]` (continuity to `PayoffAtExpiry` at/
  after expiry, smooth-before-expiry, stock leg linear). 436 ctest tests pass;
  build clean. AG-3 (probability overlay + POP/P50 estimates) still planned.

- [x] (unplanned, 2026-09-13) — **Strategy analysis graph — hover P/L readout
  (1.4.11)**. Moving the pointer over the payoff plot shows a vertical guide, a
  dot on each curve at the cursor's underlying price, and a readout box (Price /
  P/L exp / P/L theo — theo only while the theoretical curve is live), matching
  the tastytrade DATE/PRICE/P/L box; the box flips/clamps to stay inside the
  plot. UI-only.

- [x] (unplanned, 2026-09-14) — **Strategy analysis graph — AG-3: probability
  overlay + POP/P50 (1.4.12)**. Adds a driftless lognormal terminal model to
  `OptionChain.h`: `LognormalCdf`/`LognormalPdf` (median = spot, log-stdev
  `sigmaT`) and `ProbPayoffAtLeast(legs, netPrice, multiplier, spot, sigmaT,
  level)` — probability the expiry payoff is ≥ `level`, computed exactly by
  partitioning `[0, sMax]` at the option strikes (payoff is piecewise-linear),
  solving the `payoff == level` crossing per segment, and summing lognormal CDF
  mass over the qualifying sub-intervals; returns −1 when the model is undefined
  (spot/sigmaT ≤ 0). `StrategyAnalysisWindow` computes `sigmaT = mean(option-leg
  IV)·√(maxDTE/365)` (`probSigmaT()`), draws a faint purple **probability cone**
  (the lognormal PDF, peak scaled to 45% of plot height) behind the payoff —
  toggled by a new **Prob** checkbox — and shows **POP** (`level 0`) + **P50**
  (prob of finishing ≥ 50% of a finite, non-unbounded max profit) in the stats
  strip. Both are explicitly labelled reference-only lognormal *terminal*
  estimates (tooltip), not tastytrade's path-dependent Monte-Carlo; BP Effect
  stays out (no margin feed). `[options][prob]` tests: `LognormalCdf` median/+1σ/
  zero; `ProbPayoffAtLeast` long-stock POP = 0.5 at the median + a +1σ level =
  0.1587, bull-call-spread POP = 1 − CDF(breakeven), degenerate → −1. 440 ctest
  tests pass; build clean. The analysis graph (AG-1/2/3) is complete at this
  scope.

- [x] (unplanned, 2026-09-14/15) — **Analysis-graph legend + zoom (1.4.13/14,
  1.4.22)**. Replaced the custom draw-list legend with ImPlot's native draggable
  legend (right-click location/orientation, click-to-toggle) by naming each
  series and plotting the probability cone in data space; spot / break-even as
  `PlotInfLines`. Added `[+]`/`[-]` zoom + `Fit` to the stats strip (a `m_zoom`
  factor scaling the price band around its centre; Y auto-fits). UI only.

- [x] (unplanned, 2026-09-14/15) — **Complex option strategies Phase B —
  adjustable legs + templates + cross-expiry (1.4.15–1.4.24)**, all in
  `OptionsChainWindow.{h,cpp}`. **Adjustable cart legs**: per-leg strike ◀▶
  stepper (walks the real `m_activeStrikes` ladder), expiry ◀▶ stepper (walks
  `m_meta.expirations`), click-to-flip Side (BUY/SELL) and Call/Put — each edit
  re-resolves the leg conId, resets the default net limit, and recomputes metrics
  via a shared `AfterLegEdit()`. `SyncSubscriptions` pins staged legs' exact keys
  so a leg nudged off the visible band keeps its quote. **Template picker**: a
  "+ Strategy" toolbar dropdown builds the cart by offset-from-ATM along the real
  ladder from a data-driven catalog (`StrategyCatalog`, `TplLeg{stock,right,buy,
  ratio,off,expOff}`): verticals, straddle/strangle, risk reversal, synthetic,
  butterfly + broken-wing, iron condor, buy-write/collar/conversion/reversal, and
  cross-expiry call/put calendar + diagonal (`expOff` steps the expiry). The
  same-expiry guard in `AddOrToggleLeg` was removed (legs carry their own
  expiry). **Multi-expiry payoff honesty**: the single-expiry intrinsic Max
  Profit/Loss is meaningless for a calendar, so the ticket strip shows "Max P/L:
  multi-expiry — see Analysis graph" (greeks stay valid) and
  `StrategyAnalysisWindow` (via `Input.multiExpiry`) suppresses the orange expiry
  line / shading / break-evens / POP/P50 / hover "P/L exp" and relies on the
  theoretical Black-Scholes curve. Chain selection outline now also matches the
  leg's expiry so a calendar leg only lights up on its own tab. Ticket band
  layout: legs table sized to 60% of the band so the remove `×` is always in
  view. No pure-logic change (payoff engine already N-leg), so no new tests.

- [x] **Portfolio strategy grouping — authoritative combo links (1.4.25–1.4.27;
  plan `.claude/plans/portfolio-strategy-grouping.md`)**. When the app submits a
  combo it records the exact legs so the resulting positions group with certainty
  instead of the `~` heuristic guess. **Task 1** (`OptionStrategy.h`, pure):
  `ComboLink{conIds, source}` (a partition — the label still comes from the leg
  shape); `ClassifyStrategies` gains a `links` arg with a pass-0 that groups any
  link whose legs are all still held / non-flat / non-ungrouped / unclaimed as
  `Actual` (no `~`), ahead of the heuristic — self-heals on close/reject, dedupes
  netted combos, never decomposes a link, and routes stock-inclusive links
  (covered call / married put / collar) through a generic namer. 8 new
  `[strategy][link]` cases (448 ctest pass). **Task 2** (`PortfolioWindow`):
  `m_comboLinks` + `RecordComboLink`, fed into `ClassifyStrategies`, persisted as
  `PORT_LINK` in the Portfolio block of `singleton-settings.cfg` (shares
  `ParseConIdSets`/`FormatLiveConIdSets` with `PORT_UNGROUP`; the formatter prunes
  legs no longer live). **Task 3** (`main.cpp`): the Options-Chain combo submit
  path calls `RecordComboLink` with the BAG leg conIds. **Task 4**: docs (this
  entry + architecture.md "Portfolio Strategy Grouping"). Deferred: manual merge
  (force-group arbitrary legs, the other half of ungroup/regroup), rolling, and
  dedicated stock+option strategy names beyond covered call.

- [x] (unplanned, 2026-09-15) — **Combo (BAG) modify rejection + credit price
  display (1.4.28)**. Modifying an option combo in the Orders blotter was rejected
  with IB error 321 ("Security type 'BAG' requires combo leg details") and the
  Price column showed "—". Root cause (321): `IBKRClient::openOrder` copied a
  combo's `comboLegsDescrip` but not the actual leg list, so IB's open-order ack
  overwrote `g_liveOrders` with a legless BAG; an in-place modify then re-issued a
  BAG with zero `ComboLeg`s. Fix: `openOrder` now copies `c.comboLegs`
  (conId/ratio/action/exchange) into `spec.comboLegs`, so the stored order — and
  any modify re-place via `ApplyOrderModification` (which copies the full spec) —
  carries the legs; works for combos from this session and from
  `reqAllOpenOrders`. Price "—": a combo limit is a signed net (debit +/credit −),
  so a credit vertical has `limitPrice ≤ 0` and the `> 0.0` guard hid it — the BAG
  Limit/LOC case now shows the signed net (`%+.2f`). Build clean, 448 tests pass;
  live paper re-test of a vertical modify recommended.

- [x] (unplanned, 2026-09-15) — **Stock+option combo routing limits, found on a
  live paper Gateway (1.4.28–1.4.35)**. Placing stock-leg combos surfaced a chain
  of IB requirements, resolved via stderr order-lifecycle logging
  (`[placeOrder]`/`[openOrder]`/`[orderStatus … whyHeld]`, retained). Findings:
  (a) an option combo modify was rejected with IB **321** because
  `IBKRClient::openOrder` didn't copy `c.comboLegs` back into the stored order →
  fixed by copying the legs (1.4.28); the combo credit price also showed "—"
  (signed net ≤ 0) → BAG Limit now shows `%+.2f`. (b) A **2-leg** stock+option
  combo (buy-write / married put) needs `smartComboRoutingParams NonGuaranteed=1`
  or IB won't accept it (1.4.30); it must be set **only** on 2-leg combos —
  setting it on a 3-leg combo yields IB **10043** ("Missing or invalid
  NonGuaranteed value … two legs can only be set as non-guaranteed"), so the flag
  is now `hasStock && legs==2` (1.4.34). (c) A **>2-leg** stock+option combo
  (collar / conversion / reversal) can't be placed as a single BAG at all: the
  non-guaranteed form is rejected (10043) and the guaranteed form is silently
  dropped (no ack/error). These three templates are **greyed out** in the
  strategy picker (a stock leg + >2 legs is gated off) with a tooltip; kept for
  later — legging them in as separate orders is future work (1.4.35). Verticals /
  condors (all-option, any size) and 2-leg stock combos work. `ContractSpec`
  gains `nonGuaranteed`; `PlaceOrder` emits the routing param; `openOrder` reads
  it back so an in-place modify re-sends it.

- [x] (unplanned, 2026-09-16) — **Price-ladder box on inline order-modify
  (1.4.36–1.4.41)**. Clicking a working order's primary price cell (Order Book
  or Orders blotter) opens a small floating ladder under the cell so the user can
  scroll and click a price instead of typing. Built incrementally against a live
  paper Gateway:
  - **1.4.36** — the ladder box itself: an on-demand market-data subscription on
    a reserved reqId (`OrdersWindow::kQuoteReqId = 8002`) for the edited order's
    own contract, torn down when the edit ends. A `NoFocusOnAppearing` floating
    `##pxladder` window (so it doesn't steal typing focus from the cell's
    `InputText`) rendered after the table, anchored under the captured price-cell
    rect. Rungs step by the contract's **real minTick** (from `tickReqParams` →
    `MsgTickReqParams.minTick` → `onTickReqParams(tickerId, bboExchange, minTick)`,
    routed to `OnQuoteParams`); click a rung to snap that value into the price
    buffer. Callbacks `OnRequestQuote(spec)` / `OnCancelQuote`, inbound
    `OnQuoteTick(field, price)` (1=bid 2=ask 4=last) / `OnQuoteParams(minTick)`;
    a stock order with an empty spec synthesizes a STK spec from the symbol.
  - **1.4.37** — colour-code the rungs: ask red, bid green, mid yellow; ±80-tick
    span so there's room to scroll; auto-centre once on the money via
    `SetScrollHereY` at `k==0`.
  - **1.4.38** — dropped the separate Ask/Mid/Bid header rows; the ask/mid/bid
    labels are tagged inline on their own rungs instead.
  - **1.4.40** — **combo (BAG) quote synthesis.** IB does not stream a BAG quote
    on paper/delayed feeds, so on a vertical the ladder showed rungs but no
    bid/ask/mid (confirmed live: `[placeOrder … secType=BAG]` had no quote come
    back). When the edited order is a combo, each leg is subscribed on its own
    reqId (`kLegQuoteBase = 8003 … +kMaxLegQuotes-1`, i.e. 8003–8008; secType
    inferred per leg — ratio ≥ 100 ⇒ equity STK else OPT) and the combo net NBBO
    is synthesized in `RecomputeComboQuote()` using the same signed-net convention
    as the order limit (BUY leg adds, SELL leg subtracts; equity share ratio
    normalised by 100): net-bid = passive fill (buy@bid / sell@ask), net-ask =
    marketable fill (buy@ask / sell@bid), mid = their average — waits until every
    leg has a two-sided (or last) quote. main.cpp routes 8003–8008 ticks/params to
    `OnLegQuoteTick`/`OnLegQuoteParams`; `OnCancelQuote` cancels the whole block;
    `OnRequestLegQuotes(legs)` subscribes them. Single-contract orders keep the
    direct quote path unchanged.
  - **1.4.41** — the mid is an average of two tick-aligned quotes, so it landed
    half a tick off the grid and matched no rung (no yellow tag); snap it to the
    nearest tick for tagging, and treat any non-zero bid/ask (negative combo
    credits included) as a valid two-sided mid rather than falling back to last.
  Verified live with markets open: bid/ask/mid all show on the combo modify
  ladder. UI↔callback wiring only (no pure-logic change), so no new tests.

- [x] (note, 2026-09-17) — **Rolling is already manual-capable; "dedicated
  rolling" reframed as convenience-only, still deferred.** The deferred "rolling"
  item (from the Phase 3 design note + the authoritative-links entry) was framed
  as needing the combo ticket generalized beyond same-expiry verticals — but
  **Phase B did exactly that**, so a roll needs no new capability. Verified live:
  the user assembled a diagonal roll by hand in the cross-expiry N-leg cart and
  IB accepted it as one 4-leg all-option BAG — `[placeOrder 37225] secType=BAG
  type=LMT BUY qty=1 lmt=6.82 legs=4 nonGuar=0` with two BUY/SELL pairs in
  different conId blocks (two expiries' verticals: close one + open another) →
  PreSubmitted → Submitted, no error. `nonGuar=0` is correct — all-option combos
  are guaranteed at any leg count; the NonGuaranteed=1 rule only applies to 2-leg
  *stock* combos. Because it was submitted through the app's combo path,
  `RecordComboLink` fired, so the resulting net positions group as one
  authoritative strategy (no `~`); a leg that nets flat against an existing
  position just drops out and the link self-heals. So what "dedicated rolling"
  would add is **pure UX sugar, not a functional gap**: a one-click action that
  *pre-fills* the cart with the closing legs (opposite side, held qty) + a
  suggested new expiry/strike, instead of hand-picking all legs — the order sent
  underneath is identical to what already works. Possible future shape (user's
  idea): a **right-click "Roll…" on a Portfolio single leg or strategy group**
  that seeds the Options-Chain cart from the held position. Still deferred; not
  blocking.

- [x] **INDEX option trading (1.4.45–1.5.3; plan `.claude/plans/index-options.md`)**.
  Extend the Options Chain from stocks/ETFs to cash-settled index underlyings
  (SPX/NDX/RUT/VIX/XSP/…). Futures options (FOP) deferred to a later phase.
  - **IO-1 + IO-2 — underlying secType plumbing (1.4.45, 1.5.0)**. Added
    `m_underlyingSecType` ("STK"/"IND") + `isIndex()`, persisted as
    `OPT_UNDERLYING_SECTYPE`; `OnRequestUnderlying`/`OnReqSecDefOptParams`
    callbacks carry the secType. main.cpp resolves + streams an IND underlying
    via a `ContractSpec` on its native exchange (seed map SPX/VIX/RUT/…→CBOE,
    NDX/NQX→NASDAQ; empty lets IB resolve), keeping the proven bare-symbol STK
    path byte-identical, and sends the real `underlyingSecType` to
    `reqSecDefOptParams` (was hardcoded "STK" — that was IO-2's whole content).
    Initially shipped a manual STK/IND toggle (1.4.45); replaced it (1.5.0) with
    **auto-detection** in `SetSymbol` — the symbol-search pick's `secType` wins
    (the dropdown already returns IND), with a known-index fallback for a typed
    symbol / group broadcast; a dim read-only "IND" toolbar tag reflects it.
    Minor version bump to 1.5.0 for the new feature.
  - **IO-3 — per-expiry trading class (1.5.1 diag, 1.5.2 fix)**. Live SPX loaded
    the chain (conId 416904, 61 exps / 809 strikes) but **0DTE was empty**:
    `OnStrikeEnum` filtered every strike to `m_meta.tradingClass` ("SPX"), which
    drops PM-settled **SPXW** — and a 0DTE / 3rd-Friday date lists both SPX (AM)
    and SPXW (PM), so the tradeable strikes vanished. (That filter only exists to
    hide adjusted *equity* classes like TSLA1.) Fix (index only; equity path
    byte-identical): keep every class for display and record one class per expiry
    via the new pure `core::services::PreferOptionClass(current, candidate,
    symbol)` — preferring the weekly (class != symbol, since the AM monthly is
    untradeable 0DTE) — then thread that class (`m_expiryClass` / `ClassForExpiry`)
    into the subscription, leg-conId resolution (`OnReqOptionLegConId` gains a
    `tradingClass` arg), and the single-leg order spec, so a dual-class date
    routes to the PM contract. `[options][chain][index]` tests for
    `PreferOptionClass` (order-independent / sticky / idempotent; NDX/NDXP).
    Diagnosed via temporary `[optchain]` stderr logs (conId / secDefEnd class+
    exps+strikes+spot / first spot), removed once confirmed. **Confirmed live**:
    SPX 0DTE loads and a 0DTE put vertical filled.
  - **IO-4 — no stock legs for a cash-settled index (1.5.3)**. No tradeable
    share, so the `+Buy 100`/`+Sell 100` strip buttons are omitted for an index,
    the six stock-inclusive templates (covered call / married put / collar /
    buy-write / conversion / reversal) are greyed in the picker with an
    index-specific tooltip (alongside the existing >2-leg-stock-combo gate), and
    `AddOrToggleStockLeg` early-returns. Pure-option spreads unaffected.
  - **IO-5 — docs (this entry + architecture.md "Index options")**.
  European `BlackScholesPrice` is correct for index options (SPX/NDX/RUT/VIX are
  European), so the analysis-graph theoretical curve is if anything more accurate
  here; the ×100 multiplier comes from secDefOptParams as usual. 449/449 tests
  pass; builds clean.

- [x] **Option bracket orders (OB-1..OB-8; plan `.claude/plans/options-brackets.md`;
  live pass OB-9 pending)**. Close-At-Profit (TP) + Stop-Loss (SL) attached to an
  option/combo order, modelled on tastytrade's Bracket ticket. The TP/SL
  checkboxes are the mode: neither ticked sends a plain order, either/both sends a
  **native IB attached bracket** (children carry `parentId` + a shared OCA group;
  only the last child transmits, so IB activates the whole bracket atomically and
  holds the children server-side — they survive restart and protect a resting
  entry). Independent TP/SL, each with a `$`/`%` toggle, 10/25/50/75 % presets, a
  "% from entry" readout, per-child TIF, and live Est. P/L. Options-only (stock
  ChartWindow bracket unchanged).
  - **OB-1 (1.5.10)** — pure helpers in `OptionChain.h`: `BracketClosePrice`
    (close-net magnitude, signed for credit/debit, tick-snapped, floored at 0),
    `BracketPctFromPrice` (the `$`-mode inverse), `BracketEstPnL`. `[options]
    [bracket]` tests (6 cases) use the reference ticket (E=0.06 credit → TP
    16.67%=0.05/1.00, SL 33.33%=0.08/2.00) + debit / $↔% round-trip / tick /
    degenerate.
  - **OB-2 (1.5.11)** — `OptionsChainWindow::OnBracketSubmit(entry, children)` +
    the main.cpp native-attach chain builder (parentId / `OBR_<id>` OCA / transmit
    chain; combo link recorded for the opening entry only).
  - **OB-3 (1.5.12)** — the shared header-only widget `ui::BracketChildForm`
    (`BracketChildState` + `BracketContext` + `BracketRecompute` +
    `DrawBracketChildForm`) renders the two boxes on the chain ticket; they
    collapse to a header row when off. Review & Send builds the flipped-combo
    children (`BuildBracketChildren`) and calls OnBracketSubmit, else the plain
    OnOrderSubmit.
  - **OB-4 (1.5.13)** — confirm popup shows all three legs (TP +Est/%, SL
    trigger/limit −Est/%, R:R) + after-hours guard (flag children outsideRth,
    upgrade a plain Stop to Stop-Limit, orange warning).
  - **OB-5 (1.5.14)** — persist the TP/SL enables + `$`/`%` modes + percents +
    stop type + TIFs in the optionschain block of `singleton-settings.cfg`
    (`OPT_BRK_*`); prices re-derive from each entry, so "TP on at 50% GTC on a
    vertical" returns across restart.
  - **OB-6 (1.5.15)** — right-click a working option/combo order in the Orders
    "Open" blotter → **Attach TP / SL…**: children submitted with `parentId` = the
    working order (held dormant by IB until it fills). Child builder + attach
    popup (`DrawBracketAttachPopup`) extracted into `BracketChildForm.h` and reused
    by OB-3/OB-7. OrdersWindow-only (OPT/BAG); TradingWindow blotter is stock-only.
  - **OB-7 (1.5.16)** — right-click an option position / all-option strategy group
    in the Portfolio → **Protect (TP / SL)…**: standalone OCA closers (no parent).
    `BuildProtectEntry` synthesizes an OPT (single leg) or a BAG (group: each
    leg's opening action, gcd combo qty, signed net avg cost) that the shared
    widget flips into the closers.
  - **OB-8 (1.5.17)** — the Orders "Open" tab groups a bracket's entry + TP/SL
    under a collapsible node with **Cancel all**, keyed by ocaGroup
    (`OBR_`/`BRK_`/`OPR_`; an `OBR_`/`BRK_` node also pulls in the live entry
    parent). ≥2 members = a node; everything else stays flat, member rows keep
    their inline modify / attach menu.
  - **OB-9 (verified live, 2026-09-21)** — paper-Gateway pass on a live market,
    all confirmed against IB order-lifecycle logs: combo **STP LMT** BAG accepted
    (no TP-only fallback needed); flipped-combo **close-net sign** correct on both
    credit and debit spreads; native-attach transmit chain (parent transmit=0,
    last child transmit=1) with children held `whyHeld=child,trigger` until the
    parent fills, then activating; **restart survival** (children come back
    PreSubmitted after relaunch); **entry modify** on a working parent doesn't
    detach the bracket; **OCA cancel-survivor** — a TP fill cancels the SL
    sibling (observed live: "Order cancelled" toast + STP → History as Cancelled);
    **Case A** attach-to-working-order OK; **Case B** protect places the correct
    closer and its TP fill net-reduced the position to flat.
    Two live-found fixes shipped during the pass:
    - **(1.5.19)** — child prices rejected with IB **error 110** (off the combo
      net tick): the close was snapped to $0.01 but the combo's real net tick is
      coarser (a nickel). Added `core::services::InferOptTick(entryNetMag)` — the
      coarsest of the standard chain (0.10 ⊃ 0.05 ⊃ 0.01) that divides the
      IB-accepted entry net is a multiple of the true tick, so snapping children
      to it always conforms. Wired into `BuildBracketChildren` + the ticket /
      attach / protect display ticks. `[options][bracket]` test.
    - **(1.5.20)** — protecting a *winner* (long call cost 6.21, SELL stop at
      12.50 locks a +$629 gain) showed "Est. Loss −629.38": `BracketEstPnL` is a
      magnitude and the boxes hardcoded TP=+/SL=−. Added sign-aware
      `core::services::BracketClosePnL(entryNetMag, closeMag, creditStrategy, qty,
      mult)` (long: close−entry; short/credit: entry−close); the TP/SL boxes +
      the entry-time confirm popup now label/colour Est. by the actual sign. The
      order itself was already correct. `[options][bracket]` test.
    Note: an OCA cancel that fires while the app is **closed** leaves no History
    row on restart — IB doesn't re-serve cancelled orders and the app never
    witnessed the cancel; the position is still correctly flat (OCA is enforced
    server-side). Observing the cancel in-app requires the app running at fill
    time. 456/456 ctest pass; builds clean. **Option bracket orders complete.**

- [x] (unplanned, 2026-09-21) — **Portfolio combo rows: net avg cost + net mark
  price (1.5.22)**. A grouped option-strategy parent row (`DrawPositionsTable`)
  showed `--` for both the Avg Cost and Price columns — only the per-leg rows had
  prices. Filled both with the **signed net per-combo premium** (debit +, credit
  −): the group's summed `costBasis` / `marketValue` (already signed per leg —
  short legs negative) divided by `(legMultiplier × comboQty)`, recovering the
  same signed-net BAG convention the order ticket uses. The multiplier is read
  off the group's first OPT leg (default 100); guarded by an integer `comboQty`
  and a positive denominator, so single legs (rendered flat via `DrawPositionRow`)
  and non-integer combos (`comboQty == 0`, mixed leg quantities) keep the prior
  display. UI-only (no pure-logic change), so no new tests; build clean. Live
  paper glance on a real vertical recommended to confirm the debit/credit signs.

- [x] (unplanned, 2026-09-21) — **Portfolio NAV (value-over-time) curve —
  build-forward + persisted (1.5.24)**. The equity-curve panel
  (`DrawEquityCurve`) only appended one net-liq point in `OnAccountEnd` (which
  fires on a completed **positions** batch — essentially once at connect),
  skipped the snapshot when net-liq was 0, plotted wall-clock time, and was
  never persisted — so in practice it showed the "history builds…" placeholder
  or a single flat reference line and reset to empty every launch. Reworked into
  a real portfolio-value-over-time curve, IB PortfolioAnalyst-NAV style, **built
  forward** (IB's TWS socket API exposes no historical NAV — that lives in the
  separate Flex Web Service, deferred). New `PortfolioWindow::SampleEquity()`
  takes a throttled net-liq snapshot (replace-in-place under ~1 point/min within
  a local day; a fresh point on each new local day so the prior day's close
  freezes), called from both `OnAccountEnd` and `OnPnL` (account-wide P&L
  arrives every few seconds while subscribed) so the series builds whether or
  not the panel is open. `LoadEquityCurve()` / `SaveEquityCurve()` persist to
  `~/.config/ibkr-trading-app/equity-curve.csv` (`epoch,equity,cash,positions`
  via `core::services::AtomicWriteText`/`ReadTextFile`); on save, points before
  today collapse to one-per-day (end-of-day NAV, chronological last-of-day),
  today's intraday points stay, capped at 3000 rows. main.cpp: `LoadEquityCurve`
  in `FinishConnect(false)` (after `LoadSingletonSettingsFromFile`, so past days
  show from launch), a dirty-gated 15 s flush in `RenderTradingUI`, and a sync
  flush in `DestroyTradingWindows`. The allocation donut (`DrawAllocationDonut`)
  was already working and is unchanged. UI+wiring only (no pure-logic change),
  so no new tests; build clean.

- [x] (unplanned, 2026-09-21) — **Portfolio NAV curve keyed per account
  (1.5.26)**. The build-forward NAV series is now stored per account
  (`equity-curve-<account>.csv`, account code sanitized to alnum/`_`) instead of
  one global file, so a multi-account session keeps a distinct history each.
  `PortfolioWindow` remembers the loaded account in `m_equityAccount`;
  `EquityCurveFilePath()` derives the per-account path (empty → no account known
  → save/load no-op); `LoadEquityCurve(account)` swaps series on an account
  change — persisting the previous account's file first when the window is reused
  — and is a plain load when the window was just recreated (empty
  `m_equityAccount`). Wired at both switch paths: `FinishConnect(false)` passes
  `g_selectedAccount` (window recreated by Destroy/Create, which already flushed
  the old account before teardown), and the menu-bar account selector (mid-session
  switch, window reused) calls `LoadEquityCurve(g_selectedAccount)` right after
  `ResetAccountData` so the swap persists-old + loads-new. `SaveEquityCurve()`
  writes whichever account is currently loaded. Legacy single-file
  `equity-curve.csv` (pre-1.5.26) is not migrated — history rebuilds forward per
  account. Build clean.

- [x] (unplanned, 2026-09-21) — **Portfolio NAV curve: fix sliding single point +
  drop orphan Positions/Cash bands (1.5.27–1.5.28)**. Two live-found rendering
  issues on the reworked equity curve. **(1.5.27)** `SampleEquity` overwrote the
  last point's timestamp on every intraday refresh, so the "60 s since last
  point" gap kept resetting — the series never grew past one point whose time
  slid forward each second, rendering as a flat reference line that re-centered
  every frame ("running flat line at $X every second"). Fix: within the minute
  bucket, refresh only the point's value and **keep its anchor timestamp** so a
  new point appends once the interval actually elapses; also gate the dirty flag
  on a real value change so an idle account doesn't rewrite an identical file
  every 15 s. **(1.5.28)** `DrawEquityCurve` shaded stacked Positions(0..pos) /
  Cash(pos..equity) bands, but the Y-axis auto-fits tightly around the equity
  value — anything anchored near $0 fell off-screen while its legend entry still
  showed (user saw the legend, no plot). Replaced the two bands with a single NAV
  line plus a faint area fill down to the padded axis floor (IB-style); the
  cash-vs-positions split already lives in the allocation donut. Build clean.

- [x] (unplanned, 2026-09-28) — **Replay: removed the no-op "Tick fills"
  checkbox (1.5.34)**. The Replay toolbar showed a "Tick fills" toggle that did
  nothing: `m_tickFills` was only persisted to `replay-windows.cfg`
  (`TICKFILLS:`), never read by the fill loop, and nothing called
  `IBKRClient::ReqHistoricalTicks` or `ReplayEngine::EvaluateTick`, so fills were
  always bar-based regardless. Rather than wire it, the user chose to hide it for
  now. The planned design (`replay.md` §6.2) pre-fetches a full day of ticks,
  which IB pacing (1,000 ticks/request, ~60 requests per 10 min) puts at 60–90
  min and 50–100 MB per liquid-stock day; a targeted per-bar fetch (only for bars
  whose range contains a working order's price) was proposed as the cheaper
  alternative when this is revisited. Removed the checkbox, `m_tickFills` +
  `getTickFills`/`setTickFills`, and the save/parse/restore of `TICKFILLS:`
  (the loader's prefix chain has no terminal `else`, so an old `TICKFILLS:` line
  is simply skipped). Kept the real building blocks for the revisit:
  `EvaluateTick` (still covered by `[replay]`), `ReqHistoricalTicks` +
  `MsgHistoricalTick` dispatch, and `HistoricalRange::ticks`/`ticksDate`. Note
  `EvaluateTick` only resolves Market/Limit/Stop/StopLimit/MIT/LIT/Midprice —
  Trail/TrailLimit/MOC/LOC/MTL/Relative must stay on the bar path, so any future
  hybrid has to partition orders by type to avoid double fills. 456/456 tests
  pass; build clean.

- [x] (unplanned, 2026-09-28) — **Portfolio strategy grouping: three bug fixes
  from an audit (1.5.35)**.
  1. **Combo links + ungroups were wiped on restart.** `SerializeSettings`
     pruned `PORT_LINK` / `PORT_UNGROUP` to conIds present in `m_positions`, but
     the singleton-settings flush runs on the first frame after connect (its
     timer starts at 0), before IB delivers positions — so every conId looked
     dead, both lists serialized empty, and the file was overwritten (the user's
     `singleton-settings.cfg` indeed had neither key). Symptom: ungrouped legs
     re-group and in-app combos lose certainty (`~`) after a restart; an account
     switch (`ResetAccountData` clears positions) wiped them the same way. Fix:
     new `m_positionsLoaded` flag, set in `OnAccountEnd` (positionEnd — the
     snapshot is complete) and cleared in `ResetAccountData`; sets are pruned only
     when it's true, otherwise saved verbatim. The helpers moved from an
     anonymous namespace in `PortfolioWindow.cpp` to `core::services` in
     `OptionStrategy.h` as `ParseConIdSets` / `FormatConIdSets(sets, positions,
     prune)` so they're unit-tested. **Verified live (2026-09-28):** an
     ungrouped strategy stayed ungrouped across an app restart.
  2. **Right-click menu could act on the wrong strategy.** Strategy rows took
     their ImGui ID from `underlying + label`, and several labels carry no strikes
     ("Iron Condor", "Iron Butterfly", "Condor", "N legs", "Combo (N legs)"). Two
     same-expiry iron condors placed as combos shared an ID: expanding one
     expanded both, and the context menu rendered Ungroup / Protect twice, the
     first pair acting on the *first* group — so **Protect (TP / SL)** could
     place closers on the wrong legs. Fix: new pure
     `StrategyGroupKey(group, positions)` (sorted leg conIds, index fallback)
     used for the `###` identity.
  3. **Mislabelled structures, shown as certain when linked.** `twoLegGroup`
     didn't check signs: a long call + short put at one strike was a "Straddle"
     (it's a synthetic), at different strikes a "Strangle" (a risk reversal —
     both templates exist in the chain's strategy picker, so placing one showed
     the wrong strategy with no `~`), and two long calls across expiries a
     "Calendar". The 2C+2P iron check only counted rights, so a box spread or two
     long straddles became "Iron Condor". Fix: new `StrategyKind::Synthetic`
     ("Synthetic Long/Short") and `RiskReversal` ("Bullish/Bearish Risk
     Reversal"); straddle/strangle require same-sign legs and calendar/diagonal
     opposite-sign; iron condor/butterfly require long pLo / short pHi / short
     cLo / long cHi (or all flipped → labelled "Reverse"), equal size, and
     `pHi <= cLo`, else `nullopt` so the heuristic decomposes it into verticals
     (a box → two verticals) or a link names it Custom.
  16 new `[strategy]` cases (`[signs]`, `[key]`, `[persist]`); 472/472 tests
  pass; build clean. Upgrades noted but not done: grouped-view sorting by
  aggregate, strikes in iron condor / condor labels, per-partition decompose
  fallback, double calendars, ratio-aware links.

- [x] (unplanned, 2026-09-28) — **Options order ticket: audit fixes + price
  safety (1.5.37)**. From an audit of the chain's order form:
  1. **Single-leg ratio inflated the stats, not the order.** The ratio box
     showed on a one-leg ticket; `RecomputeTicketMetrics` (and
     `BuildAnalysisInput`) used `ratio × qty` while a single option order sends
     only `Qty` — ratio 3 / qty 1 showed Max Loss and Delta for 3 contracts and
     sent 1. A combo cut down to one leg kept its ratio the same way. Fix:
     `NormalizeSingleLegRatio` pins a lone option leg's ratio to 1 (from
     `AddOrToggleLeg`, `RemoveLeg`, `AfterLegEdit` — templates go through the
     last), the input is replaced by a dim "1" with a tooltip, and both metric
     builders use ratio 1 for a single leg so the numbers match what's sent.
  2. **Confirm popup couldn't tell calendar/diagonal legs apart** — it printed
     only the first leg's expiry and no per-leg expiry. Now multi-expiry combos
     show "(multi-expiry)" in the header and the expiry on each leg; the header
     expiry comes from the first *option* leg (an equity leg has none).
  3. **Confirm popup showed Max Profit/Loss for multi-expiry combos**, which the
     ticket strip hides as meaningless — now the same "multi-expiry — see
     Analysis graph" line.
  4. **Net bid/ask row vanished on a 0.00 bid** (`bid <= 0 || ask <= 0`) — common
     on cheap far-OTM wings / 0DTE credit spreads. Factored into `NetBidAsk`,
     which treats a 0.00 bid as a real quote and only a missing ask as unquoted.
  5. **Prices rounded to $0.01, not the contract tick (IB error 110 risk).** The
     default mid, the mid/nat/net buttons and typed values all used
     `RoundToTick(…, 0.01)`, off-grid for nickel/dime classes (SPX). New pure
     `core::services::OptionTickAt(price, minTick, bid, ask)` applies the US $3
     step-up with IB's per-contract `minTick` — now routed from `tickReqParams`
     for the chain's quote pool (main.cpp 22000–22999 → `OnOptionMinTick` →
     `OptionQuote::minTick`) — and uses the live quote to recognise
     penny-everywhere classes; unknown → the 0.05/0.10 grid every class accepts.
     `TicketTick` (single leg: its own; combo: coarsest option leg) /
     `SnapToTicket` replace every ticket rounding: default (`ResetDefaultLimit`,
     which also deduplicates five copies of the default-limit code), buttons,
     typed value on `IsItemDeactivatedAfterEdit`, and a final snap on Send. A
     single-leg price that snaps to 0.00 is refused with a status message.
  6. **Marketable / fat-finger warning** (upgrade). New pure
     `core::services::CheckLimitAgainstMarket` → `LimitCheck::{Ok, Marketable,
     FarThrough, SignFlip}`; the ticket (under the price row; band height
     reserves 2 lines while a warning shows) and the confirm popup (on the exact
     price sent) show it wrapped: Marketable (amber — fills now), FarThrough (red
     — > max(20%, $0.10) past the natural, likely a typo), SignFlip (red — a
     positive net on a spread that trades as a credit pays a debit). Warning
     only; Send isn't blocked.
  9 new `[options][ticket]` cases; 481/481 tests pass; build clean. Live check
  recommended: an SPX vertical's default net should land on a nickel, and
  typing a positive net on a credit spread should show the sign-flip warning.

- [x] (unplanned, 2026-09-28) — **Orders blotter names combo strategies; DTE in
  the options confirm popup; Windows test-name fix (1.5.38)**.
  1. **Combo label.** The Orders Open/History rows labelled every 2-leg BAG
     "SYM vertical" by leg count, so a call calendar showed as a vertical. A
     combo order carries only leg conIds, so `OrdersWindow` now resolves each
     leg's contract once (`OnResolveComboLeg` → main.cpp
     `ReqContractDetailsSpec` by conId on rotating reqIds 21100–21199 →
     `SetComboLegInfo`; legs the chain just resolved at submit are seeded
     directly, so a fresh order is named immediately) and names it with the new
     pure `core::services::ComboStrategyLabel(symbol, legs)` — the same shape
     logic as the portfolio grouping, applied to synthetic positions (qty =
     ±ratio, leg actions flipped when the BAG is sold). E.g. "SPY 600C Calendar
     (Oct16/Nov20)", "SPY Oct16 600/605 Bull Call". Until the legs resolve the
     row shows a neutral "SYM combo (N legs)". Hovering the label lists each leg
     (action, ratio, option label). The label is saved as `LABEL` in the history
     file so a reloaded combo keeps its name; the attach-bracket popup summary
     uses it too. 3 `[strategy][combo-label]` cases.
  2. **DTE in the confirm popup.** Expiries on the options confirm popup (combo
     header, each calendar/diagonal leg, single leg) now read
     "20261016 (18 DTE)".
  3. **Windows CI.** Two test names added in 1.5.37 contained an em-dash; ctest
     on Windows mangles non-ASCII names and reported them failed. Replaced with
     ASCII hyphens (same fix as 1.5.29); testing.md now notes the ASCII rule.
  484/484 tests pass; build clean.

- [x] (unplanned, 2026-09-28) — **Options ticket: calendar default net priced
  from one leg (1.5.39)**. Live report: an SPY call calendar (9/10 DTE, 767)
  defaulted to Net −6.05 while the net mid was a 0.41 debit, and sending without
  touching the price placed the order as a credit (`lmt=-6.70`). Cause: a leg on
  another expiry isn't subscribed until it's added, so `ResetDefaultLimit` ran
  with that leg unquoted (`LegMid` = 0) and netted only the short leg; nothing
  re-priced the default when the quote arrived, and the sign-flip warning was
  silent because `NetBidAsk` also needs every leg. Fix: `ResetDefaultLimit` now
  zeroes the limit and sets `m_limitDefaultPending`; `ApplyDefaultLimitIfReady`
  (called each frame from `DrawOrderTicket`) prices it once every leg is quoted
  (`LegQuoted`: ask > 0, bid >= 0; equity leg needs an underlying price). While
  pending the ticket shows "waiting for leg quotes" and Send is disabled. Any
  user price (typed, a price button, a net cell) clears the pending flag so a
  late quote never overwrites it. UI only; 484/484 tests pass.

- [x] (unplanned, 2026-09-28) — **Portfolio: combo that filled while the app
  was closed wasn't named (1.5.40)**. Live report: an SPY call calendar sent
  from the chain filled with the app closed, and the Portfolio didn't show it as
  a calendar. Two causes:
  1. **The combo link was pruned before the fill.** `RecordComboLink` records a
     combo's legs at submit, but every save pruned `PORT_LINK` sets to legs that
     are held positions — a still-resting combo has none, so its link was
     deleted (the user's `singleton-settings.cfg` held only an older link). Fix:
     `FormatConIdSets` takes a `keep` set; main.cpp's `PushWorkingComboLegs`
     sends the leg conIds of every non-terminal BAG order in `g_liveOrders` to
     `PortfolioWindow::SetWorkingComboLegs` (on submit, openOrder, orderStatus,
     openOrderEnd), and links are pruned only once both positions
     (positionEnd) and open orders (openOrderEnd, reset per
     `ReqAllOpenOrders`) are loaded. A cancelled combo still self-cleans once
     it's neither working nor held.
  2. **The heuristic couldn't find a calendar in a mixed bucket.** With other
     SPY options held, the >2-leg bucket is decomposed into same-expiry
     verticals and the calendar's legs (different expiries) fell out as
     singles. `decompose` now pairs leftover legs with the same right + strike,
     opposite signs, equal size and different expiries into a (`~`) Calendar.
     This also names the user's current calendar, whose link was already lost.
  3 new cases (`[strategy][calendar]` ×2, `[strategy][persist]`); 487/487 pass.

- [x] (unplanned, 2026-09-29) — **Scanner Trend column redrawn (1.5.41)**. The
  Trend cell was one ImPlot plot per row: 24 px tall (taller than the text rows,
  so rows were uneven) and never re-fit, so when the 30 daily closes replaced the
  early live-tick trail the line kept the old scale and clipped or went flat.
  Now drawn directly with the window draw list: scaled to the series' own
  min/max, one text line tall, a faint area fill, a dot on the latest price,
  green/red by first vs last, and a hover tooltip (point count, daily closes vs
  live ticks, % change, low/high). Fewer than 5 points or a flat series shows
  "—" instead of a noise line. `implot.h` dropped from `ScannerWindow.cpp`
  (no other use). UI only; 487/487 tests pass.

- [x] (unplanned, 2026-10-01) — **Analyze held positions in the Strategy
  Analysis window (1.5.42)**. Right-click a Portfolio strategy group or option
  leg → **Analyze** pins the analysis window to those legs instead of the
  Options Chain ticket; a "Position: <label> x" header shows the pin, and the
  **x**, the ticket's **Analysis** button, closing the window, or the position
  going away (once positions are loaded) returns it to the ticket.
  - **Pure (`OptionPricing.h`)**: `ImpliedVolFromPrice` (bisection on
    `BlackScholesPrice`; 0 when no vol in (0.0001, 5) fits — below intrinsic,
    expired, no spot), `BlackScholesGreeks` (per-share delta, theta per day),
    and the shared `kAssumedRiskFreeRate` (the window's private constant now
    points at it). **`OptionChain.h`**: `DaysFromCivil` + `ExpiryDte` (counted
    like the chain's expiry tabs). **`OptionStrategy.h`**:
    `BuildPositionAnalysis(held, spot, y, m, d)` → `PositionAnalysis` — legs at
    their signed held size, `netPrice` from the cost basis (the real entry, not
    today's mid), combo qty = gcd, multi-expiry flag, stock legs carried; IB
    gives no IV/greeks for positions, so each leg's IV is backed out of its mark
    and delta/theta come from Black-Scholes.
  - **`PortfolioWindow`**: `OnAnalyze(conIds, label, symbol)` menu items,
    `BuildAnalysisInput(conIds, spot, label, out)`, `positionsLoaded()`.
    **`StrategyAnalysisWindow`**: `Input.pinnedLabel` + `OnUnpin`.
  - **`main.cpp`**: `AnalysisPin` / `PinAnalysis` / `UnpinAnalysis`; the
    underlying streams on reqId 21200 (an index via the shared
    `IndexExchanges()` map, also used by the chain now); per-frame push builds
    from the Portfolio while pinned, else from the chain ticket.
  15 new cases (`[options][pricing][iv]`, `[greeks]`, `[dte]`,
  `[strategy][analysis]`); 494/494 pass; build clean.

- [x] (unplanned, 2026-10-02) — **Portfolio: group legs manually (1.5.43)**.
  The other half of Ungroup / Re-group: Ctrl+click Portfolio legs to select them
  (teal rows; the toolbar shows "N legs selected" + Clear), then right-click any
  leg or group → **Group N selected legs as strategy**. Disabled with a reason
  unless 2+ held legs, one underlying, at least one option, option/stock only.
  Merges are fed to `ClassifyStrategies` as `ComboLink`s with
  `GroupSource::Manual`, **ahead of** the in-app combo links, so the user's
  grouping claims its legs first; named by the same shape logic, no `~`, hover
  "Grouped by you". **Ungroup legs** on a merged group removes the merge (legs
  return to automatic grouping) instead of pinning them flat. New pure helpers
  in `OptionStrategy.h`: `ApplyManualMerge` (drops earlier merges sharing a
  leg; strips the legs from the pinned-flat sets, since a pinned leg would
  block the merge from matching; drops sets left with <2 legs) and
  `FindManualMerge`. Persisted as `PORT_MERGE` in the Portfolio block of
  `singleton-settings.cfg`, pruned once positions load like `PORT_UNGROUP`.
  3 `[strategy][merge]` cases; 497/497 pass; build clean.

- [x] (unplanned, 2026-10-02) — **Portfolio: Roll… a held option position
  (1.5.44)**. Right-click a Portfolio option leg or all-option strategy group →
  **Roll…** stages a combo in the Options Chain cart: the held legs closed
  (buy back shorts, sell out longs) plus the same legs reopened one expiry out,
  at combo qty = gcd of the leg sizes. Each leg rolls to the first listed expiry
  after its own, so a calendar keeps its shape; strikes are kept and the user
  adjusts strikes / expiry with the cart steppers, then sends as usual (default
  net waits for every leg's quote). The chain switches to the underlying and
  loads itself first if needed (`StageRoll` → `m_pendingRoll` → applied in
  `OnSecDefOptParamsEnd`) and shows the new expiry's tab. Limited to 1–3 option
  legs (a roll doubles the legs; 6 per combo). Pure `BuildRollPlan` in
  `OptionStrategy.h`. **Combo links now skip closing legs**: a combo's
  Portfolio link records only the legs that open or add (`OpeningComboLegs`,
  main.cpp `ComboLinkLegs`) — before, a roll's link included the legs that go
  flat on fill and so never matched, leaving the new legs to the `~` heuristic.
  4 `[strategy][roll]` cases; 501/501 pass; build clean.

- [x] (unplanned, 2026-10-02) — **Options confirm popup: margin impact via
  IB what-if (1.5.45)**. Opening the options confirm popup sends the entry to
  IB with `whatIf=true` (nothing is placed) and shows the answer under the
  order: initial / maintenance margin change (red when the requirement rises,
  with the after-trade total), estimated commission (or IB's min-max range),
  and IB's warning text (e.g. a margin deficiency). "checking with IB..." while
  waiting, "no answer from IB" after 10 s, IB's error text on a reject.
  Plumbing: `core::Order::whatIf` → `::Order::whatIf` in `PlaceOrder`;
  `IBKRClient::openOrder` turns a what-if ack into the new `MsgWhatIf`
  (`core::WhatIfResult`, `onWhatIf`) instead of an open order; pure
  `ParseMarginAmount` (IBKRUtils.h) maps IB's unset markers (empty, DBL_MAX) to
  NaN. main.cpp allocates a real order id per check (`g_whatIfOrderId`), routes
  its errors to the popup and keeps them out of the blotter / toasts, and drops
  any orderStatus for a what-if id (`g_whatIfIds`). Brackets check the entry
  only. Tests: `[queue][whatif]` dispatch + `[ibkr_utils][whatif]` parser;
  503/503 pass; build clean. Live check pending: IB's margin figures for a
  defined-risk spread vs a naked short.

- [x] (unplanned, 2026-10-02) — **Portfolio: strikes in four-leg labels +
  strategy rows follow the column sort (1.5.46)**.
  1. **Labels**: iron condor / iron butterfly / condor names now carry their
     strikes low to high, like verticals and butterflies already did — "SPY
     Oct16 590/595/605/610 Iron Condor", "SPX Oct16 4900/5000/5100 Iron
     Butterfly" (shared body once), "XYZ Oct16 100/105/110/115 Call Condor";
     "Reverse" stays as before. Two same-expiry condors no longer read alike.
  2. **Sorting**: in the grouped view, strategy rows were left in classifier
     order while the column sort only reordered legs. New pure
     `StrategySortValue` / `SortStrategyGroups` (OptionStrategy.h) sort groups
     and singles together by the clicked column, using the group's totals (net
     per-combo cost / mark, combo count, summed value / P&L / weight) and its
     first leg where there's no total (Realized P&L, Day Chg %).
  3. **Day P&L sort fix**: that column shows `dailyPnL` but `SortPositions`
     sorted it by `dayChange` (price change); both sorts now use `dailyPnL`.
  `[strategy]` label expectations updated + a `[strategy][sort]` case;
  504/504 pass; build clean.

- [x] (unplanned, 2026-10-02) — **Live roll follow-ups (1.5.47)**. From a live
  SPY roll (order 37263, filled):
  1. **Combo link pruned right after the fill.** Once the order hit Filled its
     legs left the working-combo keep set, and IB sends the new leg positions a
     few seconds later — the once-a-second save in between pruned the link
     (`PORT_LINK` had no entry), so the new legs fell back to the `~`
     heuristic. main.cpp `g_comboFilledAt` records when each BAG order first
     reached Filled; `PushWorkingComboLegs` keeps a filled combo's legs for
     10 minutes (`kComboFillGraceSec`).
  2. **One toast per combo fill.** IB reports a combo fill once per leg plus
     once for the combo, so a 4-leg roll raised 5 "Filled" toasts. A BAG order
     now toasts once ("BUY 1 SPY combo (4 legs)"); single orders unchanged.
  3. **Portfolio Performance tab** laid out with fixed 200 px columns and
     space-padded labels, which overlapped in a proportional font. Now a
     6-column fit-to-content table (three label|value pairs).
  504/504 pass; build clean.

- [x] (unplanned, 2026-10-02) — **Options ticket: mark each leg open / add /
  close / flip (1.5.48)**. A live roll's new SELL Oct09 767C landed on a
  contract already held long, so IB netted it into a close and the roll merged
  into an existing position with no warning. Each cart leg (after its BUY/SELL)
  and each leg in the confirm popup now carries a tag from the held position in
  that contract (the chain's `m_positions`, the qty-pill feed): dim **open** /
  **add**, amber **close**, red **flip** (closes and opens the rest on the other
  side), with a tooltip naming the held size. Leg quantity = ratio x Qty for a
  combo, Qty for a single leg. Pure `ClassifyLegEffect` / `LegEffectLabel` in
  `OptionStrategy.h`; `[strategy][leg-effect]` case. Action column widened
  (Symbol narrowed). 505/505 pass; build clean.

- [x] (unplanned, 2026-10-02) — **Leg in collars / conversions / reversals
  (1.5.49)**. IB won't take a stock leg plus 2+ option legs as one combo (10043
  non-guaranteed, silently dropped guaranteed), so these templates were greyed
  out and a hand-built cart got stuck. Now they're legged in — user's choice:
  **options first, then the stock at a marketable limit**.
  - **Ticket**: `legIn()` (pure `NeedsLegIn`: 1 stock + ≥2 option legs). The
    Net field becomes "Opt net" and prices only the option legs (`NetMid` /
    `NetBidAsk` skip the stock); the stats / analysis graph add the stock back
    at its marketable price (`StockLegNet`) so the payoff covers the package.
    An amber note replaces the TP/SL boxes (no bracket on a legged-in combo).
    Send builds an option-only BAG plus `m_pendingStock` (shares = ratio x
    Qty, limit = `MarketableStockLimit`: ask to buy / bid to sell, rounded
    outward to the cent). Confirm popup lists both steps, warns to keep the app
    running, and labels the what-if "option combo only". `SubmitPending()`
    replaces the three duplicated submit blocks. Templates re-enabled (only the
    index block remains).
  - **main.cpp**: `SubmitChainOrder` (the old chain submit lambda, now shared)
    records the link with the stock conId added. `g_pendingStockLegs[optId]`
    holds the stock order; when the option combo reaches Filled / Cancelled /
    Rejected (orderStatus or the onError reject path), `SendLegInStock` sends
    the stock for the combos that filled, re-priced at the chain's live ask/bid
    (submit-time price as fallback), with toasts for sent / not sent (no fill,
    no quote, not connected). Pending stock and its working / just-filled order
    keep the stock conId in the link keep set (`g_legInStockOrders`). In memory
    only — the app must be running when the options fill.
  `[options][legin]` tests (NeedsLegIn, MarketableStockLimit); 507/507 pass;
  build clean. Live check pending.

- [x] (unplanned, 2026-10-02) — **Modify safety: no edits before IB accepts,
  a refused change never rejects the order (1.5.50)**. Live log: combo 37268
  was placed, and before IB acknowledged it (no openOrder yet, status
  Pending) the user changed its net in the blotter; IB answered the re-place
  with **103 "Duplicate order id"**. `onError` treated any error on a live
  order as a rejection, so the app showed 37268 Rejected although the order
  may still be working at IB.
  1. **No inline edit while Pending** (OrdersWindow + TradingWindow blotters):
     the cells aren't clickable until IB accepts; hover says "Waiting for IB to
     accept the order".
  2. **`g_modifyInFlight`** (main.cpp): `ApplyOrderModification` and the chart
     drag-modify insert the id; the next openOrder / orderStatus for it clears
     it. An error (< 2000) while it's set refused the change, not the order:
     a "Change not accepted" toast with IB's reason, the open orders are
     re-read (`ReqAllOpenOrders`) so the blotter shows IB's real price again,
     and the order is NOT marked Rejected.
  UI / wiring only; 507/507 pass; build clean.

- [x] (unplanned, 2026-10-02) — **Pending orders: cancellable again, "no reply"
  flagged (1.5.51)**. 1.5.50 reused the "not Pending" edit gate for the Cancel
  button, so an order IB never acknowledged showed Pending with no way to
  cancel it. Live logs showed why orders sat Pending: 37268 and 37270 got no
  openOrder / orderStatus / error at all, and 37268 wasn't in IB's open-order
  list at reconnect — consistent with IB Gateway (on the Windows host) holding
  them behind an order confirmation dialog.
  1. OrdersWindow splits `live` (Cancel button + attach menu, includes
     Pending) from `active` (inline edit, excludes Pending).
  2. Status column: amber **NO REPLY** after 5 s Pending, tooltip pointing at
     a Gateway / TWS confirmation dialog; `CheckUnacknowledgedOrders`
     (per frame, main.cpp) toasts "Order not acknowledged" once per order.
  3. `onError` 135 / 10147 (the order to cancel isn't found at IB) closes a
     still-open local order as Cancelled ("Not found at IB (never accepted)")
     instead of leaving it Pending; a leg-in's stock is dropped with it.
  UI / wiring only; 507/507 pass; build clean.

- [x] (unplanned, 2026-10-02) — **Conversion / reversal named in the Portfolio
  (1.5.53)**. First live leg-in (QBTS conversion): option combo 37280 filled,
  the app sent BUY 100 QBTS @ 16.43 (37281), filled — the leg-in path works.
  But the Portfolio named the linked group "Collar": the stock-link namer
  only counted legs. Long stock + long put + short call at the same strike
  and expiry is now "QBTS Oct16 17 Conversion"; short stock + short put + long
  call at one strike "… Reversal"; different strikes stay "Collar". 1 new
  `[strategy][link]` case; 508/508 pass. Also 1.5.52: `[whatIf <id>] reply`
  stderr line, to diagnose orders IB never acknowledged.

- [x] (unplanned, 2026-10-02) — **Margin check is opt-in (1.5.54)**. Every
  combo that IB never acknowledged (37268, 37270, 37272, 37274, 37285 — an
  INTC collar's option combo) was placed right after an automatic what-if
  that got no reply either. The confirm popup no longer sends the what-if on
  open; a **Check margin** button sends it on request. Confirms whether the
  what-if is what stalls Gateway.

- [x] (unplanned, 2026-10-02) — **Combos IB never acknowledged: Gateway
  crash, not a dialog (1.5.55)**. With Gateway's API log on, every unanswered
  combo (what-if 37287 and order 37288, INTC collar options) shows
  `ESecDefComboProcessor.finishProcessing` followed by a
  `NullPointerException ... jcomb.strategy.validator` — IB Gateway's combo
  validator crashes and drops the order with no reply. The earlier
  "confirmation dialog" theory was wrong. First attempt: stop sending a
  `multiplier` on the BAG contract (`MakeContractFromSpec`), which IB's
  documented combo form doesn't include. Unconfirmed — needs a live retest of
  the same INTC collar. 508/508 pass; build clean.

- [x] (unplanned, 2026-10-02) — **Collars go as one combo again; two steps
  opt-in (1.5.56)**. A live TWS test filled an INTC collar as ONE combo (BUY
  100 INTC + BUY Nov20 110P + SELL 130C, net 118.74 per share = 121.34 + 6.20 −
  8.80, the app's per-share convention). So IB does accept a stock + 2-option
  combo; the earlier "silently dropped" API attempts (1.4.35) were most likely
  the same IB Gateway 10.45 combo-validator crash (NullPointerException in
  `jcomb.strategy.validator`, seen in Gateway's API log for the INTC option
  combo too). The ticket now sends collar / conversion / reversal as one
  guaranteed BAG priced per share with the stock in the net (matching TWS);
  "Send in two steps" (`m_legInMode`, default off) keeps the 1.5.49 leg-in path
  as an opt-in. `legIn()` = mode on and `legInEligible()`. Gateway 10.45 may
  still drop these combos. (Correction, 1.5.59: TWS 10.45.1j crashes the same
  way through the API — see below.)
  508/508 pass; build clean.

- [x] (unplanned, 2026-10-02) — **1.5.56 restored as 1.5.58; 1.5.57 dropped**.
  A detached (dragged-out) Options Chain froze under WSLg: its confirm modal
  became a separate OS window hidden behind the chain. 1.5.57 pinned the modal
  to the chain's viewport (`SetNextWindowViewport`) but the freeze remained, so
  it was reverted. 1.5.56 runs fine on Windows — the freeze looks WSLg-specific
  (multi-viewport windows). Workaround on WSL: keep the chain docked in the main
  window, or press Esc to cancel the hidden confirm dialog. Both 1.5.56 and
  1.5.57 were briefly reverted to 1.5.55 for testing; 1.5.56's code returns
  unchanged under version 1.5.58.

- [x] (unplanned, 2026-10-02) — **Notification noise: replayed fills + option
  legs as "unguarded" shares (1.5.59)**. From a live Notifications screenshot.
  1. **Every connect re-toasted today's fills.** `FinishConnect` calls the
     unfiltered `ReqExecutions(8001)`, whose replies go through
     `onFillReceived` like live fills, so each restart raised a "Filled" toast
     per earlier execution. `core::Fill::historical` (set in
     `IBKRClient::execDetails` when `reqId >= 0`; IB sends live executions with
     -1) now skips the toast. Blotter, trade history and bracket handling still
     get the fill.
  2. **Option legs treated as stock positions.** `g_positions` is keyed by
     symbol and drives the chart / DOM position strips and the unguarded-stop
     guard. Option legs share the underlying's symbol, so each leg overwrote
     the SPY entry — "Unguarded position: SPY 1 sh @ $552.62" (a per-contract
     cost), the chart's SPY position strip and the DOM marker showed an option
     leg, and the toast re-fired as legs replaced each other.
     `IsSymbolLevelPosition` (not OPT/FOP/BAG) keeps option legs out of
     `g_positions` and the DOM `SetPosition` (they stay in the conId-keyed
     `g_optionPositions`). A per-position `pnlSingle` only writes the daily P&L
     when its conId matches the underlying's own position.
  3. "Order not acknowledged" no longer points at a confirmation dialog (the
     live cause was Gateway's combo validator dropping the order).
  `[fill][defaults]` asserts `historical == false`; 508/508 pass; build clean.
  4. **TWS log (10.45.1j) for the INTC collar.** The API combo-validator crash
     is not Gateway-only. Every INTC combo the app sent hit the same
     `NullPointerException` in `jcomb.strategy.validator` right after
     `ESecDefComboProcessor.finishProcessing`, with no reply to the API:
     37254 / 37256-37259 on TWS (3-leg collars with no multiplier, so 1.5.55
     didn't help) and 37287-37290 on Gateway. 37289/37290 were option-only,
     the same NOV 20 110P / 130C legs TWS filled from its own window. QBTS
     (37276, 37280) and SPY 4-leg combos with the same contract layout went
     through. TWS's own window places the combo under IB's combo contract
     (conid 28812380, "Combo EC substitution"); API orders go through
     `ESecDefComboProcessor`, where it crashes. Nothing in the order the app
     sends explains it; NO REPLY text and docs updated. Open question: every
     dropped combo also contained a put and a call on opposite sides at
     different strikes (a risk reversal), while the accepted QBTS combo had
     them at one strike and the SPY ones were verticals / calendars. A risk
     reversal on another symbol would tell INTC-specific from shape-specific.
     **Answered live (Gateway):** an AAPL collar (37293) and an INTC collar
     (37295) were dropped too, while an INTC conversion sent as one 3-leg BAG
     (37296: stock + put + call at one strike) was accepted and filled. So
     through the API, IB drops a combo whose put and call sit on opposite
     sides at different strikes; the same shape at one strike goes through.
  5. **IB warnings 2000-2999 no longer reject an order.** 37296 got 2161 ("we
     will cap the price of your Limit Order to 119.49 …") while working; the
     generic order-error path marked it Rejected (with a toast and a leg-in
     stock drop) until the fill arrived. `onError` now returns early for
     2000-2999 with an "IB order warning" toast when the id is a live order.
  6. **Collar / risk reversal greyed out.** Conversions (INTC, QBTS) and
     reversals (KO; IBM filled from TWS) go through as one combo; only the
     put+call-at-different-strikes shape is dropped. Pure
     `IsApiDroppedRiskReversal` (OptionChain.h: exactly one put + one call,
     opposite sides, same expiry, different strikes) greys out the Collar and
     Bull/Bear Risk Reversal templates with a tooltip pointing to TWS's combo
     window, and shows a red warning on the ticket and confirm popup for a
     hand-built cart (warning only, Send stays enabled).
     `[options][api-shape]` case; 509/509 pass.

- [x] (unplanned, 2026-10-02) — **Every window remembers being closed
  (1.5.60)**. User report: the Scanner reopened after every restart. Audit:
  Options Chain, WSH Calendar, News, Strategy Analysis and Notifications
  already persisted open/closed; the first Chart / Order Book / Scanner /
  Replay / Watchlist instance (always created by `CreateTradingWindows`) and
  Portfolio / Orders did not. Second cause: `ApplyLastPresetOnOpen` re-applied
  the last window preset at every startup (the user's `LAST_PRESET:Options`
  shows the Scanner), overriding any saved state. Fix: `g_windowOpenPrefs`
  (`CHART_OPEN` / `DOM_OPEN` / `SCANNER_OPEN` / `REPLAY_OPEN` /
  `WATCHLIST_OPEN` / `PORTFOLIO_OPEN` / `ORDERS_OPEN` in `app-prefs.cfg`),
  staged from the live windows on save and before teardown, applied after the
  spawns. A closed first Watchlist isn't created (it would subscribe the Mag 7
  defaults); a closed first Chart / Order Book skips the AAPL seed. The
  startup preset re-apply is removed (`LAST_PRESET` still marks the menu); a
  preset that shows the Watchlist creates it if missing. Defaults unchanged
  for a fresh install. Build clean, 509/509 pass.

- [x] (unplanned, 2026-10-03) — **Watchlist accepts indexes (1.5.61)**. Adding
  an index (SPX, VIX, …) failed with IB error 200 on reqId 6900: the Watchlist
  requested contract details and market data by bare symbol, which IB resolves
  as a stock. `OnReqContractDetails` now carries secType + exchange (from the
  symbol-search pick, or the saved item for the description-enrichment pass);
  main.cpp's `WatchlistIndexSpec` turns an IND row (or a known index symbol,
  via `IndexExchanges()`) into an IND `ContractSpec` on its exchange for both
  `ReqContractDetailsSpec` and `ReqMarketDataSpec` (generic ticks "165" only —
  no RTVolume for an index). `IBKRClient::contractDetails` reports an index's
  listing exchange as `primaryExch` (IB leaves primaryExchange empty for IND),
  so the saved row keeps its exchange across restart.
  **Same session: charts (and every bare-symbol request) accept indexes.** A
  chart opened on SPX waited forever: `ReqChartData` requests history and
  quotes by bare symbol, which `IBKRClient` built as STK/SMART. The known-index
  table moved to `IBKRUtils.h` (`KnownIndexExchanges` / `IsKnownIndexSymbol`,
  main.cpp's `IndexExchanges()` now returns it) and new
  `IBKRClient::MakeSymbolContract` (futures → FUT, known index → IND on its
  exchange, else STK) replaces the futures-or-stock choice in
  `ReqHistoricalData`, `ReqContractDetails`, `ReqMarketData`, `ReqMktDepth`
  and `ReqTickByTickData` — so the chart, Order Book quotes and contract-detail
  lookups all work for SPX / VIX / NDX / RUT / …. An index outside the table
  still resolves as a stock on these paths. `[ibkr_utils][index]` case;
  510/510 pass, build clean.

- [x] (unplanned, 2026-10-03) — **Watchlists, presets, chart modes and replay
  windows now save on Windows (1.5.62)**. User report: Watchlist tabs saved as
  "ETF" / "INDEX" presets came back as Mag 7 after a restart, even after an
  export. Cause: `WatchlistsFilePath`, `ChartModesFilePath`,
  `ReplayWindowsFilePath` (main.cpp) and the Watchlist preset / export paths
  built the path from `HOME`, falling back to `/tmp`. Windows has no `HOME`, so
  they pointed at `\tmp\.config\ibkr-trading-app\` on the current drive, which
  doesn't exist (the folder is created under `USERPROFILE`), and every write
  failed silently. Exports worked only because they create their own folder.
  Presets had a second bug: saved with `std::rename`, which on Windows won't
  replace an existing file. Fix: all five go through
  `core::services::ConfigFilePath` (USERPROFILE-aware); presets save with
  `AtomicWriteText`. New `LegacyConfigFilePath` (state-io.h, empty when `HOME`
  is set) lets the loaders and Import read a file an older build left in the
  `\tmp` folder. `watchlists.cfg` is also flushed once a second, written only
  when its content changes (it was saved only at exit). `[state-io][fs]` case;
  511/511 pass, build clean.

- [x] (unplanned, 2026-10-03) — **Closed charts stay closed across restart
  (1.5.63)**. User report: a closed chart reopened after a restart. The
  hash-diff savers for `chart-settings.cfg`, `trading-settings.cfg`,
  `scanner-settings.cfg` and `watchlist-settings.cfg` returned early on empty
  text, so with every window of a kind closed the file was never rewritten.
  Its old blocks stayed, and the loader's spawn pre-pass recreated the window.
  They now return early only when the entry vector is empty (windows not
  created yet) and otherwise write, even an empty file. `chart-modes.cfg` was
  written only after a style switch (`g_chartModesDirty`, now removed), so a
  closed chart or a symbol change kept a stale block. It is now hash-diff'd
  and flushed once a second and at teardown. Replay windows were dirty-gated
  the same way; the per-frame detector now also marks `replay-windows.cfg`
  dirty when a replay window opens or closes. Build clean, 511/511 pass.

- [x] (unplanned, 2026-10-05) — **Collars and risk reversals work on Gateway
  10.50; templates back on (1.5.64)**. The combo-validator crash
  (`NullPointerException` in `jcomb.strategy.validator`, order dropped with no
  reply) was an IB bug in Gateway / TWS 10.45. After the user upgraded Gateway
  to 10.50 an SPCX collar was accepted and filled. A `NonGuaranteed=1` test
  switch (added and removed within this version) did not help on 10.45: 37312
  (3-leg collar) and 37313-37315 (2-leg risk reversal) all went unanswered
  with the flag set.
  - The Collar and Bull / Bear Risk Reversal templates are enabled again; the
    red "IB drops this combo" warning, `cartApiDropped`, the pure
    `IsApiDroppedRiskReversal` / `ComboShapeLeg` and their `[api-shape]` test
    are removed. The NO REPLY tooltip now says 10.45 drops these and 10.50
    accepts them.
  - **Collar label carries expiry and strikes** (Portfolio group and Orders
    combo label): "SPCX Nov20 145/190 Collar" (put / call strike), or
    "AAPL Oct16 190P / Nov20 210C Collar" when the legs' expiries differ. Was
    "SPCX Collar". `[strategy][link]` case updated.
  - **Unset average price on cancelled orders.** IB sends DBL_MAX as the
    average fill price for an order cancelled before any fill; the Orders Avg
    column showed it and `orders-history.cfg` saved it (`AVG:1.79769e+308`).
    `IBKRClient::orderStatus` now maps `UNSET_DOUBLE` to 0, and the history
    loader zeroes rows already saved that way.
  510/510 pass, build clean.

- [x] (unplanned, 2026-10-05) — **"Send in two steps" removed; an index no
  longer triggers Order Book / chart request errors (1.5.65)**.
  1. **Two-step send removed.** Conversions and reversals fill as one combo
     (PLTR 37309), and collars do too on Gateway 10.50, so the 1.5.49 leg-in
     path had no use left. Gone: the checkbox, `m_legInMode` / `legIn()` /
     `legInEligible()` / `StockLegNet()` / `stockLeg()` / `m_pendingStock`,
     `OnLegInSubmit`, main.cpp's `g_pendingStockLegs` / `g_legInStockOrders` /
     `SendLegInStock`, the pure `NeedsLegIn` / `MarketableStockLimit` and their
     `[options][legin]` tests. `SubmitChainOrder` lost its extra-link argument.
  2. **Index in the Order Book / chart group.** Loading SPX in the Options
     Chain broadcasts it to the group; the Order Book then asked for depth
     (10092), tick-by-tick trades (10189) and smart components (321 on 8040 /
     8050). `ApplyTradingSymbol` and the depth mode / rows callbacks now skip
     depth and tick-by-tick for a known index, and the smart-components lookup
     is skipped for an index or an empty BBO exchange (charts and Order Books).
     Quotes still stream.
  3. **WSH asked once per session.** Error 10276 ("News feed is not allowed")
     on a WSH request (8010, 8020-8029, 8070-8199) sets `g_wshDisabled`; chart
     and calendar WSH requests stop until the next connect instead of repeating
     on every chart symbol change.
  508/508 pass (two leg-in cases removed), build clean. Verified live
  (2026-10-05).

- [x] (unplanned, 2026-10-05) — **Reused order ids; Protect TP off the price
  grid (1.5.66)**. Live: a TP added to a held SPX strangle (Portfolio →
  Protect) was rejected with error 110, and changing the price of the second
  attempt raised error 321 on reqId 8002.
  1. **Order ids repeat after a Gateway reinstall.** Gateway 10.50 restarted
     the id sequence below ids used earlier (37258-37261 after 37312-37315), so
     new orders took the ids of rows in `orders-history.cfg`.
     `OrdersWindow::OnOpenOrder` merged the new order into the old row and kept
     its contract (a history BAG row has no legs), label and commission. The
     price ladder then asked for a BAG quote with no legs (321), and the row
     showed an old label ("SPY Oct02 762/766 Strangle" on an SPX order). Now a
     live order replaces a row that came from the history file
     (`m_fromHistory`), and `FinishConnect` keeps new ids above the highest id
     in the history (`OrdersWindow::maxOrderId`), so old rows aren't replaced
     either.
  2. **Protect prices snapped to $0.01.** The bracket tick is inferred from the
     entry net (`InferOptTick`), which works for an order price IB accepted.
     Protect's entry is the position's average cost, which includes commission
     (33.13 for a 33.10 fill), so the tick came out as 0.01 and a 75% TP as
     57.98. `BracketContext::costBasisEntry` (set by the Portfolio's Protect
     popup) snaps each close price with `OptionTickAt` and no known minTick:
     0.05 below $3, 0.10 from $3 - the grid every US option class accepts.
     `BracketTickAt` is shared by `BracketRecompute` and `BuildBracketChildren`.
     Entry-time and attach-to-order brackets are unchanged.
  `[options][bracket]` case; 509/509 pass, build clean. Verified live: the
  Protect TP lands on a dime and the price ladder shows the combo quote.

- [x] (unplanned, 2026-10-05) — **Bracket close prices follow the $3 tick
  step-up (1.5.67)**. Found while fixing 1.5.66, not from a live report. The
  bracket tick was inferred once from the entry net and used for every child
  price. A class that trades in pennies below $3 and nickels above gave a
  0.01 tick for an entry at 1.23, so a stop at 3.37 would be rejected with
  error 110 (the same for a nickel entry with a close above $3 on a dime
  class). New pure `BracketCloseTick(entryNetMag, closeMag, costBasisEntry)`
  (OptionChain.h) feeds the inferred entry tick to `OptionTickAt` as the
  contract's minimum, so a close at or above $3 steps up (0.01 -> 0.05,
  0.05 -> 0.10). An entry at or above $3 that is itself off the stepped grid
  (3.37, or a 118.74 buy-write net) shows the class doesn't step, and keeps
  its tick. `BracketTickAt` calls it, so the ticket boxes, the attach popup,
  the Protect popup and `BuildBracketChildren` all agree. A coarser grid is
  always inside the finer one, so the change can only make a price more
  acceptable, never less. `[options][bracket]` case; 510/510 pass, build
  clean. Verified live (2026-10-05).

- [x] (unplanned, 2026-10-06) — **Orders placed in TWS show in the blotter
  (1.5.68)**. User report: a bracket on an SPCX Dec15'28 80 Call placed in TWS
  did not appear under Orders / Open. Two causes, both from reading the code
  (no log of the session): IB reports an order placed outside the API client
  with order id 0, so the bracket's three orders shared one slot in
  `g_liveOrders` / `OrdersWindow::m_orders`; and open orders were read only at
  connect, so an order placed in TWS later never arrived (IB pushes updates
  only to the client that owns an order).
  1. **Own id per outside order.** `IBKRClient::LocalOrderId(orderId, permId)`
     maps an id <= 0 to a local negative id per permId (`openOrder` and
     `orderStatus`); `core::Order::external` marks it.
  2. **Read-only.** IB lets only the owner change or cancel an order, and a
     `placeOrder` with the local id would create a new order. `PlaceOrder` /
     `CancelOrder` refuse ids <= 0; `RefuseExternalOrder` (main.cpp) toasts on
     a cancel, inline change or chart drag; Orders and Order Book rows show
     "TWS" / "in TWS" with no Cancel, edit or attach; a TWS bracket's node has
     no "Cancel all". Never written to `orders-history.cfg`.
  3. **Re-read every 5 s** (`RefreshOpenOrdersIfDue` →
     `IBKRClient::RefreshOpenOrders`, sent through the order send queue so it
     can't overtake a pending change). At openOrderEnd an outside order the
     re-read no longer lists is dropped (`OrdersWindow::RemoveOrder`,
     `TradingWindow::RemoveOrder`) - IB doesn't say whether it filled or was
     cancelled. Because the re-read re-delivers the app's own orders too:
     `onOpenOrder` keeps the first-seen time and hold reason, a change sent
     while a re-read is in flight isn't treated as answered by it
     (`g_modifiedDuringRefresh`), and the `[openOrder]` / `[orderStatus]`
     stderr lines print only when they change.
  `[queue][external]` case + `Order::external` default; 511/511 pass, build
  clean. Verified live (2026-10-06): the TWS bracket shows in the blotter.

- [x] (unplanned, 2026-10-06) — **Portfolio price / value / unrealized P&L
  update every second (1.5.69)**. User report: Portfolio P&L doesn't refresh
  in real time. A row's price, market value and unrealized P&L came only from
  `updatePortfolio`, which IB sends every few minutes; the per-position
  `pnlSingle` feed (about once a second) was used for Day P&L alone and its
  `value` was discarded. `PortfolioWindow::OnPnLSingle(conId, daily, value)`
  now sets the row's market value from it and derives price
  (value / (qty x multiplier)), unrealized P&L / %, and weight with the same
  formulas as `RecalcAccountTotals` (shared `PositionMultiplier`). Stocks and
  options only (a future's value carries a multiplier the window doesn't
  hold); an unset or non-positive value keeps the last price. Strategy group
  rows and the pinned Analysis graph read the same fields, so they follow.
  Account totals are unchanged (they already came from the account P&L feed).
  UI wiring only; 511/511 pass, build clean. Verified live (2026-10-06).

- [x] (unplanned, 2026-10-07) — **Toasts moved to the bottom-right corner
  (1.5.70)**. User report (Windows): the toasts shown after app load or an
  account switch covered the account selector in the menu bar. The stack in
  `NotificationOverlay.cpp` was anchored top-right, 40 px below the top edge;
  it is now anchored to the main viewport's bottom-right corner and grows
  upward (oldest at the bottom). UI only; build clean. Verified live
  (2026-10-08).

- [x] (unplanned, 2026-10-08) — **Options Chain: bid / ask cells show the
  side on hover (1.5.71)**. User request: the cell should colour before the
  click, not only after. A chain bid / ask cell is an ImGui `Selectable`, so
  hovering it used the default blue highlight. `priceCell` now pushes
  `ImGuiCol_HeaderHovered` / `HeaderActive` per cell: green on an ask (a click
  buys), red on a bid (a click sells) - the same colours as the outline a
  staged leg gets. UI only; build clean. Verified live (2026-10-09).

- [x] (unplanned, 2026-10-08) — **Portfolio: an option's Avg Cost is per
  share (1.5.72)**. User report: a single long put / call showed its cost
  basis in the Avg Cost column. IB reports an option's `avgCost` per contract
  (premium x multiplier: 621.00 for a 6.21 premium) and the row printed it
  as is, beside a per-share Price - for one contract that is the cost basis.
  New pure `core::services::AvgCostPerUnit(position)` (OptionStrategy.h)
  divides an option's cost by its multiplier (100 when IB sent none) and
  leaves other asset classes alone; `DrawPositionRow` shows it, and both
  sorts (`SortPositions`, `StrategySortValue` for a single) use the same
  figure. Legs inside a strategy group change too, which now matches the
  group row's per-share net. Cost Basis, P&L and the Protect / Roll / Analyze
  paths still use IB's per-contract value. `[strategy][sort]` case; 512/512
  pass, build clean. Verified live (2026-10-08).

- [x] (unplanned, 2026-10-08) — **Orders History: 7 days, sortable, exact
  times (1.5.73)**. User report: the history is permanent and unsorted.
  1. **Kept for 7 days.** Finished orders stayed until the 500-row cap. Pure
     `core::services::OrderHistoryExpired(updatedAt, now, keepDays = 7)`
     (OrderEdit.h; a row with no timestamp counts as expired) is applied when
     `orders-history.cfg` is loaded and saved, and `PruneOldHistory` drops
     expired rows from a running session once a minute.
  2. **Sortable.** `m_orders` is an `unordered_map`, so the History rows came
     out in hash order. The table is now `ImGuiTableFlags_Sortable`: newest
     first by default, any of ID / Symbol / Side / Type / Qty / Price / Filled
     / Avg / Comm / Updated / Status on a header click (ties: newest first).
     ImGui keeps the chosen column in `imgui.ini`.
  3. **Timestamps saved exactly.** `UPDATED` went through `SetDouble`
     (`%.6g`), which rounds a Unix time to the nearest 10,000 s, so a reloaded
     row's time was off by up to ~1.4 h. It is now written as whole seconds.
     Rows saved earlier keep their rounded time.
  4. **Date on older rows.** The Updated column shows "Oct 05 14:32" for a row
     from an earlier day (time only for today).
  `[order-edit][history]` case; 513/513 pass, build clean. Verified live
  (2026-10-08).

- [x] (unplanned, 2026-10-09) — **News: provider-wide live feeds on the
  Market tab (1.5.74)**. From a TWS "API announcements" notice (generic tick
  292; topic news with the news source as the exchange). The app already used
  tick 292, but on one stock: `SubscribeToNews(201)` defaults to AAPL, so the
  Market tab's live headlines were AAPL's. IB documents a second form, the
  "broad tape": `reqMktData` on a NEWS contract `<CODE>:<CODE>_ALL`, exchange
  `<CODE>`, generic ticks `mdoff,292`, delivering every headline of that
  provider through `tickNews`.
  - `IBKRClient::SubscribeToNewsTopic(reqId, provider, topic)`.
  - main.cpp `SyncNewsTopicFeeds` (called from `RebuildEntitledNewsProviders`,
    so it follows IB's entitled list and the Settings checkboxes): one feed
    per enabled provider on reqIds 210-249. `OnNewsTopicError` steps to the
    next topic name (`NewsTopicCandidates`: BRFUPDN tries `BRF_ALL` first) or
    marks the provider failed, and keeps these errors out of the toasts.
    Feeds are cancelled in `CancelAllSubscriptions` and forgotten on connect.
  - Settings -> News providers shows each provider's state: live /
    subscribed / no live feed (IB's refusal in the tooltip).
  - `NewsWindow::OnMarketNewsItem` drops an article already listed (same
    provider + article id), since it can arrive from both sources.
  513/513 pass, build clean. Live (2026-10-09, Windows): BRFG, BRFUPDN and
  DJNL show "live"; the five Dow Jones feeds (DJ-N, DJ-RT, DJ-RTA, DJ-RTE,
  DJ-RTG) are refused with error 321 - cause not yet known (topic name, or no
  API entitlement for live Dow Jones headlines). The notice's "*" topic lookup
  is not implemented.

- [x] (unplanned, 2026-10-09) — **News: Portfolio and Stock tabs load
  (1.5.75)**. User report: Market news loads, Portfolio and Stock don't. Not
  from 1.5.74 - three older faults in the historical-news path (main.cpp):
  1. **Only the first request of a session was answered.** `newsConIdFired`
     (one flag per lookup reqId, so a symbol that resolves to several
     contracts asks for headlines once) was never cleared. The Stock tab's
     second symbol and any Portfolio refresh were dropped, and the tab stayed
     on "Loading". The request lambdas now clear the flag before each lookup.
  2. **Provider list joined with ':'.** `reqHistoricalNews` takes a
     '+'-separated list; with ':' IB reads the whole string as one provider
     (the old comment quotes its answer: "Not subscribed for 'BRFUPDN:...'
     provider"). `RebuildEntitledNewsProviders` joins with '+'.
  3. **Requests answered before the provider list arrived came back empty.**
     `ReqNewsProviders` is the last call of `FinishConnect`, after the market
     seeds and usually after the positions. `onNewsProviders` now clears the
     flags and asks again: market seeds, plus the new
     `NewsWindow::ReloadHistorical` (Portfolio and the Stock tab's symbol).
  513/513 pass, build clean. Verified live (2026-10-09).

- [x] (unplanned, 2026-10-09) — **Options ticket: limit stuck at 0.00
  (1.5.76)**. User report: closing a short SOFI Nov20'26 call quoted 0.08 /
  0.09, the limit defaulted to 0.00 and a typed 0.08 went back to 0.00, so
  the order couldn't be sent. Cause (from the code; no log): the ticket snaps
  every price to the leg's `minTick` from `tickReqParams`. On the protobuf
  path the decoder passes `UNSET_DOUBLE` (DBL_MAX) when IB sends no minTick;
  `minTick > 0.0` accepted it, and `RoundToTick(0.08, DBL_MAX)` is 0.
  1. `IBKRClient::tickReqParams` maps an unset / non-finite / negative
     minTick to 0 (unknown) for every consumer (chain, Orders price ladder).
  2. `OptionTickAt` treats a minTick outside (0, 1] as unknown, and with an
     unknown minTick reads the class off the live quote: a bid or ask off the
     nickel grid means pennies (0.08 / 0.09 -> 0.01), at any price. Before,
     an unknown minTick always meant 0.05 / 0.10, which would have turned 0.08
     into 0.10. With no quote it still uses 0.05 / 0.10.
  `[options][ticket][tick]`: two new cases, one expectation changed (an
  unknown minTick with a 5.37 / 5.39 quote is now a penny grid); 515/515
  pass, build clean. Verified live (2026-10-09).

- [x] (unplanned, 2026-10-09) — **Portfolio: another account's values on the
  cards and the NAV curve (1.5.77)**. User report with a TWS screenshot: Net
  Liquidation fluctuates and the value curve is jagged while TWS is stable.
  The app showed net liq 1536.02 / cash -324.42 / buying power 1103.42 /
  initial margin 1860.44 against TWS's 14,310 / -3,305 / 32,591 / 9,421 EUR -
  none of this account's figures in either currency. Cause:
  `reqAccountSummary` is sent for the group "All", so IB returns each tag once
  per managed account; `IBKRClient::accountSummary` dropped the account name
  and main.cpp applied every row to the Portfolio as the selected account's.
  Those rows and the selected account's own `reqAccountUpdates` rows then took
  turns, and `SampleEquity` recorded whichever was current.
  - `MsgAcctSummary` and `onAccountSummary` carry the account; main.cpp drops
    rows of any account but `g_selectedAccount`. `onAccountValue` filters the
    same way (rows of the previous account can still arrive after a switch).
  - Not repaired: points already saved in `equity-curve-<account>.csv` (both
    accounts' files hold some of the other's values).
  - To check after this fix, not changed: the cards and the position rows
    share one currency symbol, and this account has a EUR base with USD
    positions, so one of the two may carry the wrong symbol.
  - **Positions of every account at startup** (second report, same version):
    after picking one account at connect the Portfolio listed all accounts'
    positions; switching account in the menu bar then showed the right ones.
    `reqPositions` covers every managed account and `IBKRClient::position`
    dropped the account name; the switch path clears the list and refills it
    from `reqAccountUpdates`, which is per account. `core::Position::account`
    is now set by `position` and `updatePortfolio`, and `onPositionData` /
    `onPortfolioUpdate` (main.cpp) skip other accounts' rows.
  - Not changed: the Orders blotter and the trade history still list every
    account's orders and fills; `g_optionPositions` (chain qty pills) isn't
    cleared on an account switch.
  `[queue][account]` cases (2) + `Position::account` default; 517/517 pass,
  build clean. Verified live as part of the 1.5.78 build (2026-10-09).

- [x] (unplanned, 2026-10-09) — **Orders: Account column and filter; account
  names (1.5.78)**. User request, after 1.5.77 left the Orders window listing
  every account's orders.
  - **Account column** in Orders Open and History, after ID (sortable in
    History). The column indexes shifted, so the tables are now `##open2` /
    `##history2` (widths and the History sort saved for the old ids are
    dropped). `ACCOUNT` is saved in `orders-history.cfg`; rows saved earlier
    have none.
  - **Account filter** above the tabs (`m_filterAccount`, `ORD_FILTER_ACCOUNT`
    in the Orders block): "All accounts" or one account, applied to both tabs
    and the tab counts. Drawn only when the orders span two or more accounts.
  - **Account names**: Settings -> Accounts has a name field per managed
    account (`g_accountNames`, `ACCT_NAME_<code>` in `app-prefs.cfg`).
    `AccountLabel(code)` shows "Name (code)" in the menu bar label and menu,
    the connect-time selector and the Orders column / filter. Names are the
    user's own; the app does not read IB's account alias.
  - **Modify keeps the order's account.** `ApplyOrderModification` and the
    chart drag-modify stamped `g_selectedAccount` on the re-sent order, so
    changing another account's order would have sent it under the wrong
    account. They now keep the order's own account (found reading the code).
  - **Account in the Portfolio's Trade History** (same request): `core::Fill`
    and `core::TradeRecord` carry the account (`execution.acctNumber` in
    `IBKRClient::execDetails`); the table has an Account column after
    Date/Time (now `##tradeHist2`), and the filter box matches the symbol or
    the account's code / name. Trades of every account are still listed, and
    the Performance tab still totals all of them.
  `[queue][account]` fill case; 518/518 pass, build clean. Verified live
  (2026-10-09).

- [x] (unplanned, 2026-10-09) — **Account names from IB (1.5.79)**. User
  request: load the accounts' alternative names from IB instead of typing
  them. The API has one source: `requestFA(ALIASES)`, answered through
  `receiveFA` with a `<ListOfAccountAliases>` XML list. IB documents it under
  its advisor features; whether this user's login is served is not known.
  - `IBKRClient::ReqAccountAliases()`; `receiveFA` logs the XML to stderr and
    pushes `MsgAccountAliases` (pure `ParseAccountAliases` in IBKRUtils.h,
    tag names matched without regard to case) -> `onAccountAliases`.
  - main.cpp asks once the connection is up and there are 2+ accounts, before
    the account selector shows. `g_ibAccountAliases` keeps aliases that differ
    from the code (IB repeats the code where none is set); `AccountLabel`
    uses IB's alias first, then the name typed in Settings.
  - Settings -> Accounts (the typed names) is shown only when IB gave no
    aliases (the user asked for it to go once IB supplies them).
  - An error mentioning "FA data" / "non FA" (IB's refusal for a login that
    isn't an advisor's) is logged and not toasted.
  `[ibkr_utils][alias]` (2) and a `[queue][account]` dispatch case; 521/521
  pass, build clean. The XML tag names are from memory of IB's sample, not
  from a captured reply. Live (2026-10-09): IB refused the request for this
  user's login - `code=321 ... FA data operations ignored for non FA
  customers` - so no aliases arrive, the refusal is logged without a toast,
  and the names typed in Settings -> Accounts stay in use. The alias path is
  untested against a real reply. The user confirmed the build and chose to
  keep the typed names; reading aliases through IB's Client Portal web API
  (`/iserver/accounts`) was considered and dropped (a second gateway and
  login, and a possible conflict with the TWS session).
  **Removed in 1.5.80** at the user's request: `ReqAccountAliases`,
  `receiveFA`, `MsgAccountAliases` / `onAccountAliases`,
  `ParseAccountAliases`, `g_ibAccountAliases`, the error filter and their
  tests are gone (the source files are back to their 1.5.78 state), and
  Settings -> Accounts is always shown again. 518/518 pass, build clean.

- [x] (unplanned, 2026-10-09) — **Chart: auto price scale (1.5.80)**. User
  report: the chart is missing "auto (fits data to screen)". The price axis
  was fitted once, to the last 100 bars, when data loaded; panning or zooming
  to bars at other prices left them off screen until the axis was dragged.
  - New **Auto** checkbox after the `[+]` / `[-]` zoom buttons (`m_autoY`,
    default on, saved as `AUTO_Y` in `chart-settings.cfg`). While on, each
    frame fits the price axis to the bars in view with the new pure
    `core::services::VisiblePriceRange` (ChartAnalysis.h): low / high of the
    bars whose index is inside the X range, plus an 8% margin. Candles only.
  - While on, the price axis takes no input (`ImPlotAxisFlags_Lock`), so a
    drag or wheel in the chart moves through time only. A drag or wheel on
    the price axis switches Auto off; a double-click on it switches Auto on.
  - Carries the 1.5.80 alias removal (see the 1.5.79 entry).
  `[analysis][autoscale]` cases (2); 520/520 pass, build clean. Verified
  live (2026-10-09).

- [x] (unplanned, 2026-10-09) — **Chart: space right of the last candle;
  cursor price line (1.5.81)**. Two user requests.
  1. **Space after the last candle** ("~20 min, so no label is over the
     candle"). The view ended 1.5 bars after the last bar (1.0 after a new
     bar), so the right-edge price tag sat on the last candle. The X axis is a
     bar index, not time, so the gap is a pixel width: `m_rightPadFrac` =
     `em(140)` over the plot's pixel width (clamped 4%-30%, refreshed each
     frame in `DrawCandleChart`), and `RightPadBars()` turns it into bars for
     the current zoom. Used by `InitViewRange` (100 bars plus the gap),
     `UpdateLiveBar` (a new bar scrolls the view when it comes closer to the
     right edge than the gap) and `EnsureTodayBar`. At the default 100-bar
     view on a ~900 px plot that is about 18 bars. The `[+]` / `[-]` buttons
     now zoom about the last bar while it is in view (about the centre
     otherwise), so the gap keeps its share of the plot.
  2. **Cursor price line.** With the mouse over the price chart a thin dashed
     line follows it, with the price tagged on the right edge (end of
     `DrawOverlays`). Not drawn while an order is armed or an order line is
     dragged, which draw their own line.
  UI only, no new tests; 520/520 pass, build clean. Not live-tested (the
  chart needs an IB connection).
  **Broken as shipped; fixed in 1.5.82.** Live screenshot: Dear ImGui error
  box, "Setup needs to be called after BeginPlot and before any setup locking
  functions" (repeated), "Missing PopID()" and a conflicting-ID notice; the
  time axis showed raw bar numbers. Cause: the plot width was read with
  `ImPlot::GetPlotSize()` right after `BeginPlot`. That call ends ImPlot's
  setup phase, so the `SetupAxes` / `SetupAxisFormat` / `SetupAxisLinks` /
  `SetupLegend` calls after it were refused. The read now sits after
  `SetupFinish()`. The gap and the cursor line themselves showed correctly in
  the screenshot. Verified live in 1.5.82 (2026-10-09).

- [x] (unplanned, 2026-10-12) — **Chart: a finished intraday candle kept a
  price from the next bar (1.5.83)**. User report with two screenshots: SPX
  1-minute candles differ from IBKR Desktop. The 21:08 bar (18:08 UTC) showed
  O 7801.98 / H 7801.98 / L 7800.41 / C 7801.95 in the app and O 7801.89 /
  H 7801.98 / L 7800.41 / C 7801.62 in Desktop. IB's own 1-minute history for
  that bar (read through the IBKR connector) is O 7801.98 / H 7801.98 /
  L 7800.41 / C 7801.62.
  - **Close: the app's bug.** `OnLastPrice` wrote every last-price tick into
    the last bar. The next bar arrives from the keepUpToDate history stream up
    to ~5 s after a bar closes, so ticks from the first seconds of the new
    minute changed the finished bar's close (and could extend its high / low),
    and nothing corrected it afterwards. 7801.95 is inside the 21:09 bar's
    range (7801.01 - 7802.15). New pure `core::services::TickInBar(barStart,
    barSeconds, tickTime)` (ChartAnalysis.h); `OnLastPrice` drops a tick whose
    time (local clock) is at or past the last bar's end.
  - **Open: not the app.** Desktop's 7801.89 is the previous bar's close; the
    app's open matches IB's history.
  - Side effects: the price tag pauses for up to ~5 s after each bar closes,
    until the new bar arrives; with a session hidden (RTH only, Overnight
    off) the last shown bar no longer absorbs that session's ticks, and the
    price tag stays at that bar's close. Bars already drawn wrong stay so
    until the chart reloads.
  - Not changed: a finished bar's close is the last tick seen before the bar's
    end, not a value re-read from IB's history, so a difference of a tick step
    is still possible.
  `[analysis][livebar]` case; 521/521 pass, build clean. Verified live
  (2026-10-19).

- [x] (unplanned, 2026-10-13) — **Broken-wing butterfly named (1.5.84)**.
  Live: an SPX broken-wing call butterfly sent from the chain's template
  (37419: BUY 1 / SELL 2 / BUY 1, with a take-profit child 37420) filled; its
  take-profit showed in Orders as "SPX 3 legs". `tryNamedMulti`
  (OptionStrategy.h) named a 1:-2:1 three-leg group only when the wings were
  equal, so the template's shape fell through to the "N legs" label, in the
  Portfolio group and in the Orders combo label (`ComboStrategyLabel` uses the
  same namer). Three legs of one right and expiry sized 1:-2:1 over rising
  strikes with unequal wings are now "SPX Oct13 7805/7810/7820 Call Broken
  Wing Butterfly" (kind `Butterfly`; long and short, calls and puts).
  - **Open:** the user also reported the filled position shown in the
    Portfolio as a 2-leg strategy. Not reproduced: three fresh legs give one
    3-leg group with or without the combo link. A 2-leg group needs one leg
    left out of it - e.g. a leg that closed or added to a contract already
    held (`OpeningComboLegs` drops a closing leg from the link), or a leg
    claimed by an earlier link / merge. A new BWB (2026-10-19, 4x SPX Oct19
    7700/7705/7715) showed as one 3-leg "Call Broken Wing Butterfly" group,
    so the item is closed without a code change.
  `[strategy]` case + `[strategy][combo-label]` case; 523/523 pass, build
  clean. Verified live (2026-10-19).

- [x] (unplanned, 2026-10-15) — **Font size slider, presets and shortcuts
  (1.5.85)**. User request: Large is too big and Medium a bit small; wanted
  sizes in between, set like Word's font sizes or with a slider. The three
  settings were multipliers of the 14 px font (0.85 / 1.0 / 1.5, so 12 / 14 /
  21 px). `g_fontSize` / `kFontScales` are replaced by `g_fontPx` (10-24 px,
  `FONT_PX` in `app-prefs.cfg`; an older `FONT_SIZE` 0 / 1 / 2 loads as 12 /
  14 / 21 px). Settings has a slider (applied on release) and Small (12) /
  Medium (14) / Large (21) buttons; `HandleFontShortcuts()` after `NewFrame`
  gives Ctrl + = / Ctrl + - (1 px steps, keypad +/- and Ctrl + Shift + = too)
  and Ctrl + 0 (back to 14 px). All go through `SetFontPx` (clamp, rescale,
  save). The scale is `px / 14`; ImGui 1.92 renders glyphs at that size, so
  in-between sizes are sharp. UI only, no new tests; 523/523 pass, build
  clean. Verified live (2026-10-19).

- [x] (unplanned, 2026-10-15) — **Recent symbols in the Order Book and
  Options Chain (1.5.86)**. User request: the chart's "v" recent-symbols menu
  in those two windows too. New `ui/RecentSymbols.h`: a `RecentSymbolList`
  per window kind (shared by all instances, saved in the config folder as
  `recent-symbols-chart.txt` / `-orderbook.txt` / `-optionchain.txt`) and
  `DrawRecentSymbolsButton`; pure list logic in `core/services/RecentSymbols.h`.
  Each window's `SetSymbol` adds the symbol. A pick does what typing the
  symbol does: Order Book re-subscribes and broadcasts to its group, Options
  Chain also loads the chain. The chart moved onto the same code: its list was
  `symbol_history.txt` in the working folder (so on Windows it depended on
  where the app was started) and every chart kept its own copy that
  overwrote the others; the old file is read once if the new one is missing.
  Each entry also keeps the security type when the window knows it (saved as
  `SYMBOL|IND`; plain `SYMBOL` lines from the old file still load): the
  Options Chain records the type it detected, and a pick passes it to
  `SetSymbol(sym, secTypeHint)`, so an index outside the known-index list
  still loads as an index. Indexes are tagged "IND" in the menu. `[recent]`
  cases (4, new `tests/test_recent_symbols.cpp`); 527/527 pass, build clean.
  Verified live (2026-10-19).

- [x] (unplanned, 2026-10-16) — **Orders blotter: the price ladder no longer
  covers the TIF list (1.5.87)**. User report with a screenshot: clicking a
  working order's TIF cell put the whole row into edit mode and opened the
  price ladder under the Price cell, on top of the TIF dropdown. The box now
  shows only while the price is the field in use (`m_ladderShown`): it opens
  when the edit starts from the Price cell or the price input is clicked, and
  hides when the Qty or Aux input is clicked or the TIF list opens (the TIF
  `Combo` became `BeginCombo` / `Selectable` so its open state is known). The
  quote subscription still starts with the edit, so the ladder has prices when
  it reappears. UI only; 527/527 pass, build clean. Verified live
  (2026-10-17).

- [x] (unplanned, 2026-10-17) — **Portfolio: Protect for stocks; Close for
  options and combos (1.5.88)**. User request.
  1. **Protect (TP / SL) on a stock position.** `BuildProtectEntry` builds a
     STK entry (side from the sign, |qty| shares, per-share avg cost) for a
     single stock row; the row menu now opens for stock rows. The shared
     bracket widget gains `BracketContext::stock`: prices snap to $0.01
     ($0.0001 under $1), multiplier 1, presets 2 / 5 / 10 / 20 % instead of
     10 / 25 / 50 / 75; the popup opens with TP 10 % and SL 5 % on. main.cpp's
     `OnProtectPosition` clears a STK child's spec so it goes through the plain
     stock contract (a spec'd STK would default its primary exchange to
     NASDAQ). Outside RTH the children are flagged `outsideRth` and the stop
     becomes a Stop-Limit, as for options. A group with a stock leg still
     can't be protected.
  2. **Close… on an option leg or strategy group.** New pure
     `BuildClosePlan(held, maxLegs)` (OptionStrategy.h, reuses `RollPlan`;
     `RollLeg::stock`): the opposite trade per leg, qty = gcd of the option
     legs, up to 6 legs, plus at most one stock leg (covered call / collar /
     conversion) whose ratio is its shares per combo.
     `OptionsChainWindow::StageClose` shares the roll's pending path
     (`StagePending`, `m_pendingIsClose`): switches to the underlying, loads
     the chain if needed, and fills the cart; the default limit is the net mid
     once every leg is quoted, and the user sends through the normal confirm
     (leg tags show "close"). The menu item is disabled with the reason when
     the plan can't be built.
  `[strategy][close]` cases (3); 530/530 pass, build clean. Verified live
  (2026-10-19).

- [x] (unplanned, 2026-10-19) — **Options Chain: held legs of the previous
  account stayed after an account switch (1.5.89)**. User report: the chain
  shows option positions from accounts other than the selected one. The
  incoming position rows were already filtered to the selected account
  (1.5.77), but the conId-keyed `g_optionPositions` map (the chain's qty pills
  and the open / close tags on ticket legs, and the held quantities used for
  combo links) was never cleared - the 1.5.77 entry listed it as not changed.
  The menu-bar account switch now clears it and pushes the empty set to the
  chain (the new account's rows refill it from `reqAccountUpdates`), and
  `DestroyTradingWindows` clears it with `g_positions`. Wiring only; 530/530
  pass, build clean. Verified live (2026-10-19).

- [x] (unplanned, 2026-10-19) — **Portfolio: analyze several combos or legs
  together (1.5.90)**. User request: select two combos, or loose legs, and see
  one payoff graph. Built on the existing Ctrl+click selection (manual merge)
  and the pinned Analyze path.
  1. **Ctrl+click a strategy row** selects all its legs (or drops them all
     when already selected) and highlights the row; the tree node's open state
     is restored so the click doesn't also expand / collapse it. A plain click
     on a strategy row clears the selection, like a plain click on a leg.
  2. **Analyze N selected legs** in the right-click menu (beside Group N
     selected legs). Disabled with the reason unless every selected leg is
     held, option or stock, on one underlying, with at least one option. Pins
     the Strategy Analysis window through `OnAnalyze` with all selected conIds;
     the grouping is untouched.
  3. **Header label** `SelectionLabel`: "SPX: Butterfly + Vertical (5 legs)",
     from the kinds of the groups drawn last frame (`m_lastGroups`, kind name +
     leg conIds) that are wholly selected, plus a count of loose legs.
  `BuildPositionAnalysis` already took any held legs (combo qty = gcd, so 4x +
  1x combine at 1x; totals are right). UI only, no new tests; 530/530 pass,
  build clean. Verified live (2026-10-19).

- [x] (unplanned, 2026-10-19) — **Strategy Analysis: held position plus the
  staged order on one graph (1.5.91)**. User request (the follow-up offered
  with 1.5.90). While the window is pinned to a Portfolio position, a
  **+ Order ticket** checkbox in its header adds the order staged in the
  Options Chain, so the graph shows the position as it would be after the
  fill (a hedge, an adjustment, a Roll or Close staged from the Portfolio).
  - Pure `core::services::CombineLegSets(legsA, netA, legsB, netB)`
    (OptionChain.h): legs concatenated, signed nets added, qty = gcd of the
    option legs, multi-expiry when option legs' expiries differ. Payoff,
    greeks and extrinsic are linear in the legs, so a ticket leg that closes a
    held leg cancels its payoff and the net difference is the P/L it locks in.
  - main.cpp `AddChainOrderToAnalysis` (called on the pinned path each frame):
    builds the chain ticket's `Input`, combines when it is on the same
    underlying and multiplier and has a price, unions the strikes, recomputes
    `ComputeStrategyMetrics`, and labels the header "<position> + order".
    Otherwise the header says why: no order staged, the order is on another
    symbol, different multiplier, or no price yet.
  - `StrategyAnalysisWindow`: `m_addOrder` / `addOrder()`, Input
    `canAddOrder` / `addOrderNote`. The ticket's Analysis button still
    unpins, so the order is staged in the chain without pressing it.
  `[options][combine]` cases (3); 533/533 pass, build clean. Verified live
  (2026-10-20), with 1.5.93.

- [x] (unplanned, 2026-10-20) — **Options ticket no longer jumps as quotes
  tick (1.5.92)**. User report: the Options Chain order cart jumps up and
  down, and the checkboxes and other controls are hard to click. Causes, all
  in the ticket's right column:
  1. The limit warning (Marketable / far-through / sign-flip) appears and
     disappears as quotes move around the limit. It added 2 lines to
     `kTicketBandHeight` (resizing the chain table above) and pushed the TP /
     SL boxes and the Send / Transmit row down. The warning now sits in a
     fixed 2-line child (`##opt_limit_warn`), always reserved in the band
     height; "waiting for leg quotes" moved there from the Qty row.
  2. The stats strip wrapped on the live widths of EXT / Delta / Theta; it
     now wraps on a fixed width per stat, and keeps its line ("waiting for
     quotes") before the metrics are valid.
  3. The bid / mid / ask (and net mid) buttons wrapped on the live price; the
     wrap decision now uses a fixed "-0000.00" width.
  UI only; 533/533 pass, build clean. Verified live
  (2026-10-20).

- [x] (unplanned, 2026-10-20) — **Strategy Analysis: the add-order checkbox
  could not be found (1.5.93)**. User report: pinned a broken-wing butterfly,
  staged a vertical in the chain, and saw no checkbox. It sat on the same
  line as "Position: <label> x"; with a long label ("SPX Oct20 7700/7705/7715
  Call Broken Wing Butterfly") in a narrow, docked window it ran past the
  right edge. It now has its own line under the header and reads **Add the
  order staged in the Options Chain**; the reason it can't be added (no
  order staged, another symbol, no price yet) shows whether or not it is
  ticked, and the tooltip warns that the ticket's Analysis button switches
  the window to the ticket alone. UI only; 533/533 pass, build clean.
  Verified live (2026-10-20).

- [x] (unplanned, 2026-10-21) — **Chart trade panel: Outside RTH checkbox
  instead of the session list (1.5.94)**. User report: the session list
  (Regular / Pre-Market / After Hours / Overnight) was confusing - every
  choice but Regular sent the same order (`outsideRth = true`), and
  Overnight didn't reach IB's overnight session (that needs the OVERNIGHT
  exchange; the order still went SMART). Replaced with an **Outside RTH**
  checkbox, as in the Order Book (`m_outsideRth` replaces `m_sessionIdx`;
  disabled for MOC / LOC), with a tooltip: DAY + Outside RTH is IBKR's "DAY +
  fill outside RTH", and a limit price is needed. Not saved across restarts
  (the session list wasn't either). UI only; 533/533 pass, build clean.
  Verified live (2026-10-22).

- [x] (unplanned, 2026-10-21) — **Attach TP / SL to stock orders; chart
  defaults to Limit with preset sizes (1.5.95)**. User request.
  1. **Orders → Open: Attach TP / SL… on a stock order** (was options and
     combos only). `OrdersWindow::AttachEntryFor` makes the entry: a STK copy
     priced at the order's limit (stop for a Stop, trigger for MIT); a Market
     order has no price, so the menu item is disabled with the reason. Stock
     defaults match the Portfolio's Protect: TP 10 % and SL 5 % on, cent
     prices, 2 / 5 / 10 / 20 % presets. Not offered on an order that is itself
     a child (`parentId != 0`). main.cpp's `OnAttachBracket` clears a STK
     child's spec (plain stock path) and now gives the children the parent's
     account instead of the selected one. `BuildBracketChildren` clears the
     entry's trail / peg / trigger fields on every child, since a stock entry
     can be any order type.
  2. **Chart trade panel**: starts on Limit (`m_orderTypeIdx = 1`, was
     Market); a **v** button beside Qty lists 1 / 10 / 25 / 50 / 100 / 200 /
     500 / 1000 and, when a position is held, its size.
  The Order Book's own Open Orders tab has no attach menu yet. UI / wiring
  only; 533/533 pass, build clean. Verified live (2026-10-22).

- [x] (unplanned, 2026-10-22) — **Protect / Attach TP / SL: Fill outside RTH
  checkbox (1.5.96)**. User report: Protect and Attach TP / SL don't offer
  fill outside RTH. The exits were flagged `outsideRth` only when the popup
  was sent outside regular hours, with no way to choose. `DrawBracketAttachPopup`
  now has a **Fill outside RTH** checkbox (`BracketChildState::outsideRth`),
  ticked when the popup opens outside regular hours and changeable either
  way; its value goes to `BuildBracketChildren` as `extHours`, so with it on
  the TP and SL carry `outsideRth` and a plain Stop is sent as a Stop-Limit
  (limit = trigger), as before. Not saved between openings. The Options Chain
  ticket's entry-time TP / SL is unchanged (it still follows the session at
  send time). UI only; 533/533 pass, build clean. Verified live
  (2026-10-22).

- [x] (unplanned, 2026-10-22) — **App icon on every platform; no console
  window on Windows; log file (1.5.97)**. User request.
  1. **Icon.** New `tools/gen_icon.py` (Pillow) draws four original designs
     (none copies IBKR's logo); the user picked **B**, three candlesticks on
     charcoal. Windows: `resources/windows/app.rc` embeds the 16-256 px
     `app.ico` as `GLFW_ICON` (Explorer, title bar, taskbar, Alt+Tab); CMake
     adds the `.rc` on Windows only (`enable_language(RC)`). Linux / macOS:
     the app has no image decoder, so `src/ui/AppIcon.h`
     (`DrawAppIconRGBA`) draws the same design in C++ - `glfwSetWindowIcon`
     on Linux (X11; Wayland ignores it), the Dock icon on macOS through
     `src/platform/MacAppIcon.mm` (`enable_language(OBJCXX)`). The macOS
     binary has no bundle, so Finder shows no icon.
  2. **No console on Windows.** The target is `WIN32_EXECUTABLE`; MSVC links
     with `/ENTRY:mainCRTStartup` so `main()` stays the entry point.
  3. **Log file.** `RouteOutput` (first thing in `main()`) sends stdout and
     stderr to `app.log` in the config folder, unbuffered and appended so
     their lines stay in order, when there is no terminal: always on Windows,
     on Linux / macOS when stderr isn't a tty (started from a desktop,
     Finder or launcher). The previous run is renamed to `app.prev.log`.
     `--console` keeps the terminal (Windows: `AllocConsole`).
  `[appicon]` case; 534/534 pass, Linux build clean; the Windows and macOS
  parts are built only by CI. Verified live on Linux (2026-10-22). On
  Windows the app did not start without `--console`: `app.log` held only
  the version banner and no process was left (fixed in 1.5.98).

- [x] (unplanned, 2026-10-22) — **Windows: the app quit at its first log
  line without --console (1.5.98)**. Live report on 1.5.97: started without
  `--console` the app showed nothing, `app.log` held only the version banner
  (written to stdout) and no process remained; with `--console` it ran. The
  next line would have been the first one written to stderr ("[font]
  loaded ..."), so stderr was most likely not usable after
  `freopen_s(..., "a", stderr)` and the C runtime ended the process at that
  write - inferred, not seen on Windows. `RouteOutput` now opens the log once
  on stdout ("w"), reopens stderr on `NUL` to give it a real descriptor, then
  `_dup2`s the log's descriptor onto it; both stay unbuffered. A no-op
  `_set_invalid_parameter_handler` keeps a failed write from ending the app,
  and a failed redirect is written to the log ("[log] redirect: stdout N,
  stderr N"). Linux / macOS unchanged. 534/534 pass, Linux build clean; the
  Windows part is built only by CI. Verified live on Windows
  (2026-10-23): the app starts without `--console`, and `app.log` fills
  with the usual lines ([font], [notify], IB connect and order lines).

- [x] (unplanned, 2026-10-28) — **Save the window layout as a named preset;
  delete it later (1.5.99)**. User request. Windows → Presets gains **Save
  current layout...** (a name box; a built-in name is refused, an existing
  custom name is replaced) and **Delete preset** (pick one, confirm). Saved
  presets are listed under the built-in ones with the active one checked.
  - A preset holds ImGui's layout text (`ImGui::SaveIniSettingsToMemory`:
    window positions, sizes, docking, and table columns) plus each window
    instance's open state and group. Pure `core::services::WindowPresets.h`
    stores them in `window-presets.cfg`, one `WINDOW:<name>` block each (the
    layout escaped onto one `LAYOUT` line, `W_<kind>_<idx>:<open>,<group>`).
  - Applying sets the windows straight away: missing chart / order book /
    scanner / news / watchlist / replay instances that the preset shows open
    are created (only while connected), windows it doesn't list are closed,
    groups are set. Watchlists are never closed by a preset, since closing one
    deletes it and its symbols. The layout text is loaded before the next
    `NewFrame` (`ApplyPendingLayout`; ImGui can't reload settings
    mid-frame) and written to `imgui.ini`.
  - Not in a preset: the main OS window's own position and size.
  `[presets]` cases (4, new `tests/test_window_presets.cpp`); 538/538 pass,
  Linux build clean. Verified live (2026-10-28).

- [x] (unplanned, 2026-10-29) — **Login form remembers the last choices
  (1.5.100)**. User request: next time only click Connect. Paper / Live,
  TWS / IB Gateway, host, port and Client ID are saved in `app-prefs.cfg`
  (`LOGIN_LIVE` / `LOGIN_API` / `LOGIN_HOST` / `LOGIN_PORT` /
  `LOGIN_CLIENT_ID`) by `SaveAppPrefsFile`, which Connect (button or Enter)
  now calls before `StartConnect`, and loaded into `g_Login` by
  `LoadAppPrefsFromFile`. The startup `g_Login.UpdatePort()` call is gone: it
  would have replaced a saved custom port with the default for the mode (the
  defaults already give 7497, TWS Paper). Choosing Paper / Live or TWS /
  Gateway in the form still sets the matching default port. Values are saved
  on Connect even if the attempt fails. UI / wiring only; 538/538 pass, Linux
  build clean. Verified live (2026-10-29).

- [x] (unplanned, 2026-10-29) — **Account picker stays inside the app
  window (1.5.101)**. User request: the connect-time "Select Account" window
  should stay within the trading terminal, centred. `RenderAccountSelectorUI`
  centred it on `io.DisplaySize / 2`; with multi-viewport on, window
  positions are screen coordinates, so that point is measured from the
  screen's top-left, not the app window's, and a picker that lands outside
  the main window becomes its own OS window. It now uses the main viewport's
  centre (`GetMainViewport()->GetCenter()`), is pinned to that viewport
  (`SetNextWindowViewport`) and can't be docked. UI only; 538/538 pass, Linux
  build clean.

- [x] (unplanned, 2026-10-29) — **Orders window joins a symbol-sync group
  (1.5.102)**. User request: clicking a symbol in Open Orders should sync the
  other windows of that group. `OrdersWindow` gains `m_groupId` (default G1),
  `setGroupId` / `groupId`, `OnBroadcastSymbol`, and a `DrawGroupPicker` at the
  top left (the account filter, when shown, sits beside it). The Symbol cell
  of every row, Open and History, is a `Selectable`; a click sends the order's
  `symbol` (the underlying for an option or combo) through
  `BroadcastGroupSymbol(g_OrdersWindow->groupId(), sym)`, the same path the
  Portfolio uses. The group is saved as `ORD_GROUP` in the Orders block of
  `singleton-settings.cfg`, and saved layouts now record and restore it.
  UI / wiring only; 538/538 pass, Linux build clean. Verified live
  (2026-10-29).

- [x] (unplanned, 2026-10-31) — **Keyboard shortcuts to arm Buy / Sell on the
  chart (1.6.0)**. User request. The user chose: arm chart click only, always
  confirm with a checkbox that turns it off until restart, and rebindable keys.
  - **B** / **S** by default do what the BUY / SELL buttons do, in the focused
    chart only, not while typing or with a popup open. No key repeat.
  - An order type with no price to click (Market, MOC, Trail, ...) would send on
    the key alone, so a shortcut always opens the confirmation for it, whatever
    the checkbox says.
  - **Behaviour change:** the chart's existing Transmit Instantly now starts OFF
    (was ON) and isn't saved, so chart orders placed with the mouse confirm by
    default too. It is per chart.
  - Settings -> Keyboard Shortcuts: click a key's button, press the new chord
    (Esc cancels); keys the app uses and another action's chord are refused;
    Clear and Reset to defaults. Saved in `app-prefs.cfg`.
  Pure `core::services::TradingShortcuts.h`; `[shortcuts]` cases (5, new
  `tests/test_trading_shortcuts.cpp`); 543/543 pass, Linux build clean. Verified
  live (2026-10-31).

- [x] (unplanned, 2026-10-31) — **Keyboard shortcut for the Options Chain's
  send button (1.6.1)**. User request: pick the price with the mouse, press
  **C** to send, with Transmit Instantly ticked beforehand. C (rebindable) presses
  Review & Send, or Send with Transmit Instantly on, which then places the order
  as the button does. Sending clears the ticket, so a second press does nothing.
  Confirm in the popup still takes a click. It works with the chain focused, not
  from a text field; a chord that can't be typing (a modified Enter, a function
  key; pure `ShortcutWorksWhileTyping`) also works from the ticket's own fields,
  never from the symbol box. If the order isn't sendable yet it only sets the
  status line. The button's tooltip shows the key. `[shortcuts]` cases (2).
  Verified live (2026-10-31).

- [x] (unplanned, 2026-10-31) — **Options ticket: easier size and price;
  bid / mid / ask under the price (1.6.2)**. User request: the buttons sat next
  to the price and wrapped oddly. Bid / mid / ask now have their own line under
  the price field at a fixed width, drawn even with no quote, and also on combos
  (net bid / mid / ask; it was net mid only). Their labels dropped "(nat)" /
  "(opp)", which moved to the tooltip. Qty and the price gained **-** / **+**
  (hold to repeat; the price moves one tick) and Qty a **v** list (1 to 100, plus
  the held size for a single leg). Qty and the price each wrap as one group. The
  button ids no longer contain the live price: a quote tick between press and
  release used to change the id and lose the click. UI only; 545/545 pass, Linux
  build clean. Verified live (2026-10-31).

- [x] (unplanned, 2026-10-31) — **Type over Qty / price, then press the key;
  arrows step them; U updates an order (1.6.3)**. User request.
  1. **Type over.** Clicking chart Qty, ticket Qty / price, Order Book Quantity /
     Lmt / Stp / Trigger or a blotter edit field selects it, so typing replaces
     the value. A numpad `,` needs nothing: ImGui's number filter turns it into
     `.` whatever the locale (read in its source, not tried on the user's keyboard).
  2. **Keys fire from those fields.** C (ticket) and B / S (chart) now work with
     the cursor in them, using the value typed so far; the symbol box and other
     fields keep their keys. On a chart the key still arms, and the click sets
     the price. Pure `ShortcutWorksInNumberField` replaces `ShortcutWorksWhileTyping`.
     Blank reads as 0 (`ParseEmptyRefVal`) and is refused, since ImGui would
     otherwise keep the old value out of sight. Not blocked: with Transmit
     Instantly on, C sends what is typed so far (`1,` is 1.00).
  3. **Open orders.** Clicking a Qty / Price / Aux cell in the Orders or Order Book
     blotter puts the cursor in that cell; **U** (rebindable,
     `ShortcutAction::UpdateOrder`) commits, from those fields or with the window
     focused, and waits while a field is blank (pure `OrderEditReady`).
  4. **Arrows** (fixed, not rebindable): Ctrl = small, Shift = big. Chart Qty 1 / 10;
     ticket Qty 1 / 5 and price 1 / 5 ticks; Order Book Qty 1 / 10 and price 1 / 5
     ticks on the field that decides the order. Not while typing. A step cancels
     the keyboard navigation's own arrow move.
  `[shortcuts]` and `[order-edit]` cases; 547/547 pass, Linux build clean. Live
  (2026-10-31): the size arrows work on Chart, Options Chain and Order Book; two
  faults fixed in 1.6.4.

- [x] (unplanned, 2026-10-31) — **Fixes from the first live try of 1.6.3 (1.6.4)**.
  1. **Open orders: first click didn't reach the field.** The user had to click
     again before it selected, and typing did nothing until then. From ImGui's
     source (not seen in a debugger): a click on the cell's plain text starts
     ImGui's window move, and its release clears the active item, which by then
     was the field given focus. The cell now takes the cursor after the release.
  2. **Left / right did nothing on a 0.00 price (market closed).** The ticket's
     price steppers were off while the default limit waited for a quote, which
     with no bid / ask is forever. A step now counts as the user setting the price,
     starting from the last trade if there is one, else from 0. The Order Book
     did nothing with no market data either; it now starts from one cent.
  UI only; 547/547 pass, Linux build clean. Verified live (2026-10-31) in the
  Options Chain, Order Book and open orders. B, S, C and U verified live the same
  day.

- [x] (unplanned, 2026-11-02) — **Links in reject messages can be opened and
  copied (1.6.5)**. User request. IB's rejects carry links (a real one in the
  user's `orders-history.cfg`: the PTP reject ends in
  `https://ibkr.com/sso/Login?action=AccountSettings&config=PTPTrading`), but
  they only showed in a tooltip, which can't be reached with the mouse.
  `ui::DrawMessageCell` opens a popup on a click: full text, each link to open or
  copy, Copy message. Used on the Orders reject column and HELD chip, the Order
  Book's Rejected status and the Notifications body. Pure
  `core::services::MessageLinks.h`. Also: `onError` cut the reason at 512 and the
  toast body at 260 characters, which cost the link on long messages; both are
  whole now. Toasts show `<br>` as a space and stay clipped to the toast. Rows
  saved before this keep whatever was stored. `[links]` cases (5, new
  `tests/test_message_links.cpp`). Verified live (2026-11-02).

- [x] (unplanned, 2026-11-02) — **IB news bulletins in the Notifications window
  (1.6.6)**. User request: messages without logging in to the website. The TWS
  API offers `reqNewsBulletins` (exchange notices), not the account's Message
  Center. A bulletin is a silent toast (no WAVs for `IbBulletin`) and a
  Notifications row, category Bulletin, whose click opens the 1.6.5 popup. Today's
  earlier ones arrive at connect (`allMsgs=true`) and go to the window without a
  toast for 5 s; a reconnect's repeats are dropped. Off with the IB bulletins
  checkbox in Settings -> Notifications. IB sends no time, so a row shows when it
  arrived, and the list isn't kept across restarts. New pure `NewsBulletinTitle`,
  `NotifySilent`. `[bulletin]` and `[notify]` cases. Verified live (2026-12-07):
  a bulletin arrived on this login and showed in the Notifications window.

- [x] (unplanned, 2026-11-02) — **IB messages no longer cut (1.6.7)**. User report:
  an Order held message was cut. 1.6.5 fixed only the reject path. `onError` and
  `MaybeNotifyOrderAccepted` still cut hold reasons at 512, held toasts at 260,
  warnings at 400, refused changes at 300 and surfaced errors at 200 characters;
  all are whole now. Toasts also showed one clipped line, so a long message was
  cut on screen whatever was stored: they now wrap to at most 4 lines, and a
  longer one is complete in the Notifications window. An order held before this
  keeps what was stored until IB sends it again. UI / wiring only; 555/555 pass,
  Linux build clean. Verified live (2026-11-20).

- [x] (design, 2026-11-02) — **Orders placed outside the app stay read-only (no
  code)**. Considered cancel / modify through Client ID 0 binding. Declined: the
  user places these on mobile and the web, which binding probably doesn't cover
  (it is for hand-placed TWS orders; not tested), and switching to Client ID 0
  would make the app's own Client ID 1 orders read-only. Modify would also risk
  losing fields the app doesn't keep when it re-sends the order.

- [x] (unplanned, 2026-11-02) — **Connecting to TWS loaded no account (1.6.8)**.
  User report. The log of the TWS run shows `Connected`, `FinishConnect done`,
  and only then `Managed accounts: 5`: TWS sends `nextValidId` before the account
  list, Gateway the other way round. `onConnectionChanged` saw no account and an
  empty list, so it finished the connect with no account and never showed the
  picker. It now waits for the list (pure `NextConnectStep`), up to 5 s. 1 new
  case; 556/556 pass, Linux build clean. Verified live on TWS (2026-11-02).

- [x] (unplanned, 2026-11-02) — **DISCONNECTED badge lined up with its text
  (1.6.9)**. User report with a screenshot: the orange background sat above the
  label. The rect was drawn from the cursor position, but the menu bar's tall
  frame padding places text lower than the cursor. The label is now laid out
  unseen, and the rect and text are drawn at its real position. UI only.

- [x] (unplanned, 2026-11-03) — **Price alerts on the chart (1.6.10)**. User
  request. The user chose: an **Alert** button on the chart's Analysis row
  arms one click that sets the price; the alert fires once, then is removed;
  alerts are kept per symbol, shown on every chart of it, saved, and listed in
  a window. A triggered alert is a Warning toast with a tone and voice ("Price
  alert") and a Notifications row, category Alert (`enableAlerts` checkbox in
  Settings). Purple dashed line, drag to move, **x** or Erase to delete; Clear
  All on the Analysis row also deletes the symbol's alerts. Each symbol with an
  alert streams on its own reqId (23000-23999) so it fires with no chart open;
  checked in the app, so only while it runs and is connected. Windows → Price
  Alerts lists them with the last price. Pure `core::services::PriceAlerts.h`,
  `price-alerts.cfg`; `price_alert.wav` tone (gen_tones) and voice (piper).
  `[alerts]` cases (4); 560/560 pass, Linux build clean. Verified live
  (2026-11-03): an alert fired with sound and a Notifications row, and left
  the Price Alerts window empty.

- [x] (unplanned, 2026-11-03) — **Price Alerts window and Settings layout
  (1.6.11)**. User report with screenshots. (1) Price Alerts: the scrolling
  table took the whole window height, so Delete all and the not-connected note
  sat below the bottom edge however far the window was stretched; the table
  now leaves room for them, and its columns fit their content ("Fires when"
  was cut). (2) Settings: the notification category checkboxes were one
  unwrapped line and the new Price alerts box ran past the window edge; they
  now wrap (`FlexRow`). UI only; 560/560 pass, Linux build clean. Verified
  live (2026-11-03).

- [x] (unplanned, 2026-11-03) — **macOS CI on an Intel runner (CI only, no
  version)**. Since 1.6.5 the `build-macos` job got no GitHub runner ("not
  acquired by Runner of type hosted"; GitHub's notice: capacity constraints on
  macOS arm64 runners) and was cancelled with no steps, so macOS hadn't
  compiled since 1.6.4. The job now runs on `macos-15-intel`, which the user
  can test on an Intel Mac; its FetchContent cache key became
  `macos-intel-deps-` so arm64 objects aren't restored. The macOS download is
  now an x86_64 build, configured with `CMAKE_OSX_DEPLOYMENT_TARGET=12.0`
  (the test Mac runs macOS 12.7.6), so CI catches library features newer
  macOS needs. The download still links CI's Homebrew libraries, built for
  macOS 15, so building on the Mac itself is the dependable way to run it there. The first
  Intel run built and passed (2026-11-03).

- [x] (unplanned, 2026-11-03) — **Analysis row reordered; Erase in amber
  (1.6.12)**. User request. The chart's Analysis row is now Cursor, H-Line,
  Trend, Fib, Alert, a gap, then Erase and Clear All, so the removing tools sit
  apart from the drawing ones. Erase is amber with dark text (brighter while
  on), next to the red Clear All. UI only; 560/560 pass, Linux build clean.
  Verified live (2026-11-03).

- [x] (unplanned, 2026-11-09) — **Options Chain: a group symbol showed the
  previous underlying's quote (1.6.13)**. User report: picking a symbol in
  another G1 window left the chain's strip (last, change, bid, ask, volume)
  the same for every symbol, while typing or picking it in the chain worked.
  A group broadcast only called `SetSymbol`, which kept the strip's bid / ask /
  volume / change, and the underlying feed (reqId 21002) is re-subscribed only
  when a chain loads, so the old symbol's ticks kept arriving. Now
  `OptionsChainWindow::SetGroupSymbol` loads the chain as typing does (while
  the window is open, or when it next opens: `m_loadOnOpen`), `SetSymbol`
  clears every strip field, and main.cpp drops 21002 ticks unless the feed is
  for the chain's symbol (`ChainUnderlyingFeedCurrent`, via `g_tickerSymbols`).
  A broadcast now also requests the chain (secDefOptParams + option quotes),
  which it deliberately didn't before. 560/560 pass, Linux build clean.
  Verified live (2026-11-10).

- [x] (unplanned, 2026-11-11) — **IV Rank on the Options Chain strip
  (1.6.14)**. User request. After IVX the strip shows `IVR: 34  IV%ile: 41
  IV: 28.1%`, from a 1-year daily history of IB's 30-day implied volatility
  (`reqHistoricalData`, whatToShow `OPTION_IMPLIED_VOLATILITY`, "1 Y" / "1 day")
  sent when the chain loads; today's IV is the last daily value, so no generic
  tick is needed (IB refuses those on delayed / paper data). Pure
  `core::services::ComputeIvStats` (OptionChain.h): rank = where today sits in
  the year's low-high range, percentile = share of earlier days with a lower IV;
  days with no IV are skipped. The reqId rotates through 21004-21009
  (`kIvHistReqBase`) so bars still arriving for the previous symbol are
  dropped; errors on those ids go to the strip's tooltip. Index underlyings ask
  on their IND contract, others through `ReqHistoricalData`, which gains a
  `whatToShow` argument (default TRADES). The hover tooltip shows the 1-year
  range, day count and how the numbers are made. `[options][ivr]` cases (2);
  562/562 pass, Linux build clean. Verified live (2026-11-20); whether IB sends IV
  history for every symbol on this login is unknown.

- [x] (unplanned, 2026-11-14) — **Resource audit, Phase 1 (no version)**. Plan
  at `.claude/plans/resource-audit.md`; eight read-only work packages run by
  smaller models, findings under `.claude/plans/audit-findings/`. No serious
  memory leak found by reading (growth is tens to low hundreds of KB a day);
  `tests-ibkr` is clean under ASan / UBSan / LSan. The real findings were
  reconnect and order-safety bugs (fixed in 1.6.15 onward), feeds left running
  for closed windows, and per-frame costs (both still open). 30 doc mismatches
  corrected (TWS ports and API version in ibkr-api.md, request-id layout,
  saved-settings keys, test counts). The whole-app leak run (WP-0 checklist)
  is the user's and not done yet.

- [x] (unplanned, 2026-11-14) — **Reconnect and connection fixes from the
  audit (1.6.15)**. Written by a Sonnet worker, reviewed line by line.
  1. **P&L after an automatic reconnect.** `g_pnlSubscribed` and the
     per-position maps were reset only on Disconnect and account switch, so
     after a lost connection the new client never re-requested account P&L or
     `pnlSingle`; Day P&L and (since 1.5.69) the Portfolio's per-second price /
     value stayed frozen. `ResetPnLSubscriptionState()` now runs in the
     reconnect branch of `FinishConnect`; the existing `onAccountValue` /
     `onPositionData` paths then re-subscribe.
  2. **Fills counted twice.** `ReqExecutions(8001)` runs on every reconnect and
     its replies went through `onFillReceived` again: duplicate rows in the
     Portfolio's trade history, commissions added twice. `g_seenExecIds`
     (cleared in `DestroyTradingWindows`, not on reconnect) drops an execId
     already processed. The Orders History "Load" query uses `onQueriedFill`
     and is not affected.
  3. **File -> Disconnect during a reconnect attempt** deleted the client
     while the connect worker was inside `Connect()`. `Disconnect()` now aborts
     and joins the worker first, as the Esc-cancel and exit paths did.
  4. **IB error 1100** (the Gateway lost its link to IB's servers) was treated
     as a dead socket: the app deleted a working connection and re-subscribed
     everything. Pure `ConnectivityActionFor` (IBKRUtils.h): 1100 and 1102 are
     status only - a Warning toast "IB servers unreachable" and a Success toast
     "IB servers reachable again" (existing connection sounds); 1101 (restored,
     data lost) and 1300 (socket port changed) take the full reconnect path.
     1101 used to be a plain error. A real socket drop still arrives through
     `connectionClosed()`.
  `[ibkr_utils][connectivity]` case; 563/563 pass, Linux build clean. Verified
  live (2026-11-16): P&L and quotes come back after a reconnect. The 1100 /
  1102 toasts were not seen (they need IB's servers to drop).

- [x] (unplanned, 2026-11-14) — **Order-safety and minimised-window fixes from
  the audit (1.6.16)**. Written by a Sonnet worker; reviewed, and the bracket
  part changed in review.
  1. **Chart bracket exits on a partial fill.** The stop and take-profit were
     sent for the whole order on the entry's first fill. They are now sized to
     what has filled: placed on the first fill, raised with the same order ids
     on each later one (pure `NextBracketFillStep`, OrderEdit.h;
     `PendingBracketStop` gains `filledQty` / `stopOrderId` / `tpOrderId`). An
     exit IB hasn't accepted yet can't be changed (error 103), so the new size
     waits in `g_bracketExitTargetQty` and `SyncBracketExitQty` sends it from
     `onOpenOrder` / `onOrderStatusChanged`. A fill replayed after a reconnect
     still counts (the entry may have filled while disconnected). Not covered:
     an entry's Cancelled status arriving before its last fill leaves the exits
     one fill short.
  2. **Unguarded-position warning.** A stop on the same symbol in another
     account silenced it. Pure `OrderProtectsPosition` (OrderEdit.h) also
     checks the account; an order with no account still counts.
  3. **Minimised window.** The loop skipped `RenderMainUI` while minimised, and
     with it `NotificationService::Tick`, so alert and fill sounds waited for
     the window to come back; the 5 s open-order re-read, the config savers and
     the unacknowledged-order check stopped too. `RunBackgroundTasks()` now
     holds the timed work that needs no ImGui frame and runs once per loop in
     both paths. The savers now run before `NewFrame`.
  `[order-edit][bracket-fill]` and `[order-edit][guard]` cases (in
  `test_models.cpp`); 565/565 pass, Linux build clean. The bracket change is
  NOT live-tested yet: it needs a partly filled entry on paper.

- [x] (unplanned, 2026-11-14) — **Closed windows hold no IB streams; feeds
  come back after a reconnect; request ids are not reused while live
  (1.6.17)**. From the audit (WP-5, WP3-07). Written by a Sonnet worker and
  reviewed; the id guard was added in review.
  1. **Chart / Order Book / Scanner closed with x** kept their quote, history,
     depth, tape and scan lines, and a group symbol change or a reconnect
     re-requested them for the hidden window. `SyncWindowStreams()` (once per
     frame after the windows render) compares each entry's `open()` with its
     `wasOpen`: on close it cancels (`ReleaseChartStreams` /
     `ReleaseTradingStreams` / `ReleaseScannerStreams`), on reopen it requests
     again for the window's current symbol (`ReopenChartStreams`,
     `ApplyTradingSymbol`). `ReqChartData` and `ApplyTradingSymbol` return
     before any IB call while the window is closed, and the reconnect loops
     skip closed windows. A scan that ends after its window closed drops its
     subscription and asks for no quotes. A chart reopened on the same symbol
     shows its old bars until the new history arrives.
  2. **After an automatic reconnect** only charts, order books, alerts and
     futures were re-opened. Now also: watchlist quotes
     (`WatchlistWindow::ResubscribeAll`), the Options Chain's option quotes
     (`ResetQuotesAfterReconnect`, then the normal sync) and underlying quote,
     the pinned Strategy Analysis feed, and the scanner's bookkeeping (so the
     next scan starts clean). No cancels are sent for the dead client's ids.
  3. **News feeds** (the real-time line 201 and the provider feeds 210-249)
     run only while a News window is open. The live / failed state shown in
     Settings is rebuilt when one opens again.
  4. **Per-position P&L**: the feed is cancelled when the position goes flat
     (`StopPnLSingle`), and `AllocPnLSingleReqId` wraps inside 9001-9999 and
     skips ids in use (it used to count up into the chart pool).
  5. **Orders window** closed mid-edit ends the edit, so the price-ladder
     quote is released.
  6. **Rotating id pools** (chart quote / history / extend, order book quote /
     depth / tape, option quotes, alert feeds) skip an id a live stream still
     holds when they wrap after 1,000 requests (pure `NextRotatingId`,
     IBKRUtils.h). Before, a long session could hand a live id to another
     symbol.
  The unguarded-stop hint for an Order Book no longer borrows levels from a
  closed chart. Not done: the four futures feeds (charts show them) and a
  delay on the IV history request. `[ibkr_utils][reqid]` case; 566/566 pass,
  Linux build clean. Verified live (2026-11-16).

- [x] (unplanned, 2026-11-14) — **Less work per frame and per tick (1.6.18)**.
  From the audit (WP-4). Written by a Sonnet worker and reviewed; nothing
  drawn or sent should differ. Costs below are the audit's estimates, not
  measurements.
  1. **Chart draws only the bars in view.** `DrawCandlesticks`,
     `DrawVolumeChart` and `DrawSessionBands` looped over every loaded bar each
     frame (with a `gmtime` per bar); they now loop over
     `core::services::VisibleBarRange(m_idxs, plot X limits, margin 2)`. The
     WSH markers find their bar by binary search instead of a scan per event.
  2. **Indicators on ticks at most every 250 ms.** `OnLastPrice` / `OnDayTick`
     ran `ComputeIndicators` (and `DetectStructure`) on every tick. The bar and
     candle still update at once; `RecomputeIndicatorsForTick` recomputes when
     250 ms have passed, and `Render()` does the trailing one. A new bar, a
     history load and the toggles recompute at once as before.
  3. **Options Chain.** `FindQuote` was a linear scan with string compares per
     cell per frame; it now uses `m_quoteIndex` (quotes are only appended or
     cleared). `RecomputeExpectedMove` ran on every option bid / ask / greeks
     tick; ticks now set `m_expectedMoveDirty` and `Render()` recomputes once
     per frame. The ticket's own metrics are untouched.
  4. **Orders.** The combo label (a strategy classification per BAG row per
     frame) is cached per order id (`m_comboLabelCache`, dropped when the
     order or any leg's info changes). The History table uses
     `ImGuiListClipper`, so only visible rows are laid out; leg lookups for a
     combo scrolled out of view are asked for when it scrolls in.
  Left alone, with reasons: the Order Book ladder (its centring, click zones
  and markers depend on every row being submitted; can't be shown equal
  without running it), the Portfolio's per-frame grouping (invalidated every
  second by live P&L anyway), a cached sort for Orders History (too many
  mutation sites). `[analysis][visible-range]` case; 567/567 pass, Linux
  build clean. Verified live (2026-11-16).

- [x] (unplanned, 2026-11-14) — **Crash when the Gateway restarts
  (1.6.19)**. Live report on 1.6.18: `Auto-reconnect attempt`, then
  `Disconnected: Not connected`, then a segfault. The WSL core dump (read with
  a small script: no gdb on the machine) puts the crashing thread in the
  connect worker, `EClient::sendConnectRequest` under `IBKRClient::Connect`.
  A restarting Gateway accepts the socket and closes it; the new client then
  reports "Not connected" while the worker is still inside `Connect()`.
  `onConnectionChanged(false)` took that for a lost connection and set
  `g_clientDeletePending`, so the main loop deleted the client under the
  worker. The code is older than this session's changes (the audit's WP-1 left
  exactly this open as "could not decide"). Now, while `g_connectInFlight`, a
  drop only sets `g_connectDropped`; `PollConnectState` joins the worker,
  disconnects, deletes the client and schedules the next attempt. 567/567
  pass, Linux build clean. Verified live (2026-11-14): two Gateway restarts,
  no crash; quotes coming back after a reconnect confirmed on 2026-11-16.

- [x] (unplanned, 2026-11-17) — **IB error 354 toasted once per session
  (1.6.20)**. User question about the 354s in the log ("Requested market data
  is not subscribed": the login has no data, not even delayed, for that
  contract). They came from two Watchlist rows and ~25 option quotes, and
  `onError` raised an Error toast "IB error 354" for each one, order or not.
  `g_toasted354` (reset on a new connect, not on a reconnect) lets the first
  one through and leaves the rest to the log line. UI wiring only; 567/567
  pass, Linux build clean. Verified live (2026-11-18): one 354 toast, and a
  reconnect after the Gateway exited still works.

- [x] (unplanned, 2026-11-18) — **IB's reader thread joined once on
  disconnect (1.6.21)**. Found by the whole-app ASan leak run: at exit ASan
  aborted in `pthread_join` (`EReader::stop()` from `~EReader`, via
  `IBKRClient::Disconnect`), so no leak report was written. The vendor
  `EClientSocket::eDisconnect()` joins a registered reader's thread, and
  `~EReader` joins it again and then calls `eDisconnect()` (a third join);
  joining a finished thread again is undefined on Linux / macOS (Windows
  waits, which is harmless). `Disconnect` now stops its message thread, calls
  `registerEReader(nullptr)` and lets `~EReader` do the one join and close the
  socket. Also: `eConnect()` leaves the socket pointing at a temporary reader
  that no longer exists, so `Connect` clears it right after, and
  `AbortConnect` unregisters before `eDisconnect()` (with the temporary reader
  registered it joined the connect worker's own thread from the main thread).
  No vendor change. `build-asan` is now RelWithDebInfo + ASan (was Debug, too
  slow to move windows). 567/567 pass, Linux build clean. Verified live
  (2026-11-18): the ASan app exits cleanly and writes its leak report - 112
  bytes in 2 indirect leaks on a thread of a library unloaded before exit
  (likely the WSL GPU driver), nothing from the app's own code.

- [x] (unplanned, 2026-11-19) — **Chart bracket sent through the confirm
  popup had no take-profit (1.6.22)**. Live report (Windows, paper): a TENX
  5000-share bracket filled in full and only the stop appeared under Orders /
  Open. The confirm popup listed the TP, but its Confirm path built the pending
  exits with `tpPrice = 0.0` (the transmit-instantly path passed it), so only
  the stop was placed, with no OCA group. The bug dates from the popup's
  bracket support; since 1.6.0 the chart confirms by default, so every chart
  bracket hit it. Confirm now passes `m_bracketTpPrice` and clears it. The
  1.6.16 partial-fill sizing is still untested (this entry filled at once).
  Build clean, tests pass. Verified live (2026-11-19, Windows paper): a COOT
  bracket filling in parts kept a stop and a take-profit, both resized to the
  filled 100 shares - which also confirms the 1.6.16 partial-fill sizing.

- [x] (unplanned, 2026-11-19) — **Partial-fill toast counted the fill twice
  (1.6.23)**. Live (same COOT test): the toast read "200/5000 COOT" with 100
  filled (Orders and the resized exits showed 100). The toast added the
  execution to `Order::filledQty`, which comes from orderStatus - a cumulative
  count that often arrives before the execution and already includes it.
  `g_execFilledQty` (main.cpp, per order id, summed from executions, cleared
  with `g_seenExecIds`) now gives the count, taking the larger of it and the
  orderStatus count so a GTC order filled partly on an earlier day still adds
  up. Wiring only; 567/567 pass, Linux build clean. Verified live (2026-11-20).

- [x] (unplanned, 2026-11-20) — **Paper and live order history kept apart
  (1.6.24)**. User report: the Orders History tab mixed paper and live orders.
  Both modes saved to one `orders-history.cfg`, so whichever mode connected
  next loaded the other's rows too (and `EnsureNextOrderIdAtLeast` lifted the
  order-id sequence past the other mode's ids). History now goes to
  `orders-history-paper.cfg` or `orders-history-live.cfg`, picked by
  `g_Login.isLive` when it loads in `FinishConnect` (`g_ordersHistoryFile`).
  On a mode's first run the rows are taken from the old shared file by account
  code (paper codes start with `D`; rows saved without an account are
  dropped), and the old file is left for the other mode. The Portfolio's trade
  history isn't saved, so it wasn't affected. Wiring only; 567/567 pass, Linux
  build clean. Verified live (2026-11-20).

- [x] (unplanned, 2026-11-20) — **Sub-dollar prices shown with their real
  decimals (1.6.25)**. User report (COOT, ~$0.28): prices showed as 0.28 when
  the order sat between 0.28 and 0.29, and the TP / SL -/+ buttons seemed dead
  until several $0.0001 steps added up to a visible cent. Every price was
  printed with 2 decimals. New pure `core::services::PriceDecimals(price)`
  (NumberFormat.h: 2, or up to 4 when the price has digits past the cent) is
  now used for prices in the Protect / Attach TP / SL boxes (also the tick's
  decimals, so each step shows), the Orders and Order Book blotters and DOM
  ladder, the chart's order lines, armed-order bubble, price tag, cursor line,
  OHLC bar and position strip, Portfolio avg cost / price / trade prices,
  Watchlist, Scanner, Replay, and the Price Alerts window. **Order safety
  fix:** a blotter inline modify started from a 2-decimal copy of the price,
  so changing only the quantity of a $0.3412 order would have re-sent it at
  $0.34; the edit now starts from the exact price. Chart order lines and
  chart-click orders snap to $0.0001 under $1 (was $0.01). `[format]` case;
  568/568 pass, Linux build clean. Verified live (2026-11-20, Windows), except
  the order-impact line, fixed in 1.6.26.

- [x] (unplanned, 2026-11-20) — **Order-impact line shows the full price
  (1.6.26)**. Live on 1.6.25: the Order Book form read "ADD TO LONG 100 sh @
  0.29" for a 0.2893 limit. The impact line under the order form ("... sh @",
  "open ... @", the chart's confirm "Open:" / "Shares:") in the Order Book,
  chart and Replay now uses `PriceDecimals`.
  **Order Book ladder on the stock's own step** (same version, user asked to
  check the ladder). The ladder was built on a fixed $0.01 grid: virtual rows,
  spread rows, the volume-at-price buckets, and the half-cent matching of
  working orders, the position marker and the last-price highlight. For a
  sub-dollar stock quoted in $0.0001 a working order at 0.2893 tinted the 0.29
  row and the 0.2890 / 0.2895 NBBO rows too, and the position marker could
  appear twice. New `TradingWindow::LadderStep()` ($0.0001 when the ask / mid /
  last is under $1, else $0.01) sets the row step, the spread row count and
  label, the volume buckets and the matching window (half a step). A $1-plus
  stock is unchanged. With 25 rows a side a sub-dollar ladder now spans only
  +/-$0.0025; the Rows list goes to 300. The position pill shows the exact
  average. 568/568 pass, Linux build clean. Verified live (2026-11-20).

- [x] (unplanned, 2026-11-20) — **Average fill price with its real decimals
  (1.6.27)**. Live on 1.6.26: the Avg column in Orders (Open and History) and
  in the Order Book's Open Orders still showed 0.29 for a 0.2893 fill. Both now
  use `PriceDecimals`, as do the remaining 2-decimal prices in the Order Book:
  the header's mid and position labels and tooltip, the NBBO spread, the
  trail amount in the confirm popup, the execution log and the Time & Sales
  tape, and the unguarded-position warning (Order Book and chart). The chart's
  hover tooltip (open / high / low / close, change, VWAP, SMA, EMA) and the
  info bar's change and VWAP use the bar's decimals, at least 4 under $1, so
  averages on a sub-dollar stock don't round onto the cent. `PriceDecimals`
  now gives 2 for any price at $1 and above (the Watchlist showed sub-penny
  prints such as NVDA 136.355 and SPCX 129.9524): orders there can't be finer
  than a cent, so only prints and averages had the extra digits.
  **Watchlist row showed another symbol's quotes.** Live: ANT's Bid / Ask /
  Last switched between ~85.7 and ~273 for a whole session (High / Low / Open
  stayed right); a restart cleared it, and the Order Book and chart were fine.
  At connect the Watchlist subscribes its Mag 7 defaults on 7000-7006, then
  `LoadWatchlists` cancels them and gives the same ids to the saved list at
  once; ANT took slot 4 (GOOGL's), and the GOOGL feed apparently kept arriving
  on it (inferred, not seen in the log). `AllocSlot` now rotates through the
  100 slots (`NextRotatingId`, `m_slotCursor`) instead of taking the lowest
  free one, and skips a slot an add is waiting on (`m_pendingSlot`), so a
  just-cancelled id isn't reused right away (also for remove + add and preset
  switches). 568/568 pass, Linux build clean. Watchlist verified live
  (2026-11-20); price decimals verified the same day.

- [x] (unplanned, 2026-11-20) — **Reader thread takes the socket lock (1.6.28)**.
  From the audit (WP2-02, the last crash-class item). `EReader::processMsgs()`
  starts with `onSend()`, which flushes the socket's pending out-buffer (left
  by a partial or blocked earlier send) on our reader thread with no lock,
  while every `Req*` / `Cancel*` and the send thread append to the same buffer
  under `m_socketMutex`. With a slow Gateway or network the two could corrupt
  an outgoing message, possibly an order. The reader thread now holds
  `m_socketMutex` around `processMsgs()`. Checked: the IB callbacks it runs
  only `Push()` (`m_queueMutex`) or use `m_fillsMutex`, never send or take the
  socket lock, nothing takes the socket lock while holding another one, and
  `Disconnect()` joins the thread holding no lock - so no deadlock. Cost: a
  `Req*` on the UI thread can wait while a batch of messages is decoded (pushes
  only). Not covered: IB's own reader thread reads `isOutBufferEmpty()` and can
  call `eDisconnect()` on a socket error without the lock (vendor code). No
  test (needs a live socket under backpressure); 568/568 pass, Linux build
  clean. Verified live (2026-11-20).

- [x] (unplanned, 2026-11-20) — **Options Chain waits 400 ms before loading a
  group symbol (1.6.29)**. From the audit (WP5-07). Each group symbol change
  reloaded the chain at once: contract details, chain definition, the IV
  Rank history request (1 Y daily) and the option quotes, so clicking quickly
  through a watchlist sent one set per click towards IB's history pacing
  limit. `SetGroupSymbol` now sets the symbol (the strip clears at once) and
  a deadline `m_groupLoadAt` = now + `kGroupLoadDelaySec` (0.4 s); `Render()`
  loads when it passes, so only the symbol you stop on loads. Typing a symbol,
  Load Chain, a Roll / Close and reopening a closed chain load at once, and
  any direct load clears a pending one. Charts in the group still request
  their history on every click (not changed). WP3-03 (trimming chart bars)
  was dropped: a live chart grows ~100-230 KB a day, the large growth is the
  history the user pans left to load, and trimming the front would shift the
  bar indexes drawings and the view use. UI only; 568/568 pass, Linux build
  clean. Verified live (2026-11-23).

- [x] (unplanned, 2026-11-23) — **Futures feeds only with a chart open; the
  chain's underlying quote stops when the chain closes (1.6.30)**. From the
  audit (WP5-06). (1) The four /ES and /NQ feeds (reqIds 140-143, shown only in
  charts: the info bar and the market-health gate) were opened at every
  connect and reconnect whether or not a chart existed. `SyncWindowStreams`
  now opens them (`ReqFuturesFeeds`, `g_futuresActive`) while any chart window
  is open and cancels them when the last one closes; `FinishConnect` only
  resets the flag, and `CancelAllSubscriptions` cancels them only when on.
  (2) Closing the Options Chain cancelled its option quotes but left the
  underlying quote (21002) running until the next load. `SyncWindowStreams`
  now cancels it on the chain's close and asks for it again on reopen (unless
  the chain's own load already did); `CancelAllSubscriptions` cancels it too.
  The News feeds named in the same finding were already gated in 1.6.17.
  Wiring only; 568/568 pass, Linux build clean. Verified live (2026-11-23).

- [x] (unplanned, 2026-11-23) — **Small audit fixes (1.6.31)**. From the audit.
  1. **WP1-02**: a chart style switch queued just before Disconnect was
     applied to the next session's chart with the same index (an extra
     history request with the old style's duration). `DestroyTradingWindows`
     clears `g_pendingStyleSwitches`.
  2. **WP1-05**: a dropped socket often reports twice (`connectionClosed` plus
     an error), which raised two "Disconnected" toasts and log lines. The
     second report returns once `g_clientDeletePending` is set.
  3. **WP7-01**: while the Gateway was down the log got two lines every 5 s
     (93 % of one real `app.prev.log`). `g_reconnectAttempts` (reset when the
     connection is lost) and `ShouldLogReconnect`: the first attempt, then one
     line per minute, each with the attempt number.
  4. **WP2-03**: `NotificationService`'s pending sound queue is capped at
     `kMaxQueued` like the toast queue.
  5. **WP2-04**: `IBKRClient::m_filterReqId` (Orders History "Load", written
     on the UI thread, read in `execDetails` on the reader thread) is a
     `std::atomic<int>`.
  6. **WP2-05**: after Esc cancelled a connect still inside `connect()`, a
     quick second Connect waited for it on the UI thread and froze the window.
     The Connect button (and Enter) is disabled while `g_connectInFlight`,
     with a tooltip.
  568/568 pass, Linux build clean. Verified live (2026-11-23).

- [x] (unplanned, 2026-11-23) — **Detached windows minimise and restore with
  the main window (1.6.32)**. User report: minimising the trading terminal
  left windows dragged out of it (their own OS windows, ImGui viewports) on
  screen, frozen, since nothing is drawn while the main window is minimised.
  `SyncDetachedWindowsMinimised()` (main loop, every iteration, before the
  minimised check) watches the main window's iconified state: on minimise it
  calls `glfwIconifyWindow` on every other viewport window that isn't already
  minimised and remembers them; on restore it restores those that still exist
  and focuses the main window. A window the user minimised on its own stays
  down. Idle readings taken for the audit's idle-rate question (Windows,
  focused, 1.6.31, market open so quotes were moving): CPU about 2 %, GPU
  11.5-13 %; minimised, both about 0 %.
  Wiring only; 568/568 pass, Linux build clean. Verified live (2026-11-23).

- [x] (unplanned, 2026-11-23) — **Idle frame cap (1.6.33)**. From the audit
  (WP-4 idle analysis; the user's decision: a capped rate, not sleep until an
  event). Measured on Windows with the market open: ~2 % CPU and 11.5-13 % GPU
  while the app sat untouched, because every frame was redrawn at the display
  rate. `ShouldDrawFrame()` (main loop, after `RunBackgroundTasks` and the
  minimised check) draws at the display rate while the user is busy and at
  `kIdleFps` = 15 once there has been no input for `kIdleAfterSec` = 1 s.
  Busy = an event waiting in ImGui's input queue (`GImGui->InputEventsQueue`,
  filled by GLFW during `glfwPollEvents`: mouse move / click / wheel, key,
  focus), a mouse button held, `IsAnyItemActive()`, or a Replay window
  playing (`ReplayWindow::isPlaying`). A skipped pass sleeps 5 ms and loops,
  so `ProcessMessages` (already before the draw) still drains IB messages
  many times between drawn frames, and sounds / timers / savers run as
  before. Visible while idle: quotes redraw up to 15 times a second, the DOM
  fill flash and toast fades step coarser. main.cpp includes
  `imgui_internal.h`. 568/568 pass, Linux build clean. Verified live
  (2026-11-23): the user called it very efficient.

- [x] (unplanned, 2026-11-23) — **Attach TP / SL from the Order Book
  (1.6.34)**. The Order Book's Open Orders tab had no attach menu (noted in
  1.5.95). Right-click a working order's ID cell → **Attach TP / SL…**, the
  same popup as in the Orders window (stock defaults TP 10 % / SL 5 %, Fill
  outside RTH checkbox). Shared code: `AttachEntryFor` (was a private static of
  `OrdersWindow`), new `AttachDefaultsFor` and `AttachSummary` in
  `ui/BracketChildForm.h`; main.cpp's attach lambda became
  `AttachBracketToOrder`, wired to both windows, and it now also adds the
  children to the Order Book blotters at once (IB's openOrder did it before,
  a moment later). The popup's order line shows sub-dollar prices in full
  (`PriceDecimals`; it was 2 decimals). UI / wiring only; 568/568 pass, Linux
  build clean. Verified live (2026-11-24), with 1.6.35.
  **Also in 1.6.35** (user report): the Portfolio's Price column showed an
  option's mark with 4 decimals (0.2342 - IB's model price, not a tradable
  one) since 1.6.25. An OPT / FOP row now shows it to the cent; Avg Cost keeps
  its decimals (they match IBKR Desktop), and stocks under $1 keep theirs.

- [x] (unplanned, 2026-11-24) — **News window's article maps pruned
  (1.6.36)**. From the audit (WP3-06). `NewsWindow` kept a provider and an
  article id per headline (`m_itemProviders` / `m_itemArticleIds`, used to
  open an article and to drop a headline already listed) and never removed
  them, while the lists themselves are capped or replaced: roughly 15-200 KB a
  day per connection. New `PruneItemMaps()`, called after each headline is
  added: once the maps hold more than twice the listed headlines (+64), the
  ids no list (Market, Stock, Portfolio) shows are dropped. Nothing visible
  changes. UI only; 568/568 pass, Linux build clean. Verified live (2026-11-24).

- [x] (unplanned, 2026-11-24) — **Chart volume profile computed only when its
  inputs change (1.6.37)**. From the audit (WP4-06). With the VP checkbox on
  (the Day Trading and Swing styles turn it on), `DrawVolumeProfile` ran
  `ComputeVolumeProfile` over every loaded bar on every frame: about 0.05 ms at
  1,000 bars, ~1 ms at 20,000, per chart (audit estimate). It now keeps the
  inputs of the last computation (`m_vpKey`: the visible price range, bin count,
  bar count and array, first bar's high / low, last bar's high / low / volume)
  and recomputes only when one differs - a pan or zoom, a new or updated last
  bar, a reload. The profile drawn is the same. UI only; 568/568 pass, Linux
  build clean. Verified live (2026-11-24).

- [x] (unplanned, 2026-11-24) — **Chart offers only futures contracts that
  still trade (1.6.38)**. Seen in the soak test log: picking `/ES 202606` or
  `/NQ 202606` on a chart returned IB error 200 (no security definition). The
  chart's quick buttons were fixed at June and December of the current year,
  so from late June the June ones had expired, and from late December both.
  The market-health feeds on 142 / 143 asked for December of the current year
  too, which from 22 December is expired and from late September is the same
  contract as the front-month feed (140 / 141). New pure
  `core::services::QuarterlyContractMonth(y, m, d, ahead)` (IBKRUtils.h): the
  front quarterly month (Mar / Jun / Sep / Dec, expired from the 22nd) or one
  `ahead` quarters after it; `FuturesFrontMonth(ahead)` applies it to today.
  The quick buttons now offer the front and the next contract (in November:
  202612 and 202703), worked out each frame so a running app follows a roll,
  and 142 / 143 and their labels in the futures strip use the next contract.
  `[futures]` case; 569/569 pass, Linux build clean. Verified live (2026-11-25).

- [x] **Phase 15 Tasks B/C** — **CVD pane and price / CVD divergence on the
  chart (1.6.39)**. Plan at `.claude/plans/order-flow-insights.md`. Intraday
  charts gain a **CVD** checkbox (Auto: row) that adds a pane under RSI: per
  bar, volume bought at the ask minus volume sold at the bid (green / red bars,
  left axis), and its running total for the session (blue line, right axis).
  **Div** tags the price chart BEARISH DIV (a higher high in price on a lower
  CVD high) or BULLISH DIV (a lower low on a higher CVD low) over the last 50
  bars, with a line joining the two swings on both panes. Data comes from an
  Order Book open on the same symbol: main.cpp classifies each tape trade
  against that Order Book's bid / ask (pure `ClassifyAggressor`: quote, then
  mid, then tick rule) and passes the signed size to the charts; only the first
  open Order Book on a symbol feeds them. The chart keeps one total per second
  and buckets them per bar in `ComputeIndicators` (pure `ComputeCvd`, reset per
  session like VWAP; `DetectCvdDivergence` on swings after the first live bar
  and the last session start). Delta exists only from when the tape started
  ("CVD from HH:MM"); without an Order Book the pane says so. Settings saved in
  `chart-settings.cfg` (`IND_CVD`, `AUTO_CVD_DIV`, `CVD_RATIO`). Also: an Order
  Book's saved bid / ask is cleared on a symbol change (only CVD reads it).
  `[cvd]` / `[divergence]` cases (7); 576/576 pass, Linux build clean. Verified
  live (2026-11-25).

- [x] (unplanned, 2026-11-25) — **CVD pane explains an index (1.6.40)**. User
  question: CVD does not work on SPX. An index is calculated, not traded, and
  IB sends no tick-by-tick trades for one (error 10189), so there is nothing to
  classify; the pane said "No trade tape - open an Order Book on SPX", which
  would not help. For a known index (`IsKnownIndexSymbol`) it now says "SPX is
  an index and has no trades - use /ES or SPY for CVD", and the CVD tooltip
  says the same. Showing /ES delta on an SPX chart was offered and not chosen.
  UI only; 576/576 pass, Linux build clean. Verified live (2026-11-25).

- [x] (unplanned, 2026-11-25) — **Account switch also re-reads the positions
  snapshot; positions logged (1.6.41)**. User report (Windows): the Portfolio
  showed no positions for one account (Ieva), and the same had happened before
  with another. The cause wasn't seen: the Windows `app.log` was locked by the
  running app, and the previous run's log has no account or position lines.
  After a menu-bar switch the new account's positions came only from
  `reqAccountUpdates` (updatePortfolio rows), and the `reqPositions` snapshot,
  whose end marker sets `m_positionsLoaded`, was not asked again. The switch
  now also sends `CancelPositions` + `ReqPositions` (new
  `IBKRClient::CancelPositions`; rows of other accounts are dropped in
  `onPositionData` as before), so positions arrive from both feeds. New log
  lines: `[acct] switched to <code>` and `[positions] snapshot done: N for
  <code>, M of other accounts`. If an account still comes up empty, the log
  shows whether IB sent its rows. The user said it happened after a switch
  while using the app, and a restart (which asks for both) fixed it. Also: the
  previous run's log was 4,168 copies of "GLFW Error 65544: Win32: Failed to
  query monitor DPI" (Windows sends it while the screen is locked or the
  monitor sleeps); `glfw_error_callback` now prints each code + message once.
  Wiring only; 576/576 pass, Linux build clean. Not yet live-tested.

- [x] (unplanned, 2026-11-25) — **Log whose portfolio rows arrive after an
  account switch (1.6.42)**. Follow-up to 1.6.41: on 1.6.40 the user
  reproduced it - connect with another account, switch to Ieva, and the
  Portfolio is empty; picking Ieva at connect works. 1.6.41 should cover it
  (the switch now also asks for the positions snapshot), but the reason the
  `reqAccountUpdates` feed brought nothing for Ieva is not known. One
  candidate in the app: `onPortfolioUpdate` drops rows whose account isn't
  `g_selectedAccount`, silently. It now logs, once per selected account,
  `[portfolio] updates arriving for <code> (row account '<code>')` and
  `[portfolio] dropping rows of <code> (selected <code>)`. Logging only;
  576/576 pass, Linux build clean. Not yet live-tested.

- [x] (unplanned, 2026-11-25) — **Positions get prices without IB's
  account-updates feed (1.6.43)**. The 1.6.42 log answered it: for every other
  account `reqAccountUpdates` delivered `updatePortfolio` rows, but for Ieva
  (U15566621) it delivered none, at connect or after a switch; only the
  `reqPositions` snapshot ("10 for U15566621") arrived. 1.6.41 made those
  positions appear, but a snapshot row has quantity and average cost only, and
  the per-position P&L feed (`reqPnLSingle`, which carries the value about once
  a second and so the price) was started only from an `updatePortfolio` row,
  gated on `g_accountId`, which only `updateAccountValue` set; the account-wide
  P&L (9000) was started only from `updateAccountValue` too. New
  `EnsurePnLSingle(pos)` and `EnsureAccountPnL()` start them from the
  snapshot rows, its end marker and the account summary as well; `g_accountId`
  is gone. Restarting IB Gateway brought Ieva's account updates back (an app
  restart had not), so the silent feed was Gateway state; 1.6.43 keeps the
  prices coming if it happens again. Wiring only; 576/576 pass, Linux build
  clean. Verified live (2026-11-25).

- [x] (unplanned, 2026-11-25) — **Order Book keeps its symbol across restarts;
  a new one opens on its group's symbol (1.6.44)**. User report: the Order
  Book came back as AAPL at every start, while charts keep theirs, and a new
  Order Book should show its group's symbol. Its symbol wasn't saved, and the
  connect seed put AAPL on the first one; "+ New Order Book" showed the default
  "AAPL" label with nothing subscribed.
  - `TradingWindow::SerializeSettings` writes `TW_SYMBOL` to
    `trading-settings.cfg`; `LoadTradingSettingsFromFile` loads it with
    `ApplyTradingSymbol` (quotes, depth, tape) and returns the restored
    instances, and the AAPL seed skips those. A file from before has no
    symbol, so the first start keeps AAPL once.
  - `OpenNewOrderBook` (the menu item): spawns, then loads
    `GroupActiveSymbol(group)` - the group's last broadcast, else the first
    open chart or Order Book in that group (a chart restored at connect doesn't
    broadcast), else the window's default - so it shows live data at once.
  Not changed: "+ New Chart" (asked about the Order Book only).
  Wiring only; 576/576 pass, Linux build clean. Verified live (2026-11-25).

- [x] (unplanned, 2026-11-27) — **Account switch also re-requests the account
  summary (1.6.45)**. User report: one account's (nedievas) Risk & Margin tab
  stayed empty after a switch and filled "after a long while". The account
  values (net liquidation, cash, buying power, margin, excess liquidity) come
  from `reqAccountUpdates` for the selected account and from the
  `reqAccountSummary` subscription for every account, asked once at connect;
  `onAccountSummary` drops other accounts' rows, and IB re-sends a summary value
  only when it changes (about every 3 minutes). With the account-updates feed
  slow for that account (the Gateway state seen with Ieva in 1.6.43), the cards
  waited for the next summary change. The switch now sends
  `CancelAccountSummary` + `ReqAccountSummary` as well, so the full summary
  arrives at once. Gross position value and leverage are computed from the
  positions (priced since 1.6.43). Wiring only; 576/576 pass, Linux build
  clean. Verified live (2026-11-27).

- [x] (unplanned, 2026-11-27) — **Options Chain: far rows and far legs get
  their quotes (1.6.46)**. User report: with Strikes 20 the ladder stops at
  +/-20 strikes, with ALL the rows scrolled to far from the money stay empty,
  and closing a far position can't be priced. Two causes:
  1. `DiffSubscriptions` kept, over the 72-line cap, the strikes nearest the
     money - so the rows on screen when scrolled out, and a far staged leg,
     were the ones cut. It also applied the cap before dropping repeats (the
     ATM core and staged legs are often also on screen), wasting slots. It now
     takes the caller's list in priority order, drops repeats, then keeps the
     front; `SyncSubscriptions` lists staged legs, then the ATM+/-2 core, then
     the visible rows from the middle of the view outward.
  2. The sync ran only when the visible rows changed, so a leg staged off
     screen (Close / Roll of a far strike) waited for a scroll.
     `ResolveLegConIds` (every leg change) and Clear now re-run it.
  With Strikes ALL, scrolling now streams the rows in view. A view taller
  than ~31 strikes still loses its top and bottom rows to the cap.
  `[options][subs]`: the cap case rewritten for priority order, a repeats case
  added. Same version, user request: the order-ticket band is always shown
  under a loaded chain, empty until a leg is staged ("Order: click an ask to
  buy or a bid to sell, or use + Strategy"), so the table no longer fills the
  window with empty rows on a short ladder and staging the first leg doesn't
  move the layout. 577/577 pass, Linux build clean. Verified live (2026-11-27).

- [x] (unplanned, 2026-11-27) — **Futures: the right exchange, the slash
  kept, local symbols (1.7.0)**. Part F-1 (first half) of
  `.claude/plans/futures-options.md`. User report: `/SIL` charted a different
  price, and `SILH7` didn't load. The 1.6.44 log showed the chart had loaded
  **SIL the stock** (Global X Silver Miners ETF).
  - **Search kept no slash.** For a futures pattern the symbol search offered
    one result, the bare root, and Enter took it: `/SIL` became `SIL`, which
    isn't a known root, so it loaded as a stock. The result is now
    `FormatFuturesSymbol(root, month)` (`/SIL`, `/SIL 202703`) on the
    product's exchange.
  - **Every future was built on CME.** New `FuturesExchanges()` /
    `FuturesExchange(root)` (IBKRUtils.h): CME, CBOT (YM, treasuries,
    grains), COMEX (gold, silver, copper), NYMEX (crude, gas, RB / HO,
    platinum, palladium), CME for an unknown root. `MakeFuturesContract` uses
    it. Added roots: micros MES / MNQ / M2K / MYM / MGC / SIL / MCL, HG, ZQ.
  - **Local symbols.** `ParseFuturesLocalSymbol` reads `SILH7`, `ESZ6`,
    `6EZ26`, `/SIL H7` (month code + one- or two-digit year; a one-digit year
    already gone this decade means the next decade), and `ParseFuturesSymbol`
    uses it, so `SILH7` loads `/SIL 202703`.
  - **A bare root is a stock.** `IsFuturesSymbol` now needs the `/` or a
    month: SIL is an ETF and ES Eversource Energy's ticker. The search, quick
    buttons and saved symbols all use `/`; a Scanner futures row (which knows
    its contract) is sent as `/ROOT YYYYMM`.
  - `StripFuturesPrefix` (used only by the old search code) removed.
  The default month is still the quarterly rule (`FuturesFrontMonth`), and
  futures orders still go out as stock: next steps (1.7.1 months from IB by
  volume + month picker; F-2 tick rules; F-3 orders). `[futures]` cases (3,
  2 removed); 578/578 pass, Linux build clean. Not yet live-tested.

- [x] (unplanned, 2026-11-27) — **Micro silver loads; a refused chart shows
  IB's reason, not made-up bars (1.7.1)**. Live on 1.7.0: `/SIL` and `SILH7`
  both drew candles around 100 while tastytrade showed 43.985.
  1. **SIL is SI at IB.** IB lists micro silver under symbol SI on COMEX,
     trading class SIL (local symbols SILZ6, SILH7); every request for symbol
     SIL got error 200. New pure `FuturesIbNameFor(root)` (IBKRUtils.h) gives
     the IB symbol and trading class, and `MakeFuturesContract` uses it.
  2. **No simulated bars.** The candles around 100 were not IB's: a chart
     filled itself with generated bars (`GenerateSimulatedBars`) on the frame
     after each request, kept until real bars arrived - so a refused request
     left fake prices on screen. Removed with `RefreshData` /
     `m_needsRefresh`. A chart now shows "Loading" until bars arrive, and an
     IB error (< 2000) on its history request goes to
     `ChartWindow::SetDataError`, which shows "No data for /SIL: <IB's
     message>".
  Not changed: `/CL` still asks for 202612, already expired (the default
  month from IB's listed months is the next F-1 step). `[futures]` case;
  579/579 pass, Linux build clean. Verified live (2026-11-27).

- [x] (unplanned, 2026-11-27) — **Futures: IB's listed months, the default
  by volume, a month picker (1.7.2)**. Second half of F-1
  (`.claude/plans/futures-options.md`). A future with no month (`/CL`) used
  the quarterly equity-index rule, so `/CL` asked for 202612, already expired.
  - **Listed months.** `IBKRClient::ReqFuturesMonths(reqId, root)` asks for
    contract details of the FUT on its exchange with no month (reqIds
    24000-24099). `MsgContractConId` gains `contractMonth`, `localSymbol`,
    `exchange`, `minTick`, `marketRuleIds` (the last two for F-2), and
    `contractDetailsEnd` now sends `MsgContractDetailsEnd` ->
    `onContractDetailsEnd`. Pure `ListedFuturesMonths` (IBKRUtils.h) drops
    expired months and repeats and sorts them; when IB also returns another
    class (asking for SI returns SIL too), only the asked-for class is kept.
  - **Default by volume.** The first three months with at least 3 days to
    their last trade (`FuturesProbeMonths`) are quoted on 24100-24199; the one
    with the most volume today wins (`PickActiveMonth`; a tie goes to the
    earlier month; with no volume within 4 s, the first of them). The quotes are
    then cancelled. Log line: `[futures] /CL months: CLF7(...) CLG7(...) ->
    202701`.
  - **A bare root follows it.** The shared cache (`ui/FuturesMonths.h`,
    `FuturesMonthCache`) holds each root's months; `IBKRClient::futuresMonthFor`
    reads its default, so every request on `/CL` (history, quotes, depth, tape)
    gets that month. A chart (`ReqChartData`) or Order Book
    (`SubscribeTradingStreams`, split out of `ApplyTradingSymbol`) on a bare
    root waits for the lookup and is sent by `FinishFuturesMonths`. If IB lists
    no months, the quarterly rule is used (IB's error then shows on the chart)
    and the lookup is retried after a minute.
  - **Month picker** beside the symbol on Chart and Order Book, for a future
    whose months are in: "Active (CLF7)" keeps the bare root, each month by its
    local symbol with the volume probed. Picking one loads `/CL 202702`.
  Not changed: the /ES and /NQ quick buttons and the futures strip (140-143)
  still use the quarterly rule; the cache isn't refreshed during a session (a
  roll while the app runs for days isn't seen until a restart); `/SI` with a
  month can be ambiguous at IB (SI and SIL share symbol and month).
  `[futures]` cases (4) and a `[queue][futures]` dispatch case; 584/584 pass,
  Linux build clean. Verified live (2026-11-28).

- [x] (unplanned, 2026-11-28) — **Futures move in IB's own tick (1.7.3)**.
  Part F-2 of `.claude/plans/futures-options.md`. The Order Book ladder, its
  arrow steps, chart order lines and chart-click prices all moved a future in
  cents, and prices showed 2 decimals (SIL's 43.985 read 43.99).
  - **Market rules.** `IBKRClient::ReqMarketRule` + the `marketRule` EWrapper
    override -> `MsgMarketRule` -> `onMarketRule`. The listed-months lookup
    (1.7.2) now keeps each month's `minTick` and its rule id for the month's
    exchange (`PickMarketRuleId` over `marketRuleIds` / `validExchanges`;
    `MsgContractConId` gains `validExchanges`), and asks each rule once
    (`ui::MarketRuleCache`). Log line: `[futures] market rule 67: 0:0.25`.
  - **Pure `MarketRule.h`.** `TickForPrice` (the step at or below the price,
    sign ignored), `SnapToRule` (nearest / up / down; a snap into a coarser
    step is snapped again on it; 1/64 comes out exact), `TickDecimals`.
    `NumberFormat.h` gains `PriceDecimals(price, tick)`.
  - **Where it applies** (futures only; `ui::FuturesTickAt` /
    `SnapFuturesPrice` give 0 / the price unchanged for a stock, so stocks keep
    cents and $0.0001):
    - Order Book: `LadderStep`, Ctrl/Shift + arrow price steps, and
      `SubmitOrder` snaps limit / stop / trail stop / MIT-LIT trigger.
    - Chart: order lines, chart-click and armed-line prices (`SnapPrice`), and
      the bracket stop's after-hours limit (rounded away from the stop).
    - Price labels in both windows show the decimals the tick needs
      (`DisplayTick`): 3 for SIL, 6 for ZN's 1/64.
  Not changed: setup suggestions and the unguarded-stop hint still use stock
  dollar pads; futures orders still go out as stock until F-3.
  `[market-rule]` cases (4, new `tests/test_market_rule.cpp`) and a
  `[queue][market-rule]` dispatch case; 589/589 pass, Linux build clean. Not
  yet live-tested.

- [x] (unplanned, 2026-11-28) — **Windows build of 1.7.3 fixed (1.7.4)**.
  `tests-ibkr` failed on MSVC with C2589 in `MarketRule.h` (`std::max` after
  `Windows.h`'s `max` macro): the app target defines `NOMINMAX`, the test
  target didn't. `MarketRule.h` now writes `(std::max)(...)`, and `tests-ibkr`
  defines `NOMINMAX` on MSVC like the app. No behaviour change; 1.7.3's
  futures ticks ship in this build. 589/589 pass, Linux build clean. Verified
  live (2026-11-30).

- [x] (unplanned, 2026-11-30) — **A futures order went to IB as a stock and
  filled (1.7.5)**. Live (paper): a chart on `/ES` placed an order that
  filled as **ES the stock** (Eversource). Chart and Order Book orders carry
  no contract spec, and `IBKRClient::PlaceOrder` built every spec-less order
  with `MakeStockContract(o.symbol)` - STK on SMART with symbol "/ES ...",
  which IB matched to the ES stock. Part F-3's order half.
  - `PlaceOrder` now builds the contract on the caller's thread (it reads
    `futuresMonthFor`, UI state): a futures symbol is a FUT on its exchange
    and month (the symbol's month, else the 1.7.2 default by volume). With no
    month known the order is **not sent**: a `MsgError` code 201 ("Not sent:
    the contract month of /ES isn't known yet ...") goes through the normal
    reject path (Rejected row, toast). No quarterly guess for an order.
  - A FUT keeps its own exchange: the chart / Order Book stamp
    `exchange = "SMART"`, which is now applied to non-futures only.
  - The `[placeOrder]` log line shows the symbol and month.
  - The Orders price ladder quotes a futures order as the future (it built a
    STK spec from the symbol).
  Not done yet (rest of F-3): order impact, position strip, P/L previews and
  bracket P/L don't multiply by the contract size (/ES $50 a point); F-4
  Portfolio. The ES stock position from the test has to be closed by hand.
  **Same version, user report (screenshot):** staging legs in the Options
  Chain (e.g. SPY 727/729/733/735) and then loading another underlying left
  the legs in the cart, hidden while the new chain loaded, and the Analysis
  graph still showed them under the new symbol; adding a leg then showed the
  old strikes labelled with the new symbol (SPCX 727.00). `SetSymbol` reset
  the ticket flag but never cleared `m_legs`; it now clears the legs, a confirm
  popup left open and its staged TP / SL. A Roll / Close still stages its legs
  after the switch.
  `[queue][futures]` case; 590/590 pass, Linux build clean. Verified live
  (2026-11-30): an `/ES` order went to IB as the future (rejected only for
  the paper account's missing futures trading permission).

- [x] (unplanned, 2026-11-30) — **Futures dollar amounts use the contract
  size (1.7.6)**. Rest of F-3 (`.claude/plans/futures-options.md`). Every
  dollar figure on a futures order counted 1 dollar per point: a 4-point /ES
  stop showed -$4 instead of -$200.
  - The listed-months lookup keeps each month's `multiplier` (contract
    details; /ES 50, /SIL 1000). `ui::ContractMultiplier(symbol)` gives it, 1
    for a stock or before IB's details arrive; `ui::QtyUnit` gives "ct" / "sh".
  - Pure `ComputeOrderImpact` gains a `multiplier` (default 1): the closing
    leg's P&L is points x quantity x multiplier, the per-contract commission
    is not multiplied, and the average cost stays in points.
  - Chart: the order-impact strip, the confirm popup (contracts, multiplier,
    notional, est. value, est. P&L %), the bracket STP / TP leg P&L on the
    cursor, a working order line's P&L, the armed line's "~ $" notional, and
    the position strip's computed unrealized P&L. Order Book: the impact strip,
    est. value in the form and the confirm popup, and the ladder's P&L column.
    A future's "cost" reads "notional", and sizes read "ct".
  Not changed: a futures position doesn't reach the chart / Order Book yet -
  IB reports it as "ES" with the average cost per contract, not "/ES 202612"
  in points (F-4); Replay and the setup suggestions are stock-only.
  `[order-impact][futures]` case; 591/591 pass, Linux build clean. Verified
  live (2026-11-30).

- [x] (unplanned, 2026-11-30) — **Futures positions and orders under the
  app's name; Portfolio values with the contract size (1.7.7)**. Part F-4 of
  `.claude/plans/futures-options.md`. IB names a future by its root ("ES",
  which is also a stock ticker; micro silver is "SI") and reports its average
  cost per contract. So a futures position showed as "ES" with a per-contract
  cost, a click on it sent the ES stock to the group, and it never matched a
  chart or Order Book on `/ES`.
  - **Pure `FuturesContractSymbol`** (IBKRUtils.h): "/ES 202612" from IB's
    local symbol (`ESZ6`; `SILH7` -> `/SIL 202703`), else the trading class
    (a known root) or IB's symbol with the month from the last trade date.
  - **IBKRClient**: positions (`position` / `updatePortfolio`) of FUT and FOP
    keep expiry, multiplier, local symbol and the new `Position::tradingClass`;
    an open order and a fill of a FUT are named "/ES 202612", and the order
    keeps its conId, exchange and trading class, so a modify rebuilds that
    exact contract.
  - **Portfolio**: a FUT row is labelled "/ES 202612" and a click sends that
    to the group; `PositionMultiplier` covers FUT / FOP, so value and
    unrealized P&L are points x size; `AvgCostPerUnit` shows the cost in points
    (no default size: unknown stays as IB sent it); the once-a-second price
    from `pnlSingle` now covers futures too.
  - **Chart / Order Book**: `SymbolLevelPosition` (main.cpp) keeps a future in
    `g_positions` as "/ES 202612" with its cost in points. `ui::FuturesKey`
    turns a window's "/ES" into its active month, so the position strip, the
    Order Book position, working-order lines on the chart, the Order Book's
    open orders (which now accept FUT orders), the unguarded-stop warning and
    commissions all match. The suggested stop is snapped to the future's tick,
    away from the position.
  Not changed: futures options (Part FO). The Portfolio's gross position value
  counts a future's notional.
  `[futures]` cases (2); 593/593 pass, Linux build clean. Not yet
  live-tested (needs an account with a futures position).

- [x] (unplanned, 2026-12-12) — **US stocks 23x5: no OVERNIGHT TIF or venue,
  new session hours on the chart (1.7.8)**. Plan at
  `.claude/plans/us-23x5-hours.md`. IB moved US stocks to 23x5 on 6 December
  2026: the OVERNIGHT time-in-force and the OVERNIGHT venue are gone, DAY +
  Outside RTH covers 21:00 to 20:00 ET, a short EARLY window runs 20:00-21:00
  ET, and the trade date turns at 20:00 ET.
  1. **TIF lists.** OVERNIGHT is no longer offered in the Order Book entry
     form, its blotter edit or the Orders inline edit (`core::kSelectableTIFs`
     / `SelectableTIFIndex`, OrderData.h). An order read back with it still
     shows OVERNIGHT, and `PlaceOrder` sends it as DAY + Outside RTH; an Order
     Book default saved as OVERNIGHT loads as DAY + Outside RTH. The chart's
     list is DAY / GTC / OPG: GTD went too (it was sent as GTC with no date).
     Also fixed: the Order Book confirm popup read its TIF from a 4-item list,
     out of bounds for OPG.
  2. **OVERNIGHT venue** dropped from the routing lists built from IB's smart
     components (`RoutableExchange`, main.cpp).
  3. **Chart sessions.** Live check: a stock chart with Ext.Hrs on has bars all
     through 20:00-04:00 ET, shaded and hidden as "Overnight". New pure
     `core::StockBarSession` (MarketData.h): `BarSession` before 6 Dec 2026
     18:00 ET; after it 20:00-21:00 ET (Sundays from 18:00) is EARLY
     (`Session::Overnight`) and 21:00 to the open is PreMarket. On a stock the
     Overnight checkbox and legend read **Early** and hide only that hour; a
     future keeps `BarSession` and Overnight (`ChartWindow::SessionOf`).
  4. **Trade date.** VWAP / CVD restarted at the UTC date change (19:00 ET in
     winter, inside after-hours) and the daily pivots split days at the user's
     local midnight. Both now use `core::TradeDayNumber` (`TradeDayOf`): 20:00
     ET for stocks, 18:00 ET for futures (CME).
  Not changed: Replay (`BarSession`; its day model is a calendar day), the
  "regular hours now" guards (RTH is unchanged), no EARLY TIF (API string
  unconfirmed, needs API 10.53).
  5. **IB notice 2157** ("Sec-def data farm connection is broken") was shown
     as an error toast; it is now dropped like its partner 2158 (connection
     OK), since the Gateway reconnects on its own.
  `[session][23x5]` (4) and a selectable-TIF case; 598/598 pass, Linux build
  clean. Verified live (2026-12-12): Early on a stock chart, Overnight on
  /ES, and the Order Book TIF list without OVERNIGHT.

- [x] (unplanned, 2026-12-12) — **TWS API 10.53.01; Include Early for US
  stocks (1.7.9)**. IB's 23x5 EARLY session (20:00-21:00 ET) needs API
  10.53.01. IB ships the API only as an install4j installer now, so it was run
  unattended into a scratch folder (HOME redirected); `vendor/TWSAPI_VERSION`
  has the new steps.
  1. **Vendor upgrade 10.49.01 -> 10.53.01.** C++ client, protos, NOTICE and
     third-party license texts replaced; the OrderId/TickerId shim re-applied.
     The client file list and every EWrapper signature are unchanged; new:
     `Order::includeEarly` / `conditionsIncludeEarly`, `OrderState` extra
     fields, combo implied bid / ask tick types (112 / 113), error 594, and
     `MAX_CLIENT_VER` 228. The app built as is.
  2. **EARLY is a flag, not a TIF.** `core::Order::includeEarly`;
     `PlaceOrder` sets `::Order::includeEarly` only for a STK contract and
     only when the Gateway's server version is 228+
     (`IBKRClient::SupportsIncludeEarly`; the API refuses the order
     otherwise), else logs that it dropped it. `openOrder` reads it back, so
     a modify keeps it. The server version is logged at connect.
  3. **Include Early checkbox** (`ui/EarlySession.h`) beside Outside RTH in
     the Order Book (saved as `DEFAULT_INCLUDE_EARLY`; DOM clicks use it too)
     and the chart trade panel; not shown for a future or index, greyed with a
     tooltip when the Gateway is too old or for an on-close order. Both
     confirm popups say "Include Early: YES"; the Orders Ext RTH column shows
     `E` / `Y+E`, and `EARLY` is saved in the order history.
  Order `includeEarly` default added to `test_models`; 598/598 pass, Linux
  build clean. Not yet live-tested: needs the server version line from your
  Gateway 10.50.1k, and an order between 8 and 9 pm ET.

- [x] (unplanned, 2026-12-15) — **Chart position strip's unrealized P&L
  updates every second (1.7.10)**. Live (paper, a /NES 202703 position): the
  chart strip's Unreal P&L didn't match the Portfolio's. The strip read price
  and unrealized P&L from `g_positions`, which only `updatePortfolio` refreshes
  (every few minutes); since 1.5.69 the Portfolio derives them from the
  per-position `pnlSingle` value about once a second, and that feed only set
  the strip's Day P&L. `onPnLSingle` now also sets the `g_positions` entry's
  market price (value / (qty x size)) and unrealized P&L (value - qty x avg
  cost x size; a future's cost is in points, size from its multiplier), for
  stocks and futures. Also seen: NES (CME E-Nano S&P 500) isn't in the root
  table but went to CME, the default. Wiring only; 598/598 pass, Linux build
  clean. Verified live (2026-12-15).

- [x] (unplanned, 2026-12-15) — **Options Chain: an expiry's strikes appear
  only once they have all arrived (1.7.11)**. Live: SPX 0DTE sometimes showed
  a chain with most strikes missing. An expiry's strike list comes from a
  wildcard `reqContractDetails` (reqId 21003), one contract per callback -
  hundreds for SPX + SPXW - and `OnStrikeEnum` switched the table to the list
  at the first one. A request cut short (an IB error, or a reload of the chain
  while it ran, whose late replies landed in the new chain) left that partial
  list cached for the session, and a second expiry's request could overlap
  the first on the same reqId. Now strikes gather in `m_enumPending` and
  replace the table's list in `OnStrikeEnumEnd` (contractDetailsEnd on 21003);
  an IB error on 21003 drops them and keeps the full list. One request runs at
  a time (its end asks for the expiry shown now), replies to a request from
  before a reload are dropped (`m_enumStale`), and a reconnect forgets the
  request in flight. UI / wiring only; 598/598 pass, Linux build clean.
  Verified live (2026-12-15).

- [x] (unplanned, 2026-12-16) — **A GTC take-profit / stop on an Include Early
  order was rejected (1.7.12)**. Live: Attach TP / SL on a working IBM buy
  with Include Early on was rejected with `[10052] Invalid time in force:GTC`
  for the TP (SELL LMT 313, GTC). `BuildBracketChildren` copies the entry, so
  the children kept its `includeEarly`, and IB refuses GTC with Include Early.
  A child now keeps Include Early only when its TIF is Day; a GTC child is sent
  without it, so it can't fill in the 20:00-21:00 ET EARLY window. Covers
  Attach, Protect and the Options Chain's entry-time TP / SL (only a stock
  order carries the flag). The chart trade panel and the Order Book let you
  pick GTC / OPG with Include Early ticked, which IB would refuse the same
  way: `DrawIncludeEarlyCheckbox` gains `notDay` and greys the checkbox (with
  a tooltip) for any TIF but DAY, and `PlaceOrder` drops the flag (logged
  "TIF not DAY") on a non-DAY order from any path, e.g. a blotter TIF change.
  The chart's bracket exits are built without the flag and were not affected.
  598/598 pass, Linux build clean. Not yet live-tested.

- [x] (unplanned, 2026-12-18) — **Weekend stock bars on the chart; weekend
  trades count toward Monday (1.7.13)**. IB notice: US stocks now trade on
  weekends (24/7 session, Friday 20:00 ET to Monday, via SMART to Bruce
  Markets ATS), and weekend trades count toward Monday's trade date. The app
  would have shaded and filtered weekend bars as EARLY / pre-market, and its
  trade date (VWAP / CVD resets, daily pivots) would have made them a
  separate Saturday / Sunday day.
  - New `core::Session::Weekend`. `StockBarSession` gives it from Friday
    20:00 ET to Sunday 21:00 ET, when the 23x5 extended session opens; the
    weeknight 20:00-21:00 ET window stays EARLY. Sunday's "EARLY from 18:00"
    is gone (that time is now weekend).
  - `TradeDayNumber` moves a Saturday or Sunday date to Monday. Futures never
    land there (CME's Sunday 18:00 open is already Monday).
  - Chart: a **Weekend** checkbox beside Early on a stock with Ext.Hrs on
    (`m_showWeekend`, off by default, saved as `SHOW_WEEKEND`), purple
    shading and a legend entry; futures don't show it.
  Not done (waits for IB's API notes or a live test): a Trading Session list
  on the order tickets, whether 24/7 allows GTC (1.7.12 blocks GTC + Include
  Early), and ETH / 24/7 in the Orders Ext RTH column. Whether IB sends
  weekend bars for `useRTH = 0` history is not yet seen. `[session][23x5]`
  cases (1 new, 1 rewritten); 599/599 pass, Linux build clean. Not yet
  live-tested.

- [x] (unplanned, 2026-12-18) — **Worthless options show their unrealized
  P&L (1.7.14)**. User report with a screenshot: the short GME Dec18'26 27 Call,
  IBIT Dec18'26 49 Call and QBTS Dec18'26 6 Put (expiring that day, price 0.00)
  showed Mkt Value 0 and Unreal P&L +0.00 instead of the premium received.
  `OnPositionUpdate` took a row with `marketPrice < 1e-9` for a `reqPositions`
  snapshot (qty + avg cost only) and dropped IB's value and P&L, and
  `RecalcAccountTotals` didn't count a price of 0. New `Position::priced`
  (set by `updatePortfolio` and by a `pnlSingle` price): a priced row at 0 is
  an option worth nothing, and its unrealized P&L is value - cost basis (the
  whole premium for a short). `Position::priced` default added to
  `test_models`; 599/599 pass, Linux build clean. Not yet live-tested.

Derived-metric corrections (each verified against the real definition after an
initial wrong implementation): **expected move** → tastytrade straddle
weighting, not annualised IV; **IVx** → Cboe VIX-style variance-swap integral,
not ATM IV; **strategy metrics** verified against a real SPX ticket. BP Effect /
POP / P50 deliberately out of scope (plan §10b).

Live-testing fixes (found only by running against a paper Gateway — none caught
by the test suite, since the failures were all in UI↔callback wiring):
- **1.3.0** — CI never built this branch (push/PR triggers omitted
  `feature/**` and `fix/stability-review`), so every downloaded build was
  stale; fixed the triggers. Version bump made the running build identifiable.
- **1.3.1** — closing a Watchlist left an undeletable ghost menu entry (my
  earlier OPEN:0 persistence resurrected it every restart); closing now
  destroys the instance (null the slot, not erase — index-capturing lambdas).
- **1.3.2** — chain never loaded: the Load Chain button was dropped in the
  sketch rewrite, and OnRequestUnderlying/OnUnderlyingPrice were never wired.
- **1.3.3** — quotes rejected (IB error 200): tradingClass omitted from the
  streaming subscription (union-flatten mismatch); rejected contracts
  blacklisted; errors surfaced on the status line. Duplicate table header IDs
  fixed.

