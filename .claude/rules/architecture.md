# Architecture Rules

## Directory Structure

```
├── src/
│   ├── core/
│   │   ├── services/         # IBKRClient.{h,cpp} (IB bridge), NotificationService.{h,cpp}, and
│   │   │                     #   header-only pure logic: IBKRUtils, ChartAnalysis, TradingStyle,
│   │   │                     #   ReplayEngine, OptionChain, OptionPricing, OptionStrategy, OrderEdit,
│   │   │                     #   PriceAlerts, RecentSymbols, TradingShortcuts, WindowPresets,
│   │   │                     #   MessageLinks, NumberFormat, state-io
│   │   └── models/           # POD data: MarketData, NewsData, ScannerData, PortfolioData, OrderData,
│   │                         #   ContractSpec, OptionData, ReplayData, SmartRouting, WatchlistData,
│   │                         #   WindowGroup
│   ├── ui/
│   │   ├── UiScale.h         # em() font-scale helper + FlexRow CSS-flex-wrap struct
│   │   ├── *.h               # shared widgets: SymbolSearch, RecentSymbols, DatePicker, ChartRender,
│   │   │                     #   BracketChildForm, MessagePopup, TradingShortcuts, AppIcon, WshData
│   │   ├── NotificationOverlay.{h,cpp}   # toasts
│   │   └── windows/          # One .h/.cpp pair per window
│   ├── platform/             # MacAppIcon.mm (macOS Dock icon)
│   ├── bid_stubs/            # bid_stubs.c — Intel BID64 double bit-cast
│   └── main.cpp              # Vulkan/GLFW init, login state machine, IB callback wiring, UI dispatch
├── tests/                    # Catch2 test suite, 15 test files (see testing.md)
├── tools/                    # gen_tones.cpp, gen_voice.sh, gen_icon.py (asset generators)
├── assets/sounds/            # tone and voice WAVs
├── resources/windows/        # app.rc, app.ico
├── third_party/miniaudio/    # audio backend (single header)
├── vendor/twsapi/            # IB TWS API sources (in-tree; see vendor/TWSAPI_VERSION)
├── .github/workflows/        # CI
├── CMakeLists.txt
└── build/                    # Generated, not committed
```

## Design Principles

1. **Service Layer**: IB Gateway communication lives in `core/services/`. UI never calls IB API directly.
2. **Event-Driven**: `IBKRClient` bridges EWrapper callbacks → UI thread via `std::variant` message queue.
3. **Dependency Injection**: Services injected into window constructors for testability.
4. **One window = one file**: Each UI window gets its own `.h`/`.cpp` in `src/ui/windows/`.
5. **Models are POD-first**: Data models in `core/models/` are plain structs — no business logic.
6. **Utility extraction**: Pure logic extracted from class privates into standalone headers (`IBKRUtils.h`) so it can be unit-tested without IB API linkage.

## Main Entry Point Pattern

`main.cpp` uses the `ImGui_ImplVulkanH_Window` helper pattern:
- `SetupVulkan()` — instance, physical device, logical device, descriptor pool
- `SetupVulkanWindow()` — swapchain, render pass, framebuffers (via ImGui helper)
- `FrameRender()` / `FramePresent()` — render loop
- `RenderMainUI()` — dockspace + all windows dispatched from here

**Main loop**: `RunBackgroundTasks()` runs once per iteration before the minimised check: `NotificationService::Tick`, the style-switch queue, the once-a-second config savers, the equity-curve save, the company-name queue, `CheckUnacknowledgedOrders` and `RefreshOpenOrdersIfDue`. None of it may call `ImGui::` - there is no frame open, and while minimised nothing is drawn at all. After it, `ShouldDrawFrame()` caps drawing at `kIdleFps` (15) once there has been no input for `kIdleAfterSec` (1 s): any event in ImGui's input queue, a held mouse button, an active item or a playing Replay keeps the display rate. A skipped pass sleeps 5 ms and loops, so `ProcessMessages` and the background work keep running between drawn frames. Detached windows (other viewports) are minimised and restored with the main window (`SyncDetachedWindowsMinimised`).

## Multi-Instance Windows

Chart, Order Book (Trading), Scanner, News, Watchlist and Replay support up to **10 simultaneous instances** each.
Singleton windows: Portfolio, Orders, Options Chain, Strategy Analysis, WSH Calendar, Notifications, Price Alerts.

`kMaxMultiWin = 10` in `main.cpp`.

Entry structs in `main.cpp` hold per-instance state:
```cpp
struct ChartEntry   { ui::ChartWindow* win; int histId, extId, mktId; core::BarSeries pendingBars, pendingExtBars; };
struct TradingEntry { ui::TradingWindow* win; int depthId, mktId; double nbboBid, nbboAsk, ...; };
struct ScannerEntry { ui::ScannerWindow* win; int scanBase, activeScanId, mktBase; ... };
struct NewsEntry    { ui::NewsWindow* win; int nextArtReqId, artEnd;
                      std::unordered_map<int,int> artReqToItemId;
                      std::unordered_map<int,bool> newsConIdFired; };
```

**Streams follow `open()`**: a Chart, Order Book or Scanner closed with **x** holds no IB streams. `SyncWindowStreams()` (once per frame, after the windows render) compares `open()` with the entry's `wasOpen` and cancels on close / requests again on reopen for the window's current symbol; `ReqChartData` and `ApplyTradingSymbol` do nothing on the IB side while the window is closed (the symbol is still set on it), and the reconnect loops skip closed windows. A window docked behind another tab is open. The News real-time line and provider feeds run while any News window is open, the /ES and /NQ feeds (140-143, `g_futuresActive`) while any chart is open, and the Options Chain's underlying quote (21002) while the chain is open. Rotating reqId pools use `core::services::NextRotatingId`, which skips an id a live stream still holds.

Vectors: `g_chartEntries`, `g_tradingEntries`, `g_scannerEntries`, `g_newsEntries` (max 10 each).

Spawn helpers: `SpawnChartWindow(idx)`, `SpawnTradingWindow(idx)`, `SpawnScannerWindow(idx)`, `SpawnNewsWindow(idx)` — create the window, wire all callbacks with `idx` capture, push to the vector. Windows → **+ New Order Book** goes through `OpenNewOrderBook`, which also loads the group's symbol (`GroupActiveSymbol`: the group's last broadcast, else the first open chart or Order Book in it, else the window's default) with live data.

**ReqId layout (no overlaps, 10 instances each):**
- Chart hist: 1,3,5,7,9,11,13,15,17,19 (initial slot; rotates through 12000-12999 on every cancel→reissue cycle) · ext: 2,4,6,8,10,12,14,16,18,20 (initial slot; rotates through 13000-13999) · mkt: 100-109 (initial slot; rotates through 10000-10999 on each symbol change — `AllocChartMktId` / `AllocChartHistId` / `AllocChartExtId` in main.cpp)
- Trading mkt: 110-119 (initial slot; rotates through 14000-14999) · depth: 120-129 (initial slot; rotates through 15000-15999) · tick-by-tick: 130-139 (initial slot; rotates through 16000-16999). Every `ApplyTradingSymbol`, `OnDepthModeChanged` (L1↔L2), and `OnDepthRowsChanged` cycle rotates the relevant id so stale ticks from the just-cancelled subscription (IB streams for a few ms after cancel) land on ids no entry owns and are silently dropped at the dispatcher — prevents crossed/intercalated L2 books on symbol switch.
- Futures /ES,/NQ (front-month): 140-141 · /ES,/NQ (next quarterly contract after the front, `FuturesFrontMonth(1)`): 142-143 (market health)
- Scanner scan: 1000,1100,...,1900 (+99 each) · mkt: 17000 + idx×25 (25 slots) · history: 18000 + idx×25 · fundamentals: 19000 + idx×25
- News real-time tick (AAPL): 201 · provider-wide topic feeds: 210-249 (`kNewsTopicReqBase`, one per enabled provider)
- News stock conId: 2000-2009 · port conId: 2010-2199 · hist stock: 2210-2219 · hist port: 2220-2399
- News articles: 2500-3499 (100 per instance) · hist market: 3500-3599 · market conId: 3600-3699
- Account: 900
- Watchlist contract details: 6900–6909 · market data: 7000–7999 (watchlistIdx×100 + symbolSlot)
- Symbol search: rotating 8200–8299 · Execution filter: 8001 · Orders price-ladder quote: 8002, combo legs 8003–8008
- Replay bars: 11000–11999 (per instance base 11000 + idx×100)
- WSH meta: 8010 · WSH events per chart instance: 8020–8029
- Smart components per TradingWindow: 8050–8059
- Display group query: 8060 · group subscriptions G1–G4: 8061–8064
- WSH Calendar window (aggregate, per-position conId): 8070–8199
- P&L account-wide: 9000 · P&L single per-position: 9001–9999
- Company-name enrichment (Portfolio / Scanner): 20000–20999
- Options Chain (singleton): secDefOptParams 21000 · underlying reqContractDetails 21001 · underlying market data 21002 · per-expiry strike enumeration 21003 · IV history for IV Rank 21004–21009 (`kIvHistReqBase`, rotating per request) · combo-leg conId resolution 21010–21015 (`kLegConIdBase` + legIdx, up to `kMaxLegs`=6) · Orders-blotter combo-leg lookup 21100–21199 (`AllocComboLegLookupId`, rotating; one reqContractDetails per unknown BAG leg conId → `OrdersWindow::SetComboLegInfo`) · Strategy Analysis pinned-position underlying 21200 (`kAnalysisUnderlyingReqId`) · option market-data rotating pool 22000–22999 (`AllocOptionMktId`, wraps)
- Price-alert feeds: 23000–23999 (`AllocAlertFeedId`, rotating; one per symbol with an alert)
- Futures month lookup (contract details for a root): 24000–24099 · volume probes of its first months: 24100–24199 (both rotating)

## UiScale — Responsive Toolbar Helpers

`src/ui/UiScale.h` provides two tools for font-scale-aware responsive layout:

```cpp
// Convert design-time px (authored at 13 px base font) to scaled value
inline float em(float px) { return px * ImGui::GetFontSize() / 13.0f; }
```

Use `em()` everywhere a pixel width or height is hardcoded for a widget:
```cpp
ImGui::SetNextItemWidth(em(80));   // scales with font size
ImGui::Button("OK", ImVec2(em(62), em(22)));
```

```cpp
struct FlexRow { ... };
```

`FlexRow` is a CSS `flex-wrap: wrap` equivalent for ImGui toolbars. Call `row.item(width)` **before** each widget — it calls `SameLine()` only if the item fits on the current line, otherwise wraps to the next line. Static helpers `buttonW`, `checkboxW`, `textW` estimate item widths from `CalcTextSize`.

All window toolbars use `FlexRow` so items wrap rather than overflow when the window is narrow.

## Settings

`main.cpp` globals for the text size:
```cpp
static constexpr int kFontPxBase = 14;            // the font is loaded at this size
static constexpr int kFontPxMin = 10, kFontPxMax = 24;
static constexpr int kFontPxPresets[] = { 12, 14, 21 };   // Small / Medium / Large
static int        g_fontPx = kFontPxBase;
static ImGuiStyle g_baseStyle;   // saved once after style setup
```

`RenderSettingsWindow()` shows a 10-24 px slider (applied on release, `IsItemDeactivatedAfterEdit`) and the three preset buttons; `HandleFontShortcuts()` (right after `NewFrame`) maps Ctrl + = / Ctrl + Shift + = / Ctrl + keypad + to +1 px, Ctrl + - / keypad - to -1 px and Ctrl + 0 / keypad 0 to 14 px. All of them go through `SetFontPx`, which clamps, calls `ApplyAppPrefsToStyle()` and saves `FONT_PX` to `app-prefs.cfg`. `ApplyAppPrefsToStyle()` sets `io.FontGlobalScale = px / 14`, restores `g_baseStyle`, then calls `ScaleAllSizes(scale)`; ImGui 1.92 renders glyphs at the scaled size, so in-between sizes stay sharp. `g_baseStyle` must be saved *before* any `ScaleAllSizes` call to prevent compounding. A file without `FONT_PX` (before 1.5.85) is read from `FONT_SIZE` 0 / 1 / 2 as 12 / 14 / 21 px.

## Windows Menu

`Windows → <instance list>` — the window list sits directly under the `Windows` menu (the old `Windows → IBKR → …` intermediate submenu was removed).
`ImGuiItemFlags_AutoClosePopups = false` is pushed for the whole `Windows` menu body so clicking window toggles or "+ New" buttons does not close the menu.
`ImGuiWindowFlags_NoFocusOnAppearing` on all windows prevents newly shown windows from stealing focus and collapsing the menu.

**Trading shortcuts**: `core::services::TradingShortcuts.h` (pure: `ShortcutAction`, `ShortcutChord`, `FormatChord` / `ParseChord`, `IsReservedShortcut`, `FindShortcutConflict`) and `ui/TradingShortcuts.h` (the map in use, `ShortcutPressed`, `CaptureShortcutChord`). A key is kept by its ImGui name and saved as text (`SHORTCUT_ARM_BUY` / `SHORTCUT_ARM_SELL` in `app-prefs.cfg`, `none` = cleared). `ChartWindow::DrawTradePanel` checks them only when its window is focused (`RootAndChildWindows | NoPopupHierarchy`, so not with a popup open) and `!io.WantTextInput`, then calls the same `fireOrder` as the BUY / SELL buttons; an order type with no price to click always goes to `DrawConfirmPopup`, never straight to IB. `m_transmitInstantly` on the chart defaults to false and isn't saved, so it is off at every start. `SendOptionOrder` (default C, `SHORTCUT_SEND_OPTION_ORDER`) presses the Options Chain ticket's Review & Send / Send, only while the order is sendable, and `UpdateOrder` (default U, `SHORTCUT_UPDATE_ORDER`) commits an inline order edit in the Orders and Order Book blotters once `OrderEditReady` says no field is blank. `ui::ShortcutAllowed(action, numberFieldActive)` gates all of them: with the cursor in a text field, only if the caller says it is one of its number fields (chart Qty; ticket Qty / price; the row being edited) and `ShortcutWorksInNumberField` says the chord can't be typed there (letters but E, function keys, a modified Enter), so a symbol box or filter keeps its keys. Those fields use `AutoSelectAll`, so typing replaces the value, and `ParseEmptyRefVal` on the chart and ticket, so blank reads as 0 and is refused instead of sending the old value unseen. ImGui turns a typed `,` into `.` in these fields. Clicking a blotter cell also moves the cursor into it (`m_editFocusField`), once the mouse is released: a click on plain text starts ImGui's window move, and its release clears whatever is active. Ctrl / Shift + arrows (`ui::StepKeysActive`, `ui::ArrowStep`, not rebindable, reserved in `IsReservedShortcut`) step the size and price while nothing is being typed: chart Qty only (its price comes from the click), the ticket (Qty 1 / 5, price 1 / 5 ticks), Order Book entry (Qty 1 / 10; the limit for LMT / LOC / STP LMT / LIT, the stop or trigger for STP / MIT; 1 / 5 cents, 1/100 cent under $1). A step cancels the keyboard navigation's move of the same arrow (`NavMoveRequestCancel`). Rebinding is in `RenderSettingsWindow`.

**Presets menu**: the built-in `kBuiltinPresets` (visibility + group of the first instance of each kind, `ApplyPreset`), then the user's saved layouts. **Save current layout...** (`CaptureCustomPreset`) stores `ImGui::SaveIniSettingsToMemory()` (positions, sizes, docking, table columns) plus every window instance's open state and group (`PresetWindow{kind, index, open, group}`; kinds `chart` / `dom` / `scanner` / `news` / `watchlist` / `replay` / `portfolio` / `optionschain` / `orders` / `analysis` / `wsh` / `notifications`) in `window-presets.cfg` — one `WINDOW:<name>` block per preset via the pure `core::services::FormatCustomPresets` / `ParseCustomPresets` (`WindowPresets.h`; `LAYOUT` is the ini text on one escaped line, `W_<kind>_<idx>` is `open,group`). A built-in name can't be reused; an existing custom name is replaced. `ApplyCustomPreset` sets the windows at once — creating missing multi-instance windows the preset shows open (connected only), closing those it doesn't list, but never closing a Watchlist (that deletes it) — and `ApplyPendingLayout` loads the layout text right before the next `NewFrame`, since ImGui can't reload settings mid-frame; it then writes `imgui.ini`. **Delete preset** asks to confirm. The main OS window's own position / size isn't part of a preset. Built-in and custom names share `LAST_PRESET` (a checkmark only).

Window title format: `"<Type> <Symbol> <Group>###<type><id>"` (e.g. `"Chart AAPL G1###chart0"`).
The `###` triple-hash gives ImGui a stable identity while the display label changes every frame.

## State Persistence (state-io.h)

`src/core/services/state-io.h` — header-only inline helpers shared by every per-feature `.cfg` file under `~/.config/ibkr-trading-app/`. No IB API / ImGui dependency so tests-core links it cleanly. Used by `watchlists.cfg`, `chart-modes.cfg`, `replay-windows.cfg`, plus the new chart/trading/scanner/news/singleton/app-prefs files added in `state-persistence.md`.

Public API:
- `EnsureConfigDir()` — returns `~/.config/ibkr-trading-app` creating it on demand; empty string on failure (no HOME, mkdir failed). Cross-platform (`USERPROFILE` fallback on Windows).
- `ConfigFilePath(filename)` — convenience: returns `<config-dir>/<filename>`.
- `LegacyConfigFilePath(filename)` — `/tmp/.config/ibkr-trading-app/<filename>` when `HOME` is unset (where builds before 1.5.62 wrote some files on Windows), else empty. Loaders fall back to it read-only. Never build a config path from `HOME` directly — Windows has no `HOME`; use `ConfigFilePath`.
- `AtomicWriteText(path, contents)` — writes to `<path>.tmp` then renames over `<path>`. Returns false on failure, leaves the original untouched. Falls back to copy+remove on cross-device rename failure.
- `ReadTextFile(path, &exists)` — reads whole file; `*exists=false` for missing files (not an error — first launch).
- `ParseStateBlocks(contents) → vector<StateBlock>` — line-based parser. Each block is `INSTANCE:<idx>` followed by `KEY:value` lines. Comments (`#…`) and blank lines skipped; malformed lines (no colon) skipped; bad `INSTANCE:` values default the instance to -1. Values containing colons are preserved (split on first colon only — URL-style values round-trip).
- `FormatStateBlocks(blocks) → string` — reverse builder, keys sorted alphabetically per block for deterministic diffs.
- `GetBool/GetInt/GetDouble/GetString(block, key, dflt, [lo, hi])` — typed accessors with range clamping; missing keys / parse failures / NaN/Inf return the default.
- `SetBool/SetInt/SetDouble/SetString(block, key, value)` — insertion-side helpers used by `Serialize*` methods on window classes.

`StateBlock` POD: `{ int instance; unordered_map<string, string> fields; }`.

**ImGui layout persistence**: `main.cpp` sets `io.IniFilename = ConfigFilePath("imgui.ini").c_str()` immediately after `ImGui::CreateContext()`. Pointer must outlive ImGui — backed by a `static const std::string`. Restores window positions, sizes, dock arrangement, splitter regions ImGui owns, and table column widths across launches regardless of CWD.

**Per-chart UI settings** (`chart-settings.cfg`): one `INSTANCE:N` block per `ChartWindow` covering every user-tunable preference: `IndicatorSettings` (10 toggles + 7 numeric params), `AutoAnalysisSettings` (9 toggles + 7 params), `SetupSettings` (1 master + 6 numeric + 7 confluence + 2 advanced), and the splitter-level `USE_RTH` / `SHOW_OVERNIGHT` / `SHOW_LEGEND` / `VOL_RATIO` / `RSI_RATIO` fields. `ChartWindow::SerializeSettings(StateBlock&) const` and `ChartWindow::ApplySettings(const StateBlock&)` are the public hooks — pure methods (no IB calls, no rendering side effects). All numeric fields are clamped on apply via `GetInt`/`GetDouble` so a corrupted file with `SMA1_PERIOD:9999999` rounds to a sane bound. main.cpp's `SaveChartSettingsFile()` builds a `vector<StateBlock>` by calling `SerializeSettings` per chart, formats via `FormatStateBlocks` (sorted keys → deterministic diffs), hashes the output, and only writes when the hash differs from `g_lastChartSettingsHash` — so the per-second flush in `RenderTradingUI` is a no-op when nothing changed, no dirty-flag plumbing required across the 40+ toolbar/popup mutation sites in `ChartWindow.cpp`. `LoadChartSettingsFromFile()` runs in `FinishConnect(false)` immediately after the existing `chart-modes.cfg` restore block — chart-modes restores style+symbol (which stamps preset defaults onto `m_ind`/`m_auto`/`m_setupSettings` via `setTradingStyle`), then chart-settings layers the user's customisations on top. `m_useRTH` is loaded AFTER the chart-modes `ReqChartData` was already issued with `!isIntraday` — the (rare) mismatch just means a few extra bars get filtered at render time, not a correctness bug. Sync flush from `DestroyTradingWindows` covers disconnect / app-exit.

**Per-trading-window UI settings** (`trading-settings.cfg`): one `INSTANCE:N` block per `TradingWindow` covering `USE_L2`, `EXCH_FILTER` (saved by **name**, not index — survives the dynamic per-symbol smart-component list refresh), `NUM_DEPTH_ROWS`, `LADDER_ROWS_IDX`, `TOP_HEIGHT_RATIO`, `BOOK_WIDTH_RATIO`, `CLICK_TO_TRADE`, `EXPAND_SPREAD`, `AUTO_FOLLOW`, `TW_GROUP`, `TW_SYMBOL` (the last symbol; `LoadTradingSettingsFromFile` loads it with `ApplyTradingSymbol` and returns the instances it restored, so the AAPL default skips them), and order-entry defaults `DEFAULT_QTY` (string buffer), `DEFAULT_SIDE`, `DEFAULT_TYPE` (clamped to the 13 OrderType variants), `DEFAULT_TIF`, `DEFAULT_OUTSIDE_RTH`. `TradingWindow::SerializeSettings(StateBlock&) const` / `ApplySettings(const StateBlock&)` are pure — `ApplySettings` sets fields directly (no setter calls) so loading before any depth subscription exists doesn't fire `OnDepthRowsChanged` / `OnDepthModeChanged` spuriously. On apply, the saved `EXCH_FILTER` name is looked up in the current `m_exchangeList` (just `{"All"}` on initial load — actual exchanges are populated as ticks arrive); when the name isn't present the filter falls back to index 0 ("All"). `LADDER_ROWS_IDX` apply also re-derives `m_ladderRows` from `kLadderOptions[]` to keep the two in sync. main.cpp's `SaveTradingSettingsFile` / `LoadTradingSettingsFromFile` use the same hash-diff persistence pattern as chart-settings. Load fires in `FinishConnect(false)` immediately after `LoadChartSettingsFromFile`; no subscription side effects because `TradingWindow` doesn't auto-subscribe — the user-typed-symbol path (`ApplyTradingSymbol`) later reads `numDepthRows()` / `useL2()` and issues the depth subscription with the restored values.

**Per-scanner UI settings** (`scanner-settings.cfg`): one `INSTANCE:N` block per `ScannerWindow` covering `ASSET_CLASS` (0=Stocks..3=Futures), `PRESET_IDX` (index into `kPresets[10]`), `SHOW_FILTERS` (filter bar expanded flag), all `ScanFilter` numeric ranges (`FLT_MIN_PRICE` / `FLT_MAX_PRICE` / `FLT_MIN_CHGPCT` / `FLT_MAX_CHGPCT` / `FLT_MIN_VOLUME` / `FLT_MAX_VOLUME` / `FLT_MIN_MKTCAP` / `FLT_MAX_MKTCAP` / `FLT_MIN_RSI` / `FLT_MAX_RSI`), string filters (`FLT_SECTOR`, `FLT_EXCHANGE`), filter-input char buffers (`FLT_BUF_MIN_PRICE` / `FLT_BUF_MAX_PRICE` / `FLT_BUF_MIN_CHG` / `FLT_BUF_MAX_CHG` / `FLT_BUF_MIN_VOL` / `FLT_BUF_SECTOR` — persisted alongside the parsed ranges so the input fields look identical across restart), `SCAN_GROUP`, sort column + direction (`SORT_COL` clamped to the 16-value `ScanColumn` enum, `SORT_ASC`), and `AUTO_REFRESH` + `AUTO_REFRESH_SEC` (5–3600s clamp). Column visibility and order are ImGui table state in `imgui.ini`, not in this file. `ScannerWindow::SerializeSettings/ApplySettings` are pure; main.cpp's `SaveScannerSettingsFile/LoadScannerSettingsFromFile` use the same hash-diff pattern. Load fires in `FinishConnect(false)` after `LoadTradingSettingsFromFile`. No scan side effects on apply — `RunScan` is user-initiated; the user clicking "Scan" picks up the restored asset-class + preset + filters.

**Singleton-window settings** (`singleton-settings.cfg`): three `WINDOW:<name>` blocks (no `INSTANCE:` lines — these are singletons) for Portfolio, Orders, and WshCalendar. The `StateBlock` struct in `state-io.h` carries a `windowName` field; `ParseStateBlocks` treats `WINDOW:` lines as block delimiters alongside `INSTANCE:`, and `FormatStateBlocks` emits `WINDOW:<name>` for blocks whose `windowName` is non-empty. Portfolio block: `PORT_SORT_COL` (clamped 0–12, `PositionColumn` enum), `PORT_SORT_ASC`, `PORT_FILTER_SYMBOL` (trade-history filter buffer), `PORT_GROUP`, `PORT_GROUP_STRATEGIES`, `PORT_UNGROUP` / `PORT_MERGE` / `PORT_LINK` (column visibility is ImGui table state in `imgui.ini`). Orders block: `ORD_FILTER_SYMBOL` / `ORD_FILTER_SIDE` (0–2) / `ORD_FILTER_ACCOUNT` (the date filter is not saved), `ORD_GROUP` (symbol-sync group, clamped `[1, kNumGroups]`; the window's `DrawGroupPicker` sits left of the account filter, and a click on an order's Symbol cell fires `OnBroadcastSymbol(o.symbol)` → `BroadcastGroupSymbol`). WshCalendar block: `WSH_FILTER_SYMBOL` / `WSH_FILTER_FROM` / `WSH_FILTER_TO` (date strings), `WSH_FILTER_TYPE` (0–4) / `WSH_FILTER_IMPORTANCE` (0–3), `WSH_SORT_COL` (0–4) / `WSH_SORT_ASC`, `WSH_OPEN`. Active-tab state on Portfolio and Orders is NOT included — both use ImGui `TabItem` which ImGui's `imgui.ini` already persists via the stable `io.IniFilename` path set in Task 2 (`Task #79`). All three windows' `SerializeSettings`/`ApplySettings` are pure (no IB calls, no side effects). main.cpp's `SaveSingletonSettingsFile` / `LoadSingletonSettingsFromFile` use the same hash-diff pattern. Sync flush in `DestroyTradingWindows`, per-second flush in `RenderTradingUI`, load in `FinishConnect(false)` immediately after `LoadScannerSettingsFromFile`.

**Save/load invariants (closed-entry guard + instance spawn)**:
- All per-instance save builders (`SaveChartModesFile`, `BuildChartSettingsText`, `BuildTradingSettingsText`, `BuildScannerSettingsText`, replay save) skip entries where `!win || !win->open()` — closed windows (`m_open=false`) never reach disk. On restart they don't reappear.
- The savers rewrite the file even when every window is closed (empty text) — they return early only when the entry vector is empty (windows not created yet). Skipping an empty write left the old blocks on disk, and the loaders' spawn pre-pass recreated the closed windows. `replay-windows.cfg` is marked dirty when a replay window opens or closes.
- All per-instance loaders (`LoadChartSettingsFromFile`, `LoadTradingSettingsFromFile`, `LoadScannerSettingsFromFile`, and the chart-modes restore block) first compute `maxInstanceIdx` from the saved blocks and call the appropriate `Spawn*Window()` in a `while` loop to fill the vector up to that index — so settings for G2/G3 (beyond instance 0) land on existing windows.
- `CreateTradingWindows()` spawns only instance 0; the restore path fills higher indices from disk.

**App-wide UI preferences** (`app-prefs.cfg`): singleton-block file (no `INSTANCE:` lines) covering `FONT_PX` (text size 10-24 px, drives `io.FontGlobalScale = px / 14` + `ScaleAllSizes`; older files' `FONT_SIZE` 0/1/2 is read as 12/14/21 px), `DEFAULT_TRADING_STYLE` (int enum value applied to every newly-spawned `ChartWindow` in `SpawnChartWindow`; existing charts keep their per-chart style from `chart-modes.cfg`), and `SYNC_TWS_DISPLAY_GROUPS` (the Settings toggle wired to `SetTwsGroupSync`). Window open/closed flags live here too: `NEWS_OPEN` / `NOTIF_OPEN` / `ANALYSIS_OPEN`, plus `CHART_OPEN` / `DOM_OPEN` / `SCANNER_OPEN` / `REPLAY_OPEN` / `WATCHLIST_OPEN` (the first instance of each, which `CreateTradingWindows` always creates) and `PORTFOLIO_OPEN` / `ORDERS_OPEN` (`g_windowOpenPrefs`, staged by `StageWindowOpenPrefs` on save and before `DestroyTradingWindows` deletes the windows). A closed first Watchlist isn't created at all, and a closed first Chart / Order Book skips the AAPL default. The login form is saved here too — `LOGIN_LIVE` / `LOGIN_API` / `LOGIN_HOST` / `LOGIN_PORT` / `LOGIN_CLIENT_ID`, written when Connect is pressed (and on any later prefs save) and loaded into `g_Login` at startup, so the next start needs only Connect; a file without them keeps the TWS Paper defaults (7497). `LAST_PRESET` only marks the Presets menu; it is no longer re-applied at startup. `LoadAppPrefsFromFile()` runs in `main()` immediately after `g_baseStyle = ImGui::GetStyle()`; `ApplyAppPrefsToStyle()` then sets `FontGlobalScale` + re-scales the saved baseline so the login window already renders at the user's preferred size on launch. The TWS sync global stages there too — the actual `SubscribeToGroupEvents` fan-out fires from the existing post-connect block in `FinishConnect` which already inspects `g_twsGroupSync`. `SaveAppPrefsFile()` fires immediately on every Settings UI change (font radio click, default-style combo selection, TWS toggle) — small writes, frequent enough not to need a debounce.

## Price Alerts

Set from a chart: **Alert** (`DrawTool::Alert`) on the Analysis row arms one click, which calls `ChartWindow::OnAddAlert(symbol, price, last)`. main.cpp keeps the list (`g_priceAlerts`, per symbol, shared by every chart) and pushes each chart its symbol's alerts every frame (`PushAlertsToCharts` → `SetPriceAlerts`). The chart draws them as purple dashed lines (drag → `OnMoveAlert`, **x** or Erase → `OnDeleteAlert`); **Clear All** also calls `OnClearAlerts(symbol)`. The pure part is `core::services::PriceAlerts.h`: `PriceAlert{id, symbol, price, above}`, `AlertIsAbove` (side from the last price when set or moved), `AlertTriggered`, and `FormatPriceAlerts` / `ParsePriceAlerts` for `price-alerts.cfg` (`SYMBOL|PRICE|A|B` lines, loaded in `main()`, written on every change).

Checking: `SyncAlertFeeds` keeps one market-data subscription per symbol with an alert (reqIds 23000–23999, `g_alertFeedIds` / `g_alertFeedSyms`), so an alert fires without a chart open; `RestartAlertFeeds` runs at the end of `FinishConnect` and `CancelAllSubscriptions` cancels them. In `onTickPrice` a last-price tick (field 4, or delayed 68) on one of those reqIds goes to `CheckPriceAlerts`, which fires each reached alert once — `NotificationEvent::PriceAlert` in category `Alerts` (`enableAlerts`, a Settings checkbox), with `price_alert.wav` tone and voice — and removes it. The **Price Alerts** window (`RenderAlertsWindow`, Windows menu, `ALERTS_OPEN` in `app-prefs.cfg`) lists every alert with its symbol's last price.

## Recent Symbols

The **v** button next to the symbol box (Chart, Order Book, Options Chain) opens the last 10 symbols. `src/ui/RecentSymbols.h` holds one `RecentSymbolList` per window kind (`ChartRecentSymbols()` / `OrderBookRecentSymbols()` / `OptionChainRecentSymbols()`, function-local statics shared by every instance) saved to `recent-symbols-chart.txt` / `-orderbook.txt` / `-optionchain.txt` in the config folder, and `DrawRecentSymbolsButton(current, list)` draws the button and popup and returns the picked symbol. Each window's `SetSymbol` adds to its list, so typed, picked and group-broadcast symbols all count. An entry (`core::services::RecentSymbol`) keeps the symbol and, when known, its security type (saved as `SYMBOL|IND`): the Options Chain records the type it detected and passes it back on a pick (`SetSymbol(sym, secTypeHint)`), so an index outside the known-index list loads as an index; the menu tags indexes "IND". The list logic (`PushRecentSymbol`, `ParseRecentSymbols`, `FormatRecentSymbols`) is pure, in `core/services/RecentSymbols.h`. The chart list used to be `symbol_history.txt` in the working folder (per-instance copies that overwrote each other); it is read once if the new file is missing.

## IBKRUtils

`src/core/services/IBKRUtils.h` — standalone header with no IB API dependency:
- `ParseStatus(const std::string&) → core::OrderStatus` — maps IB order-status strings to enum; `"PendingCancel"` → `OrderStatus::PendingCancel`
- `ParseIBTime(const std::string&) → std::time_t` — parses IB date/timestamp formats (YYYYMMDD, Unix string, formatted datetime)
- Futures symbols: `FuturesExchanges()` / `FuturesExchange(root)` (each root's exchange: CME, CBOT, COMEX, NYMEX; CME for an unknown root), `FuturesIbNameFor(root)` (the IB symbol and trading class when they differ from the app's root: SIL is SI class SIL), `ParseFuturesLocalSymbol` (`SILH7`, `ESZ6`, `/SIL H7` -> root + YYYYMM; a one-digit year is the next year ending in it), `ParseFuturesSymbol` (`/ROOT`, `/ROOT YYYYMM`, `ROOT:YYYYMM`, local symbols) and `FormatFuturesSymbol` (the app's `/ROOT [YYYYMM]` spelling). `IsFuturesSymbol` needs the `/` or a month: a bare root is a stock ticker (SIL is an ETF, ES Eversource). The symbol search offers a future as `/ROOT [YYYYMM]`, and a Scanner futures row is sent the same way. Listed months: `ListedFuturesMonths` / `FuturesProbeMonths` / `PickActiveMonth` (the default is the month with the most volume today among the first three with 3+ days to their last trade). main.cpp looks a root up once (`EnsureFuturesMonths` → `ReqFuturesMonths` → details → volume probes → `FinishFuturesMonths`) into `ui::FuturesMonthCache()` (`ui/FuturesMonths.h`); `IBKRClient::futuresMonthFor` gives a bare `/CL` that month in every contract it builds, a chart or Order Book on a bare root waits for the lookup (`awaitFutures`), and `DrawFuturesMonthPicker` beside the symbol switches months. Each month also carries `minTick` and its market rule id; main.cpp asks each rule once (`ReqMarketRule` → `onMarketRule` → `ui::MarketRuleCache`), and `ui::FuturesTickAt` / `SnapFuturesPrice` (pure steps in `core/services/MarketRule.h`) give the Order Book ladder / arrow steps / submit, chart order lines and clicks, and price labels (`DisplayTick`) the future's tick; a stock gets 0 and keeps its cent rule. Each month's `multiplier` gives `ui::ContractMultiplier` (1 for a stock): the chart and Order Book (`Mult()`) pass it to `ComputeOrderImpact` and multiply every dollar figure on an order (est. value, notional, bracket leg P&L, ladder P&L) by it. IB names a future by its root ("ES") with the average cost per contract; `FuturesContractSymbol` gives the app's name ("/ES 202612") for positions, open orders and fills, `SymbolLevelPosition` (main.cpp) keeps a futures position in `g_positions` under that name with its cost in points, and `ui::FuturesKey` turns a window's bare "/ES" into its active month wherever positions or orders are matched to a window.
- `KnownIndexExchanges()` / `IsKnownIndexSymbol(sym)` — well-known cash-settled indexes (SPX, VIX, NDX, RUT, …) and their listing exchange. `IBKRClient::MakeSymbolContract` uses it so every bare-symbol request (chart history, quotes, depth, tick-by-tick, contract details) builds an IND contract on that exchange instead of a stock; futures still go through `MakeFuturesContract`.

## ChartAnalysis

`src/core/services/ChartAnalysis.h` — standalone header (no IB API / ImGui / ImPlot deps) for the auto technical-analysis layer **and** the classic single-series indicator helpers. Both `ChartWindow` and `ReplayWindow` call into it, and tests-core verifies the math without a UI/IB dependency. Inline free functions in `core::services`:
- `SMA(close, period) → vector<double>` — simple moving average; entries before `period-1` are 0.
- `EMA(close, period) → vector<double>` — exponential moving average seeded with the SMA of the first `period` values; entries before `period-1` are 0.
- `ComputeBollinger(close, period, sigma) → BollingerBands{mid, upper, lower}` — middle = SMA(period), upper/lower = mid ± sigma·stdev (population stdev with N=period). All three vectors are sized to `close.size()` with leading zeros for indices `< period-1`.
- `RSI(close, period) → vector<double>` — Wilder-smoothed RSI; `RSI[period]` is the simple-average seed, subsequent values use Wilder smoothing. Entries before `period` are 0.
- `FindSwings(highs, lows, k, scanCap=0) → SwingResult` — pivot detection with left/right window `k`. Strict `>` on the left and `>=` on the right (mirror for lows) so flat tops/bottoms register as a single swing. `scanCap` limits the scan to the last N bars.
- `ATR(highs, lows, closes, period) → vector<double>` — Wilder's true-range smoothing.
- `ClusterLevels(swings, tol) → vector<Level>` — sweeps swings sorted by price, merging consecutive ones within `tol` into a single `Level{price, touches, firstIdx, lastIdx, minPrice, maxPrice}`. Cluster price = mean of constituents; `minPrice`/`maxPrice` track the lowest/highest constituent so ChartWindow can render thickness-aware supply/demand zones.
- `KeepTopN(clusters, currentPrice, side, minTouches, maxLevels) → vector<Level>` — filters by side (`Above`/`Below`), min touches, then ranks by `(touches desc, lastIdx desc)` and caps at `maxLevels` (`maxLevels=0` = no cap).
- `LinearRegression(closes, lookback) → TrendFit{valid, slope, intercept, sigma, firstIdx, lastIdx}` — closed-form OLS using bar idx as x over the trailing `lookback` closes. `sigma` is population residual stdev (used by the optional ±2σ channel). Returns `valid=false` on too-small input or zero-variance x.
- `DonchianBands(highs, lows, N) → DonchianResult{hi, lo}` — rolling N-bar max/min envelope. Vectors are sized to `highs.size()` with `0.0` for indices `< N-1` (matching the convention used by `CalcSMA`/`CalcEMA`/`CalcBollingerBands`).
- `LargestSwingSpan(swingHighs, swingLows, window) → AutoFibSpan{valid, hiIdx, hiPrice, loIdx, loPrice}` — picks the (high, low) pair with the largest absolute price difference among the last `window` swings of each list. Used to anchor the auto-Fibonacci overlay. `valid=false` on empty input or zero-span.
- `ClassicPivots(prevH, prevL, prevC) → DailyPivot{valid, p, r1-r3, s1-s3}` — pure formula for classic pivot points (`P=(H+L+C)/3`, `R1=2P-L`, `R2=P+(H-L)`, `R3=H+2(P-L)`, mirror for S). Caller is responsible for picking the previous trading day's OHLC (ChartWindow does this in `ComputeDailyPivots()` by walking `m_xs` backwards using `localtime`). Returns `valid=false` on non-positive prices or `H<L`.
- `FindBreakouts(resistances, supports, highs, lows, closes, atr, lookback, minTouches) → vector<BreakoutMark{idx, y, up}>` — walks the last `lookback` bars and emits a mark whenever `close[i-1] <= R.price < close[i]` (up) or the support mirror (down). Uses `cluster.firstIdx` as a causality guard so a level cannot mark bars before it was established. `minTouches` filters trivially-weak clusters. Mark `y` = `highs[i] + 0.5·atr[i]` (up) or `lows[i] - 0.5·atr[i]` (down). Caller passes the raw cluster output (not `KeepTopN`-filtered) so already-broken levels still produce historical marks.
- `SessionVwap(highs, lows, closes, volumes, sessionStarts) → VwapResult{vwap, sd1Up, sd1Dn, sd2Up, sd2Dn}` — session-anchored volume-weighted average price plus ±1σ / ±2σ volume-weighted bands. Single-pass closed-form `Var[X] = E[X²] − E[X]²` formulation: tracks running `cumTPV`/`cumVol`/`cumTPV2`, resets at each index in `sessionStarts` (and at `i==0`); zero-volume bars carry the previous values forward; first-bar zero-volume falls back to `closes[0]`. `varVw < 0` clamp guards ULP-level numerical drift. Caller computes `sessionStarts` (ChartWindow uses `localtime` ET-day boundary detection — empty list = single cumulative run). Per-bar typical price = `(H+L+C)/3`.

`ChartWindow.h` re-exports `Level` as `ChartWindow::AutoLevel` and `TrendFit` as `ChartWindow::AutoTrend`. Auto-detection results live in `m_autoSupports`/`m_autoResistances`/`m_atr14`/`m_autoTrend` and are populated by `DetectStructure()`, which runs at the tail of `ComputeIndicators()` so every existing recompute trigger refreshes auto-analysis. Toolbar toggles in `DrawAnalysisToolbar()` call `DetectStructure()` directly. Rendering: `DrawAutoSupportResistance()` is invoked from `DrawOverlays()` between the current-price line and the user drawings — red dashed h-lines for resistance, green for support, alpha proportional to touch count, left-edge price tag formatted ` R 187.42 (3×) `.

**Auto trend line** (`AutoAnalysisSettings::trend`, default ON; `trendLookback` default 50): `m_autoTrend` is populated whenever `trend` is on (using `min(trendLookback, n)` so short series still fit). `DrawAutoTrend()` is invoked from `DrawOverlays()` after S/R rendering: solid segment from `(firstIdx, y(firstIdx))` to `(lastIdx, y(lastIdx))` plus a faded (60% alpha) `L/4`-bar forward projection. Colour reflects slope direction (green if `slope > +ε`, red if `< −ε`, grey otherwise) with `ε = 0.05·sigma/L`. When `m_auto.trendChannel` is on, ±2σ parallel lines render on both segments at 50% alpha (fainter on the projection). A right-edge ` trend +0.123/bar ` label tags the projection endpoint.

**Supply/demand zones + imminent-breakout signal** (`AutoAnalysisSettings::zones`, default OFF): `ComputeBreakoutSignal()` runs at the tail of `DetectStructure()` when `zones` is on. It walks supply zones first then demand zones, finds the one whose `[minPrice − 0.5·ATR, maxPrice + 0.5·ATR]` interval contains the latest close, and only emits a `LongSetup`/`ShortSetup` (`m_breakoutSignal`) when (a) `bbWidth[n-1] < 0.7 × avg(bbWidth[n-50..n-1])` (BB compression, ≥20 valid samples required) and (b) `closes[n-1] − mean(closes[n-6..n-2])` exceeds ±0.1·ATR. `DrawAutoZones()` is invoked from `DrawOverlays()` immediately before `DrawAutoSupportResistance()` so the dashed S/R lines render on top of the rectangles: translucent red fill + thin red border for supply, translucent green for demand. When a signal is active, the right edge of the active zone gets a coloured triangle (▲ green / ▼ red) at the zone midpoint with a ` LONG SETUP ` / ` SHORT SETUP ` label tag to its left. `DetectStructure()` now populates the S/R clusters whenever `zones` is on, even if the individual `supports`/`resistances` toggles are off, since zones reuse the same cluster output.

**Donchian + Keltner channels** (`AutoAnalysisSettings::donchian`/`keltner`, default OFF): Donchian uses `core::services::DonchianBands(m_highs, m_lows, donchianLen)` (default `donchianLen=20`); Keltner reuses `m_ema` (always computed in `ComputeIndicators`, regardless of the EMA20 indicator toggle) and `m_atr14` to build `m_keltUpper = m_ema + 2·m_atr14` / `m_keltLower = m_ema - 2·m_atr14`. Both render via `ImPlot::PlotLine` from `DrawCandleChart()` (faded yellow for `Donch Hi`/`Donch Lo`, faded cyan for `Kelt Hi`/`Kelt Lo`) so they participate in the legend alongside SMA/BB/EMA.

**Auto-Fibonacci** (`AutoAnalysisSettings::autoFib`, default OFF): `m_autoFib = LargestSwingSpan(sw.highs, sw.lows, /*window=*/30)` picks the largest-span pair among the last 30 swings of each list. `DrawAutoFib()` (called from `DrawOverlays()` after S/R/trend) renders six dashed h-lines at `kFibLevels[]` between `loPrice` and `hiPrice`, in faded `kFibColors` with **left-edge** ` F 38.2% 187.42 ` labels (manual fibs use right-edge labels — staying on opposite edges avoids collisions). Anchor markers (small filled circles) at the swing-high (orange) and swing-low (blue) make the source pair visible.

**Daily pivot points** (`AutoAnalysisSettings::pivotPoints`, default OFF; intraday only): `ComputeDailyPivots()` walks `m_xs` backwards (using `localtime` to match how intraday timestamps are interpreted elsewhere) to identify the previous trading day's first/last bar and the current day's first bar. Computes `m_pivots = ClassicPivots(prevH, prevL, prevC)` and pins `m_pivotsTodayStart`/`m_pivotsTodayEnd`. `DrawAutoPivots()` (called from `DrawOverlays()` when `pivotPoints && IsIntraday(m_timeframe)`) renders 7 dashed h-lines (S3/S2/S1 in greens, P in light grey, R1/R2/R3 in reds) spanning `[todayFirstIdx, todayLastIdx]` only, with right-aligned label tags inside today's range. Toolbar checkbox is `BeginDisabled()`-wrapped on D1/W1/MN with an `AllowWhenDisabled` tooltip explaining "Intraday only".

**Breakout markers** (`AutoAnalysisSettings::breakouts`, default OFF): `m_breakouts = FindBreakouts(highClusters, lowClusters, m_highs, m_lows, m_closes, m_atr14, /*lookback=*/50, m_auto.minTouches)` is computed in `DetectStructure()` after clustering. The unfiltered cluster output is passed (not `KeepTopN`-filtered) so already-broken levels still produce historical marks. `DrawBreakoutMarks()` (called from `DrawCandleChart()` after candlesticks/overlays) emits two `ImPlot::PlotScatter` calls — `Breakout Up` with `ImPlotMarker_Up` (green) and `Breakout Dn` with `ImPlotMarker_Down` (red).

## Setup Suggestions (Phase 12 — Task A/B helpers)

`src/core/services/ChartAnalysis.h` gains five pure helpers built on top of the auto-analysis primitives, plus two new structs (`SetupPlan` / `PositionStop`). All are pure logic — no IB / ImGui / ImPlot deps — and have full Catch2 coverage under the `[setup]` tag in `tests/test_chart_analysis.cpp` (30 cases / 107 assertions).

- `RoundToTick(price, tick=0.01) → double` — snap a price onto the contract's `minTick` grid. IB rejects prices finer than `minTick` with error 110 ("price does not conform to the minimum price variation for this contract"); the math in `AvoidRoundNumber` and the `stopLmt = stop ± offset` arithmetic both leak ULP-level drift on inputs like `0.07` / `0.10` (those literals are not exactly representable in IEEE-754), so every output of `SuggestSetup` and `SuggestStopForPosition` runs through `RoundToTick` before reaching the caller. `tick<=0` is treated as a no-op so callers can opt out. Default is $0.01 (regular US stocks above $1); $0.05 covers most options, $0.0001 covers sub-dollar stocks.
- `AvoidRoundNumber(price, pad, pushDown) → double` — snap a price *away* from the nearest .00 / .25 / .50 / .75 / 1.00 mark by at least `pad` dollars. `pushDown=true` → the price is a stop below entry; `false` → stop above. Already-safe prices (distance ≥ pad) returned unchanged. Edge: nudging past 1.00 crosses into the next integer — intentional, the safe direction is further out.
- `SuggestSetup(side, zoneTop, zoneBot, anchor, opposingLevel, atr, last, atrPad, roundPad, stopOffset, rrMin, equity, riskPct) → SetupPlan{valid, side, entry, stop, stopLmt, target, rr, shares, refLevelIdx}` — long path uses `last` as entry when past the supply zone, otherwise the zone midpoint; `rawStop = anchor − atrPad·atr`, snapped via `AvoidRoundNumber(roundPad, pushDown=true)`; target = nearest opposing level; `rr = (target-entry)/(entry-stop)` must clear `rrMin` else `valid=false`. Short mirrors with `anchor=Level.maxPrice` (passed in by ChartWindow), `pushDown=false`, target = nearest support below entry. The `anchor` parameter (originally spec'd as `anchorMin`) was renamed so a single name covers both sides — caller picks `Level.minPrice` for long, `Level.maxPrice` for short.
- `SuggestStopForPosition(isLong, entry, levels, atr, atrPad, roundPad, stopOffset) → PositionStop{valid, stop, stopLmt, pctRisk}` — filters levels by side + `touches >= 2`, picks the one closest to entry (max price for long-supports, min price for short-resistances), anchors at its `minPrice`/`maxPrice`, applies the same padding + round-snap pipeline. Caller passes the already-filtered `KeepTopN` result (or a manually-curated subset). Returns `valid=false` when no qualifying level exists, single-touch only, or empty input.
- `PositionSizeShares(equity, riskPct, entry, stop) → int` — `floor(riskPct/100 × equity / |entry-stop|)`; returns 0 on degenerate input (zero/negative equity, zero risk%, entry==stop). No max-position cap — the user already sees R:R + share count and decides.

`SetupPlan` is the ChartWindow's reference plan struct (entry / stop / stop-limit / target / R:R / suggested share size / index of the opposing level used as target anchor). `PositionStop` is the slimmer struct used by the unguarded-position guard — just the suggested stop trigger / stop-limit / `pctRisk = |entry-stop|/entry × 100`.

**ChartWindow setup overlay** (`SetupSettings { overlay=false, rrMin=2.0, atrPad=0.5, roundPad=0.07, stopOffset=0.10, riskPct=1.0, useStopLmt=true }`): `m_setup` is populated by `ComputeSetupPlan()` at the tail of `DetectStructure()` whenever `m_setupSettings.overlay && m_breakoutSignal != None`. `ComputeBreakoutSignal()` records `m_breakoutLevelIdx` (the index of the active zone within `m_autoSupports`/`m_autoResistances`) so `ComputeSetupPlan` can fetch the underlying `Level` and use its `minPrice`/`maxPrice` (not the buffered zone bounds — the structural anchor is the deepest wick, not the cluster mean). `DrawSetupOverlay()` is invoked from `DrawOverlays()` between `DrawAutoSupportResistance()` and `DrawAutoTrend()` — three dashed h-lines (entry cyan ` ENTRY 187.42 x N sh `, stop red ` STOP 184.97 (-1.31%) `, target green ` TGT 192.10 (R:R 2.1) `, all right-edge labels so they don't collide with left-edge S/R tags). A faint stop-limit companion line renders when `m_setupSettings.useStopLmt`. `DrawAnalysisToolbar()` `Setup` checkbox in the Auto: row toggles `m_setupSettings.overlay`; `DrawSetupSettingsPopup()` (invoked from inside `DrawAutoSettingsPopup()`) exposes R:R minimum (1.0–5.0), ATR padding (0.1–2.0), round-number pad ($) (0.0–0.50), stop-limit offset ($) (0.0–1.0), risk per trade (%) (0.1–5.0), and a `Use Stop-Limit (off = plain Stop)` checkbox; any change re-runs `DetectStructure()`.

**`[Use suggestion]` button** in `DrawTradePanel()`: when `m_setupSettings.overlay && m_setup.valid`, a blue button renders right after the SELL button. Click → forces `m_orderTypeIdx = 1` (Limit), adopts `m_setup.shares` as the qty when known, builds a Limit order via the existing `buildOrder()` lambda, sets `o.limitPrice = m_setup.entry`, stages it in `m_pendingConfirmOrder`, and opens `DrawConfirmPopup()` regardless of the *Transmit Instantly* toggle. Tooltip explicitly says "Reference plan, not advice."

**Equity accessor**: `main.cpp` exposes free function `double GetSelectedAccountEquity()` returning `g_PortfolioWindow ? g_PortfolioWindow->netLiquidation() : 0.0`; `ChartWindow.cpp` forward-declares it (`extern double GetSelectedAccountEquity();`) so `ComputeSetupPlan` can size the suggested share count without including main.cpp internals. Returns 0 before `accountSummary()` fires on fresh connect — `PositionSizeShares` returns 0 and the entry label simply omits the `× N sh` suffix.

**Confluence gates (Phase 15b)**: Five optional boolean filters run inside `ComputeBreakoutSignal()` after the BB-compression + momentum checks and before the final `LongSetup`/`ShortSetup` assignment. Each gate returns `true` if disabled in `m_setupSettings`, or if the condition is met. The gates are:

1. **Trend align** (`trendAlign`, default OFF) — auto-trend slope must agree with trade direction (`TrendSupportsSide`).
2. **VWAP context** (`vwapContext`, default OFF) — long only above VWAP, short only below (`VwapSupportsSide`).
3. **Market health** (`marketHealth`, default OFF) — /ES and /NQ (front month + the next quarterly contract) must not move strongly against the setup (`FuturesSupportDirection`). Configured per trading-style preset; the next contract is subscribed on reqIds 142/143 and fanned out to all charts via `OnFuturesTick`.
4. **RSI filter** (`rsiFilter`, default OFF) — long RSI ≤ 70, short RSI ≥ 30 (`RsiSupportsSide`).
5. **Volume confluence** (`volumeConfluence`, default OFF) — the active supply/demand zone's buffered range must overlap at least one high-volume bin (≥30% of POC volume) in `m_vp`.

The four pure helpers (`TrendSupportsSide`, `VwapSupportsSide`, `RsiSupportsSide`, `FuturesSupportDirection`) live in `core::services::ChartAnalysis.h` with full Catch2 coverage under the `[setup]` tag. Gate controls appear in `DrawSetupSettingsPopup()` with per-style defaults in `TradingStyle.h`.

**Multi-target exits**: When `m_setupSettings.multiTarget` is on, `ComputeSetupPlan` walks the remaining KeepTopN levels beyond T1 to find a second take-profit level (T2), rendered as a magenta dashed h-line in `DrawSetupOverlay()`. `SetupPlan` gains `t2Target` / `t2SplitPct` fields.

## Unguarded-Position Guard (Phase 12 — Task C)

A position is "unguarded" if non-zero quantity exists with **no** active protective `Stop` / `StopLimit` / `Trail` / `TrailLimit` order on the same symbol on the opposite side. When detected, both the matching `ChartWindow` and the matching `TradingWindow` show a yellow warning strip with `Place stop` and `Dismiss` buttons. The check is global (one per app instance), the rendering is per-window.

`main.cpp` adds:
```cpp
struct UnguardedPosition { std::string symbol; long conId; double qty, avgCost; };
static std::vector<UnguardedPosition> g_unguarded;
static void RecomputeUnguardedPositions();   // walks g_positions × g_liveOrders
static void PushUnguardedHintsToWindows();   // per-frame fan-out to chart + trading windows
```

`RecomputeUnguardedPositions()` is cheap (O(positions × orders), both small) and runs after the existing logic in four IB callback hooks — `onPositionData`, `onPortfolioUpdate`, `onOpenOrder`, `onOrderStatusChanged`. Re-entrant-safe: no IB calls, no UI calls. Match criteria for "guarded" (pure `OrderProtectsPosition` in `OrderEdit.h`): same account as the position (an order with no account counts), opposite side, status in `{Pending, Working, PartialFill, PendingCancel}`, type in `{Stop, StopLimit, Trail, TrailLimit}`, quantity > 0. (v1 does **not** require `sum(stop.quantity) >= |pos.quantity|` — partial-coverage is treated as guarded; v2 deferred per plan §7.) `onPositionData` also mirrors `pos` into `g_positions` so the guard sees the same single source of truth `onPortfolioUpdate` populates (quantity-zero erases the entry so the warning self-clears on flat).

`PushUnguardedHintsToWindows()` is called once per frame from `RenderTradingUI()` right before window `Render()` calls, after `UpdateAllChartPendingOrders()`. For each `g_chartEntries[i]` it builds the hint from that chart's own `getAutoLevels()` + `core::services::SuggestStopForPosition()` (using fixed defaults `atrPad=0.5`, `roundPad=0.07`, `stopOffset=0.10` — the per-chart `SetupSettings` knobs are reserved for the overlay path; the warning uses safe constants so all charts agree). For each `g_tradingEntries[i]` it borrows S/R from the *first* chart on the same symbol via `symToChart[symbol]`; falls back to `active=false` (no warning) when no chart instance is open for the symbol (v1 behaviour per plan §3f). Cleared hints (`active=false`) are sent to all non-matching windows so stale strips clear automatically.

`ChartWindow::getAutoLevels() → AutoLevelSnapshot{supports, resistances, atrLast}` is the public accessor used by `PushUnguardedHintsToWindows` to read each chart's auto-detected S/R without coupling main.cpp to private members.

Both `ChartWindow.h` and `TradingWindow.h` declare an identical `UnguardedHint { active, symbol, qty, avgCost, stopTrig, stopLmt, pctRisk }` struct (independent declarations to avoid header coupling between the two windows; `PushUnguardedHintsToWindows` does a field-by-field copy when forwarding chart-side → trading-side). Each window holds:
- `UnguardedHint m_unguarded;`
- `std::unordered_set<std::string> m_dismissedUnguarded;`
- `double m_lastWarnedQty = 0.0;` — change-detection so dismissal clears when the user trims/adds.
- `void SetUnguardedSuggestion(const UnguardedHint& h);` — entry-point called per frame.
- `void DrawUnguardedStrip();` — renders the yellow strip (or nothing).

`DrawUnguardedStrip()` self-suppresses on `!active`, symbol mismatch, dismissed symbol, or `stopTrig <= 0` (so partially-populated hints — e.g. a chart that hasn't run auto-analysis yet — render nothing rather than a placeholder). Layout: `BeginChild` band with `ImGuiChildFlags_Borders` (note: the enum is *plural* in ImGui 1.92.6-docking — singular `ImGuiChildFlags_Border` does not exist), yellow background (`0.30, 0.24, 0.05, 0.90`), gold border, FlexRow toolbar with `WARNING <SYM> <side> N sh @ $X - no protective stop. Suggested stop $Y (-Z%).` text + `Place stop` button (gold) + `Dismiss` button. Tooltips on both buttons.

`ChartWindow::DrawUnguardedStrip()` "Place stop" stages a `core::Order` (`StopLimit` if `m_setupSettings.useStopLmt`, else plain `Stop`) on the opposite side of the position, full quantity, DAY/RTH-only (`outsideRth=false`, `tif=DAY`, `exchange="SMART"`), then sets `m_pendingConfirmOrder = o; m_showConfirmPopup = true;` — routed through `DrawConfirmPopup()`, never bypasses confirmation.

`TradingWindow::DrawUnguardedStrip()` "Place stop" pre-fills the order-entry buffers (`m_sideIdx`, `m_typeIdx=3 = StopLimit`, `m_tifIdx=0 = DAY`, `m_outsideRth=false`, `m_qtyBuf`, `m_stpBuf`, `m_lmtBuf`) and triggers `m_showConfirm = true` so the existing `DrawConfirmationPopup()` reads the right values and the order-entry panel stays in sync.

Render-order sites:
- `ChartWindow::Render()` calls `DrawUnguardedStrip()` immediately after `if (!m_viewInitialized) InitViewRange();` — above `DrawInfoBar()` / `DrawPositionStrip()` / `DrawCandleChart()`.
- `TradingWindow::Render()` calls it inside the `##entry_panel` `BeginChild`, above `DrawOrderEntry()`.

## Trading Styles (Phase 13)

`src/core/services/TradingStyle.h` — standalone POD header (no IB / ImGui / file I/O deps) defining five chart presets (four canonical + a user-driven Free escape hatch):

```cpp
enum class TradingStyle : int { Scalping=0, DayTrading=1, Swing=2, Investment=3, Free=4 };
struct StylePreset { Timeframe timeframe; const char* historyDuration; <auto fields>; bool indVwap, indVwapBands; <setup fields>; };
StylePreset GetPreset(TradingStyle s);
template<typename Ind, typename Auto, typename Setup>
void ApplyPreset(const StylePreset&, Ind&, Auto&, Setup&, Timeframe&);
```

The preset bundle hard-binds `{timeframe + history horizon + auto-analysis params + indicator/setup defaults}` so the auto S/R, breakout signal, setup overlay, unguarded-stop suggestion, and VWAP all stay coherent within a session. Per the plan in `.claude/plans/trading-styles.md`:

| Style | TF | History | Highlights |
|---|---|---|---|
| Scalping | M1 | 2 D | S/R + zones + pivots + breakouts; VWAP on (no bands); rrMin=1.5, riskPct=0.5% |
| Day Trading | M15 | 20 D | + trend; VWAP + ±σ bands; rrMin=1.75, riskPct=0.75% |
| Swing | D1 | 1 Y | + autoFib; VWAP off; rrMin=2.0, riskPct=1.0% |
| Investment | W1 | 5 Y | trend + autoFib; no zones / no breakouts; rrMin=3.0, atrPad=1.0, riskPct=1.5% |
| Free | (any) | TF default | Construction-default baseline. TF combo is unlocked; all settings remain user-editable across TF changes. |

`ApplyPreset` is **templated on the settings struct types** so the helper can be instantiated by tests with hand-rolled stubs that have the same field names — no ChartWindow.h dependency. The `[style]` Catch2 tag in `tests/test_chart_analysis.cpp` covers field-by-field assertions on each preset (including Free's construction-default baseline), full stub-struct stamping, a Scalping → Investment round-trip proving no carry-over, and a Investment → Free round-trip.

**ChartWindow integration**: `m_tradingStyle` (default `Swing`), `tradingStyle()` accessor, `setTradingStyle(s, silent=false)` mutator. The mutator applies the preset, wipes every derived buffer (`m_xs`/`m_idxs`/all OHLCV/all indicators/all auto-analysis state/`m_setup`/`m_unguarded`/`m_drawings`), sets `m_loading=true`, and fires `OnStyleChange(s, preset.historyDuration, m_useRTH)` unless `silent=true`.

**Free-mode special case**: `setTradingStyle(Free)` preserves the chart's current `m_timeframe` (saves it before `ApplyPreset` and restores it after — the whole point of Free is to let the user pick any TF), and the `OnStyleChange` duration is computed from the preserved TF via `TimeframeIBDuration(currentTF)` rather than from the static preset value. A separate `setTimeframeFree(tf, silent=false)` method lets the toolbar's editable TF combo (rendered only when `m_tradingStyle == Free`) update `m_timeframe` and refetch — it wipes data buffers + derived analysis state but **preserves user settings** (`m_ind` / `m_auto` / `m_setupSettings` / `m_drawings`) so a TF change within Free mode doesn't reset the user's customizations.

Toolbar Style combo lives next to the timeframe display: for non-Free styles the TF is shown as a read-only `[1D]`-style label; for Free the TF widget becomes an editable Combo populated from `kAllTimeframes[]`. `silent=true` is used by the chart-modes.cfg load path so connect doesn't enqueue redundant IB requests.

**Mode-switch queue + throttle** (main.cpp): switching styles re-issues `ReqHistoricalData` with the preset's `historyDuration`. To stay under IB's 60-req-per-10-min-per-contract pacing limit, switches go through `g_pendingStyleSwitches` (deque) drained at most once per `kStyleSwitchThrottleSec` (1.0 s) by `DrainStyleSwitchQueue()`. The drain function:
1. Cancels the chart's in-flight `extId` extend-history request (so older bars from the previous TF can't land into the new series).
2. Reads `symbol` and `useRTH` at drain time (not enqueue time), so a symbol change between click and drain doesn't strand the wrong contract.
3. Calls `ReqChartData(..., durationOverride=p.historyDuration)`.

`OnStyleChange` lambda (in `SpawnChartWindow`) drops any prior queue entry for the same `chartIdx` (latest-wins) before pushing the new entry, so spamming the combo settles on the last pick rather than walking through every intermediate mode. Throttle math: 1 req/sec × 10 charts = 10 s spacing on bulk mode-switch.

`ReqChartData(...)` was extended with an optional `const std::string& durationOverride = ""` parameter — empty falls back to `core::TimeframeIBDuration(tf)` (existing behaviour); non-empty passes through to `ReqHistoricalData`.

**Persistence**: `~/.config/ibkr-trading-app/chart-modes.cfg` (atomic `.tmp` + `rename`, mirroring `WatchlistsFilePath()`). Format:
```
INSTANCE:0
SYMBOL:AAPL
STYLE:2          (integer enum value; 0=Scalping..3=Investment, 4=Free)
TF:6             (optional; only written when STYLE==Free. Integer Timeframe enum value 0..8.)
```

`SaveChartModesFile()` is hash-diff'd: `RenderTradingUI()` calls it once per second and `DestroyTradingWindows()` once more at teardown, and it writes only when the text changed — so a symbol change or a closed chart lands too, not only a style switch. `FinishConnect(false)` post-`CreateTradingWindows()` and post-watchlist-load calls `LoadChartModesFromFile()`, then for each saved block: `setTradingStyle(style, silent=true)` → (Free only: `setTimeframeFree(savedTF, silent=true)` to apply the persisted TF override) → `SetSymbol(b.symbol)` → `ReqChartData(... duration)` with `duration = TimeframeIBDuration(tf)` for Free or `preset.historyDuration` otherwise, and `useRTH = !isIntraday(tf)`. Tracks restored chart indices in `restoredCharts[]` so the AAPL D1 fallback seed for chart 0 is gated on `!restoredCharts[0]`. `LoadChartModesFromFile()` clamps `STYLE:` to `[0, Free]` and `TF:` to `[M1, MN]` to reject corrupt data; older configs without `TF:` lines load fine since the parser falls through to default `timeframe=-1` (= use preset's TF).

**Drain-queue Free-mode duration recompute**: `DrainStyleSwitchQueue()` recomputes `duration = TimeframeIBDuration(ce.win->getTimeframe())` for Free-mode entries at drain time, bypassing the enqueued static value. Protects against the edge case where the user toggles to Free, the throttle elapses and drains the entry, then they change the TF — without this, the drain would fire `ReqChartData` with the wrong duration. For non-Free modes the enqueued static value is still used.

## VWAP + ±σ Bands

`ChartWindow::IndicatorSettings::vwap` (default true on intraday-flavoured presets, false on Swing/Investment) and `::vwapBands` (default false everywhere except Day Trading) toggle the VWAP centre line and its volume-weighted ±1σ / ±2σ bands. `m_vwap` (centre) and four band vectors `m_vwapSd1Up`/`m_vwapSd1Dn`/`m_vwapSd2Up`/`m_vwapSd2Dn` are populated by `ComputeIndicators()` calling `core::services::SessionVwap(m_highs, m_lows, m_closes, m_volumes, sessionStarts)`. `sessionStarts` is built from `m_xs` using `localtime` ET-day boundary detection on intraday TFs; for D1/W1/MN it stays empty (single cumulative run from index 0). `DrawCandleChart()` plots the centre line in solid gold (`1.0, 0.85, 0.0, 1.0`, width 1.5) and, when `m_ind.vwapBands`, renders four extra `ImPlot::PlotLine` entries: `VWAP+1σ`, `VWAP-1σ` at alpha 0.30; `VWAP+2σ`, `VWAP-2σ` at alpha 0.18 — same gold hue. Toolbar gains a compact `±σ` checkbox right after the existing `VWAP` checkbox, gated on `m_ind.vwap` (only renders when VWAP is on). The previous `ChartWindow::CalcVWAP` static is removed; tests-core now covers the math directly under the `[vwap]` tag (6 cases / 84 assertions).

## Cumulative Volume Delta (Phase 15 — CW-3 / CW-4)

Intraday only. `IndicatorSettings::cvd` (toolbar **CVD**, `IND_CVD`) adds a sub-pane under RSI (`DrawCvdChart`, splitter above it, `m_cvdHeightRatio` / `CVD_RATIO`): per-bar delta as green / red bars on the left axis, the running total as a blue line on the right axis (`ImAxis_Y2`). `AutoAnalysisSettings::cvdDivergence` (**Div**, `AUTO_CVD_DIV`) tags the price chart with BEARISH DIV / BULLISH DIV at the later swing and joins the two swings on both panes (`DrawCvdDivergenceTag`).

Data: the Order Book's tick-by-tick trades (no new subscription). main.cpp's `onTickByTick` classifies each trade with `core::services::ClassifyAggressor` against that Order Book's NBBO (`TradingEntry::nbboBid/Ask`, cleared on a symbol change; tick rule from `aggPrevPrice` / `aggPrevSide`) and passes the signed size to every chart on the symbol (`ChartWindow::OnAggressorTrade`). Only the first open Order Book on a symbol feeds, so two don't double-count. `PushCvdTapeToCharts` (per frame) tells each chart whether such a tape exists, for the empty-pane text. The chart keeps one signed total per second (`m_cvdTrades`, in time order, kept across timeframe changes, cleared on a symbol change, trimmed to the oldest bar) and `ComputeIndicators` turns it into `m_barDelta` / `m_cvd` with `ComputeCvd` (reset at the same session starts as VWAP) and, when Div is on, `m_cvdDiv` with `DetectCvdDivergence` (last 50 bars, `m_auto.swingK`). Delta starts when the tape starts; earlier bars have none and the pane says "CVD from HH:MM". A known index has no trades at all (IB sends no tick-by-tick for one), so its pane says to use the futures or ETF instead.

## Volume Profile (Phase 15 — CW-1)

`core::services::ChartAnalysis.h` gains `VolumeBin` / `VolumeProfile` structs and `ComputeVolumeProfile(highs, lows, volumes, priceLo, priceHi, numBins=50) → VolumeProfile{bins, pocIdx, maxVolume, totalVol, valueAreaLoIdx, valueAreaHiIdx}` as a pure inline free function. Each bar's volume is distributed *uniformly across the bar's [low, high] range*, normalised against the bar's *full* range — so a partially-clipped bar contributes only `visibleRng / fullRng` of its volume. Matches TradingView / IB convention; avoids the "POC sits at one big bar's close" artefact of pure-typical-price profiles. POC = `argmax(bins.volume)`. Value Area (~70% of total volume) computed by expanding outward from POC, picking whichever side has the larger neighbouring bin (right-bias on ties). `numBins` clamped to `[10, 200]`; degenerate inputs (`priceHi <= priceLo`, mismatched lengths, empty bars) yield empty profile / `pocIdx = -1`.

`ChartWindow::IndicatorSettings::volumeProfile` (default false; per-mode defaults driven by `StylePreset.indVolumeProfile` — Day Trading and Swing ON, others OFF) and `::vpBins` (default 50) drive the histogram. `m_vp` is recomputed every frame inside `DrawVolumeProfile()` from `ImPlot::GetPlotLimits()` Y-range, so panning / zooming re-buckets to the visible price band. `DrawVolumeProfile()` is invoked from `DrawCandleChart()` between `DrawCandlesticks()` and `DrawOverlays()`; renders translucent right-anchored horizontal bars via the plot drawlist (not `PlotBarsH`, so it doesn't interact with the X-axis or auto-fit). Histogram occupies the rightmost ~25% of the plot at the POC; bins scale proportionally against `m_vp.maxVolume`. Three alphas: ~18% normal, ~29% value-area bins, ~43% POC + thin gold POC border. Toolbar `VP` checkbox lives in the Auto: row right after `Setup`; `DrawAutoSettingsPopup()` exposes `VP bins` `InputInt` (10–200). Tests under `[volume-profile]` tag in `tests/test_chart_analysis.cpp` (12 cases / 72 assertions) cover single-bar uniform distribution, POC concentration, out-of-range bars (above + below), partial overlap proportional contribution, empty / mismatched / degenerate input, `numBins` clamping, zero-volume bars skipped, and value-area expansion (synthetic profile [10,20,50,20,10] → POC=4, VA=[3,5]).

## Symbol Search

`src/ui/SymbolSearch.h` — reusable autocomplete widget, no IB API dependency (takes a callback):

```cpp
struct SymbolSearchState {
    std::vector<SymbolResult> results;
    double  debounceEnd = 0.0;  int selected = -1;
    char    lastQuery[33]     = {};
    char    lastConfirmed[33] = {};  // last IB-validated symbol — reverted to on bad input
    char    searchedQuery[33] = {};  // query actually sent to IB (race guard)
    bool    popupOpen = false;  ImGuiID ownerID = 0;
    bool    searching = false;  bool searched = false;
};
bool DrawSymbolInput(const char* label, char* buf, int bufSize,
                     std::function<void(const std::string&)> reqMatchFn,
                     SymbolSearchState& state);
```

- Debounces 300 ms before firing `reqMatchFn`
- Opens tooltip-style popup with up to 10 results; arrow-key + Enter to select
- On empty IB results: reverts `buf` to `lastConfirmed` (prevents non-existent symbols)
- On focus-lost without confirm: reverts `buf` to `lastConfirmed`
- All confirm paths (click, Enter) update `lastConfirmed`
- Returns `true` when a confirmed symbol change occurs
- reqId 8000 (cancel-before-reissue pattern); each window has its own `SymbolSearchState`

Both were previously private statics on `IBKRClient`. Extracting them allows unit testing without linking ibapi-lib.

`IBKRClient::Push()` is **protected** (not private) so test subclasses can inject messages directly:
```cpp
class TestableIBKRClient : public IBKRClient {
public:
    void inject(IBMessage msg) { Push(std::move(msg)); }
};
```

## Order Types & PlaceOrder

`IBKRClient::PlaceOrder(const core::Order& order)` — takes a fully-populated `core::Order` struct.  
The old 9-parameter string-based overload is **gone**. All call sites (TradingWindow, ChartWindow, modify-order) build a `core::Order` and call this.

The contract is built on the caller's thread, before the order is queued for the send thread: a set `spec` → `MakeContractFromSpec`; an empty spec with a futures symbol → `MakeFuturesContract` on the symbol's month or `futuresMonthFor`'s default (no month known → not sent, a code-201 `MsgError` rejects it); otherwise a stock. A FUT ignores `o.exchange` ("SMART" from the chart / Order Book) and stays on its exchange.

`core::OrderType` enum (13 values):
```
Market, Limit, Stop, StopLimit,   // basic
Trail, TrailLimit,                 // trailing stop
MOC, LOC, MTL,                     // market/limit close/to-limit
MIT, LIT,                          // if-touched
Midprice, Relative                 // smart / pegged-to-primary
```

`core::Order` key fields for advanced types:
- `auxPrice` — trigger for MIT/LIT; peg offset for REL; trailing $ amount for TRAIL*
- `trailingPercent` — trailing % (mutually exclusive with auxPrice trail path)
- `trailStopPrice` — initial stop cap for TRAIL / TRAIL LIMIT (0 = let IB compute)
- `lmtPriceOffset` — limit offset from trail stop price for TRAIL LIMIT
- `outsideRth` — allow pre/after-hours fills (was a separate callback param, now on struct)
- `account` — IB account code; stamped from `g_selectedAccount` at submit time in `main.cpp`
- `parentId` — non-zero links an order as an IB-native bracket child of the parent order
- `ocaGroup` / `ocaType` — One-Cancels-All linkage. Siblings sharing the same `ocaGroup` are mutually-OCA; `ocaType=1` is cancel-with-block (most common). Used by ChartWindow's Bracket order to OCA-pair the STP stop-loss and TP take-profit legs submitted on entry fill.
- `holdReason` — informational IB warning when an order is accepted but held (e.g. pre/post-market submission held until RTH open, "Outside RTH attribute ignored"). Distinct from `rejectReason`: the order is still live. Populated in `main.cpp`'s `onError` lambda for a curated warning-code allowlist (399, 404, 2109, 2148, 10311); cleared implicitly once the order transitions to Filled/Cancelled/Rejected. The OrdersWindow status column appends a yellow `HELD` chip; the ChartWindow pending-order overlay renders the leg's dashed line in amber and appends `⚠ HELD` to the row label.

## Bracket Orders (ChartWindow)

ChartWindow's "Bracket" order type (entry LMT + STP stop-loss + optional TP take-profit) is **synthesized client-side**, not submitted as an IB-native bracket-with-`parentId`. The click order is **Entry → STP → TP** (not the more-conventional STP first) so that once the entry leg is locked, the cursor bubbles for the STP and TP placements can show projected $ loss / gain, % move from entry, and live R:R against the locked entry. The flow:

1. User picks `Bracket` from the order-type combo, clicks BUY/SELL → enters chart-click arming.
2. **Click 1** — entry LMT price (stored in `m_firstPrice`; `m_firstPricePlaced=true`). The cursor bubble for this phase shows only estimated cost (`~ $N`) since no risk leg exists yet.
3. **Click 2** — STP stop-loss price (stored in `m_secondPrice`; `m_secondPricePlaced=true`). Side-validated: BUY rejects STP at-or-above entry; SELL rejects STP at-or-below entry. While positioning, the cursor bubble shows ` STOP $X  -$Y (-Z%) ` — projected loss in dollars and percent vs the locked entry.
4. **Click 3** — TP take-profit price; fires the entry LMT and stuffs `PendingBracketStop{symbol, stopSide=opposite, qty, stopPrice, tpPrice}` into `g_pendingBracketStops` keyed by the entry order id. Side-validated: BUY rejects TP at-or-below entry; SELL rejects TP at-or-above entry. The cursor bubble shows ` TP $X  +$Y (+Z%)  R:R W ` — projected gain plus risk:reward computed from the locked entry/STP and the live TP cursor. The locked STP line additionally shows its frozen ` STOP $X  -$Y (-Z%) ` label.
5. On entry fill (`onFillReceived` in main.cpp): the map is consulted. STP and TP are submitted as a pair with shared `ocaGroup = "BRK_<entryId>"` and `ocaType = 1`. IB auto-cancels the survivor when one fills.

`drawArmedLine` accepts optional `pct` and `extra` (free-form trailing string) parameters used to compose the bracket-leg labels: `pct` formats as ` (+%.2f%%)` after the dollar P&L, and `extra` appends a trailing token like `R:R 2.34`. Bubble and right-edge labels share the same composer so they stay consistent.

The `DrawOrderImpactBadge` uses `m_firstPrice` (locked entry) as the fill-price proxy from phase 2 onward, so the position-impact strip below the trade panel reflects the open-position impact at the entry — not a future closing leg's price.

**Partial fills**: the exits are sized to what the entry has filled so far (`NextBracketFillStep`): placed on the first fill, then raised with the same order ids on each later fill, and the pending entry is dropped once the whole entry has filled (or the entry is cancelled / rejected). A size change waits until IB has accepted the exit (`g_bracketExitTargetQty` → `SyncBracketExitQty`, called from `onOpenOrder` / `onOrderStatusChanged`).

`tpPrice == 0.0` in the pending struct is treated as a legacy stop-only bracket — only the STP leg is submitted on fill, with no `ocaGroup`. Reserved for backward compatibility; new bracket orders always include TP.

The confirmation popup (when `Transmit Instantly` is off or Ctrl+click) renders all three legs with computed R:R; the Confirm button fires the entry and the on-fill handler then dispatches STP+TP. Cancel/Escape clears `m_isBracketConfirm` / `m_bracketStopPrice` / `m_bracketTpPrice` and the dual-price phase state.

`core::TimeInForce` keeps `Overnight` so an order read back from IB still shows, but IB retired it on 6 Dec 2026: the lists offer only `core::kSelectableTIFs` (DAY / GTC / IOC / FOK / OPG; the chart DAY / GTC / OPG) and `PlaceOrder` sends an OVERNIGHT order as DAY + Outside RTH. The OVERNIGHT venue is dropped from the routing lists (`RoutableExchange`, main.cpp). IB's EARLY session (20:00-21:00 ET) is `core::Order::includeEarly`, not a TIF: the **Include Early** checkbox (`ui/EarlySession.h`, beside Outside RTH in the Order Book and the chart trade panel, stocks only) is enabled only while `IbSupportsEarly()` (main.cpp: the Gateway's server version is 228+), and `PlaceOrder` sends the flag only then; the Orders Ext RTH column shows `E` / `Y+E`.

`core::OrderStatus` enum: `Pending, Working, PartialFill, Filled, Cancelled, Rejected, PendingCancel`
- `PendingCancel` maps to IB string `"PendingCancel"` and renders as `"CANCELLING"` in the UI
- `onError` handler skips marking `PendingCancel` orders as Rejected (errors 10148/10149 are informational)

`TradingWindow::OnOrderSubmit` callback: `std::function<void(const core::Order&)>`  
`ChartWindow::OnOrderSubmit` callback: `std::function<void(const core::Order&)>` — main.cpp lambda stamps account and calls `PlaceOrder`.

## Connection State Machine

`ConnectionState` enum in `main.cpp`:

| State | Meaning |
|---|---|
| `Disconnected` | Not connected — login screen shown |
| `Connecting` | Initial connect in progress |
| `SelectingAccount` | IB `managedAccounts()` fired, waiting for user to pick an account (multi-account live sessions only) |
| `Connected` | Live session — trading UI shown |
| `LostConnection` | Unexpected drop — trading UI stays alive, DISCONNECTED badge shown, auto-reconnect polling |
| `Error` | Initial connect failed — login screen with error message |

**Connect order**: IB's account list and `nextValidId` come in either order: Gateway sends the list first, TWS after. `onConnectionChanged` uses the pure `NextConnectStep`: with no account known and no list it sets `g_awaitingAccounts` and `onManagedAccounts` carries on through `ContinueAfterConnect`; after `kAwaitAccountsSec` with no list `RenderMainUI` goes on anyway.

**`FinishConnect(bool isReconnect)`** — called once account is known (immediately on single-account, or after modal confirm on multi-account). Calls `ReqAccountUpdates`, `ReqPositions`, `ReqAccountSummary`, `ReqOpenOrders`, `ReqAllOpenOrders`, `ReqExecutions(8001)`. On first connect also creates trading windows and subscribes initial symbols. On reconnect re-subscribes all open chart/trading windows.

**Auto-reconnect** (`StartSilentReconnect()`):
- Polled every frame from main loop when `LostConnection && !g_IBClient`
- Timer: `g_reconnectNextAttempt` (5s interval via `kReconnectIntervalSec`)
- On success (`onConnectionChanged(true)` with `isReconnect=true`): skips `DestroyTradingWindows`/`CreateTradingWindows`, re-subscribes each chart/trading window using `getSymbol()`/`getTimeframe()` accessors
- On failure: schedules next retry in 5s, stays `LostConnection`
- A client is never deleted while its connect worker runs: a connection-lost message that arrives during the attempt (a restarting Gateway accepts and closes the socket) sets `g_connectDropped`, and `PollConnectState` ends the attempt after joining the worker

**After a reconnect**: the new client has none of the old subscriptions. `FinishConnect(true)` calls `ResetPnLSubscriptionState()` so account P&L and `pnlSingle` are requested again by the usual callbacks. `ReqExecutions(8001)` replays today's fills on every (re)connect; `onFillReceived` drops an `execId` it has already processed (`g_seenExecIds`, cleared with the windows, kept across reconnects). `Disconnect()` aborts and joins an in-flight connect worker before deleting the client.

The reconnect branch also re-opens what the old client held for open windows: watchlist quotes (`ResubscribeAll`), the Options Chain's quotes (`ResetQuotesAfterReconnect` + its normal sync) and underlying, the pinned analysis feed; scanner bookkeeping is dropped without cancels. Per-position `pnlSingle` feeds are cancelled when the position goes flat.

**IB connectivity codes** (`ConnectivityActionFor` in `IBKRUtils.h`): 1100 (Gateway lost IB's servers) and 1102 (back, data kept) leave the socket alone and only toast; 1101 (back, data lost) and 1300 (socket port changed) end the connection so the reconnect path re-subscribes everything.

**DISCONNECTED badge**: orange background rect + yellow text, left of account selector in menu bar.

**Account selector** (menu bar, right of DISCONNECTED badge, left of `[LIVE]`/`[PAPER]`): always visible after connect. Single-account: shows account ID as plain text. Multi-account: shows a clickable combo that opens an inline popup to switch accounts (re-calls `FinishConnect`). Globals: `g_managedAccounts` (all accounts from `managedAccounts()` callback), `g_selectedAccount` (active account), `g_pendingReconnect` (deferred reconnect flag used when account modal is shown during reconnect).

**Account values are per account**: `reqAccountSummary` is sent for the group "All", so IB answers with one row per tag for every managed account. `MsgAcctSummary` carries the row's account and `onAccountSummary` (main.cpp) drops rows that aren't `g_selectedAccount`'s; `onAccountValue` does the same for `reqAccountUpdates` rows. Orders are not filtered: the Orders window shows every account's orders with an Account column (index 1; tables `##open2` / `##history2`) and an account filter (`ORD_FILTER_ACCOUNT`, drawn only when orders span 2+ accounts), and a modify re-sends an order under its own `account`. User-given account names live in `g_accountNames` (`ACCT_NAME_<code>` in `app-prefs.cfg`, edited under Settings → Accounts); `AccountLabel(code)` gives "Name (code)" for the menu bar, the selector modal `OrdersWindow::AccountLabel` and `PortfolioWindow::AccountLabel`. The Portfolio's Trade History also lists every account's fills, with an Account column (`core::Fill::account` / `TradeRecord::account` from `execution.acctNumber`) and a filter box that matches symbol or account. `reqPositions` covers every account as well: `core::Position::account` is set by `position` / `updatePortfolio`, and `onPositionData` / `onPortfolioUpdate` skip rows of other accounts, and the account switch clears `g_positions` and the chain's `g_optionPositions` before the new account's rows arrive. Without the filter another account's net liquidation / cash / margin overwrote the Portfolio cards and the NAV curve every few minutes.

## Window Groups & Symbol Sync

`src/core/models/WindowGroup.h` provides:
- `kNumGroups = 10` — number of sync groups (matches `kMaxMultiWin`)
- `GroupState { int id; std::string symbol; }` — active symbol per group (10 slots)
- `WindowPreset` — visibility + group snapshot for all windows
- `DrawGroupPicker(int& groupId, const char* popupId)` — renders the `G1`/`G-` button + popup with G1–G10 options
- Group ids are clamped to `[1, kNumGroups]` in all `Spawn*` functions via `(idx % kNumGroups) + 1`

`BroadcastGroupSymbol(int groupId, const std::string& sym)` in `main.cpp`:
- Guard: `groupId > kNumGroups` upper-bound check prevents out-of-bounds access to `g_groups[]`
- Guard: `g_groupSyncInProgress` prevents re-entrant loops
- For chart entries: calls `win->SetSymbol(sym)` → fires `OnDataRequest` → `ReqChartData`
- For trading entries: calls `ApplyTradingSymbol(te, sym)` — updates display AND re-subscribes IB mkt data + depth
- For news entries: calls `win->SetSymbol(sym)` → switches to Stock tab
- TWS display group sync only covers G1–G4 (IB's fixed limit); G5–G10 are app-local only

Default group assignment: instance N → group `(N % 10) + 1`.
Group picker button (`G1`–`G10` / `G-`) is the leftmost item in every window's toolbar.
`OnDataRequest` callback is suppressed during `FinishConnect` chart-modes restore to prevent cascading group broadcasts during initial load.

## TradingWindow Layout

Three panels with user-draggable splitters:
- **Top-left**: DOM ladder (`DrawOrderBook`) — width controlled by `m_bookWidthRatio` (default 0.54)
- **Top-right**: Order entry (`DrawOrderEntry`) — takes remaining top width
- **Bottom**: Tabbed panel (Open Orders / Execution Log / Time & Sales) — height controlled by `m_topHeightRatio` (default 0.65)

Splitters are 4px `InvisibleButton` widgets; dragging updates the ratio stored on the window instance. Resize cursors (`ResizeEW` / `ResizeNS`) shown on hover.

**Order entry** supports all 13 `OrderType` values. Conditional fields render per type:
- Trail Stop / Trail Limit: $/% toggle (`m_trailByPct`), trailing amount buffer, optional stop cap, lmt offset (Trail Limit only)
- MIT / LIT: trigger price field (reuses `m_stpBuf`)
- Relative: peg offset (`m_offsetBuf`), optional price cap
- Midprice: optional price cap (reuses `m_lmtBuf`)
- MOC / MTL: no price fields

`SubmitOrder()` uses an explicit `kTypeMap[]` array (not an enum cast) to map `m_typeIdx` → `core::OrderType`.

## Order Impact — Side-Intent Badge + PnL Preview

`src/core/services/ChartAnalysis.h` adds two pure helpers used by both `ChartWindow` and `TradingWindow` to surface, before order submission, what the order would do to the user's position and the projected PnL at the prices currently entered:

- `ComputeOrderImpact(posQty, avgCost, commissionPerShare, isBuy, orderQty, fillPrice, multiplier = 1) → OrderImpact` (a future's points x contract size; the average cost stays in points) — determines the side-intent kind (OpenLong/OpenShort, AddToLong/AddToShort, ReduceLong/ReduceShort, CloseLong/CloseShort, FlipToShort/FlipToLong) and computes closing-leg PnL, new position quantity, and (for Open/AddTo paths) the post-fill average cost. `commissionPerShare` is per-share (caller derives it from `totalCommission / |posQty|`).
- `PreviewStopTarget(targetImpact, stopImpact) → StopTargetPreview` — computes the R:R ratio from two `OrderImpact` legs (target fill + stop-out), both of which must be closing-path impacts.

Both windows render an **inline badge** (a colored `BeginChild` strip with `ImGuiChildFlags_Borders`, same pattern as `DrawUnguardedStrip`) showing:
- Open/AddTo paths: `OPEN LONG · 100 sh @ $187.42 · cost ~ $18,742` (blue)
- Reduce/Close paths: `CLOSE LONG · 100 sh · est. PnL +$425.00 (+2.27%)` (green if profit, red if loss)
- Flip paths: `FLIP TO SHORT · close 100 (+$425) → open 50 short @ $187.42` (orange)

When the Phase 12 setup overlay is active, a second line shows target/stop preview with R:R ratio.

Fill-price derivation is per order type:
- Market / MOC / MTL / Midprice → `last` (current price)
- Limit / LOC → `limitPrice`
- Stop → `stopPrice`
- StopLimit → `stopPrice` for the stop leg, `limitPrice` for the fill leg
- Trail / TrailLimit → `last ± trailAmount`
- MIT → `auxPrice`
- LIT → `auxPrice` for trigger, `limitPrice` for fill leg
- Relative → `last ± pegOffset`

In `ChartWindow` the badge renders below the BUY/SELL row when a side is armed. In `TradingWindow` it renders above the submit button and updates live as the user types prices.

## Replay Window (Phase 14)

Plan at `.claude/plans/replay.md`. Multi-instance (up to 10), group-syncable window for replaying historical trading days.

### Files
| Path | Purpose |
|---|---|
| `src/core/models/ReplayData.h` | `TickType`, `HistoricalTick`, `HistoricalDay` PODs |
| `src/core/services/ReplayEngine.h` | Pure-logic engine: `ReplaySession`, `ReplayClock`, `SimulatedAccount`/`SimulatedOrderBook`, `EvaluateBar`/`EvaluateTick` (all 13 OrderTypes), `BarRangeForSession`, `SnapCursorToNearestBar` |
| `src/ui/ChartRender.h` | Shared candlestick rendering (`RenderCandlestickBodies`, `RenderCursorLine`) — used by both `ChartWindow` and `ReplayWindow` |
| `src/ui/DatePicker.h` | Reusable calendar date-picker popup (`DrawDatePicker`) — shared by `WshCalendarWindow` and `ReplayWindow` |
| `src/ui/windows/ReplayWindow.{h,cpp}` | Window with toolbar (date picker, session/TF/speed/mode controls, Load/Play/Step buttons), ImPlot candlestick chart, scrubber, status bar, order entry (Operate mode, 13 types + confirmation popup), bottom tabs (Actual Trades, Sim Orders, Stats, AI Analysis), unguarded-position strip |
| `tests/test_replay.cpp` | 207 cases / 987 assertions under `[replay]` tag |

### Architecture
```
ReplayWindow (UI)  →  OnDataRequest  →  main.cpp  →  ReqHistoricalData (IB)
                    →  OnPaperOrderSubmit  →  SimulatedOrderBook (engine)
                    →  OnCursorMove  →  BroadcastReplayCursor (group sync)

ReplayEngine (pure logic, no I/O)  →  EvaluateBar/Tick  →  SimulatedAccount
```

### ReqId layout (11000–11999)
Per instance N (0–9): base = 11000 + N×100
- bars initial: base + 0
- bars extend: base + 1

### Key patterns
- **Data flow**: `ReqHistoricalData` → `onBarData` routing (reqIds 11000+) → `pendingBars` → `HistoricalDay` → `SetDay()`
- **Engine tick**: Clock always advances in both modes; bar evaluation + fills only in Operate mode
- **Progressive reveal**: Only candles up to `cursorBarIdx` are rendered via `RenderCandlestickBodies`'s `visibleCount` parameter
- **Group-time-sync**: `BroadcastReplayCursor()` with 100ms throttle per group, `g_replayCursorSyncInProgress` guard
- **Persistence**: `~/.config/ibkr-trading-app/replay-windows.cfg` — atomic `.tmp`+`rename`, per-second flush, restore on `FinishConnect`
- **Safety**: `ReplayWindow` holds no `IBKRClient` pointer; all orders go through `OnPaperOrderSubmit` → engine

## Options Chain (Phase 18)

Plan at `.claude/plans/options-chain.md`. Singleton window (`g_OptionsChainWindow`)
showing expirations × strikes for one underlying, with an N-leg order-ticket
**cart** (Phase A of complex strategies). Scope decisions: stocks / ETFs /
cash-settled indexes (see "Index options" below), visible-row streaming,
singleton (no multi-instance). The ticket accumulates up
to `kMaxLegs` (6) legs, each with its own expiry, BUY/SELL and
per-leg ratio; 1 leg = a single OPT order, ≥2 = a BAG combo priced at a signed
net (debit+/credit−). Click a chain bid/ask cell to add a leg, click the same
(strike,right,side) again to toggle it off, or `x` in the cart to drop one. This
covers straddle/strangle/butterfly/condor/iron-condor/iron-butterfly/ratio and,
across expiries, calendars and diagonals, with no new payoff math — `ComputeStrategyMetrics` is already
N-leg. Leg conIds resolve via `kLegConIdBase + legIdx` (Send gated until all
resolve, combos only). **Stock-leg combos (Phase D)**: `TicketLeg.stock` adds
the underlying equity as a leg (100 shares/contract, own BUY/SELL, uses the
already-resolved `m_underlyingConId`) via the
`+Buy 100`/`+Sell 100` buttons on the underlying strip — building covered call /
married put / collar as one BAG. `NetMid` prices per-share (the equity ratio is
normalised by the option multiplier, matching TWS's buy-write net).
`ComputeStrategyMetrics` models the equity leg (a `StrategyLeg` with `stock=true`
whose `ratio` is in shares): its expiry value is linear, `(ratio/multiplier)·S`,
and its slope feeds the unbounded-profit test — so a covered call caps at the
short strike, a married put keeps unbounded upside + defined downside, and a
collar reads defined-risk both sides. The stats strip therefore shows real Max
Profit/Loss for stock combos (the old "Payoff n/a" note is gone). The
"+ Strategy" picker builds the cart from templates. Cash-secured put needs no
stock leg — it's a plain short put (Phase A).

**Index options** (plan `.claude/plans/index-options.md`, IO-1..IO-4): the
underlying can be a cash-settled index (SPX/NDX/RUT/VIX/XSP/…) as well as a
stock/ETF. `m_underlyingSecType` ("STK" / "IND") is **auto-detected** in
`SetSymbol` — the symbol-search pick's `secType` wins (the dropdown returns IND
for indexes), with a known-index fallback list for a typed symbol or a group
broadcast that carries no secType; a dim read-only "IND" toolbar tag reflects
it, persisted as `OPT_UNDERLYING_SECTYPE`. Four things differ from equities:
- **Underlying resolution**: an IND underlying is resolved + streamed via a
  `ContractSpec` on its **native exchange** (main.cpp seed map SPX/VIX/RUT/…→
  CBOE, NDX/NQX→NASDAQ; empty lets IB resolve), not the bare-symbol STK/SMART
  path. `reqSecDefOptParams` sends the real `underlyingSecType` ("IND").
- **Per-expiry trading class**: an index expiry can list two classes on one date
  — SPX (AM-settled monthly) + SPXW (PM-settled weekly), or NDX/NDXP, RUT/RUTW.
  For an index `OnStrikeEnum` keeps *every* class's strikes for display (the
  equity "drop the adjusted TSLA1 class" filter would wrongly hide SPXW) and
  records one class per expiry via `core::services::PreferOptionClass` —
  preferring the weekly (class != symbol), since the AM monthly is untradeable
  0DTE. That chosen class (`m_expiryClass`, read via `ClassForExpiry`) is
  threaded into the subscription (`OnSubscribeOption`), leg-conId resolution
  (`OnReqOptionLegConId` carries a `tradingClass`), and the single-leg order spec
  so a dual-class date routes to the PM contract instead of resolving
  ambiguously. Equities pass an empty class throughout (byte-identical to before)
  — IB resolves the standard class from symbol+expiry+strike+right.
- **No stock legs**: cash-settled — no tradeable share. The `+Buy 100`/`+Sell
  100` strip buttons are omitted for an index, the six stock-inclusive templates
  (covered call / married put / collar / buy-write / conversion / reversal) are
  greyed in the picker, and `AddOrToggleStockLeg` early-returns.
- **Pricing**: `BlackScholesPrice` is European, which is *correct* for index
  options (SPX/NDX/RUT/VIX are European) and only an approximation for American
  equity options — so the analysis-graph theoretical curve is, if anything, more
  accurate here. Multiplier (×100) comes from secDefOptParams as usual.

Futures options (FOP — /ES, /NQ) are deferred to a later phase (different
underlying secType FUT + `futFopExchange` + multipliers).

**Strategy analysis graph** (`ui::StrategyAnalysisWindow`, singleton
`g_StrategyAnalysisWindow`; plan §12): a P&L-at-expiry graph for the staged
cart, opened by the **Analysis** button on the ticket. Holds no `IBKRClient` —
like `ReplayWindow` it renders only from a `StrategyAnalysisWindow::Input`
snapshot that main.cpp pushes each frame while the window is open, built by
`OptionsChainWindow::BuildAnalysisInput` from the same leg vector + net
convention as `RecomputeTicketMetrics`. AG-1 (landed) draws the expiry payoff
line, profit/loss shading, strike gridlines, spot + break-even markers, and the
Max Profit/Loss / EXT / Δ / Θ stats. The shape comes from two shared pure
helpers in `OptionChain.h` — `PayoffAtExpiry(legs, netPrice, multiplier, S)`
(also called by `ComputeStrategyMetrics`, so the graph and the strip can't
drift) and `BreakevensAtExpiry(...)` — both stock-aware. AG-2 (landed) adds the
smooth theoretical "P/L today" curve: `core::services::BlackScholesPrice` (new
`OptionPricing.h`) + `TheoreticalPnL(legs, netPrice, multiplier, S, daysElapsed,
r)` reprice each option leg at its remaining time (`leg.dte − daysElapsed`) using
the per-leg IV carried on `StrategyLeg` (`iv`/`dte`, filled by
`BuildAnalysisInput` from the quote + expiry); stock legs stay linear and at
`daysElapsed ≥ dte` it collapses to `PayoffAtExpiry` (a tested continuity
invariant). A fixed `kRiskFreeRate` stands in for the (absent) rate feed. The
window draws the blue theoretical curve under the orange expiry line with an
"Evaluate at date" day-slider + Today reset. AG-3 (landed) adds a driftless
lognormal terminal model (`LognormalCdf`/`LognormalPdf`/`ProbPayoffAtLeast` in
`OptionChain.h`, sigmaT = mean-leg-IV·√(maxDTE/365), median = spot): a faint
purple probability cone behind the payoff (toggle **Prob**) and **POP** (=
`ProbPayoffAtLeast(level 0)`) + **P50** (= prob of finishing ≥ 50% of a finite
max profit) in the stats strip, both explicitly labelled reference-only
estimates — terminal, not tastytrade's path-dependent Monte-Carlo. Also a hover
crosshair with a Price / P/L-exp / P/L-theo readout box. Open/closed persists as
`ANALYSIS_OPEN` in `app-prefs.cfg`. The analysis graph (AG-1/2/3) is complete;
BP Effect stays out (no margin feed).

**Pinned to a held position**: right-click a Portfolio strategy group or option
leg → **Analyze** pins the window to those legs (`main.cpp` `AnalysisPin`,
`PinAnalysis`/`UnpinAnalysis`). While pinned, `PortfolioWindow::BuildAnalysisInput`
feeds it via the pure `core::services::BuildPositionAnalysis`: legs at their
held signed size, `netPrice` from the positions' cost basis (so P/L is measured
from the real entry), IV backed out of each leg's mark (`ImpliedVolFromPrice`)
and delta/theta from `BlackScholesGreeks`, since IB supplies no greeks for
positions. The underlying streams on reqId 21200 for the spot. The window shows
a "Position: <label> x" header; the x, the ticket's Analysis button, closing the
window, or the position disappearing (after positions load) returns it to the
ticket.

**Position + staged order**: a checkbox on its own line under the pinned
header, **Add the order staged in the Options Chain**
(`StrategyAnalysisWindow::addOrder()`). main.cpp's
`AddChainOrderToAnalysis` builds the chain ticket's input too and, when it is
on the same underlying and multiplier and has a price, merges it with the pure
`core::services::CombineLegSets` (legs concatenated, signed nets added, qty =
gcd of option sizes, multi-expiry when option legs differ in expiry), then
recomputes the metrics. A ticket leg that closes a held leg cancels its payoff,
so the graph shows the P/L a close locks in. When it can't be added the header
shows why (`Input::canAddOrder` / `addOrderNote`).

### Files
| Path | Purpose |
|---|---|
| `src/core/models/OptionData.h` | POD: `OptionContractKey`, `OptionQuote`, `OptionChainMeta`, `VerticalSpread` |
| `src/core/services/OptionChain.h` | Pure logic (no IB/ImGui): chain merge/dedup, ATM/moneyness, strike-range filter, subscription diffing, spread net-price, expected move, VIX-style IVx, strategy payoff metrics |
| `src/ui/windows/OptionsChainWindow.{h,cpp}` | The window: toolbar, mirrored Calls\|Strike\|Puts table, underlying strip, expiry tabs, order ticket + confirm popup, subscription manager |
| `tests/test_option_chain.cpp` | `[options]` tag in tests-core |

### Data flow
```
OptionsChainWindow → OnRequestUnderlying → main.cpp → ReqContractDetails(21001) + ReqMarketData(21002)
                   → OnReqSecDefOptParams → ReqSecDefOptParams(21000)
                   → OnSubscribeOption/OnCancelOption → ReqMarketDataSpec / CancelMarketData (22000–22999)
                   → OnOrderSubmit → PlaceOrder (core::Order with an OPT ContractSpec)
IB callbacks route back: onContractConId(21001) → OnUnderlyingConId; onTickPrice(21002) → OnUnderlyingPrice;
  onSecDefOptParams → OnSecDefOptParams; onTickPrice/Size/OptionComputation/Generic (22000–22999) → OnOption*;
  onTickReqParams (22000–22999) → OnOptionMinTick (per-quote min tick);
  onError(21000) → OnChainError; onError(22000–22999) → OnOptionError.
```

### Order-ticket price safety
- **Tick snapping**: every ticket price — the default (mid / net mid), the
  bid/mid/ask and net-bid/net-ask buttons, a typed value once the field loses
  focus, and a final snap on Send — goes through `SnapToTicket`, which rounds to
  `TicketTick`: the leg's grid from `core::services::OptionTickAt(price,
  minTick, bid, ask)` (penny 0.01 → 0.05 at $3, nickel/dime 0.05 → 0.10; a live
  penny quote above $3 keeps 0.01 for SPY/QQQ/IWM; an unknown minTick - IB can
  omit it, and `IBKRClient::tickReqParams` turns the decoder's DBL_MAX
  placeholder into 0 - is read off the quote: a bid / ask off the nickel grid
  means pennies, otherwise the 0.05/0.10 grid every US class accepts), and for a combo the coarsest option
  leg's tick. Before this, prices rounded to $0.01, which IB rejects with error
  110 on nickel/dime classes such as SPX. A single-leg price that snaps to 0.00
  is refused (a 0.00 sell limit fills at any price).
- **Limit warning**: `CheckLimit` → `core::services::CheckLimitAgainstMarket`
  compares the limit with the natural side (leg ask/bid, or the synthetic net
  ask from `NetBidAsk`) and the ticket + confirm popup show a wrapped warning:
  **Marketable** (at/through the natural — fills now), **FarThrough** (> max(20%
  of the natural, $0.10) past it — likely a typo), or **SignFlip** (a positive
  net on a combo that trades as a credit — pays a debit across the spread).
  Warning only; it doesn't block Send.
- **Stable layout**: the ticket band is always pinned under a loaded chain,
  empty (a one-line hint) until a leg is staged, so the table never takes the
  whole window and the first leg doesn't move it. Nothing in the ticket changes
  height or wrapping as quotes tick. The limit warning (or "waiting for leg quotes") lives in a
  fixed 2-line slot that `kTicketBandHeight` always reserves; the stats strip
  wraps on fixed widths, and bid / mid / ask sit on their own fixed-width line
  under the price, drawn even with no quote ("--"), with ids that don't include
  the live price so a quote tick can't lose a click.
- **Steppers**: Qty and the price have **-** / **+** (`ImGuiItemFlags_ButtonRepeat`).
  The price moves one `TicketTick`, snapped, using the tick below a step-up price
  when going down, and a single leg stays at least one tick. With no default yet
  (market closed, no quote) a step is the user setting the price, as typing is:
  it clears the pending default and starts from the last trade if there is one.
- **Default limit waits for quotes**: the default (mid / net mid) is set only once every leg has a quote (`ApplyDefaultLimitIfReady`, run each frame). A calendar/diagonal leg on another expiry is subscribed only after it's added, so pricing immediately would net the quoted legs alone. Send is disabled while the default is pending; a price the user sets clears it.
- **Margin impact (what-if)**: the confirm popup's **Check margin** button
  (opt-in since 1.5.54) calls `OnWhatIf`;
  main.cpp re-sends the entry with `core::Order::whatIf=true` on a fresh order
  id (`g_whatIfOrderId`, all ids kept in `g_whatIfIds`). IB answers through
  `openOrder`, which `IBKRClient` turns into `MsgWhatIf` → `onWhatIf` →
  `SetWhatIfResult` (margin change / after, commission, warning; unset amounts
  NaN via `ParseMarginAmount`). Errors on that id go to `SetWhatIfError`, never
  to the blotter or toasts; a stray orderStatus for a what-if id is dropped.
- **Stock + 2+ option legs (collar / conversion / reversal)**: one guaranteed
  BAG with the stock in it, priced per share like TWS. (The opt-in "Send in two
  steps" path was removed in 1.5.65 — nothing needed it.) Gateway / TWS 10.45
  crashes in its combo validator on a put and a call on opposite sides at
  different strikes (risk reversal / collar) sent through the API and drops the
  order silently (NO REPLY); 10.50 accepts them (an SPCX collar filled), so
  nothing in the app blocks the shape.
- **Leg open / close tags**: every cart leg and confirm-popup leg is tagged
  open / add / close / flip by `ClassifyLegEffect` against the held position in
  that contract (`HeldFor`), since IB nets a fill against an existing position.
- **Single-leg ratio**: a single option order carries only Qty, so a lone option
  leg's ratio is pinned to 1 (`NormalizeSingleLegRatio`, input hidden) and the
  stats / analysis graph use ratio 1 for it — the numbers describe exactly what
  is sent.
- **Confirm popup**: multi-expiry combos print each leg's expiry, and show "Max
  P/L: multi-expiry" instead of a meaningless single-expiry number (same rule as
  the ticket strip). The synthetic Net bid/ask treats a 0.00 bid as a quote.

### Key design points
- **Contract construction**: options reuse `ContractSpec` + `MakeContractFromSpec`'s
  `secType=="OPT"` branch (SMART routing, strike/right; tradingClass omitted for
  streaming because the chain flattens all listing exchanges into one union and a
  merged class can mismatch a contract — IB resolves the standard class from
  symbol+expiry+strike+right). `core::Order::spec` carries the contract to
  `PlaceOrder`; an empty `spec.secType` keeps the legacy stock path byte-identical.
- **Visible-row streaming**: only strikes in view (± the expected-move core of
  ATM±2) hold a live subscription, capped at `kMaxOptionSubs = 72`. Scroll is
  debounced 250 ms. Every (re)subscribe rotates its reqId via `AllocOptionMktId`
  so stale post-cancel ticks land on a retired id (the Phase 15 contamination
  guard). `DiffSubscriptions` (pure, tested) computes the minimal sub/cancel sets;
  the list is in priority order and over the cap the front of it wins (repeats
  dropped first): staged legs, then the ATM±2 expected-move core, then the rows
  on screen from the middle of the view outward. Any change to the legs
  (`ResolveLegConIds`, Clear) re-runs the sync, so a leg staged off screen gets
  its quote without a scroll.
- **Quote lookup**: `FindQuote` goes through `m_quoteIndex` (contract key → position in `m_quotes`). Quotes are only appended in `SyncSubscriptions` or cleared (`CancelAll`, `ResetQuotesAfterReconnect`); anything that erased from the middle would have to rebuild the index. Option ticks mark the expected move / IVx stale (`m_expectedMoveDirty`) and `Render()` recomputes once per frame.
- **Dead contracts**: IB's flat strikes × flat expiries include combos that don't
  trade and 200 ("no security definition"). `OnOptionError` blacklists a rejected
  key so it is not re-requested each debounce; the status line explains a wall of
  dashes instead of leaving it silent.
- **Derived metrics** (all pure + tested in `OptionChain.h`): expected move is
  tastytrade's straddle weighting (`0.60·straddle + 0.30·strangle1 +
  0.10·strangle2`, `0.85·straddle` fallback), not annualised IV; IVx is Cboe's
  VIX-style variance-swap integral over the OTM wings per expiry, not ATM IV;
  `ComputeStrategyMetrics` gives Max Profit/Loss (with unbounded flags),
  extrinsic, net delta/theta — verified against a real SPX ticket. BP Effect,
  POP, P50 are out of scope (need whatIf plumbing or an unreproducible model —
  see plan §10b).

## Portfolio Strategy Grouping

Plan at `.claude/plans/portfolio-strategy-grouping.md`. `PortfolioWindow` groups
option legs into strategy rows (Vertical / Calendar / Iron Condor / …) via
`core::services::ClassifyStrategies` (`OptionStrategy.h`, pure, `[strategy]`
tests). IB delivers only **net positions** — the original combo linkage is gone
by the time legs reach the portfolio — so grouping has two sources of truth:

- **Heuristic** (fallback): OPT legs are bucketed by underlying and named from
  their shape (leg count / strikes / rights / signs). Any multi-leg grouping is a
  guess (`GroupSource::Inferred`), rendered with a leading `~` + tooltip, because
  six naked legs are indistinguishable from three spreads. `>2`-leg buckets that
  aren't a named 3/4-leg pattern decompose into their constituent verticals; leftover legs with the same right + strike, opposite signs,
  equal size and different expiries pair into a calendar.
- **Authoritative combo links** (`ComboLink{conIds, source}`): when the app itself
  submits a combo it knows the exact legs, so `main.cpp`'s
  `OnOrderSubmit` (Options Chain) calls `PortfolioWindow::RecordComboLink(conIds)`
  with the BAG leg conIds. `ClassifyStrategies(positions, ungrouped, links)`
  resolves each link first: if **every** leg is still a present, non-flat,
  non-ungrouped position (not already claimed), it groups them with certainty
  (`source = Actual`, no `~`, named by the same shape logic), ahead of the
  heuristic. A link is only a **partition** — the label still comes from the
  matched legs. Verification against live positions is the safety net: an
  unfilled / rejected / netted-away combo simply stops matching (self-heals);
  a duplicate link finds its legs already claimed and is a no-op (netted combos
  group once); an explicit link partition is never decomposed. Links that include
  the underlying stock conId (covered call / married put / collar) go through a
  generic namer. A collar is named with its expiry and put / call strikes
  ("SPCX Nov20 145/190 Collar"), a conversion / reversal with its one strike.

**Manual override**: right-click a group → *Ungroup legs* pins those conIds flat
(each becomes a `Manual` single, excluded from pairing and from link matching, so
the user's rejection wins over a link); right-click a pinned leg → *Re-group*
restores it. **Manual merge**: Ctrl+click legs (any rows, flat or nested), then
right-click → *Group N selected legs as strategy* records the conId set in
`m_manualMerges` (`ApplyManualMerge`: drops earlier merges sharing a leg and
un-pins the legs from the ungrouped sets). Merges go to `ClassifyStrategies` as
`GroupSource::Manual` links **before** the combo links, so they claim their legs
first; *Ungroup legs* on a merged group removes the merge rather than pinning
flat.

**Analyze a selection**: Ctrl+click on a strategy row adds all its legs to the
same selection (`m_mergeSel`), or drops them when they're all in it already;
the row's open state is put back so the click doesn't also expand it. The
right-click menu then offers *Analyze N selected legs*
(`AnalyzeSelectionBlocker`: held legs, option / stock only, one underlying,
at least one option), which pins the Strategy Analysis window to those conIds
through the same `OnAnalyze` as a single group. The header label comes from
`SelectionLabel` ("SPX: Butterfly + Vertical (5 legs)"), using the kinds of the
groups drawn last frame (`m_lastGroups`) that are wholly selected.

**Roll**: right-click an option leg / all-option group → *Roll…* sends the
held legs to `OptionsChainWindow::StageRoll`, which (after loading the chain if
needed) fills the cart from the pure `BuildRollPlan`: closing legs + the same
legs on each leg's next expiry, qty = gcd. When a combo is sent, its link
records only the legs that open or add (`OpeningComboLegs`), so a roll's new
legs group with certainty once the closing legs go flat.

**Close**: right-click an option leg or a group → *Close…* sends the held legs
to `OptionsChainWindow::StageClose` (same pending path as a roll,
`m_pendingIsClose`), which fills the cart from the pure `BuildClosePlan`: the
opposite trade per leg, qty = gcd of the option legs. One stock leg may ride
along (covered call / collar / conversion) as the cart's stock leg on the
underlying's conId, ratio = shares per combo. The default limit is the net mid
once every leg is quoted; the user sends through the normal confirm.

**Persistence** (Portfolio block of `singleton-settings.cfg`): `PORT_UNGROUP`
(ungrouped sets), `PORT_MERGE` (manual merges) and `PORT_LINK` (authoritative
links) all persist as
`conId-conId|…`, sharing the pure `core::services::ParseConIdSets` /
`FormatConIdSets(sets, positions, prune)` helpers in `OptionStrategy.h`. The
formatter prunes conIds that are no longer a live, non-flat position, so closed /
expired combos self-clean on save — but **only once IB's positions snapshot is
complete** (`m_positionsLoaded`, set on positionEnd, cleared on account switch).
Until then the sets are saved verbatim; pruning against the empty list that
exists on the first frame after connect would wipe them. Links are additionally kept while
their combo order is still working (`SetWorkingComboLegs`, fed by main.cpp's
`PushWorkingComboLegs` from `g_liveOrders`) and pruned only after IB's
open-order snapshot is complete too (openOrderEnd) — a link is recorded at
submit, so a combo that fills later (even while the app is closed) keeps it.

**Sorting**: the grouped view sorts strategy rows together with singles by the
clicked column (`SortStrategyGroups`), using each group's totals; legs inside a
group keep the per-position sort.

**Row identity**: a strategy row's ImGui ID comes from
`StrategyGroupKey(group, positions)` (sorted leg conIds), never the label — labels
can repeat (two same-expiry "Iron Condor"s), and a shared ID would make the
right-click Ungroup / Protect act on the wrong group.

**Sign-aware naming**: straddle/strangle need same-sign legs (opposite signs are
`Synthetic` / `RiskReversal`), calendar/diagonal need one long + one short, and
an iron condor/butterfly must be long pLo / short pHi / short cLo / long cHi (or
all flipped, "Reverse"), equal size, with `pHi <= cLo` — a box spread is not one. Three legs of one right and expiry sized 1:-2:1 are a butterfly when the wings are equal and a broken-wing butterfly when they aren't ("SPX Oct13 7805/7810/7820 Call Broken Wing Butterfly"). `PORT_GROUP_STRATEGIES` toggles
grouping vs a flat list.

## Option Bracket Orders

Plan at `.claude/plans/options-brackets.md`. Adds a Close-At-Profit (TP) +
Stop-Loss (SL) bracket to option / combo orders (options-only; the stock
ChartWindow bracket is separate). The TP/SL checkboxes are the mode: neither
ticked → a plain order (`OnOrderSubmit`), either/both → a **native IB attached
bracket**.

**Shared widget** `src/ui/BracketChildForm.h` (header-only, no window/IB coupling
— like `DrawGroupPicker` / `DatePicker`):
- `BracketChildState` — the persisted preference (TP/SL enables, `$`/`%` modes,
  percents, SL stop type, TIFs) + the resolved prices.
- `BracketContext` — rebuilt each frame from the entry being protected
  (`entryNetMag` = |net|, `creditStrategy`, multiplier, qty, tick).
- `BracketRecompute(state, ctx)` — in `%` mode derives the price from the percent
  via `core::services::BracketClosePrice`; in `$` mode derives the percent via
  `BracketPctFromPrice`; the SL limit tracks the trigger until overridden.
- `DrawBracketChildForm(state, ctx)` — the two boxes (collapse to a header row
  when off; `$`/`%` toggle, 10/25/50/75 presets, "% from entry" readout, per-child
  TIF, live Est. P/L).
- `BuildBracketChildren(entry, state, extHours, out)` — the closing children: for
  a combo flips every leg's action, for a single leg flips the side; a single-leg
  premium is positive, a flipped combo's net is the opposite sign of the entry
  net; children come out **fresh** (no id / parent / oca / fill state). Outside
  RTH it flags them `outsideRth` and upgrades a plain Stop to Stop-Limit.
- `DrawBracketAttachPopup(...)` — the compact Attach/Protect modal wrapping the
  boxes, with a **Fill outside RTH** checkbox (`BracketChildState::outsideRth`,
  ticked on open when outside regular hours, passed to `BuildBracketChildren`
  as its `extHours`); returns the built children on Send.

**Three call sites, one implementation:**
1. **Entry-time** (`OptionsChainWindow` ticket): the boxes render in the ticket;
   Review & Send builds the children and fires `OnBracketSubmit(entry, children)`.
   main.cpp allocates the entry id, sets each child `parentId = entryId` + a
   shared `OBR_<id>` OCA group (`ocaType=1`), and transmits only the last child so
   IB activates the bracket atomically and holds the children server-side.
2. **Attach to a working order** (right-click the ID cell → *Attach TP / SL…* in
   the Orders window's Open tab or the Order Book's Open Orders tab; a stock, OPT
   or BAG order with no parent of its own): `OnAttachBracket(parentOrderId, children)`
   on both windows goes to main.cpp's `AttachBracketToOrder`, which submits the
   children with `parentId` = the live working order (each child transmits; IB
   holds them until the parent fills), under the parent's account, and shows them
   in both blotters. The shared helpers in `BracketChildForm.h`: `AttachEntryFor`
   turns a stock order into a STK entry priced at its limit (stop for a Stop,
   trigger for MIT; a Market order has no price and can't take one),
   `AttachDefaultsFor` sets the popup's starting TP / SL, `AttachSummary` the
   line describing the order. main.cpp clears a STK child's spec so it goes
   through the plain stock path.
3. **Protect a held position** (`PortfolioWindow` right-click → *Protect (TP /
   SL)…*, a stock position or an all-option one): `PortfolioWindow::BuildProtectEntry`
   synthesizes an OPT (single leg), BAG (group: each leg's opening action, gcd
   combo qty, signed net avg cost) or STK (shares at their per-share average
   cost) entry. For STK, `BracketContext::stock` prices in cents (1/100 cent
   under $1), multiplier 1, with 2 / 5 / 10 / 20 % presets, and main.cpp clears
   the spec so the closers go through the plain stock contract path; `OnProtectPosition(children)` places them as
   standalone OCA closers (`parentId=0`, shared `OPR_` group when ≥2).
   The entry price here is an average cost (commission included), not an
   order price, so the popup passes `costBasisEntry`: close prices snap to the
   0.05 / 0.10 grid every US class accepts (`BracketTickAt`) instead of a tick
   inferred from the entry.

**Child price grid**: every child price is snapped with `BracketTickAt` →
`core::services::BracketCloseTick(entryNetMag, closeMag, costBasisEntry)`. The
tick inferred from the entry (`InferOptTick`) holds near the entry's own price;
a close at or above $3 steps it up (0.01 → 0.05, 0.05 → 0.10) unless the entry
itself sits above $3 off that stepped grid. `BracketContext::tick` is only the
step of the price inputs.

**Persistence**: the `BracketChildState` toggles/modes/percents/type/TIFs persist
as `OPT_BRK_*` in the optionschain block of `singleton-settings.cfg`; child prices
re-derive from each entry's net, so the habit ("TP on at 50% GTC") returns across
restart.

**Orders blotter tree**: `OrdersWindow`'s "Open" tab groups a bracket's entry +
TP/SL under a collapsible node with a **Cancel all** button, keyed by ocaGroup
(`OBR_` entry/attach, `BRK_` chart stock brackets, `OPR_` protect; an `OBR_`/`BRK_`
node also pulls in the live entry parent parsed from the suffix). A node forms
only with ≥2 live members; other orders stay flat, and member rows keep their
inline modify / attach menu.

**Inline modify price ladder**: editing a working order in the Orders "Open"
tab subscribes a quote for it (reqId 8002; a combo's legs on 8003-8008 with
the net synthesized) and floats a ladder of prices under the Price cell. The
box shows only while the price is the field in use (`m_ladderShown`): it hides
when Qty / Aux is clicked or the TIF list opens, since it would cover them.

**Reused order ids**: IB's id sequence can restart lower after a Gateway / TWS
reinstall. `FinishConnect` keeps new ids above the highest id loaded from
`orders-history.cfg`, and a live order whose id matches a history row replaces
that row (`m_fromHistory`) instead of merging into it.

**Order history**: finished orders live in `orders-history-paper.cfg` or `orders-history-live.cfg` (by the login's mode, `g_Login.isLive`, chosen when the history loads at connect; the first run of each mode takes its rows from the old shared `orders-history.cfg` by account code - paper codes start with `D` - and leaves that file in place) for 7 days
(`core::services::OrderHistoryExpired`, applied on load, on save and by a
once-a-minute prune of the running session). The History table is sortable
(newest first by default; ImGui stores the chosen column), and `UPDATED` is
saved as whole seconds - `SetDouble`'s 6 digits would round a timestamp.

**Orders placed outside the app** (TWS, another session): IB reports them with
order id 0 and pushes no updates for them. `IBKRClient::LocalOrderId` gives each
a local negative id by its `permId` and `openOrder` sets `core::Order::external`.
They are view-only — `PlaceOrder` / `CancelOrder` refuse ids <= 0, main.cpp's
`RefuseExternalOrder` toasts on a cancel / change attempt, and the Orders and
Order Book rows show "TWS" / "in TWS" instead of the buttons. main.cpp's
`RefreshOpenOrdersIfDue` re-reads the open orders every 5 s
(`IBKRClient::RefreshOpenOrders`, queued behind pending order sends); at
openOrderEnd an external order the re-read didn't list is dropped from
`g_liveOrders` and both blotters. The re-read also re-delivers the app's own
orders: `onOpenOrder` keeps their first-seen time and hold reason, an order
changed while a re-read is in flight keeps its `g_modifyInFlight` mark
(`g_modifiedDuringRefresh`), and the `[openOrder]` / `[orderStatus]` log lines
print only when they change. External orders are never saved to
`orders-history.cfg`.

**IB news bulletins**: `IBKRClient::ReqNewsBulletins` → `updateNewsBulletin` → `MsgNewsBulletin` → `onNewsBulletin`. `FinishConnect` asks with `allMsgs=true`; main.cpp's handler drops repeats (`g_seenBulletins`, a reconnect replays the day) and calls `NotificationService::NotifySilent` under category `Bulletins` (`enableBulletins`, a Settings checkbox): no sound, so no WAVs exist for `IbBulletin`, and no toast for the first `kBulletinReplaySec` after a connect, when the day's earlier ones arrive. They live in the Notifications window, in memory only. Message Center / FYI notices aren't in the TWS API.

**Order messages with links**: IB's reject and warning text can hold `<br>` tags and web addresses. `ui::DrawMessageCell` (`ui/MessagePopup.h`) replaces the hover tooltip on the Orders reject column and HELD chip, the Order Book's status of a rejected order, and the Notifications body: a click opens a popup with the full text (`core::services::CleanMessageText`), each link (`ExtractLinks`, http / https / www. only) to open with `ImGui::TextLinkOpenURL` or copy, and a Copy message button. `onError` keeps every IB message whole (reject, hold, warning, refused change), with no fixed-size buffer. A toast wraps the clean text to at most 4 lines.

**Pure math** (`core::services`, `[options][bracket]` tests): `BracketClosePrice`
/ `BracketPctFromPrice` / `BracketEstPnL`, validated against the reference ticket
(E=0.06 credit → TP 16.67%=0.05/1.00 cr, SL 33.33%=0.08/2.00 db).

**Live-verified separately** (OB-9, needs an open market): IB accepting combo
STOP orders (TP-only fallback otherwise), the flipped-combo close-net sign,
OCA cancel-survivor, `parentId` on an already-transmitted working combo,
position-protect netting, and the option avg-cost/multiplier convention.

## Bracket After-Hours Guard

When a bracket order (entry LMT + STP stop-loss + TP take-profit) is placed outside regular trading hours (09:30–16:00 ET), IB only evaluates the stop trigger during extended hours when the stop leg itself is marked `outsideRth = true`. Originally we hardcoded the stop leg to `outsideRth = false` on the assumption that "stop conditions only trigger during RTH regardless" — that turned out to be wrong; IB *does* evaluate stop triggers in pre/after-market for stocks that allow ext-hours stops, but only when the flag is set. With it false the order was just parked until the next RTH open, leaving the position effectively unguarded.

**Detection**: `core::BarSession(std::time(nullptr))` checks current session at bracket fire time (both confirmation popup and transmit-instantly paths).

**Behavior outside RTH**:
1. Confirmation popup shows an orange warning: *"IB does not trigger stop orders outside regular trading hours..."*
2. Stop type auto-switches from `STP` to `STP LMT` (`useStopLmt = true` in `core::PendingBracketStop`)
3. Stop limit offset = `stopPrice * 0.001` rounded via `core::services::RoundToTick(raw, 0.01)` to the penny grid (prevents IB error 110)
4. **`outsideRth = true` on the stop leg** — propagated from `PendingBracketStop.outsideRth` in `main.cpp`'s `onFillReceived` bracket handler. Makes the stop eligible to fire pre/post-market for instruments that support it.
5. `outsideRth = true` on the TP leg (limit orders can fill outside RTH)
6. During regular hours — `PendingBracketStop.outsideRth = false`, propagates to both legs unchanged (plain STP / RTH-only TP).

**Caveat**: not every instrument honours `outsideRth = true` on stop orders — futures and some ETFs behave differently from common stocks. When IB still parks the order until RTH open, it sends an informational warning (`error()` code 399/404/2109/2148/10311) that the `holdReason` plumbing surfaces as an amber `HELD` chip in the OrdersWindow and on the chart pending-order overlay (amber dashed line + `⚠ HELD` row tag).

`core::PendingBracketStop` struct moved from `ChartWindow.h` to `core/models/OrderData.h` with 7 fields including `outsideRth` and `useStopLmt` (both default `false`). Unit-tested in `test_models.cpp`.

## Historical Data Safety Net

`core::services::ShouldReplaceHistoricalBars(existingCount, existingSymbol, newSymbol, newCount) → bool` in `ChartAnalysis.h` — pure function used by `ChartWindow::SetHistoricalData` to reject three classes of broken replacement:

1. **Empty completion on existing data** — keepUpToDate reset sends `done=true` with no bars
2. **Symbol mismatch** — stale response from a previous subscription (backstops histId rotation)
3. **Data-loss ratchet** — existing ≥ 50 bars, new ≤ 5 bars → rejected (catches keepUpToDate mid-session resets delivering a 1-bar stub)

Full Catch2 coverage in `test_chart_analysis.cpp` (6 cases / 16 assertions).

## Chart Sub-Plot Splitters

Two draggable splitter bars (same style as TradingWindow's panel splitters) between:
- **Price chart ↔ Volume** — adjusts `m_volumeHeightRatio` (clamped 5%–50%)
- **Volume ↔ RSI** — adjusts `m_rsiHeightRatio` (clamped 5%–40%)

5px `InvisibleButton` with `ImGuiButtonFlags_MouseButtonLeft`, background rect (grey → white-grey on hover/drag), `ImGuiMouseCursor_ResizeNS` cursor. Heights are pre-computed in `DrawCandleChart()` and stored in `m_cachedVolumeH` / `m_cachedRsiH` for consistent sub-plot sizing.

**Legend toggle**: `m_showLegend` checkbox in toolbar (next to "Sessions") — hides the ImPlot legend box without removing indicators. Uses `ImPlotFlags_NoLegend`.

**Auto price scale**: `m_autoY` (toolbar checkbox "Auto", default on, `AUTO_Y` in `chart-settings.cfg`). Before `BeginPlot`, `DrawCandleChart()` sets the linked `m_priceMin` / `m_priceMax` from `core::services::VisiblePriceRange(m_idxs, m_highs, m_lows, m_xMin, m_xMax)` (the visible bars' low / high plus an 8% margin; candles only, not indicators or order lines). While on, the Y axis carries `ImPlotAxisFlags_Lock`, so a drag or wheel in the plot moves through time only. A drag or wheel on the Y axis itself switches it off; a double-click on the Y axis switches it on.

**Space right of the last bar**: `m_rightPadFrac` is the share of the plot width kept empty after the last candle, so the right-edge labels (price tag, setup levels) don't sit on it — `em(140)` over the plot's pixel width, clamped 4%–30%, refreshed each frame in `DrawCandleChart()` after `SetupFinish()` (`ImPlot::GetPlotSize()` ends the setup phase, so calling it earlier makes ImPlot refuse the `Setup*` calls that follow). `RightPadBars()` converts it to bars at the current zoom (at least 1.5); `InitViewRange`, `UpdateLiveBar` and `EnsureTodayBar` use it for `m_xMax`. The `[+]` / `[-]` buttons zoom about the last bar while it is in view, which keeps the share.

**Live ticks and bar windows**: intraday bars come from the keepUpToDate history stream (`UpdateLiveBar`, about every 5 s), and `OnLastPrice` moves the last bar's close / high / low between those updates. A new bar is delivered up to ~5 s after the previous one closes, so `OnLastPrice` drops a tick once the local clock is at or past the last bar's end (`core::services::TickInBar`); otherwise the finished bar keeps a price from the next minute. This also keeps ticks from a hidden session (RTH only, Overnight off) out of the last shown bar.

**Drawing and tick cost**: the candle, volume and session-band loops run over `core::services::VisibleBarRange` (the bars inside the plot's X limits plus a margin), not every loaded bar. A live tick updates the last bar at once but recomputes indicators at most every 250 ms (`RecomputeIndicatorsForTick`; `Render()` does the trailing recompute); every other caller of `ComputeIndicators` is immediate.

**Session hours**: `ChartWindow::SessionOf` / `TradeDayOf` pick the rules by symbol. A stock uses `core::StockBarSession` (IB's 23x5 hours since 6 Dec 2026: weeknight EARLY 20:00-21:00 ET as `Session::Overnight`, pre-market from 21:00 to the open, and IB's weekend 24/7 session Fri 20:00 - Sun 21:00 ET as `Session::Weekend`; `BarSession` for older bars) and a trade date from 20:00 ET, with a Saturday / Sunday date counted as Monday (`TradeDayNumber`); a future uses `BarSession` and 18:00 ET. Shading, the RTH / Overnight filters, VWAP / CVD session starts and the daily pivots all go through them. On a stock the Overnight checkbox and legend read "Early", and a **Weekend** checkbox (`m_showWeekend`, `SHOW_WEEKEND` in `chart-settings.cfg`) shows or hides the weekend bars, shaded purple. The "is it regular hours now" guards (bracket after-hours, attach / protect popups) keep `BarSession`.

**Cursor price line**: at the end of `DrawOverlays()`, a dashed line at the mouse's price with a right-edge price tag while the plot is hovered. Skipped while `m_limitArmed` or `m_dragPendingActive` (those draw their own line).

## TradingWindow DOM — Click-to-Trade, Last-Price Highlight, Legend

**Click-to-trade**: two-sided. In `RowOverlay` (called for every ladder row, L2 and NBBO fallback) the left (Bid) column of any row places a BUY limit at that row's price and the right (Ask) column a SELL limit; each zone is an `InvisibleButton` in its own column with a table-wide unique id, and a green / red hover tint shows the side.

**Last-price highlight**: `m_lastPrice` updated from `OnTick()` and `OnTickByTick()`, cleared on `SetSymbol()`. Any DOM row within ±$0.005 of the last traded price renders in gold with a ` *` suffix.

**Ladder legend**: Compact color-coded legend below the submit button showing:
- Green = Bid depth (resting buy orders)
- Red = Ask depth (resting sell orders)
- Blue = Executed volume (actual trades today)

**Futures health fix**: `OnFuturesTick` now only accepts LAST (field 4) for the displayed price — BID (1) and ASK (2) no longer contaminate the value. `DrawFuturesItem` shows price-only when prevClose hasn't arrived yet, avoiding bogus `+29158.75 (0.00%)` reads.
