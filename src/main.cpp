/**
 * Interactive Brokers Trading Application — Main Entry Point
 *
 * Connects to a running IB Gateway or TWS via the C++ TWS API.
 * Authentication is handled by TWS/Gateway itself; we only need host/port/clientId.
 */

#include <cstdlib>
#include <iostream>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include <cstdint>
#include <chrono>
#include <cstring>
#include <cmath>
#include <array>
#include <unordered_map>
#include <unordered_set>
#include <memory>
#include <filesystem>
#include <deque>
#include <thread>
#include <atomic>

// Platform-specific exe-path discovery (used in the asset-dir resolver).
#if defined(_WIN32)
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #include <windows.h>
    #include <io.h>       // _dup2 / _fileno (RouteOutput)
#elif defined(__APPLE__)
    #include <mach-o/dyld.h>
#endif
#if !defined(_WIN32)
    #include <unistd.h>   // isatty (RouteOutput)
#endif

#define GLFW_INCLUDE_NONE
#define GLFW_INCLUDE_VULKAN
#include <GLFW/glfw3.h>

#include "imgui.h"
#include "imgui_internal.h"   // InputEventsQueue (idle frame cap)
#include "core/services/NumberFormat.h"
#include "implot.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_vulkan.h"

#include "ui/windows/ChartWindow.h"
#include "ui/windows/NewsWindow.h"
#include "ui/windows/TradingWindow.h"
#include "ui/windows/ScannerWindow.h"
#include "ui/windows/PortfolioWindow.h"
#include "ui/windows/OptionsChainWindow.h"
#include "ui/windows/StrategyAnalysisWindow.h"
#include "ui/windows/OrdersWindow.h"
#include "ui/windows/WatchlistWindow.h"
#include "ui/windows/WshCalendarWindow.h"
#include "ui/windows/ReplayWindow.h"
#include "ui/windows/NotificationsWindow.h"
#include "ui/SymbolSearch.h"
#include "ui/FuturesMonths.h"
#include "ui/AppIcon.h"
#include "ui/TradingShortcuts.h"

#include "core/services/IBKRClient.h"
#include "core/services/IBKRUtils.h"
#include "core/services/NotificationService.h"
#include "core/services/state-io.h"
#include "core/services/PriceAlerts.h"
#include "core/services/OrderEdit.h"
#include "core/services/ChartAnalysis.h"   // RSI/EMA/ATR for scanner technicals
#include "core/services/OptionStrategy.h"  // OpeningComboLegs (roll combo links)
#include "core/services/WindowPresets.h"
#include "core/models/WindowGroup.h"
#include "ui/NotificationOverlay.h"

// ============================================================================
// Multi-instance window entry structs
// ============================================================================
struct ChartEntry {
    ui::ChartWindow* win         = nullptr;
    int              histId      = 0;   // reqHistoricalData id
    int              extId       = 0;   // extend-history (pan-left) id
    int              mktId       = 0;   // reqMarketData id (chart ticks)
    int              wshId       = 0;   // reqContractDetails / reqWshEventData id
    bool             wshConIdFired = false;
    // Stream-active flags: a historical request enters "active" when issued
    // and exits when its done=true is dispatched (or a fresh request rotates
    // the id and abandons the old). A late historical bar arriving after the
    // stream ended would otherwise accumulate into pendingBars and trigger a
    // phantom second SetHistoricalData (visible symptom: "everything erased
    // and a single candle appears" when only one such bar got through).
    bool             histStreamActive = false;
    bool             extStreamActive  = false;
    core::BarSeries  pendingBars;
    core::BarSeries  pendingExtBars;
    std::string      bboExchange;       // last bboExchange code from tickReqParams
    bool             wasOpen = true;    // open() seen last frame (SyncWindowStreams)
    // A bare futures root ("/CL") waiting for its default month: the request
    // ReqChartData held back, sent by FinishFuturesMonths.
    bool             awaitFutures = false;
    core::Timeframe  awaitTf      = core::Timeframe::D1;
    bool             awaitUseRTH  = true;
    std::string      awaitDuration;
};

struct TradingEntry {
    ui::TradingWindow* win          = nullptr;
    int                depthId      = 0;   // reqMktDepth id
    int                mktId        = 0;   // reqMarketData id (NBBO ticks)
    int                tickId       = 0;   // reqTickByTickData id (Time & Sales)
    double nbboBid = 0, nbboBidSz = 0;
    double nbboAsk = 0, nbboAskSz = 0;
    double lastTickPrice = 0, lastTickSize = 0;
    double aggPrevPrice = 0;   // previous tape trade, for the CVD tick rule
    int    aggPrevSide  = 0;
    std::string        bboExchange;         // last bboExchange code from tickReqParams
    bool               wasOpen = true;      // open() seen last frame (SyncWindowStreams)
    bool               awaitFutures = false; // streams held until the root's month is known
};

struct ScannerEntry {
    ui::ScannerWindow* win           = nullptr;
    int                scanBase      = 0;   // reqId pool base (scanBase..scanBase+99)
    int                activeScanId  = 0;
    bool               subActive     = false;
    int                mktBase       = 0;   // market-data base for live quotes
    int                histBase      = 0;   // per-symbol daily-bar base for RSI/MACD/ATR
    int                fundBase      = 0;   // per-symbol fundamentals (258) base
    static constexpr int kMktSlots   = 25;   // matches scanner numberOfRows (see ScannerMktBase)
    std::vector<core::ScanResult> pendingResults;
    bool               wasOpen       = true;   // open() seen last frame (SyncWindowStreams)
};

static constexpr int   kMaxMultiWin = 10;   // max instances per window type
static constexpr float kTitleBarH   = 32.0f; // custom title bar height

#ifndef APP_VERSION
#define APP_VERSION "0.0.0-dev"   // fallback when built outside the CMake target
#endif
// Single display string for the whole app — "v1.2.3", from CMakeLists PROJECT_VERSION.
static constexpr const char* kAppVersion = "v" APP_VERSION;
static bool            g_tbDragging = false; // title-bar drag in progress (shared with resize handler)

struct NewsEntry {
    ui::NewsWindow*              win          = nullptr;
    int                          nextArtReqId = 0;
    int                          artEnd       = 0;
    std::unordered_map<int,int>  artReqToItemId;
    std::unordered_map<int,bool> newsConIdFired;
};

struct WatchlistEntry {
    ui::WatchlistWindow* win = nullptr;
};

struct ReplayEntry {
    ui::ReplayWindow* win        = nullptr;
    int               baseReqId  = 0;    // 11000 + idx * 100
    int               histId     = 0;    // baseReqId + 0: reqHistoricalData
    int               extId      = 0;    // baseReqId + 1: extend-history
    core::HistoricalDay day;             // current loaded day
    core::BarSeries     pendingBars;     // accumulating bars from hist fetch
    std::vector<int>    pendingReqIds;   // in-flight IB reqIds
    bool               histActive  = false; // true while a hist fetch is in-flight
    int                lastGroupId = -1;   // for per-frame group-change → dirty detection
    int                lastOpen    = -1;   // same for open/closed (-1 = not seen yet)
};

// ---- Multi-instance containers -----------------------------------------------
static std::vector<ChartEntry>      g_chartEntries;
static std::vector<TradingEntry>    g_tradingEntries;
static std::vector<ScannerEntry>    g_scannerEntries;
static std::vector<NewsEntry>       g_newsEntries;
static std::vector<WatchlistEntry>  g_watchlistEntries;
static std::vector<ReplayEntry>     g_replayEntries;

// Name of the most-recently-applied window preset ("" = none). Persisted as
// LAST_PRESET in app-prefs.cfg, re-applied on app open, and checkmarked in the
// Windows > Presets menu.
static std::string g_activePreset;

// ---- Singleton windows (one each) --------------------------------------------
static ui::PortfolioWindow*    g_PortfolioWindow    = nullptr;
static ui::OptionsChainWindow* g_OptionsChainWindow = nullptr;
static ui::StrategyAnalysisWindow* g_StrategyAnalysisWindow = nullptr;
static ui::OrdersWindow*       g_OrdersWindow       = nullptr;
static ui::WshCalendarWindow*  g_WshCalendarWindow  = nullptr;
static ui::NotificationsWindow* g_NotificationsWindow = nullptr;

// IB API client (created on Connect, deleted on Disconnect)
static core::services::IBKRClient* g_IBClient = nullptr;

// Notifications (created in main(), destroyed before ImGui shutdown).
// Audio init failure (no device, headless CI) leaves the service alive — toasts
// still queue, audio is silenced. All Notify() call sites guard on non-null.
static std::unique_ptr<core::services::NotificationService> g_NotificationService;

// Order ids we just placed locally and haven't yet observed accepted at IB.
// IB sends `onOpenOrder` (status=Working) before `onOrderStatusChanged`, and
// `onOpenOrder` also fires for every existing order on `reqAllOpenOrders`
// (connect/reconnect) — so we can't infer "first acceptance" from status
// alone. Inserted at every PlaceOrder() submission site; consumed on the
// first observation of Working/PartialFill (which then fires the
// OrderWorking / OrderHeld toast); also pruned on terminal status so a
// rejected-on-submit order doesn't leak.
static std::unordered_set<int> g_pendingLocalAccept;

// Previous-close prices keyed by symbol, used to compute change/% for scanner rows.
static std::unordered_map<std::string, double> g_scannerPrevClose;
// Day volume keyed by symbol for scanner rows.
static std::unordered_map<std::string, double> g_scannerVolume;

// Scanner indicator history: per-request bar accumulation + symbol map + a
// per-symbol fetch throttle. Daily bars change once a day, so a symbol fetched
// recently is skipped on the next auto-refresh (its cached RSI/MACD/ATR are
// re-applied window-side). Keyed by the scanner-history reqId (18000+).
static std::unordered_map<int, std::string>            g_scannerHistSym;
static std::unordered_map<int, std::vector<core::Bar>> g_scannerHistBars;
static std::unordered_map<std::string, std::time_t>    g_scannerHistFetched;
static constexpr double kScannerHistCacheSec = 900.0;   // 15 min

// Scanner fundamentals (258) — separate subscriptions (fundReqId → symbol),
// a per-symbol fetch throttle, and a session self-disable set on the first
// "Fundamentals data is not allowed" (10358) so a non-entitled account tries
// once then stays quiet instead of spamming 25 errors per rescan.
static std::unordered_map<int, std::string>         g_scannerFundSym;
static std::unordered_map<std::string, std::time_t> g_scannerFundFetched;
static bool                                         g_scannerFundDisabled = false;
// Wall Street Horizon events aren't enabled for the account (IB error 10276):
// stop asking for the rest of the session instead of once per chart symbol.
static bool                                         g_wshDisabled = false;

// News window (instance 0) open/closed state, persisted in app-prefs.cfg so a
// user who closes the News window doesn't get it reopened on every restart.
// Staged from disk in LoadAppPrefsFromFile, applied to the window in
// FinishConnect after it's spawned, and re-read from the live window (or this
// staged value if the window is already gone) in SaveAppPrefsFile.
static bool                                         g_newsOpenPref        = true;
// News window (instance 0) symbol-sync group. Same staging pattern as the open
// pref — News is multi-instance but only instance 0 is recreated on restart,
// so a single group value covers the restored window. -1 = keep spawn default.
static int                                          g_newsGroupPref       = -1;
// Open/closed state of the windows startup always creates (first Chart /
// Order Book / Scanner / Replay / Watchlist instance, Portfolio, Orders),
// persisted in app-prefs.cfg so a window closed last session stays closed.
// Staged from disk at launch and from the live windows before they're
// destroyed; applied in CreateTradingWindows.
struct WindowOpenPrefs {
    bool chart = true, dom = true, scanner = true, replay = true,
         watchlist = true, portfolio = true, orders = true;
};
static WindowOpenPrefs g_windowOpenPrefs;
// Notifications (history) window open/closed state — a true singleton created
// once in main(). Persisted so opening it survives a restart.
static bool                                         g_notifOpenPref       = false;
// Strategy-analysis graph window open/closed state (singleton, created in
// CreateTradingWindows). Persisted so it survives a restart like the others.
static bool                                         g_analysisOpenPref    = false;

// tickerId → symbol mapping (for routing tick data to windows)
static std::unordered_map<int, std::string> g_tickerSymbols;

static int    g_nextOrderId          = 1;
static std::unordered_map<int, core::PendingBracketStop> g_pendingBracketStops;
static double g_reconnectNextAttempt = 0.0;   // glfwGetTime() of next auto-reconnect try
static constexpr double kReconnectIntervalSec = 5.0;

// Async connect: IB's eConnect() blocks the calling thread through the whole
// TCP connect + API handshake. Running it on the UI thread froze the entire app
// whenever the Gateway was unreachable or held the handshake pending a
// trusted-IP approval. We run it on a worker thread instead and poll the result
// each frame (g_connectResult: -1 idle, 0 pending, 1 ok, 2 failed).
static std::thread       g_connectThread;
static std::atomic<int>  g_connectResult{-1};
static bool              g_connectInFlight    = false;
static bool              g_connectIsReconnect = false;
// Set when the user hits Esc on the login screen during a connect attempt.
// PollConnectState then reaps the worker and cleans up without transitioning to
// Error/Connected, leaving the login form usable again.
static bool              g_connectCancelled   = false;
// Set from onConnectionChanged (a callback dispatched *inside*
// g_IBClient->ProcessMessages()) instead of deleting the client there — the
// object owns the method currently on the stack, so deleting it mid-dispatch is
// a use-after-free. The main loop deletes it after ProcessMessages() returns.
static bool   g_clientDeletePending  = false;
// Reconnect attempts since the connection was lost. The log gets the first
// attempt and then one per minute, not two lines every 5 s.
static int    g_reconnectAttempts    = 0;
static bool ShouldLogReconnect() { return g_reconnectAttempts <= 1 || g_reconnectAttempts % 12 == 0; }
// IB error 354 (no market-data subscription) arrives once per refused contract,
// so a chain load can bring dozens; it is toasted once per session.
static bool   g_toasted354           = false;
// A connection-lost message arrived for a client whose connect worker is still
// running: the attempt has failed, but the client must outlive the worker.
static bool   g_connectDropped       = false;

// ---- Settings ---------------------------------------------------------------
// Text size in pixels. The font is loaded at kFontPxBase; every other size is
// that font scaled (ImGui renders glyphs at the scaled size, so text stays sharp).
static constexpr int kFontPxBase = 14;
static constexpr int kFontPxMin  = 10;
static constexpr int kFontPxMax  = 24;
static constexpr int kFontPxPresets[] = { 12, 14, 21 };   // Small / Medium / Large
static int      g_fontPx       = kFontPxBase;
static bool     g_settingsOpen = false;

// Default trading style applied to every newly-spawned ChartWindow. Restored
// from app-prefs.cfg at startup; user changes it via Settings → "Default
// trading style for new charts". Existing charts keep their own style
// (persisted via chart-modes.cfg) — this only affects fresh spawns.
static core::services::TradingStyle g_defaultTradingStyle =
    core::services::TradingStyle::Swing;

static ImGuiStyle      g_baseStyle;   // saved after initial style setup; used to re-scale cleanly

// ---- Main OS-window geometry persistence -----------------------------------
// imgui.ini persists the *inner* ImGui windows but not the borderless GLFW
// host window's position/size — those are restored here from app-prefs.cfg so
// the terminal reopens where the user left it. g_haveSavedWindowGeometry is
// set by LoadAppPrefsFromFile when a saved geometry is present.
static bool g_haveSavedWindowGeometry = false;
static int  g_savedWinX = 0, g_savedWinY = 0, g_savedWinW = 0, g_savedWinH = 0;

// ---- Window groups (10 slots; index 0 = group id 1) ------------------------
static std::array<core::GroupState, core::kNumGroups> g_groups;
// Guard against re-entrant group broadcasts when SetSymbol() re-fires callbacks.
static bool g_groupSyncInProgress = false;
static bool g_replayCursorSyncInProgress = false;

// Live orders for chart overlay (orderId → Order; refreshed on every status change)
static std::unordered_map<int, core::Order> g_liveOrders;

// Per-symbol positions and commissions for the chart P&L strip
static std::unordered_map<std::string, core::Position> g_positions;
// g_positions is keyed by symbol and feeds the chart / DOM position strips and
// the unguarded-stop guard, which all mean the underlying itself. Option legs
// share the underlying's symbol, so they stay out (they live, conId-keyed, in
// g_optionPositions) — otherwise a SPY option leg overwrote the SPY entry and
// showed up as "SPY 1 sh @ $552.62" (its per-contract cost).
static bool IsSymbolLevelPosition(const core::Position& p) {
    return p.assetClass != "OPT" && p.assetClass != "FOP" && p.assetClass != "BAG";
}
// A position as g_positions keeps it: a future under the app's name ("/ES
// 202612" - IB's "ES" is a stock ticker) with its average cost in points, the
// unit of the chart's and Order Book's prices (IB reports it per contract).
static core::Position SymbolLevelPosition(const core::Position& pos) {
    core::Position p = pos;
    if (pos.assetClass == "FUT") {
        const std::string app = core::services::FuturesContractSymbol(
            pos.symbol, pos.localSymbol, pos.tradingClass, pos.expiry);
        if (!app.empty()) p.symbol = app;
        const double mult = std::atof(pos.multiplier.c_str());
        if (mult > 0.0) p.avgCost = pos.avgCost / mult;
    }
    return p;
}
static std::unordered_map<std::string, double>          g_symbolCommissions;
// execIds already processed this session: reqExecutions replays today's fills on
// every (re)connect and each must be counted once.
static std::unordered_set<std::string>                  g_seenExecIds;
// Shares filled per order id, summed from executions (cleared with the above).
// The partial-fill toast reads this, not Order::filledQty: that one comes from
// orderStatus, which can arrive before or after the execution it already
// counts, so adding the execution to it counted the fill twice.
static std::unordered_map<int, double>                  g_execFilledQty;

// Held option positions keyed by conId (option legs share an underlying symbol,
// so a symbol key would collide — must key by the unique contract id). Feeds the
// Options Chain window's per-strike held-qty pills (Phase 2).
static std::unordered_map<long, core::Position> g_optionPositions;
// Order id of the in-flight what-if check (options confirm popup); -1 = none.
static int g_whatIfOrderId = -1;
// Every what-if id ever sent: a stray orderStatus for one must not create a
// blotter row (OrdersWindow makes a skeleton for unknown ids).
static std::unordered_set<int> g_whatIfIds;

// Leg conIds of a combo to record as its Portfolio link: the legs that open or
// add. Legs that close a held position (a roll's first half) are left out —
// they go flat on fill, and a link whose legs aren't all held never matches.
static std::vector<long> ComboLinkLegs(const core::Order& o) {
    std::vector<std::pair<long, bool>> legs;
    const bool sold = o.side == core::OrderSide::Sell;
    for (const auto& cl : o.spec.comboLegs)
        legs.emplace_back(cl.conId, (cl.action == "BUY") != sold);
    std::unordered_map<long, double> held;
    for (const auto& [cid, p] : g_optionPositions) held[cid] = p.quantity;
    return core::services::OpeningComboLegs(legs, held);
}
static void PushOptionPositionsToChain();

// Smart components cache: bboExchange code → routing destinations
// Populated by onSmartComponents; shared across all TradingWindow instances.
static std::unordered_map<std::string, std::vector<core::SmartRoute>> g_smartComponents;
// IB discontinued the OVERNIGHT venue on 6 Dec 2026: an order sent straight to
// it is rejected, and SMART covers the night session. Keep it off the routing
// lists IB's smart components still name it in.
static bool RoutableExchange(const std::string& exch) { return exch != "OVERNIGHT"; }

// symbol → conId mapping populated from contractDetails callbacks.
// Used by the IB display-group outbound sync to build contractInfo strings.
static std::unordered_map<std::string, long> g_symbolConIds;

// IB TWS Display Group sync toggle and subscription state.
static bool g_twsGroupSync = false;   // user-controlled in Settings panel

// Multi-account state
static std::vector<std::string>         g_managedAccounts;     // all accounts from managedAccounts()
static std::string                      g_selectedAccount;     // currently active account
// The user's own names for accounts (Settings -> Accounts), kept in
// app-prefs.cfg as ACCT_NAME_<code>.
static std::unordered_map<std::string, std::string> g_accountNames;

// An account as shown in the UI: "Name (code)", or the bare code when unnamed.
static std::string AccountLabel(const std::string& code) {
    auto it = g_accountNames.find(code);
    if (it == g_accountNames.end() || it->second.empty()) return code;
    return it->second + " (" + code + ")";
}
static bool                             g_pendingReconnect = false; // deferred reconnect flag
static bool                             g_awaitingAccounts = false; // connected, account list not here yet
static double                           g_awaitingAccountsUntil = 0.0;
static constexpr double                 kAwaitAccountsSec = 5.0;

// News providers entitled to this account, populated once after FinishConnect
// via reqNewsProviders → onNewsProviders. Used as the '+'-joined provider
// argument to reqHistoricalNews so we don't ask IB for unsubscribed providers.
// (Joined with ':' IB took the whole list as one provider name and answered
// 321 / 502 "Not subscribed for 'BRFUPDN:...' provider".)
// Empty = either not yet received or this account has no news entitlements;
// in that state historical-news requests are suppressed.
static std::vector<std::pair<std::string, std::string>> g_newsProvidersList;
static std::string                      g_entitledNewsProviders;

// User-disabled provider codes. The Settings panel writes this set; the
// rebuilt g_entitledNewsProviders excludes everything in here. Persisted to
// ~/.config/ibkr-trading-app/news-providers.cfg (one disabled code per line).
static std::unordered_set<std::string>  g_disabledNewsProviders;

// Real-time P&L subscription state
static bool                             g_pnlSubscribed = false;
static std::unordered_map<long, int>    g_pnlSingleConIds;     // conId → reqId
static int                              g_pnlSingleNextReqId = 9001;
static std::unordered_map<int, std::string> g_pnlReqIdToSymbol; // reqId → symbol
static std::unordered_map<int, long>        g_pnlReqIdToConId;  // reqId → conId (per option leg)

// Next free per-position P&L reqId in 9001-9999, wrapping, skipping ids still
// in use. 0 when the whole range is taken. (Running past 9999 would land in the
// chart quote pool.)
static int AllocPnLSingleReqId() {
    for (int tries = 0; tries < 999; ++tries) {
        int rid = g_pnlSingleNextReqId;
        g_pnlSingleNextReqId = (rid >= 9999) ? 9001 : rid + 1;
        if (rid >= 9001 && rid <= 9999 && !g_pnlReqIdToSymbol.count(rid)) return rid;
    }
    return 0;
}

// A position went flat: end its P&L subscription and forget its ids.
static void StopPnLSingle(long conId) {
    auto it = g_pnlSingleConIds.find(conId);
    if (it == g_pnlSingleConIds.end()) return;
    if (g_IBClient) g_IBClient->CancelPnLSingle(it->second);
    g_pnlReqIdToSymbol.erase(it->second);
    g_pnlReqIdToConId.erase(it->second);
    g_pnlSingleConIds.erase(it);
}

static bool IsTerminalOrderStatus(core::OrderStatus s) {
    return s == core::OrderStatus::Filled   ||
           s == core::OrderStatus::Cancelled ||
           s == core::OrderStatus::Rejected;
}

// Push pending order lines for a specific chart window (matched by symbol)
static void UpdateChartPendingOrders(ui::ChartWindow* win) {
    if (!win) return;
    const std::string sym = ui::FuturesKey(win->getSymbol());
    std::vector<ui::ChartWindow::PendingOrderLine> lines;
    for (const auto& [id, o] : g_liveOrders) {
        if (ui::FuturesKey(o.symbol) != sym) continue;
        if (IsTerminalOrderStatus(o.status)) continue;
        ui::ChartWindow::PendingOrderLine ln;
        ln.orderId    = id;
        ln.isBuy      = (o.side == core::OrderSide::Buy);
        ln.qty        = o.quantity;
        ln.holdReason = o.holdReason;
        if (o.type == core::OrderType::StopLimit) {
            ln.price     = o.stopPrice;
            ln.auxPrice  = o.limitPrice;
            ln.orderType = "STP LMT";
        } else if (o.type == core::OrderType::LIT) {
            ln.price     = o.auxPrice;    // trigger price — drawn as main leg
            ln.auxPrice  = o.limitPrice;  // limit price — drawn as aux leg
            ln.orderType = "LIT";
        } else if (o.type == core::OrderType::Stop) {
            ln.price     = o.stopPrice;
            ln.orderType = "STP";
        } else if (o.type == core::OrderType::Limit) {
            ln.price     = o.limitPrice;
            ln.orderType = "LMT";
        } else if (o.type == core::OrderType::LOC) {
            ln.price     = o.limitPrice;
            ln.orderType = "LOC";
        } else if (o.type == core::OrderType::MIT) {
            ln.price     = o.auxPrice;
            ln.orderType = "MIT";
        } else {
            continue;
        }
        if (ln.price <= 0.0) continue;
        lines.push_back(ln);
    }
    win->SetPendingOrders(lines);
}

static void UpdateAllChartPendingOrders() {
    for (auto& e : g_chartEntries) UpdateChartPendingOrders(e.win);
}

// Fire OrderWorking or OrderHeld toast the first time a locally-placed order
// is observed accepted (status Working or PartialFill). Idempotent: removes
// the id from g_pendingLocalAccept so subsequent observations stay quiet.
// Safe to call from both onOpenOrder and onOrderStatusChanged — whichever
// arrives first wins, the other becomes a no-op.
// Chart bracket exits whose size must follow the entry's fills: order id ->
// the quantity it should have. Sent as an in-place change once IB has accepted
// the exit (a change sent before that is refused with 103).
static std::unordered_map<int, double> g_bracketExitTargetQty;
static void SyncBracketExitQty(int orderId);

static void MaybeNotifyOrderAccepted(int orderId) {
    if (!g_NotificationService) return;
    auto pit = g_pendingLocalAccept.find(orderId);
    if (pit == g_pendingLocalAccept.end()) return;
    auto it = g_liveOrders.find(orderId);
    if (it == g_liveOrders.end()) return;
    const core::OrderStatus s = it->second.status;
    if (s != core::OrderStatus::Working && s != core::OrderStatus::PartialFill)
        return;
    const auto& o = it->second;
    const bool isHeld = !o.holdReason.empty();
    std::string body;
    if (isHeld) {
        body = o.symbol + " " + core::OrderTypeStr(o.type) + " — " + o.holdReason;
    } else {
        char live[160];
        std::snprintf(live, sizeof(live), "%s %s %g @ live",
                      o.symbol.c_str(), core::OrderTypeStr(o.type), o.quantity);
        body = live;
    }
    g_NotificationService->Notify(
        isHeld ? core::services::NotificationSeverity::Warning
               : core::services::NotificationSeverity::Info,
        core::services::NotificationCategory::Orders,
        isHeld ? core::services::NotificationEvent::OrderHeld
               : core::services::NotificationEvent::OrderWorking,
        isHeld ? "Order held" : "Order working", body);
    g_pendingLocalAccept.erase(pit);
}

// Push position info for a specific chart window (matched by symbol)
static void UpdateChartPosition(ui::ChartWindow* win) {
    if (!win) return;
    const std::string sym = win->getSymbol();
    ui::ChartWindow::PositionInfo info;
    auto it = g_positions.find(ui::FuturesKey(sym));
    if (it != g_positions.end() && std::abs(it->second.quantity) > 1e-9) {
        info.hasPosition = true;
        info.qty         = it->second.quantity;
        info.avgCost     = it->second.avgCost;
        info.lastPrice   = it->second.marketPrice;
        info.unrealPnL   = it->second.unrealizedPnL;
        info.dailyPnL    = it->second.dailyPnL;
        auto cit = g_symbolCommissions.find(ui::FuturesKey(sym));
        info.commission  = (cit != g_symbolCommissions.end()) ? cit->second : 0.0;
    }
    win->SetPosition(info);
}

static void UpdateAllChartPositions() {
    for (auto& e : g_chartEntries) UpdateChartPosition(e.win);
}

// External linkage: ChartWindow.cpp forward-declares this and calls it from
// ComputeSetupPlan() to size the suggested entry. Returns 0.0 before the first
// accountSummary() callback fires (or when no portfolio window is alive); the
// share-count helper treats 0 as "size unknown" and skips the share field.
double GetSelectedAccountEquity() {
    if (!g_PortfolioWindow) return 0.0;
    return g_PortfolioWindow->netLiquidation();
}

// External linkage: ui/EarlySession.h declares it for the Include Early
// checkbox (Order Book, chart trade panel).
bool IbSupportsEarly() {
    return g_IBClient && g_IBClient->SupportsIncludeEarly();
}

// ----------------------------------------------------------------------------
// Unguarded-position guard — Task C
//
// An "unguarded position" is one with non-zero quantity that has NO active
// protective Stop / StopLimit / Trail / TrailLimit order on the same symbol
// covering the position quantity. When any such position is detected the
// matching ChartWindow + TradingWindow show a yellow warning strip with a
// one-click "Place stop" button.
//
// `g_unguarded` is recomputed on every position/order callback (cheap O(N×M)
// walk, no IB calls). The actual stop *price* is filled in once per frame by
// PushUnguardedHintsToWindows() because it depends on the chart instance's
// auto-detected S/R levels.
// ----------------------------------------------------------------------------
struct UnguardedPosition {
    std::string symbol;
    long        conId   = 0;
    double      qty     = 0.0;       // signed
    double      avgCost = 0.0;
};
static std::vector<UnguardedPosition> g_unguarded;

// Push the current unguarded list to all chart/trading windows, computing each
// chart's protective-stop suggestion from its own auto-detected S/R. Called
// once per frame from RenderTradingUI() right before window Render() calls.
//
// For each ChartWindow / TradingWindow, exactly one matching unguarded symbol
// produces an `active=true` hint; everything else gets `active=false` so
// stale strips clear automatically. If a chart instance hasn't run
// auto-analysis yet (no S/R, no ATR) we still send `active=true` with stop=0,
// but the strip self-suppresses on `stopTrig <= 0`.
static void PushUnguardedHintsToWindows();

// Symbol-set of unguarded positions from the previous Recompute, so we can
// fire a "position unprotected" notification on transition into the unguarded
// set (and stay quiet for held conditions).
static std::vector<std::string> g_lastUnguardedSymbols;

// Tell the Portfolio which leg conIds belong to combo orders still working, so
// the combo link recorded at submit isn't pruned before the order fills.
// Cash-settled indexes and their native exchange (SMART does not resolve an
// index); used to stream an IND underlying. Empty exchange = let IB resolve.
static const std::unordered_map<std::string, std::string>& IndexExchanges() {
    return core::services::KnownIndexExchanges();
}

// Strategy Analysis pinned to held Portfolio legs (right-click -> Analyze).
// While pinned the window shows those positions instead of the Options Chain
// ticket, with the underlying streamed on its own reqId for the spot.
struct AnalysisPin {
    bool              active = false;
    std::string       symbol, label;
    std::vector<long> conIds;
    double            bid = 0.0, ask = 0.0, last = 0.0, close = 0.0;
    double spot() const {
        if (last > 0.0) return last;
        if (bid > 0.0 && ask > 0.0) return 0.5 * (bid + ask);
        return close;
    }
};
static AnalysisPin g_analysisPin;
constexpr int kAnalysisUnderlyingReqId = 21200;

// The chain's underlying feed (reqId 21002) is re-subscribed only when its
// chain loads, so after a symbol change it can still carry the old symbol's
// quote. Its ticks count only while it is for the symbol the chain shows.
static bool ChainUnderlyingFeedCurrent() {
    if (!g_OptionsChainWindow) return false;
    auto it = g_tickerSymbols.find(ui::OptionsChainWindow::kUnderlyingMktId);
    return it != g_tickerSymbols.end() && it->second == g_OptionsChainWindow->symbol();
}

static void UnpinAnalysis() {
    if (g_analysisPin.active && g_IBClient)
        g_IBClient->CancelMarketData(kAnalysisUnderlyingReqId);
    g_analysisPin = AnalysisPin{};
}

// "+ Order ticket" on a pinned position: add the Options Chain's staged order
// so the graph shows the position as it would be after the order fills.
static void AddChainOrderToAnalysis(ui::StrategyAnalysisWindow::Input& in) {
    ui::StrategyAnalysisWindow::Input t;
    if (g_OptionsChainWindow) g_OptionsChainWindow->BuildAnalysisInput(t);
    if (!t.valid)                    in.addOrderNote = "no order staged in the Options Chain";
    else if (t.symbol != in.symbol)  in.addOrderNote = "the staged order is on " + t.symbol;
    else if (std::fabs(t.multiplier - in.multiplier) > 1e-9)
                                     in.addOrderNote = "different contract multiplier";
    else if (t.netPrice == 0.0)      in.addOrderNote = "the order has no price yet";
    else                             in.canAddOrder = true;
    if (!in.canAddOrder || !g_StrategyAnalysisWindow ||
        !g_StrategyAnalysisWindow->addOrder())
        return;

    const auto c = core::services::CombineLegSets(in.legs, in.netPrice, t.legs, t.netPrice);
    in.legs        = c.legs;
    in.netPrice    = c.netPrice;
    in.qty         = c.qty;
    in.multiExpiry = c.multiExpiry;
    in.strikes.insert(in.strikes.end(), t.strikes.begin(), t.strikes.end());
    std::sort(in.strikes.begin(), in.strikes.end());
    in.strikes.erase(std::unique(in.strikes.begin(), in.strikes.end()), in.strikes.end());
    if (in.spot <= 0.0) in.spot = t.spot;
    in.metrics = core::services::ComputeStrategyMetrics(in.legs, in.netPrice,
                                                        in.multiplier, in.spot);
    in.pinnedLabel += " + order";
    in.summary = in.symbol + " · position + staged order (" + t.summary + ")";
}

// The pinned position's underlying quote (reqId kAnalysisUnderlyingReqId).
static void ReqAnalysisUnderlying(const std::string& symbol) {
    if (g_IBClient && g_IBClient->IsConnected() && !symbol.empty()) {
        auto it = IndexExchanges().find(symbol);
        if (it != IndexExchanges().end()) {
            core::ContractSpec spec;
            spec.symbol   = symbol;
            spec.secType  = "IND";
            spec.currency = "USD";
            spec.exchange = it->second;
            g_IBClient->ReqMarketDataSpec(kAnalysisUnderlyingReqId, spec, "");
        } else {
            g_IBClient->ReqMarketData(kAnalysisUnderlyingReqId, symbol, "");
        }
    }
}

// The chain's underlying quote alone (reqId kUnderlyingMktId), for a reconnect:
// the contract details and the chain itself are already loaded.
static void ReqChainUnderlyingQuote(const std::string& sym, const std::string& secType) {
    if (!g_IBClient || !g_IBClient->IsConnected() || sym.empty()) return;
    g_tickerSymbols[ui::OptionsChainWindow::kUnderlyingMktId] = sym;
    if (secType == "IND") {
        core::ContractSpec spec;
        spec.symbol   = sym;
        spec.secType  = "IND";
        spec.currency = "USD";
        auto it = IndexExchanges().find(sym);
        if (it != IndexExchanges().end()) spec.exchange = it->second;
        g_IBClient->ReqMarketDataSpec(ui::OptionsChainWindow::kUnderlyingMktId, spec, "");
    } else {
        g_IBClient->ReqMarketData(ui::OptionsChainWindow::kUnderlyingMktId, sym, "");
    }
}

static void PinAnalysis(const std::vector<long>& conIds, const std::string& label,
                        const std::string& symbol) {
    UnpinAnalysis();
    g_analysisPin.active = true;
    g_analysisPin.conIds = conIds;
    g_analysisPin.label  = label;
    g_analysisPin.symbol = symbol;
    ReqAnalysisUnderlying(symbol);
    if (g_StrategyAnalysisWindow) g_StrategyAnalysisWindow->open() = true;
}

// ── Price alerts ─────────────────────────────────────────────────────────────
// Set on a chart, kept per symbol and shared by every chart, saved in
// price-alerts.cfg. Each symbol with an alert streams on its own reqId
// (23000-23999, rotating) so an alert fires whether or not a chart shows it.
// They are checked in the app, so they only fire while it runs and is connected.
static std::vector<core::services::PriceAlert>  g_priceAlerts;
static int                                      g_nextAlertId = 1;
static std::unordered_map<std::string, int>     g_alertFeedIds;    // symbol -> reqId
static std::unordered_map<int, std::string>     g_alertFeedSyms;   // reqId -> symbol
static std::unordered_map<std::string, double>  g_alertLast;       // symbol -> last price
static bool                                     g_alertsOpen = false;   // Alerts window
static constexpr int kAlertFeedBase = 23000, kAlertFeedCount = 1000;

static int AllocAlertFeedId() {
    static int next = kAlertFeedBase;
    return core::services::NextRotatingId(next, kAlertFeedBase,
                                          kAlertFeedBase + kAlertFeedCount - 1,
                                          [](int id) { return g_alertFeedSyms.count(id) > 0; });
}

static void SavePriceAlertsFile() {
    const std::string path = core::services::ConfigFilePath("price-alerts.cfg");
    if (path.empty()) return;
    if (!core::services::AtomicWriteText(path, core::services::FormatPriceAlerts(g_priceAlerts)))
        std::fprintf(stderr, "[alerts] could not save %s\n", path.c_str());
}

static void LoadPriceAlertsFromFile() {
    const std::string path = core::services::ConfigFilePath("price-alerts.cfg");
    if (path.empty()) return;
    bool exists = false;
    std::string text = core::services::ReadTextFile(path, &exists);
    if (!exists) return;
    g_priceAlerts = core::services::ParsePriceAlerts(text);
    g_nextAlertId = (int)g_priceAlerts.size() + 1;
}

// Subscribe a feed for every symbol with an alert, cancel the rest.
static void SyncAlertFeeds() {
    std::unordered_set<std::string> wanted;
    for (const auto& a : g_priceAlerts) wanted.insert(a.symbol);
    for (auto it = g_alertFeedIds.begin(); it != g_alertFeedIds.end();) {
        if (wanted.count(it->first)) { ++it; continue; }
        if (g_IBClient) g_IBClient->CancelMarketData(it->second);
        g_alertFeedSyms.erase(it->second);
        g_alertLast.erase(it->first);
        it = g_alertFeedIds.erase(it);
    }
    if (!g_IBClient || !g_IBClient->IsConnected()) return;
    for (const auto& sym : wanted) {
        if (g_alertFeedIds.count(sym)) continue;
        int id = AllocAlertFeedId();
        g_alertFeedIds[sym] = id;
        g_alertFeedSyms[id] = sym;
        g_IBClient->ReqMarketData(id, sym, "");
    }
}

// After a (re)connect: the old subscriptions are gone or stale, so start over.
static void RestartAlertFeeds() {
    if (g_IBClient)
        for (const auto& [sym, id] : g_alertFeedIds) g_IBClient->CancelMarketData(id);
    g_alertFeedIds.clear();
    g_alertFeedSyms.clear();
    g_alertLast.clear();
    SyncAlertFeeds();
}

static void AddPriceAlert(const std::string& sym, double price, double last) {
    if (sym.empty() || price <= 0.0) return;
    auto lt = g_alertLast.find(sym);
    if (lt != g_alertLast.end() && lt->second > 0.0) last = lt->second;
    core::services::PriceAlert a;
    a.id     = g_nextAlertId++;
    a.symbol = sym;
    a.price  = price;
    a.above  = core::services::AlertIsAbove(price, last);
    g_priceAlerts.push_back(a);
    SavePriceAlertsFile();
    SyncAlertFeeds();
}

static void MovePriceAlert(int id, double price, double last) {
    for (auto& a : g_priceAlerts) {
        if (a.id != id) continue;
        auto lt = g_alertLast.find(a.symbol);
        if (lt != g_alertLast.end() && lt->second > 0.0) last = lt->second;
        a.price = price;
        a.above = core::services::AlertIsAbove(price, last);
        SavePriceAlertsFile();
        return;
    }
}

static void DeletePriceAlert(int id) {
    auto it = std::find_if(g_priceAlerts.begin(), g_priceAlerts.end(),
                           [&](const auto& a) { return a.id == id; });
    if (it == g_priceAlerts.end()) return;
    g_priceAlerts.erase(it);
    SavePriceAlertsFile();
    SyncAlertFeeds();
}

static void ClearPriceAlerts(const std::string& sym) {
    auto n = g_priceAlerts.size();
    g_priceAlerts.erase(std::remove_if(g_priceAlerts.begin(), g_priceAlerts.end(),
                                       [&](const auto& a) { return sym.empty() || a.symbol == sym; }),
                        g_priceAlerts.end());
    if (g_priceAlerts.size() == n) return;
    SavePriceAlertsFile();
    SyncAlertFeeds();
}

// A last-price tick for an alert symbol: fire and remove the alerts it reached.
static void CheckPriceAlerts(const std::string& sym, double last) {
    g_alertLast[sym] = last;
    bool fired = false;
    for (auto it = g_priceAlerts.begin(); it != g_priceAlerts.end();) {
        if (it->symbol != sym || !core::services::AlertTriggered(*it, last)) { ++it; continue; }
        if (g_NotificationService) {
            char body[128];
            std::snprintf(body, sizeof(body), "%s %s %.2f (last %.2f)", sym.c_str(),
                          it->above ? "rose to" : "fell to", it->price, last);
            g_NotificationService->Notify(core::services::NotificationSeverity::Warning,
                                          core::services::NotificationCategory::Alerts,
                                          core::services::NotificationEvent::PriceAlert,
                                          "Price alert: " + sym, body);
        }
        std::fprintf(stderr, "[alerts] %s %.2f reached (last %.2f)\n",
                     sym.c_str(), it->price, last);
        it = g_priceAlerts.erase(it);
        fired = true;
    }
    if (!fired) return;
    SavePriceAlertsFile();
    SyncAlertFeeds();
}

static void PushAlertsToCharts() {
    for (auto& ce : g_chartEntries) {
        if (!ce.win) continue;
        std::vector<core::services::PriceAlert> mine;
        for (const auto& a : g_priceAlerts)
            if (a.symbol == ce.win->getSymbol()) mine.push_back(a);
        ce.win->SetPriceAlerts(std::move(mine));
    }
}

// Alerts window (Windows menu): every alert, including symbols not on a chart.
static void RenderAlertsWindow() {
    if (!g_alertsOpen) return;
    ImGui::SetNextWindowSize(ImVec2(em(340), em(220)), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Price Alerts###alerts", &g_alertsOpen,
                      ImGuiWindowFlags_NoFocusOnAppearing)) {
        ImGui::End();
        return;
    }
    const bool connected = g_IBClient && g_IBClient->IsConnected();
    if (g_priceAlerts.empty()) {
        ImGui::TextWrapped("No alerts. Set one with Alert on a chart's Analysis row.");
    } else {
        int deleteId = -1;
        // Leave room under the table for Delete all and the connection note;
        // a scrolling table otherwise takes the whole window height.
        const float footer = ImGui::GetFrameHeightWithSpacing() *
                             (connected ? 1.0f : 2.5f);
        const float tableH = std::max(ImGui::GetContentRegionAvail().y - footer,
                                      ImGui::GetFrameHeightWithSpacing() * 2.0f);
        if (ImGui::BeginTable("##alertsTbl", 4,
                ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH |
                ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingFixedFit,
                ImVec2(0.0f, tableH))) {
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableSetupColumn("Symbol");
            ImGui::TableSetupColumn("Fires when");
            ImGui::TableSetupColumn("Last", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed,
                                    ImGui::GetFrameHeight());
            ImGui::TableHeadersRow();
            for (const auto& a : g_priceAlerts) {
                ImGui::PushID(a.id);
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                ImGui::TextUnformatted(a.symbol.c_str());
                ImGui::TableSetColumnIndex(1);
                ImGui::Text("%s %.*f", a.above ? ">=" : "<=", core::services::PriceDecimals(a.price), a.price);
                ImGui::TableSetColumnIndex(2);
                auto lt = g_alertLast.find(a.symbol);
                if (lt != g_alertLast.end()) ImGui::Text("%.*f", core::services::PriceDecimals(lt->second), lt->second);
                else                         ImGui::TextDisabled("--");
                ImGui::TableSetColumnIndex(3);
                if (ImGui::SmallButton("x")) deleteId = a.id;
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Delete this alert");
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
        if (deleteId >= 0) DeletePriceAlert(deleteId);
        if (ImGui::SmallButton("Delete all")) ClearPriceAlerts("");
    }
    if (!connected) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.f, 0.7f, 0.2f, 1.f));
        ImGui::TextWrapped("Not connected: alerts are checked only while connected.");
        ImGui::PopStyleColor();
    }
    ImGui::End();
}

static bool g_openOrdersLoaded = false;   // openOrderEnd seen this session
// When each combo order reached Filled (orderId -> time). IB sends the new leg
// positions a few seconds after the fill, so a just-filled combo's legs stay in
// the keep set for a while — otherwise the save in between prunes its link.
static std::unordered_map<int, std::time_t> g_comboFilledAt;
static constexpr std::time_t kComboFillGraceSec = 600;

static void PushWorkingComboLegs() {
    if (!g_PortfolioWindow) return;
    std::unordered_set<long> legs;
    const std::time_t now = std::time(nullptr);
    for (const auto& [id, o] : g_liveOrders) {
        if (o.spec.secType != "BAG") continue;
        if (o.status == core::OrderStatus::Cancelled ||
            o.status == core::OrderStatus::Rejected) continue;
        if (o.status == core::OrderStatus::Filled) {
            auto f = g_comboFilledAt.find(id);
            if (f == g_comboFilledAt.end() || now - f->second > kComboFillGraceSec) continue;
        }
        for (const auto& cl : o.spec.comboLegs)
            if (cl.conId) legs.insert(cl.conId);
    }
    g_PortfolioWindow->SetWorkingComboLegs(std::move(legs), g_openOrdersLoaded);
}

static void RecomputeUnguardedPositions() {
    g_unguarded.clear();

    for (const auto& [sym, pos] : g_positions) {
        if (std::abs(pos.quantity) < 1e-9) continue;          // flat
        bool isLong   = (pos.quantity > 0.0);
        core::OrderSide needSide = isLong ? core::OrderSide::Sell
                                          : core::OrderSide::Buy;
        bool hasStop = false;
        const std::string& acct = pos.account.empty() ? g_selectedAccount : pos.account;
        for (const auto& [oid, ord] : g_liveOrders) {
            // "/ES" protects "/ES 202612" when that is the active month.
            core::Order keyed = ord;
            keyed.symbol = ui::FuturesKey(ord.symbol);
            if (core::services::OrderProtectsPosition(keyed, sym, needSide, acct)) {
                hasStop = true;
                break;
            }
        }
        if (!hasStop) {
            g_unguarded.push_back({ sym, pos.conId, pos.quantity, pos.avgCost });
        }
    }

    // Edge-trigger UnguardedPosition notification on (new ∖ last) symbols.
    if (g_NotificationService) {
        for (const auto& u : g_unguarded) {
            bool wasUnguarded = false;
            for (const auto& prev : g_lastUnguardedSymbols)
                if (prev == u.symbol) { wasUnguarded = true; break; }
            if (wasUnguarded) continue;
            char body[160];
            std::snprintf(body, sizeof(body), "%s %g sh @ $%.2f — no protective stop",
                          u.symbol.c_str(), u.qty, u.avgCost);
            g_NotificationService->Notify(
                core::services::NotificationSeverity::Warning,
                core::services::NotificationCategory::Signals,
                core::services::NotificationEvent::UnguardedPosition,
                "Unguarded position", body);
        }
    }
    g_lastUnguardedSymbols.clear();
    g_lastUnguardedSymbols.reserve(g_unguarded.size());
    for (const auto& u : g_unguarded) g_lastUnguardedSymbols.push_back(u.symbol);
}

// Push the held option legs for the chain's current underlying so it can mark
// strikes with a signed qty pill. Cheap (option positions are few); called when
// the position set changes and when the chain's symbol changes.
static void PushOptionPositionsToChain() {
    if (!g_OptionsChainWindow) return;
    const std::string& sym = g_OptionsChainWindow->symbol();
    std::vector<core::Position> opts;
    if (!sym.empty())
        for (const auto& [cid, p] : g_optionPositions)
            if (p.symbol == sym) opts.push_back(p);
    g_OptionsChainWindow->SetOptionPositions(opts);
}

// Per-position real-time P&L (price, value, day P&L about once a second) and the
// account-wide P&L. Started from any feed that shows the position / account:
// for one account IB sent no reqAccountUpdates rows at all, so starting them
// only from those rows left its positions without prices.
static void EnsurePnLSingle(const core::Position& pos) {
    if (!g_IBClient || g_selectedAccount.empty() || pos.conId <= 0) return;
    if (std::abs(pos.quantity) < 1e-9) return;
    if (g_pnlSingleConIds.count(pos.conId)) return;
    const int rid = AllocPnLSingleReqId();
    if (rid == 0) return;
    g_pnlSingleConIds[pos.conId] = rid;
    g_pnlReqIdToSymbol[rid]      = SymbolLevelPosition(pos).symbol;
    g_pnlReqIdToConId[rid]       = pos.conId;
    g_IBClient->ReqPnLSingle(rid, g_selectedAccount, "", static_cast<int>(pos.conId));
}

static void EnsureAccountPnL() {
    if (g_pnlSubscribed || g_selectedAccount.empty() || !g_IBClient) return;
    g_pnlSubscribed = true;
    g_IBClient->ReqPnL(9000, g_selectedAccount);
}

// Tell each chart whether an Order Book on its symbol streams trades, so the
// CVD pane can say why it is empty.
static void PushCvdTapeToCharts() {
    for (auto& ce : g_chartEntries) {
        if (!ce.win) continue;
        const std::string sym = ce.win->getSymbol();
        bool live = false;
        if (!core::services::IsKnownIndexSymbol(sym))
            for (const auto& te : g_tradingEntries)
                if (te.win && te.win->open() && te.win->getSymbol() == sym) { live = true; break; }
        ce.win->SetCvdTape(live);
    }
}

static void PushUnguardedHintsToWindows() {
    // Read the global setup-suggestion knobs straight from any live ChartWindow
    // — they're per-instance settings, but for the protective-stop sizing all
    // we need is the (atrPad, roundPad, stopOffset) tuple. The plan defaults
    // are the right starting point for v1; users tune per-chart and the chart
    // picks its own levels anyway.
    constexpr double kAtrPad     = 0.5;
    constexpr double kRoundPad   = 0.07;
    constexpr double kStopOffset = 0.10;

    auto buildHintFromChart = [&](ui::ChartWindow* ch, const std::string& sym,
                                  double qty, double avgCost) -> ui::ChartWindow::UnguardedHint {
        ui::ChartWindow::UnguardedHint h;
        h.symbol  = sym;
        h.qty     = qty;
        h.avgCost = avgCost;

        if (!ch) return h;
        auto snap = ch->getAutoLevels();
        if (snap.atrLast <= 0.0) return h;

        bool isLong = qty > 0.0;
        const auto& levels = isLong ? snap.supports : snap.resistances;
        auto stop = core::services::SuggestStopForPosition(
            isLong, avgCost, levels, snap.atrLast,
            kAtrPad, kRoundPad, kStopOffset);
        if (!stop.valid) return h;

        h.active   = true;
        h.stopTrig = stop.stop;
        h.stopLmt  = stop.stopLmt;
        h.pctRisk  = stop.pctRisk;
        // A future's stop goes on its own tick (/ES 0.25), past the level:
        // down for a long, up for a short.
        if (ui::FuturesTickAt(sym, h.stopTrig) > 0.0) {
            const int dir = isLong ? -1 : 1;
            h.stopTrig = ui::SnapFuturesPrice(sym, h.stopTrig, dir);
            h.stopLmt  = ui::SnapFuturesPrice(sym, h.stopLmt, dir);
            if (avgCost > 0.0) h.pctRisk = std::abs(avgCost - h.stopTrig) / avgCost * 100.0;
        }
        return h;
    };

    // Map: symbol -> first ChartWindow with that symbol (used to source S/R for
    // TradingWindows on the same symbol).
    std::unordered_map<std::string, ui::ChartWindow*> symToChart;
    for (auto& ce : g_chartEntries) {
        if (!ce.win || !ce.win->open()) continue;   // a closed chart no longer updates
        const std::string s = ui::FuturesKey(ce.win->getSymbol());
        if (!s.empty() && symToChart.find(s) == symToChart.end())
            symToChart[s] = ce.win;
    }

    auto findUnguarded = [&](const std::string& sym) -> const UnguardedPosition* {
        const std::string key = ui::FuturesKey(sym);   // "/ES" -> "/ES 202612"
        for (const auto& u : g_unguarded)
            if (u.symbol == key) return &u;
        return nullptr;
    };

    // Push to each chart window — uses its own getAutoLevels().
    for (auto& ce : g_chartEntries) {
        if (!ce.win) continue;
        const std::string sym = ce.win->getSymbol();
        const UnguardedPosition* up = findUnguarded(sym);
        if (!up) {
            ui::ChartWindow::UnguardedHint cleared;
            cleared.symbol = sym;
            ce.win->SetUnguardedSuggestion(cleared);
            continue;
        }
        ce.win->SetUnguardedSuggestion(
            buildHintFromChart(ce.win, sym, up->qty, up->avgCost));
    }

    // Push to each trading window — borrow S/R from the matching chart, if any.
    for (auto& te : g_tradingEntries) {
        if (!te.win) continue;
        const std::string sym = te.win->getSymbol();
        const UnguardedPosition* up = findUnguarded(sym);
        if (!up) {
            ui::TradingWindow::UnguardedHint cleared;
            cleared.symbol = sym;
            te.win->SetUnguardedSuggestion(cleared);
            continue;
        }
        ui::ChartWindow* sourceChart = nullptr;
        auto it = symToChart.find(ui::FuturesKey(sym));
        if (it != symToChart.end()) sourceChart = it->second;
        ui::ChartWindow::UnguardedHint ch = buildHintFromChart(
            sourceChart, sym, up->qty, up->avgCost);
        // Plan §3f: if no chart S/R is available, suppress the warning (v1).
        ui::TradingWindow::UnguardedHint th;
        th.symbol   = ch.symbol;
        th.active   = ch.active;
        th.qty      = ch.qty;
        th.avgCost  = ch.avgCost;
        th.stopTrig = ch.stopTrig;
        th.stopLmt  = ch.stopLmt;
        th.pctRisk  = ch.pctRisk;
        te.win->SetUnguardedSuggestion(th);
    }

    // Push S/R levels to each trading window from the matching chart (if any).
    // Uses the same symToChart map built above. When no chart is open for the
    // symbol, clears the levels so stale markers from a previous symbol don't
    // linger.
    for (auto& te : g_tradingEntries) {
        if (!te.win) continue;
        const std::string sym = te.win->getSymbol();
        if (sym.empty()) continue;
        auto it = symToChart.find(ui::FuturesKey(sym));
        if (it != symToChart.end() && it->second) {
            auto snap = it->second->getAutoLevels();
            std::vector<double> sPrices, rPrices;
            sPrices.reserve(snap.supports.size());
            rPrices.reserve(snap.resistances.size());
            for (const auto& L : snap.supports)    sPrices.push_back(L.price);
            for (const auto& L : snap.resistances) rPrices.push_back(L.price);
            te.win->SetAutoLevels(sPrices, rPrices, snap.atrLast);
        } else {
            te.win->SetAutoLevels({}, {}, 0.0);
        }
    }
}

// ----------------------------------------------------------------------------
// Trading-style mode-switch queue — Phase 13
//
// Switching a chart's TradingStyle re-issues its historical-data subscription
// with the new (timeframe + duration). When many charts switch at once
// (e.g. user opens 10 charts and bulk-picks a mode), we throttle to one
// IB request per second to stay well under IB's
// 60-requests-per-10-min-per-contract pacing limit.
//
// Latest-wins: enqueueing a switch for a chart drops any prior pending entry
// for the same chartIdx, so spamming the combo settles on the last pick
// rather than hopping through every intermediate mode.
//
// The symbol + useRTH are read at drain time (not enqueue time) so a symbol
// change between enqueue and drain doesn't strand the wrong contract.
// ----------------------------------------------------------------------------
struct PendingStyleSwitch {
    int                          chartIdx;
    core::services::TradingStyle style;
    std::string                  historyDuration;
    bool                         useRTH;
};
static std::deque<PendingStyleSwitch> g_pendingStyleSwitches;
static double                         g_nextStyleSwitchAllowed = 0.0;
static constexpr double               kStyleSwitchThrottleSec  = 1.0;

// Persistence: chart-modes.cfg is hash-diff'd; replay-windows.cfg is
// dirty-gated. Both are flushed once per second from RenderTradingUI().
static bool   g_replayWindowsDirty    = false;
static double g_lastChartModesSave    = 0.0;
static double g_lastReplayWindowsSave = 0.0;

static int g_newsItemId    = 10000;  // unique IDs for real-time market news items
static int g_histNewsId    = 20000;  // unique IDs for historical news items
static std::vector<std::string> g_portfolioSymbols;  // known held symbols

// Request IDs (reserved ranges — no overlaps)
// Per-instance helpers: each window type has its own slot.
//   Chart   hist:  1,3,5,...,19  ext: 2,4,6,...,20  mkt: 100-109
//   Trading mkt:   110-119       depth: 120-129
//   Futures /ES,/NQ (front): 140-141  · /ES,/NQ (Dec): 142-143  (market health)
//   Scanner scan:  1000,1100,...,1900 (+99 ea)  mkt: 800,812,...,908 (+12 ea, 12 slots each)
//   News:          201(RT), 400-420(conId), 500-520(hist), 600-699(art), 700-759(mkt)
//   Account:       900
static constexpr int NEWS_RT_REQID       = 201;  // real-time news subscription (mdoff;292)
// Provider-wide live news feeds for the Market tab: 210-249, one per provider.
static constexpr int kNewsTopicReqBase   = 210;
static constexpr int kNewsTopicReqCount  = 40;

// Inline helpers — idx is 0-based instance index
inline int ChartHistId   (int idx) { return 1    + idx * 2; }   // 1,3,5,...,19
inline int ChartExtId    (int idx) { return 2    + idx * 2; }   // 2,4,6,...,20
inline int ChartMktId    (int idx) { return 100  + idx; }       // 100-109 (initial slot only)

// Rotating pool for chart market-data reqIds. On every symbol change we
// allocate a fresh id from this pool so stale ticks from the just-cancelled
// subscription (IB keeps streaming for a few ms after CancelMarketData)
// arrive with a reqId no chart owns and are silently dropped at the
// dispatcher — instead of landing on the new symbol's bar series and
// corrupting OHLC (e.g. a stale TSLA 398.55 high leaking onto a $268 stock).
inline int AllocChartMktId() {
    static int s_next = 10000;
    return core::services::NextRotatingId(s_next, 10000, 10999, [](int id) {
        for (const auto& e : g_chartEntries) if (e.mktId == id) return true;
        return false;
    });
}
// Rotating pools for chart historical-data reqIds, same rationale as
// AllocChartMktId: cancel→reissue on the same id leaks stale bars from the
// previous symbol/timeframe into the new pendingBars (e.g. AAPL bars at $200
// merging with /ES bars at $5500), which makes InitViewRange fit a Y-range
// spanning both and renders every candle as a 1-pixel sliver.
inline int AllocChartHistId() {
    static int s_next = 12000;
    return core::services::NextRotatingId(s_next, 12000, 12999, [](int id) {
        for (const auto& e : g_chartEntries) if (e.histId == id) return true;
        return false;
    });
}
inline int AllocChartExtId() {
    static int s_next = 13000;
    return core::services::NextRotatingId(s_next, 13000, 13999, [](int id) {
        for (const auto& e : g_chartEntries) if (e.extId == id) return true;
        return false;
    });
}
// Rotating pools for trading-window reqIds — same rationale as
// AllocChartMktId. ApplyTradingSymbol cancels and immediately re-issues on the
// same depthId/mktId/tickId, but IB keeps streaming for a few ms after cancel.
// Without rotation those stale messages land on the new symbol's L2 buckets,
// producing a crossed/intercalated book (e.g. PSX showing bid=8.45/ask=8.08
// when stale data from a previous $8 ticker leaks through).
inline int AllocTradingMktId() {
    static int s_next = 14000;
    return core::services::NextRotatingId(s_next, 14000, 14999, [](int id) {
        for (const auto& e : g_tradingEntries) if (e.mktId == id) return true;
        return false;
    });
}
inline int AllocTradingDepthId() {
    static int s_next = 15000;
    return core::services::NextRotatingId(s_next, 15000, 15999, [](int id) {
        for (const auto& e : g_tradingEntries) if (e.depthId == id) return true;
        return false;
    });
}
// Option-chain market-data pool. Rotates on every (re)subscribe so ticks from a
// just-cancelled contract land on an id no quote owns and are dropped.
inline int AllocOptionMktId() {
    static int s_next = 22000;
    return core::services::NextRotatingId(s_next, 22000, 22999, [](int id) {
        return g_OptionsChainWindow && g_OptionsChainWindow->optionReqIdInUse(id);
    });
}
// Combo-order leg lookup (OrdersWindow labels a BAG by its legs' contracts):
// one reqContractDetails per unknown leg conId, rotating 21100-21199.
constexpr int kComboLegLookupFirst = 21100;
constexpr int kComboLegLookupLast  = 21199;
inline int AllocComboLegLookupId() {
    static int s_next = kComboLegLookupFirst;
    int id = s_next++;
    if (s_next > kComboLegLookupLast) s_next = kComboLegLookupFirst;
    return id;
}
inline int AllocTradingTickId() {
    static int s_next = 16000;
    return core::services::NextRotatingId(s_next, 16000, 16999, [](int id) {
        for (const auto& e : g_tradingEntries) if (e.tickId == id) return true;
        return false;
    });
}
inline int TradingMktId  (int idx) { return 110  + idx; }       // 110-119 (initial slot)
inline int TradingDepthId(int idx) { return 120  + idx; }       // 120-129 (initial slot)
inline int TradingTickId (int idx) { return 130  + idx; }       // 130-139 (initial slot)
inline int ChartWshId    (int idx) { return 8020 + idx; }       // 8020-8029
inline int ScannerBase   (int idx) { return 1000 + idx * 100; } // 1000,1100,...,1900
// Scanner live-quote pool: 25 slots per instance (matches the scanner's
// numberOfRows=25) in a dedicated block so every returned row gets a quote.
// Old layout (800 + idx*12) only fit 12 quotes/instance and overlapped the
// account-summary reqId 900 at higher instance indices.
inline int ScannerMktBase(int idx) { return 17000 + idx * 25; }  // 17000,17025,...,17225
// Scanner indicator-history pool: 25 daily-bar requests per instance, one per
// result row, used to compute real RSI/MACD/ATR. Dedicated block, no overlaps.
inline int ScannerHistBase(int idx) { return 18000 + idx * 25; }  // 18000,18025,...,18225
// Scanner fundamentals pool: separate 258 subscription per row so a not-entitled
// rejection (10358) can't poison the quote stream. Cancelled once data arrives.
inline int ScannerFundBase(int idx) { return 19000 + idx * 25; }  // 19000,19025,...,19225

static constexpr int ACCT_SUMMARY_REQID  = 900;
static constexpr const char* ACCT_SUMMARY_TAGS =
    "Currency,NetLiquidation,TotalCashValue,BuyingPower,"
    "UnrealizedPnL,RealizedPnL,InitMarginReq,MaintMarginReq,ExcessLiquidity";

// News reqId layout (per-instance, idx 0-9):
//   Stock conId:   2000+idx
//   Port conId:    2010+idx*20  (+19 per entry, 20 portfolio symbols)
//   Stock hist:    2210+idx
//   Port hist:     2220+idx*20  (+19 per entry)
//   Article base:  2500+idx*100 (+99 per entry, rolling)
//   Mkt hist:      3500+idx*10  (+9 per entry, kMktSeedCount seed symbols)
//   Mkt conId:     3600+idx*10  (+9 per entry)
inline int NewsStockConId(int idx) { return 2000 + idx; }
inline int NewsPortConId (int idx) { return 2010 + idx * 20; }
inline int NewsHistStock (int idx) { return 2210 + idx; }
inline int NewsHistPort  (int idx) { return 2220 + idx * 20; }
inline int NewsArtBase   (int idx) { return 2500 + idx * 100; }
inline int NewsArtEnd    (int idx) { return 2599 + idx * 100; }
inline int NewsHistMkt   (int idx) { return 3500 + idx * 10; }
inline int NewsConIdMkt  (int idx) { return 3600 + idx * 10; }

// Symbols fetched on connection to seed the Market-tab news feed.
static const char* kMktSeedSymbols[] = { "AAPL", "SPY", "MSFT", "TSLA", "NVDA" };
static constexpr int kMktSeedCount   = 5;

// Watchlist reqId layout (per-instance, idx 0-9):
//   contract details: 6900+idx   (transient, one in flight per instance)
//   market data:      7000+idx*100  (+99 per instance, up to 100 symbols each)
inline int WatchlistCdId (int idx) { return 6900 + idx; }
inline int WatchlistMktBase(int idx) { return 7000 + idx * 100; }

// ============================================================================
// Connection / Login state
// ============================================================================
enum class ConnectionState { Disconnected, Connecting, Connected,
                             SelectingAccount, LostConnection, Error };
enum class ApiType          { TWS = 0, Gateway };

struct LoginState {
    char    host[128]  = "127.0.0.1";
    int     port       = 7497;
    int     clientId   = 1;
    bool    isLive     = false;
    ApiType apiType    = ApiType::TWS;

    ConnectionState state    = ConnectionState::Disconnected;
    std::string     errorMsg;
    std::string     connectedAs;

    void UpdatePort() {
        if (apiType == ApiType::TWS)
            port = isLive ? 7496 : 7497;
        else
            port = isLive ? 4001 : 4002;
    }
};

static LoginState  g_Login;
static GLFWwindow* g_AppWindow = nullptr;

// Returns the generic tick list for chart / trading / scanner market data.
// "165" = Misc Stats → 52-week hi/lo (fields 79/80) + avg volume (field 87),
// which drive the scanner's RelVol / 52W / %Hi columns. This works on paper /
// delayed data too — the Watchlist already requests "165,233" unconditionally
// and its 52W columns populate on paper, so the old live-only gate needlessly
// starved those columns on paper accounts.
static const char* MktDataTicks() {
    return "165";
}

// Fundamentals (market cap, P/E) ride a SEPARATE market-data subscription that
// requests only 258 = Fundamental Ratios (arrives as tickString field 47).
// Kept off the quote subscription on purpose: without a Reuters entitlement IB
// rejects a 258 request with error 10358 and drops the WHOLE subscription — if
// 258 were bundled with the quote request that would also kill price/volume.
// On the first 10358 the feature self-disables for the session (see onError).
static const char* ScannerFundTicks() {
    return "258";
}

// ============================================================================
// Vulkan globals
// ============================================================================
static VkAllocationCallbacks*   g_Allocator      = nullptr;
static VkInstance               g_Instance       = VK_NULL_HANDLE;
static VkPhysicalDevice         g_PhysicalDevice = VK_NULL_HANDLE;
static VkDevice                 g_Device         = VK_NULL_HANDLE;
static uint32_t                 g_QueueFamily    = (uint32_t)-1;
static VkQueue                  g_Queue          = VK_NULL_HANDLE;
static VkPipelineCache          g_PipelineCache  = VK_NULL_HANDLE;
static VkDescriptorPool         g_DescriptorPool = VK_NULL_HANDLE;

static ImGui_ImplVulkanH_Window g_MainWindowData;
static uint32_t                 g_MinImageCount    = 2;
static bool                     g_SwapChainRebuild = false;

// ============================================================================
// Helpers
// ============================================================================
static void glfw_error_callback(int error, const char* description) {
    // Windows reports "Failed to query monitor DPI" every frame while the screen
    // is locked or the monitor sleeps (4,000+ lines in one log). Print each
    // message once.
    static std::unordered_set<std::string> s_seen;
    if (!s_seen.insert(std::to_string(error) + ':' + (description ? description : "")).second)
        return;
    fprintf(stderr, "GLFW Error %d: %s (shown once)\n", error, description);
}
static void check_vk_result(VkResult err) {
    if (err == VK_SUCCESS) return;
    fprintf(stderr, "[vulkan] Error: VkResult = %d\n", err);
    if (err < 0) abort();
}
static bool IsExtensionAvailable(const ImVector<VkExtensionProperties>& props, const char* ext) {
    for (const VkExtensionProperties& p : props)
        if (strcmp(p.extensionName, ext) == 0) return true;
    return false;
}

// ============================================================================
// Vulkan setup / teardown
// ============================================================================
static void SetupVulkan(ImVector<const char*> instance_extensions) {
    VkResult err;
    {
        VkInstanceCreateInfo ci = {};
        ci.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;

        uint32_t cnt = 0;
        ImVector<VkExtensionProperties> props;
        vkEnumerateInstanceExtensionProperties(nullptr, &cnt, nullptr);
        props.resize((int)cnt);
        vkEnumerateInstanceExtensionProperties(nullptr, &cnt, props.Data);

        if (IsExtensionAvailable(props, VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME))
            instance_extensions.push_back(VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME);
#ifdef VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME
        if (IsExtensionAvailable(props, VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME)) {
            instance_extensions.push_back(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
            ci.flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
        }
#endif
        ci.enabledExtensionCount   = (uint32_t)instance_extensions.Size;
        ci.ppEnabledExtensionNames = instance_extensions.Data;
        err = vkCreateInstance(&ci, g_Allocator, &g_Instance);
        check_vk_result(err);
    }

    g_PhysicalDevice = ImGui_ImplVulkanH_SelectPhysicalDevice(g_Instance);
    IM_ASSERT(g_PhysicalDevice != VK_NULL_HANDLE);
    g_QueueFamily = ImGui_ImplVulkanH_SelectQueueFamilyIndex(g_PhysicalDevice);
    IM_ASSERT(g_QueueFamily != (uint32_t)-1);

    {
        ImVector<const char*> dev_exts;
        dev_exts.push_back("VK_KHR_swapchain");
        uint32_t cnt2 = 0;
        ImVector<VkExtensionProperties> props2;
        vkEnumerateDeviceExtensionProperties(g_PhysicalDevice, nullptr, &cnt2, nullptr);
        props2.resize((int)cnt2);
        vkEnumerateDeviceExtensionProperties(g_PhysicalDevice, nullptr, &cnt2, props2.Data);
#ifdef VK_KHR_PORTABILITY_SUBSET_EXTENSION_NAME
        if (IsExtensionAvailable(props2, VK_KHR_PORTABILITY_SUBSET_EXTENSION_NAME))
            dev_exts.push_back(VK_KHR_PORTABILITY_SUBSET_EXTENSION_NAME);
#endif
        const float prio[] = {1.0f};
        VkDeviceQueueCreateInfo qi[1] = {};
        qi[0].sType            = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
        qi[0].queueFamilyIndex = g_QueueFamily;
        qi[0].queueCount       = 1;
        qi[0].pQueuePriorities = prio;
        VkDeviceCreateInfo dci = {};
        dci.sType                   = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
        dci.queueCreateInfoCount    = IM_ARRAYSIZE(qi);
        dci.pQueueCreateInfos       = qi;
        dci.enabledExtensionCount   = (uint32_t)dev_exts.Size;
        dci.ppEnabledExtensionNames = dev_exts.Data;
        err = vkCreateDevice(g_PhysicalDevice, &dci, g_Allocator, &g_Device);
        check_vk_result(err);
        vkGetDeviceQueue(g_Device, g_QueueFamily, 0, &g_Queue);
    }

    {
        VkDescriptorPoolSize pool_sizes[] = {
            {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
             IMGUI_IMPL_VULKAN_MINIMUM_IMAGE_SAMPLER_POOL_SIZE},
        };
        VkDescriptorPoolCreateInfo pi = {};
        pi.sType         = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        pi.flags         = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
        pi.maxSets       = 0;
        for (auto& ps : pool_sizes) pi.maxSets += ps.descriptorCount;
        pi.poolSizeCount = IM_ARRAYSIZE(pool_sizes);
        pi.pPoolSizes    = pool_sizes;
        err = vkCreateDescriptorPool(g_Device, &pi, g_Allocator, &g_DescriptorPool);
        check_vk_result(err);
    }
}

static void SetupVulkanWindow(ImGui_ImplVulkanH_Window* wd, VkSurfaceKHR surface, int w, int h) {
    VkBool32 res;
    vkGetPhysicalDeviceSurfaceSupportKHR(g_PhysicalDevice, g_QueueFamily, surface, &res);
    if (res != VK_TRUE) { fprintf(stderr, "No WSI support\n"); exit(-1); }

    const VkFormat fmts[] = {
        VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM,
        VK_FORMAT_B8G8R8_UNORM,   VK_FORMAT_R8G8B8_UNORM,
    };
    wd->Surface       = surface;
    wd->SurfaceFormat = ImGui_ImplVulkanH_SelectSurfaceFormat(
        g_PhysicalDevice, surface, fmts, IM_ARRAYSIZE(fmts),
        VK_COLORSPACE_SRGB_NONLINEAR_KHR);
    VkPresentModeKHR pm[] = {VK_PRESENT_MODE_FIFO_KHR};
    wd->PresentMode = ImGui_ImplVulkanH_SelectPresentMode(
        g_PhysicalDevice, surface, pm, IM_ARRAYSIZE(pm));
    IM_ASSERT(g_MinImageCount >= 2);
    ImGui_ImplVulkanH_CreateOrResizeWindow(
        g_Instance, g_PhysicalDevice, g_Device, wd, g_QueueFamily,
        g_Allocator, w, h, g_MinImageCount, 0);
}

static void CleanupVulkan() {
    vkDestroyDescriptorPool(g_Device, g_DescriptorPool, g_Allocator);
    vkDestroyDevice(g_Device, g_Allocator);
    vkDestroyInstance(g_Instance, g_Allocator);
}
static void CleanupVulkanWindow(ImGui_ImplVulkanH_Window* wd) {
    ImGui_ImplVulkanH_DestroyWindow(g_Instance, g_Device, wd, g_Allocator);
    vkDestroySurfaceKHR(g_Instance, wd->Surface, g_Allocator);
    wd->Surface = VK_NULL_HANDLE;
}

// ============================================================================
// Frame rendering
// ============================================================================
static void FrameRender(ImGui_ImplVulkanH_Window* wd, ImDrawData* draw_data) {
    VkSemaphore img_sem  = wd->FrameSemaphores[wd->SemaphoreIndex].ImageAcquiredSemaphore;
    VkSemaphore rend_sem = wd->FrameSemaphores[wd->SemaphoreIndex].RenderCompleteSemaphore;

    VkResult err = vkAcquireNextImageKHR(g_Device, wd->Swapchain, UINT64_MAX,
                                          img_sem, VK_NULL_HANDLE, &wd->FrameIndex);
    if (err == VK_ERROR_OUT_OF_DATE_KHR || err == VK_SUBOPTIMAL_KHR) g_SwapChainRebuild = true;
    if (err == VK_ERROR_OUT_OF_DATE_KHR) return;
    if (err != VK_SUBOPTIMAL_KHR) check_vk_result(err);

    ImGui_ImplVulkanH_Frame* fd = &wd->Frames[wd->FrameIndex];
    err = vkWaitForFences(g_Device, 1, &fd->Fence, VK_TRUE, UINT64_MAX); check_vk_result(err);
    err = vkResetFences(g_Device, 1, &fd->Fence);                         check_vk_result(err);
    err = vkResetCommandPool(g_Device, fd->CommandPool, 0);                check_vk_result(err);

    VkCommandBufferBeginInfo bi = {};
    bi.sType  = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags |= VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    err = vkBeginCommandBuffer(fd->CommandBuffer, &bi); check_vk_result(err);

    VkRenderPassBeginInfo ri = {};
    ri.sType                    = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    ri.renderPass               = wd->RenderPass;
    ri.framebuffer              = fd->Framebuffer;
    ri.renderArea.extent.width  = (uint32_t)wd->Width;
    ri.renderArea.extent.height = (uint32_t)wd->Height;
    ri.clearValueCount          = 1;
    ri.pClearValues             = &wd->ClearValue;
    vkCmdBeginRenderPass(fd->CommandBuffer, &ri, VK_SUBPASS_CONTENTS_INLINE);
    ImGui_ImplVulkan_RenderDrawData(draw_data, fd->CommandBuffer);
    vkCmdEndRenderPass(fd->CommandBuffer);

    VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSubmitInfo si = {};
    si.sType                = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.waitSemaphoreCount   = 1;
    si.pWaitSemaphores      = &img_sem;
    si.pWaitDstStageMask    = &wait_stage;
    si.commandBufferCount   = 1;
    si.pCommandBuffers      = &fd->CommandBuffer;
    si.signalSemaphoreCount = 1;
    si.pSignalSemaphores    = &rend_sem;
    err = vkEndCommandBuffer(fd->CommandBuffer);   check_vk_result(err);
    err = vkQueueSubmit(g_Queue, 1, &si, fd->Fence); check_vk_result(err);
}

static void FramePresent(ImGui_ImplVulkanH_Window* wd) {
    if (g_SwapChainRebuild) return;
    VkSemaphore rend_sem = wd->FrameSemaphores[wd->SemaphoreIndex].RenderCompleteSemaphore;
    VkPresentInfoKHR pi = {};
    pi.sType              = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores    = &rend_sem;
    pi.swapchainCount     = 1;
    pi.pSwapchains        = &wd->Swapchain;
    pi.pImageIndices      = &wd->FrameIndex;
    VkResult err = vkQueuePresentKHR(g_Queue, &pi);
    if (err == VK_ERROR_OUT_OF_DATE_KHR || err == VK_SUBOPTIMAL_KHR) g_SwapChainRebuild = true;
    if (err == VK_ERROR_OUT_OF_DATE_KHR) return;
    if (err != VK_SUBOPTIMAL_KHR) check_vk_result(err);
    wd->SemaphoreIndex = (wd->SemaphoreIndex + 1) % wd->SemaphoreCount;
}

// ============================================================================
// Futures months - IB's listed months per root and the default by volume
// ============================================================================
// "/CL" with no month follows the month with the most volume today among the
// first few that don't expire within days. The months come from contract
// details for the root (24000-24099), the volumes from a short quote of each
// candidate (24100-24199). A chart or Order Book on a bare root waits for this
// (ReqChartData / SubscribeTradingStreams) and is sent by FinishFuturesMonths.
static constexpr int    kFutLookupFirst = 24000, kFutLookupLast = 24099;
static constexpr int    kFutProbeFirst  = 24100, kFutProbeLast  = 24199;
static constexpr double kFutLookupSec   = 10.0;   // contract details answer by then
static constexpr double kFutProbeSec    = 4.0;    // volumes by then, else pick by date
static constexpr double kFutRetrySec    = 60.0;   // a failed lookup is asked again after
struct FuturesProbe { std::string root; int monthIdx; };
static std::unordered_map<int, std::string>  g_futLookupReq;   // reqId -> root
static std::unordered_map<int, FuturesProbe> g_futProbeReq;    // reqId -> probe
static std::unordered_map<std::string, std::vector<core::services::FuturesMonth>> g_futLookupRaw;
static std::set<int> g_marketRulesAsked;   // reqMarketRule sent (answers go to ui::MarketRuleCache)

static void ReqChartData(ChartEntry& ce, const std::string& sym, core::Timeframe tf,
                         bool useRTH, core::BarSeries& pendingBars,
                         const std::string& durationOverride = "");
static void SubscribeTradingStreams(TradingEntry& te, const std::string& sym);

static void TodayUtcYmd(int& y, int& m, int& d) {
    const std::time_t now = std::time(nullptr);
    const std::tm* t = std::gmtime(&now);
    y = t->tm_year + 1900; m = t->tm_mon + 1; d = t->tm_mday;
}

static std::string FuturesRootOf(const std::string& sym) {
    if (!core::services::IsFuturesSymbol(sym)) return {};
    std::string root, month;
    core::services::ParseFuturesSymbol(sym, root, month);
    return root;
}

// A bare root whose default month isn't settled yet. After a failed lookup it
// isn't pending: requests go out with the quarterly rule and show IB's error.
static bool FuturesMonthPending(const std::string& sym) {
    if (!core::services::IsFuturesSymbol(sym)) return false;
    std::string root, month;
    core::services::ParseFuturesSymbol(sym, root, month);
    if (!month.empty()) return false;
    using S = ui::FuturesRootMonths::State;
    auto& cache = ui::FuturesMonthCache();
    auto it = cache.find(root);
    if (it == cache.end()) return true;
    return it->second.state != S::Ready && it->second.state != S::Failed;
}

// Start the month lookup for a futures symbol's root, unless it is known or
// running (a failed one is retried after kFutRetrySec).
static void EnsureFuturesMonths(const std::string& sym) {
    if (!g_IBClient) return;
    const std::string root = FuturesRootOf(sym);
    if (root.empty()) return;
    using S = ui::FuturesRootMonths::State;
    auto& r = ui::FuturesMonthCache()[root];
    const double now = glfwGetTime();
    if (r.state != S::None && !(r.state == S::Failed && now >= r.deadline)) return;
    static int s_next = kFutLookupFirst;
    const int id = core::services::NextRotatingId(s_next, kFutLookupFirst, kFutLookupLast,
        [](int id) { return g_futLookupReq.count(id) > 0; });
    g_futLookupReq[id] = root;
    g_futLookupRaw[root].clear();
    r.state    = S::Looking;
    r.deadline = now + kFutLookupSec;
    g_IBClient->ReqFuturesMonths(id, "/" + root);
}

static void FinishFuturesMonths(const std::string& root, bool ok) {
    using S = ui::FuturesRootMonths::State;
    auto& r = ui::FuturesMonthCache()[root];
    for (auto it = g_futProbeReq.begin(); it != g_futProbeReq.end();) {
        if (it->second.root == root) {
            if (g_IBClient) g_IBClient->CancelMarketData(it->first);
            it = g_futProbeReq.erase(it);
        } else ++it;
    }
    if (ok && !r.months.empty()) {
        int y, m, d;
        TodayUtcYmd(y, m, d);
        r.active = core::services::PickActiveMonth(r.months, r.volumes, y, m, d);
        r.state  = S::Ready;
        std::string list;
        for (size_t i = 0; i < r.months.size() && i < 6; ++i) {
            const auto& fm = r.months[i];
            list += " " + (fm.localSymbol.empty() ? fm.month : fm.localSymbol);
            if (i < r.volumes.size() && r.volumes[i] >= 0.0)
                list += "(" + std::to_string((long long)r.volumes[i]) + ")";
        }
        fprintf(stderr, "[futures] /%s months:%s -> %s\n", root.c_str(), list.c_str(),
                r.months[r.active].month.c_str());
        // Each month's price steps (usually one rule for the whole product).
        if (g_IBClient)
            for (const auto& fm : r.months)
                if (fm.marketRuleId > 0 && g_marketRulesAsked.insert(fm.marketRuleId).second)
                    g_IBClient->ReqMarketRule(fm.marketRuleId);
    } else {
        r.state    = S::Failed;
        r.deadline = glfwGetTime() + kFutRetrySec;
        fprintf(stderr, "[futures] /%s: no listed months from IB\n", root.c_str());
    }
    // Requests that waited for the month go out now.
    for (auto& ce : g_chartEntries) {
        if (!ce.awaitFutures || !ce.win) continue;
        const std::string sym = ce.win->getSymbol();
        if (FuturesRootOf(sym) != root) continue;
        ce.awaitFutures = false;
        ReqChartData(ce, sym, ce.awaitTf, ce.awaitUseRTH, ce.pendingBars, ce.awaitDuration);
    }
    for (auto& te : g_tradingEntries) {
        if (!te.awaitFutures || !te.win) continue;
        const std::string sym = te.win->getSymbol();
        if (FuturesRootOf(sym) != root) continue;
        te.awaitFutures = false;
        SubscribeTradingStreams(te, sym);
    }
}

// IB's contract details for the root are in: list the months, then ask the
// volume of the first ones (a single candidate needs no probe).
static void StartFuturesProbes(const std::string& root) {
    using S = ui::FuturesRootMonths::State;
    auto& r = ui::FuturesMonthCache()[root];
    int y, m, d;
    TodayUtcYmd(y, m, d);
    const auto ib = core::services::FuturesIbNameFor(root);
    const std::string prefer = ib.tradingClass.empty() ? ib.symbol : ib.tradingClass;
    r.months = core::services::ListedFuturesMonths(g_futLookupRaw[root], prefer, y, m, d);
    g_futLookupRaw.erase(root);
    r.volumes.assign(r.months.size(), -1.0);
    const std::vector<int> probe = core::services::FuturesProbeMonths(r.months, y, m, d);
    if (probe.size() <= 1 || !g_IBClient) {
        FinishFuturesMonths(root, !r.months.empty());
        return;
    }
    r.state    = S::Probing;
    r.deadline = glfwGetTime() + kFutProbeSec;
    static int s_next = kFutProbeFirst;
    for (int idx : probe) {
        const int id = core::services::NextRotatingId(s_next, kFutProbeFirst, kFutProbeLast,
            [](int id) { return g_futProbeReq.count(id) > 0; });
        g_futProbeReq[id] = FuturesProbe{root, idx};
        g_IBClient->ReqMarketData(id,
            core::services::FormatFuturesSymbol(root, r.months[idx].month), "");
    }
}

// A probed month's volume (or 0 after an error). Done once every probe of the
// root has one.
static void OnFuturesProbeVolume(int reqId, double volume) {
    auto it = g_futProbeReq.find(reqId);
    if (it == g_futProbeReq.end()) return;
    const std::string root = it->second.root;
    auto& r = ui::FuturesMonthCache()[root];
    const int idx = it->second.monthIdx;
    if (idx >= 0 && idx < (int)r.volumes.size()) r.volumes[idx] = std::max(0.0, volume);
    for (const auto& [id, p] : g_futProbeReq)
        if (p.root == root && p.monthIdx >= 0 && p.monthIdx < (int)r.volumes.size() &&
            r.volumes[p.monthIdx] < 0.0)
            return;
    FinishFuturesMonths(root, true);
}

// Per frame: a lookup or probe that ran out of time.
static void TickFuturesMonths() {
    using S = ui::FuturesRootMonths::State;
    const double now = glfwGetTime();
    std::vector<std::pair<std::string, bool>> done;
    for (const auto& [root, r] : ui::FuturesMonthCache()) {
        if (r.state == S::Probing && now >= r.deadline) done.push_back({root, true});
        if (r.state == S::Looking && now >= r.deadline) done.push_back({root, false});
    }
    for (const auto& [root, ok] : done) {
        if (!ok)
            for (auto it = g_futLookupReq.begin(); it != g_futLookupReq.end();)
                it = (it->second == root) ? g_futLookupReq.erase(it) : std::next(it);
        FinishFuturesMonths(root, ok);
    }
}

// The client went away: lookups and probes in flight are lost with it.
static void ResetFuturesMonthLookups() {
    using S = ui::FuturesRootMonths::State;
    g_futLookupReq.clear();
    g_futProbeReq.clear();
    g_futLookupRaw.clear();
    // A rule asked of the old client that never came back is asked again.
    for (auto it = g_marketRulesAsked.begin(); it != g_marketRulesAsked.end();)
        it = ui::MarketRuleCache().count(*it) ? std::next(it) : g_marketRulesAsked.erase(it);
    for (auto& [root, r] : ui::FuturesMonthCache())
        if (r.state == S::Looking || r.state == S::Probing) r.state = S::None;
}

// ============================================================================
// Group sync helper — must be defined before CreateTradingWindows lambdas
// ============================================================================

// Update a trading entry's displayed symbol AND re-subscribe IB market data + depth.
// Used both from BroadcastGroupSymbol and from OnSymbolChanged so the logic is in one place.
static void ApplyTradingSymbol(TradingEntry& te, const std::string& sym) {
    te.bboExchange.clear();
    // The previous symbol's quote would misclassify the new symbol's first
    // trades for the CVD; the window's own NBBO is reset by SetSymbol.
    te.nbboBid = te.nbboAsk = 0.0;
    te.nbboBidSz = te.nbboAskSz = 0.0;
    te.aggPrevPrice = 0.0;
    te.aggPrevSide  = 0;
    if (te.win) {
        te.win->SetSymbol(sym, 0.0);
        te.win->SetExchangeList({"SMART"});  // reset until tickReqParams arrives
        // Re-inject position from portfolio cache for the new symbol
        auto it = g_positions.find(ui::FuturesKey(sym));
        if (it != g_positions.end())
            te.win->SetPosition(it->second.quantity, it->second.avgCost);
        // Re-seed the DOM blotter with live orders for the new symbol (the
        // window filters each to its stock symbol; terminal ones are skipped).
        te.win->ClearOpenOrders();
        for (const auto& [id, o] : g_liveOrders)
            te.win->OnOpenOrder(o);
    }
    if (!g_IBClient) return;
    // A closed window holds no streams; SyncWindowStreams re-opens them for its
    // current symbol when it is shown again.
    if (te.win && !te.win->open()) return;
    SubscribeTradingStreams(te, sym);
}

// The Order Book's quote, depth and tape for `sym`. A bare futures root waits
// for its default month (FinishFuturesMonths calls this again).
static void SubscribeTradingStreams(TradingEntry& te, const std::string& sym) {
    if (!g_IBClient) return;
    // Cancel + rotate to fresh reqIds so stale depth/tick messages from the
    // previous subscription (IB streams for a few ms after cancel) land on
    // ids no entry owns and are silently dropped at the dispatcher.
    g_IBClient->CancelMarketData(te.mktId);
    g_IBClient->CancelMktDepth(te.depthId, te.win ? te.win->useL2() : false);
    g_IBClient->CancelTickByTickData(te.tickId);
    g_tickerSymbols.erase(te.mktId);
    te.mktId   = AllocTradingMktId();
    te.depthId = AllocTradingDepthId();
    te.tickId  = AllocTradingTickId();
    EnsureFuturesMonths(sym);
    te.awaitFutures = FuturesMonthPending(sym);
    if (te.awaitFutures) return;
    g_tickerSymbols[te.mktId] = sym;
    g_IBClient->ReqMarketData(te.mktId, sym, MktDataTicks());
    // An index has no order book and no trade tape: IB answers 10092 / 10189.
    if (core::services::IsKnownIndexSymbol(sym)) return;
    g_IBClient->ReqMktDepth(te.depthId, sym, te.win ? te.win->numDepthRows() : 20,
                            te.win ? te.win->useL2() : false);
    g_IBClient->ReqTickByTickData(te.tickId, sym);
}

// Propagate a symbol change to all windows in the same group.
// Re-entrant guard prevents loops when SetSymbol() re-fires callbacks.
static void BroadcastGroupSymbol(int groupId, const std::string& sym) {
    if (groupId <= 0 || groupId > core::kNumGroups || g_groupSyncInProgress) return;
    core::GroupState& gs = g_groups[groupId - 1];
    if (gs.symbol == sym) return;   // already broadcast this symbol
    g_groupSyncInProgress = true;
    gs.id     = groupId;
    gs.symbol = sym;
    for (auto& e : g_chartEntries)
        if (e.win && e.win->groupId() == groupId) e.win->SetSymbol(sym);
    for (auto& te : g_tradingEntries)
        if (te.win && te.win->groupId() == groupId) ApplyTradingSymbol(te, sym);
    for (auto& ne : g_newsEntries)
        if (ne.win && ne.win->groupId() == groupId) ne.win->SetSymbol(sym);
    // Replay windows adopt the group symbol into their input field (the user
    // still picks a date + presses Load — replay is historical, not live).
    for (auto& re : g_replayEntries)
        if (re.win && re.win->groupId() == groupId) re.win->SetSymbol(sym);
    // ScannerWindow is a symbol source only — no inbound SetSymbol
    // Options chain loads the group symbol like a typed one (while it is open,
    // or when it next opens), so its underlying quote follows the new symbol.
    if (g_OptionsChainWindow && g_OptionsChainWindow->groupId() == groupId)
        g_OptionsChainWindow->SetGroupSymbol(sym);

    // Outbound IB display-group sync: push new symbol into the matching TWS group.
    if (g_twsGroupSync && g_IBClient && groupId >= 1 && groupId <= 4) {
        long conId = 0;
        auto cit = g_symbolConIds.find(sym);
        if (cit != g_symbolConIds.end()) conId = cit->second;
        if (conId > 0) {
            std::string ci = std::to_string(conId) + "@SMART";
            g_IBClient->UpdateDisplayGroup(8060 + groupId, ci);  // 8061–8064
        }
    }

    g_groupSyncInProgress = false;
}

// Throttled cursor sync across replay windows in the same group (§6.3).
// Called from OnCursorMove at most once per 100ms per group.
static void BroadcastReplayCursor(int groupId, std::time_t cursorTime, int sourceIdx) {
    if (groupId <= 0 || g_replayCursorSyncInProgress) return;
    g_replayCursorSyncInProgress = true;
    for (int i = 0; i < (int)g_replayEntries.size(); ++i) {
        if (i == sourceIdx) continue;
        auto& re = g_replayEntries[i];
        if (re.win && re.win->groupId() == groupId)
            re.win->SeekToTime(cursorTime);
    }
    g_replayCursorSyncInProgress = false;
}

// Throttle: at most once per 100ms per group to avoid CPU spike at MAX speed.
static std::unordered_map<int, double> g_lastReplayCursorBroadcast;

// ============================================================================
// Window lifecycle helpers — per-instance spawn functions
// ============================================================================

// Issue / re-issue a historical + market-data subscription for a chart instance.
// `durationOverride` is empty for the default-per-timeframe path; the
// trading-style queue passes the preset's `historyDuration` (e.g. "2 D" / "5 Y")
// so the prefetch covers the right horizon for the chosen mode.
//
// On a symbol change we allocate a fresh `ce.mktId` from `AllocChartMktId()`
// so in-flight ticks from the just-cancelled subscription land with a reqId
// no chart owns and are dropped by the dispatcher rather than corrupting
// the new symbol's OHLC.
static void ReqChartData(ChartEntry& ce, const std::string& sym, core::Timeframe tf,
                         bool useRTH, core::BarSeries& pendingBars,
                         const std::string& durationOverride) {
    if (!g_IBClient) return;
    // A closed chart holds no streams; SyncWindowStreams re-opens them (through
    // here) for its current symbol when it is shown again.
    if (ce.win && !ce.win->open()) return;
    // Rotate histId+extId on every cancel→reissue cycle so stale bars from the
    // just-cancelled subscription (IB keeps streaming for a few ms after
    // CancelHistoricalData) arrive with a reqId no chart owns and are silently
    // dropped at the dispatcher — instead of leaking into the new symbol's
    // pendingBars and corrupting the series. Cross-symbol leak (AAPL→/ES) is
    // the visible symptom: stale AAPL bars merge with /ES bars, InitViewRange
    // fits a Y-range from $200 to $5500, every candle becomes a 1-pixel sliver.
    g_IBClient->CancelHistoricalData(ce.histId);
    ce.histStreamActive = false;
    ce.histId = AllocChartHistId();
    g_IBClient->CancelHistoricalData(ce.extId);
    ce.extStreamActive = false;
    ce.extId = AllocChartExtId();
    ce.pendingExtBars = core::BarSeries{};
    pendingBars         = core::BarSeries{};
    pendingBars.symbol  = sym;
    pendingBars.timeframe = tf;
    // A bare futures root ("/CL") waits for its default month; the request is
    // sent again by FinishFuturesMonths.
    EnsureFuturesMonths(sym);
    ce.awaitFutures = FuturesMonthPending(sym);
    if (ce.awaitFutures) {
        g_IBClient->CancelMarketData(ce.mktId);
        g_tickerSymbols.erase(ce.mktId);
        ce.awaitTf       = tf;
        ce.awaitUseRTH   = useRTH;
        ce.awaitDuration = durationOverride;
        return;
    }
    const char* duration = durationOverride.empty()
                               ? core::TimeframeIBDuration(tf)
                               : durationOverride.c_str();
    g_IBClient->ReqHistoricalData(ce.histId, sym,
                                  duration,
                                  core::TimeframeIBBarSize(tf),
                                  useRTH);
    ce.histStreamActive = true;
    auto it = g_tickerSymbols.find(ce.mktId);
    bool symbolChanged = (it == g_tickerSymbols.end()) || (it->second != sym);
    if (symbolChanged) {
        g_IBClient->CancelMarketData(ce.mktId);
        g_tickerSymbols.erase(ce.mktId);
        ce.mktId = AllocChartMktId();
        g_tickerSymbols[ce.mktId] = sym;
        g_IBClient->ReqMarketData(ce.mktId, sym, MktDataTicks());
        ce.bboExchange.clear();
        if (ce.win) ce.win->SetExchangeList({"SMART"});
    }
}

// Pop one pending style switch per `kStyleSwitchThrottleSec`. Called from
// RenderTradingUI() each frame; cheap empty-list early-out keeps idle cost
// flat. Cancels any in-flight extend-history request on the same chart so
// older bars from the previous timeframe can't land into the new series.
static void DrainStyleSwitchQueue() {
    if (g_pendingStyleSwitches.empty() || !g_IBClient) return;
    double now = glfwGetTime();
    if (now < g_nextStyleSwitchAllowed) return;

    auto p = g_pendingStyleSwitches.front();
    g_pendingStyleSwitches.pop_front();

    if (p.chartIdx < 0 || p.chartIdx >= (int)g_chartEntries.size()) return;
    auto& ce = g_chartEntries[p.chartIdx];
    if (!ce.win) return;

    // Cancel any in-flight extend-history request — older bars from the
    // previous TF could otherwise land into the new series.
    g_IBClient->CancelHistoricalData(ce.extId);
    ce.extStreamActive  = false;
    ce.pendingExtBars   = core::BarSeries{};

    // Read symbol + useRTH at drain time, not enqueue time, so a symbol change
    // between the user's combo click and this frame doesn't strand the wrong
    // contract. For Free mode, also recompute duration from the chart's
    // current TF so a TF change between two enqueues + a drain in between
    // never produces a TF/duration mismatch.
    const std::string sym = ce.win->getSymbol();
    if (sym.empty()) return;

    std::string duration = p.historyDuration;
    if (p.style == core::services::TradingStyle::Free)
        duration = core::TimeframeIBDuration(ce.win->getTimeframe());

    ReqChartData(ce, sym, ce.win->getTimeframe(),
                 p.useRTH, ce.pendingBars, duration);

    g_nextStyleSwitchAllowed = now + kStyleSwitchThrottleSec;
}

// Apply an inline blotter edit (qty / price legs / TIF) to a live order. Starts
// from the authoritative g_liveOrders mirror so OCA / parent / account fields
// survive, overlays the user-edited fields, then re-issues placeOrder() with
// the same orderId — IB treats a re-place on an existing id as a modification
// and preserves any OCA pairing (see OnModifyOrder for the 10327 rationale).
// Orders with a change (modify) sent and not yet acknowledged. An IB error in
// that window refused the CHANGE, not the order: the order keeps working, so
// it must not be marked Rejected (onError). Cleared by the next openOrder /
// orderStatus for the id.
static std::unordered_set<int> g_modifyInFlight;

// Open orders are re-read every few seconds. IB pushes no updates for an order
// placed outside the app (in TWS or another session), so the re-read is the
// only way such an order appears, changes or goes away here.
static constexpr double kOpenOrderRefreshSec = 5.0;
static double g_nextOpenOrderRefresh  = 0.0;     // glfwGetTime() of the next re-read
static double g_openOrderRefreshSent  = 0.0;
static bool   g_openOrderRefresh      = false;   // a re-read is in flight
static std::unordered_set<int> g_refreshSeenExternal;
// Orders changed while a re-read is in flight: its answer still shows them as
// they were, so it must not count as IB's reply to the change.
static std::unordered_set<int> g_modifiedDuringRefresh;

static void MarkModifyInFlight(int orderId) {
    g_modifyInFlight.insert(orderId);
    if (g_openOrderRefresh) g_modifiedDuringRefresh.insert(orderId);
}
// An openOrder / orderStatus arrived for the order: IB answered the change.
static void ModifyAnswered(int orderId) {
    if (g_openOrderRefresh && g_modifiedDuringRefresh.count(orderId)) return;
    g_modifyInFlight.erase(orderId);
}

// Bring a chart bracket exit to its target size, once IB has accepted it.
static void SyncBracketExitQty(int orderId) {
    auto tit = g_bracketExitTargetQty.find(orderId);
    if (tit == g_bracketExitTargetQty.end()) return;
    auto lit = g_liveOrders.find(orderId);
    if (lit == g_liveOrders.end()) { g_bracketExitTargetQty.erase(tit); return; }
    const core::OrderStatus st = lit->second.status;
    if (st == core::OrderStatus::Pending) return;              // not accepted yet
    const double target = tit->second;
    g_bracketExitTargetQty.erase(tit);
    if (st != core::OrderStatus::Working && st != core::OrderStatus::PartialFill) return;
    if (std::abs(lit->second.quantity - target) < 1e-9) return;
    if (!g_IBClient) return;
    core::Order rep = lit->second;
    rep.quantity  = target;
    rep.updatedAt = std::time(nullptr);
    lit->second = rep;
    if (g_OrdersWindow) g_OrdersWindow->OnOpenOrder(rep);
    MarkModifyInFlight(rep.orderId);
    g_IBClient->PlaceOrder(rep);
}

static void RefreshOpenOrdersIfDue() {
    const double now = glfwGetTime();
    if (now < g_nextOpenOrderRefresh) return;
    g_nextOpenOrderRefresh = now + kOpenOrderRefreshSec;
    if (!g_IBClient || !g_IBClient->IsConnected()) return;
    // Wait for the previous answer (give up on it after 30 s).
    if (g_openOrderRefresh && now - g_openOrderRefreshSent < 30.0) return;
    g_openOrderRefresh     = true;
    g_openOrderRefreshSent = now;
    g_refreshSeenExternal.clear();
    g_modifiedDuringRefresh.clear();
    g_IBClient->RefreshOpenOrders();
}

// An order placed outside the app can only be changed or cancelled by its
// owner. Returns true (with a toast) when `orderId` is such an order.
static bool RefuseExternalOrder(int orderId) {
    auto it = g_liveOrders.find(orderId);
    if (it == g_liveOrders.end() || !it->second.external) return false;
    if (g_NotificationService) {
        char body[160];
        std::snprintf(body, sizeof(body), "%s %s: change or cancel it in TWS.",
                      it->second.symbol.c_str(), core::OrderTypeStr(it->second.type));
        g_NotificationService->Notify(
            core::services::NotificationSeverity::Warning,
            core::services::NotificationCategory::Orders,
            core::services::NotificationEvent::IbError,
            "Order placed outside the app", body);
    }
    UpdateAllChartPendingOrders();   // snap a dragged chart line back
    return true;
}

// A locally placed order IB hasn't acknowledged within a few seconds: toast
// once. Seen live when IB Gateway's combo validator crashed and dropped the
// order without a reply.
static void CheckUnacknowledgedOrders() {
    static std::unordered_set<int> s_warned;
    const std::time_t now = std::time(nullptr);
    for (int id : g_pendingLocalAccept) {
        auto it = g_liveOrders.find(id);
        if (it == g_liveOrders.end()) continue;
        const core::Order& o = it->second;
        if (o.status != core::OrderStatus::Pending || o.submittedAt <= 0 ||
            now - o.submittedAt < 5 || !s_warned.insert(id).second)
            continue;
        if (!g_NotificationService) continue;
        char body[200];
        std::snprintf(body, sizeof(body),
                      "%s order %d: no reply from IB - it may not have been placed. "
                      "Check IB Gateway / TWS (and its API log).", o.symbol.c_str(), id);
        g_NotificationService->Notify(
            core::services::NotificationSeverity::Warning,
            core::services::NotificationCategory::Orders,
            core::services::NotificationEvent::OrderHeld,
            "Order not acknowledged", body);
    }
}

static void ApplyOrderModification(const core::Order& edited) {
    if (!g_IBClient || !g_IBClient->IsConnected()) return;
    if (RefuseExternalOrder(edited.orderId)) return;
    auto it = g_liveOrders.find(edited.orderId);
    if (it == g_liveOrders.end()) return;
    core::Order rep = it->second;
    rep.quantity   = edited.quantity;
    rep.limitPrice = edited.limitPrice;
    rep.stopPrice  = edited.stopPrice;
    rep.auxPrice   = edited.auxPrice;
    rep.tif        = edited.tif;
    // The blotter lists every account's orders; a change goes out under the
    // order's own account, not the selected one.
    if (rep.account.empty()) rep.account = g_selectedAccount;
    rep.updatedAt  = std::time(nullptr);
    it->second = rep;
    if (g_OrdersWindow) g_OrdersWindow->OnOpenOrder(rep);
    UpdateAllChartPendingOrders();
    MarkModifyInFlight(rep.orderId);
    g_IBClient->PlaceOrder(rep);
}

static void SpawnChartWindow(int idx) {
    ChartEntry e;
    e.histId = ChartHistId(idx);
    e.extId  = ChartExtId(idx);
    e.mktId  = ChartMktId(idx);
    e.wshId  = ChartWshId(idx);
    e.win    = new ui::ChartWindow();
    e.win->setInstanceId(idx + 1);
    e.win->setGroupId((idx % core::kNumGroups) + 1);

    // Adopt the app-wide default trading style (set via Settings; persisted
    // in app-prefs.cfg). silent=true so this doesn't enqueue a redundant IB
    // request — chart-modes.cfg restore will override this for known charts,
    // and fresh-spawn (no chart-modes entry) uses the default as-is.
    if (g_defaultTradingStyle != core::services::TradingStyle::Swing)
        e.win->setTradingStyle(g_defaultTradingStyle, /*silent=*/true);

    // Capture idx (not pointer — vector may reallocate)
    e.win->OnDataRequest = [idx](const std::string& sym, core::Timeframe tf, bool useRTH) {
        auto& ce = g_chartEntries[idx];
        ReqChartData(ce, sym, tf, useRTH, ce.pendingBars);
        UpdateChartPendingOrders(ce.win);
        UpdateChartPosition(ce.win);
        BroadcastGroupSymbol(ce.win->groupId(), sym);
        // WSH: clear stale markers and subscribe for the new symbol
        if (g_IBClient && ce.win->open()) {
            ce.win->ClearWshEvents();
            ce.wshConIdFired = false;
            g_IBClient->CancelWshEventData(ce.wshId);
            g_IBClient->ReqContractDetails(ce.wshId, sym);
        }
    };

    e.win->OnExtendHistory = [idx](const std::string& sym, core::Timeframe tf,
                                   const std::string& endDT, bool useRTH) {
        auto& ce = g_chartEntries[idx];
        if (!g_IBClient) { ce.win->PrependHistoricalData({}); return; }
        g_IBClient->CancelHistoricalData(ce.extId);
        ce.extStreamActive          = false;
        // Rotate extId (same defense as ReqChartData): a rapid pan-during-pan
        // cancels this request and re-issues, but IB keeps streaming the
        // cancelled request's bars for a few ms. Without rotation they arrive on
        // the reused extId while extStreamActive is already true for the new
        // request → they merge into pendingExtBars and corrupt the prepend.
        // After rotation they land on the old id, match no chart, and are dropped.
        ce.extId                    = AllocChartExtId();
        ce.pendingExtBars           = core::BarSeries{};
        ce.pendingExtBars.symbol    = sym;
        ce.pendingExtBars.timeframe = tf;
        g_IBClient->ReqHistoricalData(ce.extId, sym,
                                      core::TimeframeIBDuration(tf),
                                      core::TimeframeIBBarSize(tf),
                                      useRTH, endDT);
        ce.extStreamActive = true;
    };

    // Trading-style mode switch — push to the throttled queue so we don't
    // exceed IB's pacing limit when many charts switch at once. Drop any
    // previously-queued switch for this chart so spamming the combo settles
    // on the latest pick rather than walking through every intermediate mode.
    e.win->OnStyleChange = [idx](core::services::TradingStyle s,
                                 const std::string& historyDuration,
                                 bool useRTH) {
        for (auto it = g_pendingStyleSwitches.begin();
             it != g_pendingStyleSwitches.end(); ) {
            if (it->chartIdx == idx) it = g_pendingStyleSwitches.erase(it);
            else                     ++it;
        }
        g_pendingStyleSwitches.push_back({ idx, s, historyDuration, useRTH });
    };

    e.win->OnSignalChange = [](ui::ChartWindow::BreakoutDirection dir,
                               const std::string& sym, double last, double rr) {
        if (!g_NotificationService) return;
        const bool isLong = (dir == ui::ChartWindow::BreakoutDirection::LongSetup);
        char body[160];
        if (rr > 0.0)
            std::snprintf(body, sizeof(body), "%s @ $%.2f — R:R %.2f",
                          sym.c_str(), last, rr);
        else
            std::snprintf(body, sizeof(body), "%s @ $%.2f", sym.c_str(), last);
        g_NotificationService->Notify(
            core::services::NotificationSeverity::Warning,
            core::services::NotificationCategory::Signals,
            isLong ? core::services::NotificationEvent::LongSetup
                   : core::services::NotificationEvent::ShortSetup,
            isLong ? "Long setup" : "Short setup",
            body);
    };

    e.win->OnOrderSubmit = [](const core::Order& o) {
        if (!g_IBClient || !g_IBClient->IsConnected()) return 0;
        int id = g_nextOrderId++;
        for (auto& te : g_tradingEntries)
            if (te.win) te.win->SetNextOrderId(g_nextOrderId);
        core::Order order   = o;
        order.orderId       = id;
        order.account       = g_selectedAccount;
        order.status        = core::OrderStatus::Pending;
        order.submittedAt   = std::time(nullptr);
        order.updatedAt     = order.submittedAt;
        g_liveOrders[id]    = order;
        g_pendingLocalAccept.insert(id);
        if (g_OrdersWindow) g_OrdersWindow->OnOpenOrder(order);
        UpdateAllChartPendingOrders();
        g_IBClient->PlaceOrder(order);
        return id;
    };

    e.win->OnAddAlert    = [](const std::string& sym, double price, double last) {
        AddPriceAlert(sym, price, last);
    };
    e.win->OnMoveAlert   = [](int id, double price, double last) { MovePriceAlert(id, price, last); };
    e.win->OnDeleteAlert = [](int id) { DeletePriceAlert(id); };
    e.win->OnClearAlerts = [](const std::string& sym) { ClearPriceAlerts(sym); };
    e.win->OnCancelOrder = [](int orderId) {
        if (RefuseExternalOrder(orderId)) return;
        if (g_IBClient) g_IBClient->CancelOrder(orderId);
    };

    e.win->OnBracketEntry = [](int lmtOrderId,
                                const core::PendingBracketStop& p) {
        g_pendingBracketStops[lmtOrderId] = p;
    };

    e.win->OnModifyOrder = [](int orderId, double newPrice, double newAuxPrice) {
        if (!g_IBClient || !g_IBClient->IsConnected()) return;
        if (RefuseExternalOrder(orderId)) return;
        auto it = g_liveOrders.find(orderId);
        if (it == g_liveOrders.end()) return;
        // Modify in place by re-issuing PlaceOrder with the same orderId.
        // IB treats this as an order modification and preserves any OCA
        // pairing — critical for bracket STP/TP legs sharing
        // ocaGroup="BRK_<entryId>". Cancel+re-place would break the pairing
        // (IB may cancel the OCA survivor or refuse to re-pair the new leg).
        core::Order rep = it->second;
        if (rep.account.empty()) rep.account = g_selectedAccount;   // keep the order's own
        rep.updatedAt   = std::time(nullptr);
        if (rep.type == core::OrderType::Limit)     { rep.limitPrice = newPrice;  rep.stopPrice  = 0.0; }
        else if (rep.type == core::OrderType::Stop) { rep.stopPrice  = newPrice;  rep.limitPrice = 0.0; }
        else if (rep.type == core::OrderType::StopLimit) {
            rep.stopPrice = newPrice; rep.limitPrice = newAuxPrice;
        }
        it->second = rep;
        if (g_OrdersWindow) g_OrdersWindow->OnOpenOrder(rep);
        UpdateAllChartPendingOrders();
        // Re-send the full order including ocaGroup / ocaType. IB error
        // 10327 ("OCA group type revision is not allowed") fires when the
        // resent values *differ* from the server-side group membership,
        // not from re-sending matching values. As long as
        // IBKRClient::openOrder propagates ocaGroup / ocaType into
        // g_liveOrders correctly, the resend matches and IB accepts the
        // price update without breaking the OCA pairing.
        MarkModifyInFlight(rep.orderId);
        g_IBClient->PlaceOrder(rep);
    };

    g_chartEntries.push_back(std::move(e));
}

// Attach TP / SL children to a working order (Orders and Order Book blotters):
// each child gets an id, parentId = the order, a shared OBR_ OCA group and the
// parent's account; IB holds them until the parent fills.
static void AttachBracketToOrder(int parentId, const std::vector<core::Order>& children) {
    if (!g_IBClient || !g_IBClient->IsConnected() || children.empty()) return;
    const std::time_t now = std::time(nullptr);
    const std::string oca = "OBR_" + std::to_string(parentId);
    auto par = g_liveOrders.find(parentId);
    const std::string account = (par != g_liveOrders.end() && !par->second.account.empty())
                                    ? par->second.account : g_selectedAccount;
    for (const core::Order& src : children) {
        core::Order c  = src;
        // Shares go through the plain stock path (as the chart / DOM send
        // them); a spec'd STK contract would need its primary exchange.
        if (c.spec.secType == "STK") c.spec = core::ContractSpec{};
        c.orderId      = g_nextOrderId++;
        c.parentId     = parentId;
        c.ocaGroup     = oca;
        c.ocaType      = 1;
        c.transmit     = true;   // parent already live; child activates on its fill
        c.account      = account;  // the parent's account, not the selected one
        c.status       = core::OrderStatus::Pending;
        c.submittedAt  = now;
        c.updatedAt    = now;
        g_liveOrders[c.orderId] = c;
        g_pendingLocalAccept.insert(c.orderId);
        if (g_OrdersWindow) g_OrdersWindow->OnOpenOrder(c);
        for (auto& te : g_tradingEntries)
            if (te.win) te.win->OnOpenOrder(c);
        g_IBClient->PlaceOrder(c);
    }
    for (auto& te : g_tradingEntries)
        if (te.win) te.win->SetNextOrderId(g_nextOrderId);
}

static void SpawnTradingWindow(int idx) {
    TradingEntry e;
    e.depthId = TradingDepthId(idx);
    e.mktId   = TradingMktId(idx);
    e.tickId  = TradingTickId(idx);
    e.win     = new ui::TradingWindow();
    e.win->setInstanceId(idx + 1);
    e.win->setGroupId((idx % core::kNumGroups) + 1);
    e.win->SetNextOrderId(g_nextOrderId);

    e.win->OnOrderSubmit = [](const core::Order& o) {
        if (!g_IBClient || !g_IBClient->IsConnected()) return;
        core::Order order = o;
        order.account     = g_selectedAccount;
        g_pendingLocalAccept.insert(order.orderId);
        g_IBClient->PlaceOrder(order);
        if (order.orderId >= g_nextOrderId) g_nextOrderId = order.orderId + 1;
    };

    e.win->OnOrderCancel = [](int orderId) {
        if (RefuseExternalOrder(orderId)) return;
        if (g_IBClient) g_IBClient->CancelOrder(orderId);
    };

    e.win->OnAttachBracket = AttachBracketToOrder;
    e.win->OnModifyOrderFull = [](const core::Order& edited) {
        ApplyOrderModification(edited);
    };

    e.win->OnSymbolChanged = [idx](const std::string& sym) {
        auto& te = g_tradingEntries[idx];
        ApplyTradingSymbol(te, sym);
        BroadcastGroupSymbol(te.win->groupId(), sym);
    };

    e.win->OnDepthModeChanged = [idx](bool useL2) {
        auto& te = g_tradingEntries[idx];
        if (!g_IBClient || !te.win) return;
        std::string sym = te.win->getSymbol();
        if (sym.empty() || core::services::IsKnownIndexSymbol(sym)) return;
        g_IBClient->CancelMktDepth(te.depthId, !useL2);  // cancel the old mode
        te.depthId = AllocTradingDepthId();              // rotate to drop stale L1/L2 ticks
        g_IBClient->ReqMktDepth(te.depthId, sym, te.win->numDepthRows(), useL2);
    };

    e.win->OnDepthRowsChanged = [idx]() {
        auto& te = g_tradingEntries[idx];
        if (!g_IBClient || !te.win) return;
        std::string sym = te.win->getSymbol();
        if (sym.empty() || core::services::IsKnownIndexSymbol(sym)) return;
        bool useL2 = te.win->useL2();
        g_IBClient->CancelMktDepth(te.depthId, useL2);   // mode unchanged
        te.depthId = AllocTradingDepthId();              // rotate to drop stale ticks at old row count
        g_IBClient->ReqMktDepth(te.depthId, sym, te.win->numDepthRows(), useL2);
    };

    g_tradingEntries.push_back(std::move(e));
}

// The symbol a group is showing: its last broadcast, else the first open chart
// or Order Book in it (a restored chart doesn't broadcast). Empty if none.
static std::string GroupActiveSymbol(int groupId) {
    if (groupId < 1 || groupId > core::kNumGroups) return {};
    if (!g_groups[groupId - 1].symbol.empty()) return g_groups[groupId - 1].symbol;
    for (const auto& ce : g_chartEntries)
        if (ce.win && ce.win->open() && ce.win->groupId() == groupId &&
            !ce.win->getSymbol().empty())
            return ce.win->getSymbol();
    for (const auto& te : g_tradingEntries)
        if (te.win && te.win->open() && te.win->groupId() == groupId &&
            !te.win->getSymbol().empty())
            return te.win->getSymbol();
    return {};
}

// Windows -> + New Order Book: open it on its group's symbol, with live data.
static void OpenNewOrderBook() {
    SpawnTradingWindow((int)g_tradingEntries.size());
    TradingEntry& te = g_tradingEntries.back();
    if (!te.win || !g_IBClient || g_Login.state != ConnectionState::Connected) return;
    std::string sym = GroupActiveSymbol(te.win->groupId());
    if (sym.empty()) sym = te.win->getSymbol();   // no symbol in the group: its default
    ApplyTradingSymbol(te, sym);
}

static void SpawnScannerWindow(int idx) {
    ScannerEntry e;
    e.scanBase     = ScannerBase(idx);
    e.activeScanId = e.scanBase - 1;   // first increment lands on scanBase
    e.mktBase      = ScannerMktBase(idx);
    e.histBase     = ScannerHistBase(idx);
    e.fundBase     = ScannerFundBase(idx);
    e.win          = new ui::ScannerWindow();
    e.win->setInstanceId(idx + 1);
    e.win->setGroupId((idx % core::kNumGroups) + 1);

    e.win->OnSymbolSelected = [idx](const std::string& sym) {
        // Propagate to all charts/trading in the same group, or just broadcast
        BroadcastGroupSymbol(g_scannerEntries[idx].win->groupId(), sym);
        // Also update any chart windows not in a group (default behavior)
        for (auto& ce : g_chartEntries)
            if (ce.win && ce.win->groupId() == 0) {
                ReqChartData(ce, sym, core::Timeframe::D1, true, ce.pendingBars);
                ce.win->SetSymbol(sym);
                UpdateChartPendingOrders(ce.win);
                UpdateChartPosition(ce.win);
            }
        for (auto& te : g_tradingEntries)
            if (te.win && te.win->groupId() == 0)
                ApplyTradingSymbol(te, sym);  // rotates ids; drops stale ticks
    };

    e.win->OnScanRequest = [idx](const std::string& scanCode,
                                  const std::string& instrument,
                                  const std::string& location) {
        if (!g_IBClient) return;
        auto& se = g_scannerEntries[idx];
        if (se.subActive) {
            g_IBClient->CancelScannerData(se.activeScanId);
            se.subActive = false;
        }
        // Cancel stale market-data slots for this scanner
        for (int i = 0; i < ScannerEntry::kMktSlots; ++i) {
            int rid = se.mktBase + i;
            if (g_tickerSymbols.count(rid)) {
                g_IBClient->CancelMarketData(rid);
                g_tickerSymbols.erase(rid);
            }
        }
        se.pendingResults.clear();
        if (++se.activeScanId >= se.scanBase + 100)
            se.activeScanId = se.scanBase;
        g_IBClient->ReqScannerData(se.activeScanId, scanCode, instrument, location);
        se.subActive = true;
    };

    g_scannerEntries.push_back(std::move(e));
}

static void SpawnNewsWindow(int idx) {
    NewsEntry e;
    e.win          = new ui::NewsWindow();
    e.nextArtReqId = NewsArtBase(idx);
    e.artEnd       = NewsArtEnd(idx);
    e.win->setInstanceId(idx + 1);
    e.win->setGroupId((idx % core::kNumGroups) + 1);

    e.win->SetStockNewsReqId(NewsHistStock(idx));
    e.win->SetPortNewsReqIdBase(NewsHistPort(idx));
    e.win->SetMktNewsReqIdBase(NewsHistMkt(idx));

    e.win->OnSymbolChanged = [idx](const std::string& sym) {
        if (idx < (int)g_newsEntries.size() && g_newsEntries[idx].win)
            BroadcastGroupSymbol(g_newsEntries[idx].win->groupId(), sym);
    };
    // newsConIdFired stops a lookup that returns several contracts from
    // requesting the headlines more than once. It must be cleared for each new
    // request, or only the first one of the session is ever answered.
    e.win->OnStockNewsRequested = [idx](const std::string& symbol) {
        if (!g_IBClient || !g_IBClient->IsConnected()) return;
        g_newsEntries[idx].newsConIdFired.erase(NewsStockConId(idx));
        g_IBClient->ReqContractDetails(NewsStockConId(idx), symbol);
    };
    e.win->OnPortfolioNewsRequested = [idx](const std::vector<std::string>& syms) {
        if (!g_IBClient || !g_IBClient->IsConnected()) return;
        for (int i = 0; i < (int)syms.size() && i < 20; ++i) {
            g_newsEntries[idx].newsConIdFired.erase(NewsPortConId(idx) + i);
            g_IBClient->ReqContractDetails(NewsPortConId(idx) + i, syms[i]);
        }
    };
    e.win->OnArticleRequested = [idx](int itemId, const std::string& provider,
                                      const std::string& articleId) {
        if (!g_IBClient || !g_IBClient->IsConnected()) return;
        auto& ne = g_newsEntries[idx];
        int reqId = ne.nextArtReqId++;
        if (ne.nextArtReqId > ne.artEnd) ne.nextArtReqId = NewsArtBase(idx);
        ne.artReqToItemId[reqId] = itemId;
        g_IBClient->ReqNewsArticle(reqId, provider, articleId);
    };

    g_newsEntries.push_back(std::move(e));

    // If already connected, seed market news for this new window
    if (g_IBClient && g_IBClient->IsConnected()) {
        for (int i = 0; i < kMktSeedCount; ++i)
            g_IBClient->ReqContractDetails(NewsConIdMkt(idx) + i, kMktSeedSymbols[i]);
    }
}

// ============================================================================
// Watchlist persistence (Task #49)
// ============================================================================
static std::string WatchlistsFilePath() {
    return core::services::ConfigFilePath("watchlists.cfg");
}

static void EnsureWatchlistConfigDir() {
    const char* home = std::getenv("HOME");
#ifdef _WIN32
    if (!home || !*home) home = std::getenv("USERPROFILE");
#endif
    if (!home || !*home) return;
    std::filesystem::create_directories(std::string(home) + "/.config/ibkr-trading-app");
}

// Atomically swap an already-written <tmp> file over <path>. The C library's
// std::rename() does NOT overwrite an existing destination on Windows — it
// fails — so a raw rename only lands the first-ever save and silently drops
// every save after that (the .tmp is written but never swapped in). This was
// the "News-providers unchecking only persists the first time on Windows" bug,
// and it affected watchlists.cfg / chart-modes.cfg / replay-windows.cfg too.
// std::filesystem::rename replaces the destination on all platforms; fall back
// to copy+remove for the rare cross-device case.
static void AtomicReplaceFile(const std::string& tmp, const std::string& path) {
    std::error_code ec;
    std::filesystem::rename(tmp, path, ec);
    if (ec) {
        std::filesystem::copy_file(tmp, path,
            std::filesystem::copy_options::overwrite_existing, ec);
        std::filesystem::remove(tmp, ec);
    }
}

// Called once a second and at teardown; writes only when the content changed,
// so a crash or killed process loses at most a second of list edits.
static size_t g_lastWatchlistsHash = 0;

static void SaveWatchlistsFile() {
    if (g_watchlistEntries.empty()) return;
    std::string text;
    for (const auto& we : g_watchlistEntries)
        if (we.win) text += we.win->serialize();
    size_t h = std::hash<std::string>{}(text);
    if (h == g_lastWatchlistsHash) return;
    std::string path = WatchlistsFilePath();
    if (path.empty()) return;
    if (core::services::AtomicWriteText(path, text))
        g_lastWatchlistsHash = h;
}

struct WatchlistSaveBlock {
    int  instanceId = 1;
    int  groupId    = 0;
    bool open       = true;   // absent in pre-existing files -> visible
    std::vector<core::Watchlist> watchlists;
};

// ============================================================================
// Chart-mode persistence (Phase 13 — Trading-Style Modes)
//
// Stores per-chart `(instanceIdx, symbol, TradingStyle [+ TF for Free])` so a
// kill-and-restart returns each chart to its last-set mode. Symbol is part of
// the key so a saved "AAPL = Scalping" doesn't reapply when the user has since
// changed that chart's symbol — we fall back to the default Swing in that case.
//
// Format:
//   INSTANCE:0
//   SYMBOL:AAPL
//   STYLE:2          (integer enum value; 0=Scalping, 1=DayTrading, 2=Swing, 3=Investment, 4=Free)
//   TF:6             (optional; only written when STYLE==Free. Integer Timeframe enum value.)
// ============================================================================
static std::string ChartModesFilePath() {
    return core::services::ConfigFilePath("chart-modes.cfg");
}

struct ChartModeBlock {
    int         instanceIdx = 0;   // 0-based index, matches g_chartEntries position
    std::string symbol;
    int         style       = (int)core::services::TradingStyle::Swing;
    int         timeframe   = -1;  // -1 = use preset's TF; non-negative = override (Free mode)
};

// Hash-diff'd and flushed once a second, so a symbol change or a closed chart
// lands too (a dirty flag set only on a style change left stale blocks that
// respawned closed charts on restart).
static size_t g_lastChartModesHash = 0;

static void SaveChartModesFile() {
    if (g_chartEntries.empty()) return;   // windows not created yet: keep the file
    std::ostringstream f;
    {
        for (int i = 0; i < (int)g_chartEntries.size(); ++i) {
            const auto& ce = g_chartEntries[i];
            if (!ce.win || !ce.win->open()) continue;
            std::string sym = ce.win->getSymbol();
            if (sym.empty()) continue;
            f << "INSTANCE:" << i << "\n";
            f << "SYMBOL:"   << sym << "\n";
            auto style = ce.win->tradingStyle();
            f << "STYLE:"    << (int)style << "\n";
            // Free mode: also persist the user-picked TF so a restart
            // restores the chart to the same bar size.
            if (style == core::services::TradingStyle::Free)
                f << "TF:"   << (int)ce.win->getTimeframe() << "\n";
        }
    }
    std::string text = f.str();
    size_t h = std::hash<std::string>{}(text);
    if (h == g_lastChartModesHash) return;
    std::string path = ChartModesFilePath();
    if (path.empty()) return;
    if (core::services::AtomicWriteText(path, text))
        g_lastChartModesHash = h;
}

static std::vector<ChartModeBlock> LoadChartModesFromFile() {
    std::vector<ChartModeBlock> result;
    std::ifstream f(ChartModesFilePath());
    if (!f.is_open()) f.open(core::services::LegacyConfigFilePath("chart-modes.cfg"));
    if (!f.is_open()) return result;

    std::string line;
    while (std::getline(f, line)) {
        if (line.size() >= 9 && line.substr(0, 9) == "INSTANCE:") {
            ChartModeBlock b;
            try { b.instanceIdx = std::stoi(line.substr(9)); } catch (...) {}
            result.push_back(std::move(b));
        } else if (!result.empty() && line.size() >= 7 && line.substr(0, 7) == "SYMBOL:") {
            result.back().symbol = line.substr(7);
        } else if (!result.empty() && line.size() >= 6 && line.substr(0, 6) == "STYLE:") {
            try {
                int v = std::stoi(line.substr(6));
                if (v >= 0 && v <= (int)core::services::TradingStyle::Free)
                    result.back().style = v;
            } catch (...) {}
        } else if (!result.empty() && line.size() >= 3 && line.substr(0, 3) == "TF:") {
            try {
                int v = std::stoi(line.substr(3));
                if (v >= (int)core::Timeframe::M1 && v <= (int)core::Timeframe::MN)
                    result.back().timeframe = v;
            } catch (...) {}
        }
    }
    return result;
}

// ---- News provider filter persistence -----------------------------------------

static std::string NewsProvidersFilePath() {
    // Use the shared config-dir resolver so this file lands in the same
    // directory as every other .cfg. Rolling our own getenv("HOME") here broke
    // Windows, where HOME is normally unset — the old /tmp fallback wrote the
    // file to a location that never matched where EnsureWatchlistConfigDir
    // (USERPROFILE-aware) created the directory, so the filter never persisted.
    return core::services::ConfigFilePath("news-providers.cfg");
}

static void SaveDisabledNewsProviders() {
    EnsureWatchlistConfigDir();
    std::string path = NewsProvidersFilePath();
    std::string tmp  = path + ".tmp";
    {
        std::ofstream f(tmp);
        if (!f.is_open()) return;
        for (const auto& code : g_disabledNewsProviders) f << code << '\n';
    }
    AtomicReplaceFile(tmp, path);
}

static void LoadDisabledNewsProviders() {
    g_disabledNewsProviders.clear();
    std::ifstream f(NewsProvidersFilePath());
    if (!f.is_open()) return;
    std::string line;
    while (std::getline(f, line)) {
        if (!line.empty()) g_disabledNewsProviders.insert(line);
    }
}

// ── Provider-wide live news ("broad tape") ───────────────────────────────────
// The per-stock news tick only carries headlines about that one stock. A
// provider's whole feed is a NEWS contract "<CODE>:<topic>" on exchange <CODE>;
// IB documents "<CODE>_ALL" as the all-headlines topic. One feed per enabled
// provider feeds the News window's Market tab.
struct NewsTopicFeed {
    int         reqId     = 0;
    int         candidate = 0;       // index into NewsTopicCandidates(provider)
    bool        failed    = false;   // IB refused every candidate topic
    bool        live      = false;   // at least one headline arrived
    std::string error;               // IB's last refusal, for the Settings tooltip
};
static std::unordered_map<std::string, NewsTopicFeed> g_newsTopicFeeds;   // provider → feed

// Topic names to try, in order. Briefing's analyst-actions feed is published
// under the BRF topic rather than its own code.
static std::vector<std::string> NewsTopicCandidates(const std::string& provider) {
    std::vector<std::string> out;
    if (provider == "BRFUPDN") out.push_back("BRFUPDN:BRF_ALL");
    out.push_back(provider + ":" + provider + "_ALL");
    return out;
}

static void SubscribeNewsTopic(const std::string& provider, NewsTopicFeed& f) {
    const auto topics = NewsTopicCandidates(provider);
    if (f.candidate >= (int)topics.size()) { f.failed = true; return; }
    fprintf(stderr, "[news] topic feed %s on %s (reqId %d)\n",
            topics[f.candidate].c_str(), provider.c_str(), f.reqId);
    g_IBClient->SubscribeToNewsTopic(f.reqId, provider, topics[f.candidate]);
}

// The live news feeds only matter to the News windows: they run while at least
// one is open.
static bool AnyNewsWindowOpen() {
    for (const auto& ne : g_newsEntries)
        if (ne.win && ne.win->open()) return true;
    return false;
}

// Bring the live feeds in line with the enabled providers.
static void SyncNewsTopicFeeds() {
    if (!g_IBClient || !g_IBClient->IsConnected()) return;
    const bool anyNews = AnyNewsWindowOpen();
    for (auto it = g_newsTopicFeeds.begin(); it != g_newsTopicFeeds.end(); ) {
        bool wanted = anyNews && !g_disabledNewsProviders.count(it->first);
        if (wanted) {
            wanted = false;
            for (const auto& [code, _] : g_newsProvidersList)
                if (code == it->first) { wanted = true; break; }
        }
        if (wanted) { ++it; continue; }
        if (!it->second.failed) g_IBClient->CancelMarketData(it->second.reqId);
        it = g_newsTopicFeeds.erase(it);
    }
    if (!anyNews) return;
    for (const auto& [code, _] : g_newsProvidersList) {
        if (g_disabledNewsProviders.count(code) || g_newsTopicFeeds.count(code)) continue;
        bool used[kNewsTopicReqCount] = {};
        for (const auto& [p, f] : g_newsTopicFeeds) used[f.reqId - kNewsTopicReqBase] = true;
        int slot = 0;
        while (slot < kNewsTopicReqCount && used[slot]) ++slot;
        if (slot == kNewsTopicReqCount) break;
        NewsTopicFeed f;
        f.reqId = kNewsTopicReqBase + slot;
        SubscribeNewsTopic(code, f);
        g_newsTopicFeeds[code] = f;
    }
}

// IB answered a topic-feed request with an error: try the next topic name,
// or give up on that provider. Returns true when `reqId` is a topic feed.
static bool OnNewsTopicError(int reqId, int code, const std::string& msg) {
    if (reqId < kNewsTopicReqBase || reqId >= kNewsTopicReqBase + kNewsTopicReqCount)
        return false;
    if (code >= 2000 || code == 300) return true;   // notice / cancel echo
    for (auto& [provider, f] : g_newsTopicFeeds) {
        if (f.reqId != reqId || f.failed) continue;
        fprintf(stderr, "[news] topic feed for %s refused: [%d] %s\n",
                provider.c_str(), code, msg.c_str());
        f.error = "[" + std::to_string(code) + "] " + msg;
        ++f.candidate;
        SubscribeNewsTopic(provider, f);
        break;
    }
    return true;
}

// Rebuild the '+'-joined cache from g_newsProvidersList minus the user's
// disabled set. Called from onNewsProviders (fresh IB list) and from the
// Settings checkbox toggle (re-apply disabled filter without a roundtrip).
static void RebuildEntitledNewsProviders() {
    std::string joined;
    for (const auto& [code, name] : g_newsProvidersList) {
        if (g_disabledNewsProviders.count(code)) continue;
        // reqHistoricalNews takes a '+'-separated list; with any other
        // separator IB reads the whole string as one unknown provider.
        if (!joined.empty()) joined += '+';
        joined += code;
    }
    g_entitledNewsProviders = std::move(joined);
    SyncNewsTopicFeeds();
}

// ── Streams of windows closed with x ─────────────────────────────────────────
// A window the user closed holds no IB streams; showing it again brings them
// back for its current symbol. SyncWindowStreams (once per frame, after the
// windows render) watches each entry's open() for the change, so the Windows
// menu, a preset and the x button are all caught the same way.

static bool g_newsRtActive = false;   // the real-time news line (NEWS_RT_REQID) is on
static bool g_newsAnyOpen  = true;    // a News window was open last frame
static bool g_futuresActive = false;  // the /ES, /NQ feeds (140-143) are on

// The four futures feeds only show in charts (info bar, market-health gate),
// so they run while at least one chart window is open.
static void ReqFuturesFeeds() {
    g_IBClient->ReqFuturesMarketData(140, "/ES");
    g_IBClient->ReqFuturesMarketData(141, "/NQ");
    // 142/143: the quarterly contract after the front month.
    const std::string next = core::services::FuturesFrontMonth(1);
    g_IBClient->ReqFuturesMarketData(142, "/ES " + next);
    g_IBClient->ReqFuturesMarketData(143, "/NQ " + next);
}

static void ReleaseChartStreams(ChartEntry& ce) {
    // The quote entry marks a chart that ReqChartData has run for.
    if (g_IBClient && g_tickerSymbols.count(ce.mktId)) {
        g_IBClient->CancelMarketData(ce.mktId);
        g_IBClient->CancelHistoricalData(ce.histId);   // keepUpToDate runs on after done
        if (ce.extStreamActive) g_IBClient->CancelHistoricalData(ce.extId);
        if (ce.wshConIdFired)   g_IBClient->CancelWshEventData(ce.wshId);
        // Rotate so a live bar still in flight lands on an id no chart owns.
        ce.histId = AllocChartHistId();
    }
    g_tickerSymbols.erase(ce.mktId);
    ce.awaitFutures     = false;
    ce.histStreamActive = false;
    ce.extStreamActive  = false;
    ce.pendingBars      = core::BarSeries{};
    ce.pendingExtBars   = core::BarSeries{};
}

static void ReopenChartStreams(ChartEntry& ce) {
    if (!g_IBClient || !ce.win) return;
    const std::string sym = ce.win->getSymbol();
    if (sym.empty() || g_tickerSymbols.count(ce.mktId)) return;
    const core::Timeframe tf = ce.win->getTimeframe();
    const auto style = ce.win->tradingStyle();
    const std::string duration =
        style == core::services::TradingStyle::Free
            ? std::string(core::TimeframeIBDuration(tf))
            : std::string(core::services::GetPreset(style).historyDuration);
    const bool intraday = tf != core::Timeframe::D1 && tf != core::Timeframe::W1 &&
                          tf != core::Timeframe::MN;
    ReqChartData(ce, sym, tf, ce.win->useRTH() || !intraday, ce.pendingBars, duration);
    ce.win->ClearWshEvents();
    ce.wshConIdFired = false;
    g_IBClient->CancelWshEventData(ce.wshId);
    g_IBClient->ReqContractDetails(ce.wshId, sym);
}

static void ReleaseTradingStreams(TradingEntry& te) {
    if (g_IBClient && g_tickerSymbols.count(te.mktId)) {
        g_IBClient->CancelMarketData(te.mktId);
        g_IBClient->CancelMktDepth(te.depthId, te.win ? te.win->useL2() : false);
        g_IBClient->CancelTickByTickData(te.tickId);
    }
    g_tickerSymbols.erase(te.mktId);
    te.awaitFutures = false;
}

// The scanner's scan subscription and its quote / fundamentals lines. With
// `sendCancels` false the client that held them is gone (reconnect): only the
// bookkeeping is dropped, so the next scan starts clean.
static void ReleaseScannerStreams(ScannerEntry& se, bool sendCancels) {
    const bool send = sendCancels && g_IBClient;
    if (send && se.subActive) g_IBClient->CancelScannerData(se.activeScanId);
    se.subActive = false;
    for (int i = 0; i < ScannerEntry::kMktSlots; ++i) {
        const int rid = se.mktBase + i;
        if (send && g_tickerSymbols.count(rid)) g_IBClient->CancelMarketData(rid);
        g_tickerSymbols.erase(rid);
        const int fid = se.fundBase + i;
        if (send && g_scannerFundSym.count(fid)) g_IBClient->CancelMarketData(fid);
        g_scannerFundSym.erase(fid);
    }
    se.pendingResults.clear();
}

static void SyncWindowStreams() {
    for (auto& ce : g_chartEntries) {
        if (!ce.win || ce.win->open() == ce.wasOpen) continue;
        ce.wasOpen = ce.win->open();
        if (ce.wasOpen) ReopenChartStreams(ce);
        else            ReleaseChartStreams(ce);
    }
    for (auto& te : g_tradingEntries) {
        if (!te.win || te.win->open() == te.wasOpen) continue;
        te.wasOpen = te.win->open();
        if (te.wasOpen) {
            const std::string sym = te.win->getSymbol();
            if (g_IBClient && !sym.empty() && !g_tickerSymbols.count(te.mktId))
                ApplyTradingSymbol(te, sym);
        } else {
            ReleaseTradingStreams(te);
        }
    }
    for (auto& se : g_scannerEntries) {
        if (!se.win || se.win->open() == se.wasOpen) continue;
        se.wasOpen = se.win->open();
        if (!se.wasOpen) ReleaseScannerStreams(se, /*sendCancels=*/true);
        // Reopened: nothing automatic. The user scans again (or auto-refresh does).
    }

    // News: the real-time line and the provider feeds run only while a News
    // window is open.
    const bool anyNews   = AnyNewsWindowOpen();
    const bool connected = g_IBClient && g_IBClient->IsConnected();
    const bool wantRt    = anyNews && connected;
    if (wantRt && !g_newsRtActive) {
        g_IBClient->SubscribeToNews(NEWS_RT_REQID);
        g_newsRtActive = true;
    } else if (!wantRt && g_newsRtActive) {
        if (connected) g_IBClient->CancelMarketData(NEWS_RT_REQID);
        g_newsRtActive = false;
    }
    if (anyNews != g_newsAnyOpen) {
        g_newsAnyOpen = anyNews;
        SyncNewsTopicFeeds();
    }

    // Futures feeds: while any chart is open.
    bool anyChart = false;
    for (const auto& ce : g_chartEntries)
        if (ce.win && ce.win->open()) { anyChart = true; break; }
    const bool wantFut = anyChart && connected;
    if (wantFut && !g_futuresActive) {
        ReqFuturesFeeds();
        g_futuresActive = true;
    } else if (!wantFut && g_futuresActive) {
        if (connected)
            for (int rid = 140; rid <= 143; ++rid) g_IBClient->CancelMarketData(rid);
        g_futuresActive = false;
    }

    // Options Chain underlying quote (21002): closing the chain cancels its
    // option quotes itself; this drops the underlying too, and reopening asks
    // for it again unless the chain's own load already did.
    static int s_chainWasOpen = -1;
    if (g_OptionsChainWindow) {
        const int isOpen = g_OptionsChainWindow->open() ? 1 : 0;
        const int udl = ui::OptionsChainWindow::kUnderlyingMktId;
        if (s_chainWasOpen == 1 && isOpen == 0 && g_tickerSymbols.count(udl)) {
            if (connected) g_IBClient->CancelMarketData(udl);
            g_tickerSymbols.erase(udl);
        } else if (s_chainWasOpen == 0 && isOpen == 1 && !g_tickerSymbols.count(udl)) {
            ReqChainUnderlyingQuote(g_OptionsChainWindow->symbol(),
                                    g_OptionsChainWindow->underlyingSecType());
        }
        s_chainWasOpen = isOpen;
    } else {
        s_chainWasOpen = -1;
    }
}

// ---- Per-chart UI settings persistence (Phase 17 Task #81) -------------------
//
// Stores every ChartWindow user-tunable setting: indicator toggles + params,
// auto-analysis toggles + params, setup-overlay knobs + confluence gates,
// useRTH / showOvernight / showLegend, subplot height ratios. Distinct from
// chart-modes.cfg (which holds symbol + trading-style + Free-mode TF).
//
// File: ~/.config/ibkr-trading-app/chart-settings.cfg
// Format: one INSTANCE block per chart, all fields serialized by
// ChartWindow::SerializeSettings.
//
// Per-second flush from RenderTradingUI uses a hash-diff against
// g_lastChartSettingsHash so unchanged state never touches disk — no need to
// scatter dirty-flag flips across every toolbar/popup mutation site.
static size_t g_lastChartSettingsHash = 0;

static std::string BuildChartSettingsText() {
    if (g_chartEntries.empty()) return std::string();
    std::vector<core::services::StateBlock> blocks;
    blocks.reserve(g_chartEntries.size());
    for (int i = 0; i < (int)g_chartEntries.size(); ++i) {
        const auto& ce = g_chartEntries[i];
        if (!ce.win || !ce.win->open()) continue;
        core::services::StateBlock b;
        b.instance = i;
        ce.win->SerializeSettings(b);
        blocks.push_back(std::move(b));
    }
    return core::services::FormatStateBlocks(blocks);
}

static void SaveChartSettingsFile() {
    std::string text = BuildChartSettingsText();
    // Not text.empty(): with every window closed the file must still be
    // rewritten, or its stale blocks respawn the windows on restart.
    if (g_chartEntries.empty()) return;
    size_t h = std::hash<std::string>{}(text);
    if (h == g_lastChartSettingsHash) return;   // no change since last write
    std::string path = core::services::ConfigFilePath("chart-settings.cfg");
    if (path.empty()) return;
    if (core::services::AtomicWriteText(path, text))
        g_lastChartSettingsHash = h;
}

static void LoadChartSettingsFromFile() {
    using namespace core::services;
    std::string path = ConfigFilePath("chart-settings.cfg");
    if (path.empty()) return;
    bool exists = false;
    std::string contents = ReadTextFile(path, &exists);
    if (!exists) return;
    auto blocks = ParseStateBlocks(contents);
    // Spawn missing chart instances so saved blocks beyond what chart-modes.cfg
    // restored still land. chart-modes.cfg is symbol-gated (a chart with no
    // symbol isn't written there and so isn't respawned by the chart-modes
    // restore), but chart-settings.cfg has a block for every open chart — so a
    // newly-opened, still-blank chart is restored here. Mirrors the trading /
    // scanner loaders' pre-pass.
    int maxInst = -1;
    for (const auto& b : blocks)
        if (b.instance > maxInst) maxInst = b.instance;
    while (maxInst >= (int)g_chartEntries.size() &&
           (int)g_chartEntries.size() < kMaxMultiWin)
        SpawnChartWindow((int)g_chartEntries.size());
    for (const auto& b : blocks) {
        if (b.instance < 0 || b.instance >= (int)g_chartEntries.size()) continue;
        auto& ce = g_chartEntries[b.instance];
        if (!ce.win) continue;
        ce.win->ApplySettings(b);
    }
    // Stash the on-disk hash so the next per-second flush is a no-op until
    // the user actually changes something.
    g_lastChartSettingsHash = std::hash<std::string>{}(contents);
}

// ---- Per-trading-window UI settings persistence (Phase 17 Task #82) ---------
//
// L2 mode, exchange filter (by name — survives smart-component refresh),
// depth row count, splitter ratios, click-to-trade, expand-spread, and order
// entry defaults (qty / side / type / TIF / outside-RTH).
//
// File: ~/.config/ibkr-trading-app/trading-settings.cfg
// Format: one INSTANCE block per TradingWindow, serialised via
// TradingWindow::SerializeSettings.
//
// Hash-diff flush identical to chart-settings.cfg — no dirty-flag plumbing.
static size_t g_lastTradingSettingsHash = 0;

static std::string BuildTradingSettingsText() {
    if (g_tradingEntries.empty()) return std::string();
    std::vector<core::services::StateBlock> blocks;
    blocks.reserve(g_tradingEntries.size());
    for (int i = 0; i < (int)g_tradingEntries.size(); ++i) {
        const auto& te = g_tradingEntries[i];
        if (!te.win || !te.win->open()) continue;
        core::services::StateBlock b;
        b.instance = i;
        te.win->SerializeSettings(b);
        blocks.push_back(std::move(b));
    }
    return core::services::FormatStateBlocks(blocks);
}

static void SaveTradingSettingsFile() {
    std::string text = BuildTradingSettingsText();
    // Not text.empty(): with every window closed the file must still be
    // rewritten, or its stale blocks respawn the windows on restart.
    if (g_tradingEntries.empty()) return;
    size_t h = std::hash<std::string>{}(text);
    if (h == g_lastTradingSettingsHash) return;
    std::string path = core::services::ConfigFilePath("trading-settings.cfg");
    if (path.empty()) return;
    if (core::services::AtomicWriteText(path, text))
        g_lastTradingSettingsHash = h;
}

// Returns the instances whose saved symbol was loaded, so the AAPL default
// isn't put over one.
static std::unordered_set<int> LoadTradingSettingsFromFile() {
    using namespace core::services;
    std::unordered_set<int> restored;
    std::string path = ConfigFilePath("trading-settings.cfg");
    if (path.empty()) return restored;
    bool exists = false;
    std::string contents = ReadTextFile(path, &exists);
    if (!exists) return restored;
    auto blocks = ParseStateBlocks(contents);
    // Spawn missing instances so saved blocks beyond index 0 land.
    int maxInst = -1;
    for (const auto& b : blocks)
        if (b.instance > maxInst) maxInst = b.instance;
    while (maxInst >= (int)g_tradingEntries.size() &&
           (int)g_tradingEntries.size() < kMaxMultiWin)
        SpawnTradingWindow((int)g_tradingEntries.size());
    for (const auto& b : blocks) {
        if (b.instance < 0 || b.instance >= (int)g_tradingEntries.size()) continue;
        auto& te = g_tradingEntries[b.instance];
        if (!te.win) continue;
        te.win->ApplySettings(b);
        // The symbol it last showed (files saved before 1.6.44 have none).
        const std::string sym = GetString(b, "TW_SYMBOL", "");
        if (!sym.empty()) {
            ApplyTradingSymbol(te, sym);
            restored.insert(b.instance);
        }
    }
    g_lastTradingSettingsHash = std::hash<std::string>{}(contents);
    return restored;
}

// ---- Per-scanner UI settings persistence (Phase 17 Task #83) ----------------
//
// Asset class, preset index, ScanFilter ranges + UI buffers, column
// visibility (14 columns), sort column + direction, filter-bar expanded
// flag, auto-refresh toggle + interval.
//
// File: ~/.config/ibkr-trading-app/scanner-settings.cfg
// Hash-diff flush, same pattern as chart/trading.
static size_t g_lastScannerSettingsHash = 0;

static std::string BuildScannerSettingsText() {
    if (g_scannerEntries.empty()) return std::string();
    std::vector<core::services::StateBlock> blocks;
    blocks.reserve(g_scannerEntries.size());
    for (int i = 0; i < (int)g_scannerEntries.size(); ++i) {
        const auto& se = g_scannerEntries[i];
        if (!se.win || !se.win->open()) continue;
        core::services::StateBlock b;
        b.instance = i;
        se.win->SerializeSettings(b);
        blocks.push_back(std::move(b));
    }
    return core::services::FormatStateBlocks(blocks);
}

static void SaveScannerSettingsFile() {
    std::string text = BuildScannerSettingsText();
    // Not text.empty(): with every window closed the file must still be
    // rewritten, or its stale blocks respawn the windows on restart.
    if (g_scannerEntries.empty()) return;
    size_t h = std::hash<std::string>{}(text);
    if (h == g_lastScannerSettingsHash) return;
    std::string path = core::services::ConfigFilePath("scanner-settings.cfg");
    if (path.empty()) return;
    if (core::services::AtomicWriteText(path, text))
        g_lastScannerSettingsHash = h;
}

static void LoadScannerSettingsFromFile() {
    using namespace core::services;
    std::string path = ConfigFilePath("scanner-settings.cfg");
    if (path.empty()) return;
    bool exists = false;
    std::string contents = ReadTextFile(path, &exists);
    if (!exists) return;
    auto blocks = ParseStateBlocks(contents);
    // Spawn missing instances so saved blocks beyond index 0 land.
    int maxInst = -1;
    for (const auto& b : blocks)
        if (b.instance > maxInst) maxInst = b.instance;
    while (maxInst >= (int)g_scannerEntries.size() &&
           (int)g_scannerEntries.size() < kMaxMultiWin)
        SpawnScannerWindow((int)g_scannerEntries.size());
    for (const auto& b : blocks) {
        if (b.instance < 0 || b.instance >= (int)g_scannerEntries.size()) continue;
        auto& se = g_scannerEntries[b.instance];
        if (!se.win) continue;
        se.win->ApplySettings(b);
    }
    g_lastScannerSettingsHash = std::hash<std::string>{}(contents);
}

// ---- Singleton-window settings persistence (Phase 17 Task #83) -------------
//
// One WINDOW:<name> block each for Portfolio, Orders, and WshCalendar.
// Portfolio: sort column + direction, 7 column-visibility toggles, trade-
//   history filter symbol buffer.
// Orders: history-tab filter symbol, side, date.
// WshCalendar: filter symbol, date range, type, importance, sort col + asc.
//
// Active-tab state on Portfolio / Orders is NOT persisted here — both use
// ImGui TabItem which ImGui's ini file already preserves (Task 2 wired
// IniFilename to a stable path).
//
// File: ~/.config/ibkr-trading-app/singleton-settings.cfg
// Hash-diff flush, same pattern as chart/trading/scanner.

static size_t g_lastSingletonSettingsHash = 0;

static std::string BuildSingletonSettingsText() {
    using namespace core::services;
    std::vector<StateBlock> blocks;
    blocks.reserve(3);

    if (g_PortfolioWindow) {
        StateBlock b;
        b.windowName = "portfolio";
        g_PortfolioWindow->SerializeSettings(b);
        blocks.push_back(std::move(b));
    }
    if (g_OrdersWindow) {
        StateBlock b;
        b.windowName = "orders";
        g_OrdersWindow->SerializeSettings(b);
        blocks.push_back(std::move(b));
    }
    if (g_OptionsChainWindow) {
        core::services::StateBlock b;
        b.windowName = "optionschain";
        g_OptionsChainWindow->SerializeSettings(b);
        blocks.push_back(std::move(b));
    }
    if (g_WshCalendarWindow) {
        StateBlock b;
        b.windowName = "wsh";
        g_WshCalendarWindow->SerializeSettings(b);
        blocks.push_back(std::move(b));
    }
    return FormatStateBlocks(blocks);
}

static void SaveSingletonSettingsFile() {
    std::string text = BuildSingletonSettingsText();
    if (text.empty()) return;
    size_t h = std::hash<std::string>{}(text);
    if (h == g_lastSingletonSettingsHash) return;
    std::string path = core::services::ConfigFilePath("singleton-settings.cfg");
    if (path.empty()) return;
    if (core::services::AtomicWriteText(path, text))
        g_lastSingletonSettingsHash = h;
}

static void LoadSingletonSettingsFromFile() {
    using namespace core::services;
    std::string path = ConfigFilePath("singleton-settings.cfg");
    if (path.empty()) return;
    bool exists = false;
    std::string contents = ReadTextFile(path, &exists);
    if (!exists) return;
    auto blocks = ParseStateBlocks(contents);
    for (const auto& b : blocks) {
        if (b.windowName == "portfolio" && g_PortfolioWindow)
            g_PortfolioWindow->ApplySettings(b);
        else if (b.windowName == "orders" && g_OrdersWindow)
            g_OrdersWindow->ApplySettings(b);
        else if (b.windowName == "optionschain" && g_OptionsChainWindow)
            g_OptionsChainWindow->ApplySettings(b);
        else if (b.windowName == "wsh" && g_WshCalendarWindow)
            g_WshCalendarWindow->ApplySettings(b);
    }
    g_lastSingletonSettingsHash = std::hash<std::string>{}(contents);
}

// ---- Orders history persistence ---------------------------------------------
//
// Terminal orders (Filled/Cancelled/Rejected) are session-only in memory and IB
// does not re-serve them on reconnect, so the OrdersWindow History tab starts
// blank every launch. Persist them to ~/.config/ibkr-trading-app/orders-history.cfg
// and reload on startup. Hash-diff gated like the other config files; the live
// IB reload (reqAllOpenOrders / reqExecutions) still owns anything still open.
static size_t g_lastOrdersHistoryHash = 0;
// Paper and live keep separate files (orders-history-paper.cfg /
// orders-history-live.cfg): one shared file mixed both sessions' orders, and
// their order-id sequences. Set when the history is loaded at connect.
static std::string g_ordersHistoryFile;

// IB paper accounts start with "D" (DU..., DF...); live ones don't.
static bool IsPaperAccountCode(const std::string& acct) {
    return !acct.empty() && acct[0] == 'D';
}

static void SaveOrdersHistoryFile() {
    if (!g_OrdersWindow || g_ordersHistoryFile.empty()) return;
    std::vector<core::services::StateBlock> blocks;
    g_OrdersWindow->SerializeHistory(blocks);
    std::string text = core::services::FormatStateBlocks(blocks);
    if (text.empty()) return;                 // nothing terminal yet
    size_t h = std::hash<std::string>{}(text);
    if (h == g_lastOrdersHistoryHash) return;
    std::string path = core::services::ConfigFilePath(g_ordersHistoryFile);
    if (path.empty()) return;
    if (core::services::AtomicWriteText(path, text))
        g_lastOrdersHistoryHash = h;
}

static void LoadOrdersHistoryFromFile() {
    if (!g_OrdersWindow) return;
    const bool live = g_Login.isLive;
    g_ordersHistoryFile = live ? "orders-history-live.cfg" : "orders-history-paper.cfg";
    g_lastOrdersHistoryHash = 0;
    std::string path = core::services::ConfigFilePath(g_ordersHistoryFile);
    if (path.empty()) return;
    bool exists = false;
    std::string contents = core::services::ReadTextFile(path, &exists);
    if (exists) {
        g_OrdersWindow->LoadHistory(core::services::ParseStateBlocks(contents));
        g_lastOrdersHistoryHash = std::hash<std::string>{}(contents);
        return;
    }
    // First run with split files: take this mode's rows from the old shared
    // file (by account code; rows saved without an account are dropped). The
    // old file stays for the other mode's first run.
    std::string legacy = core::services::ReadTextFile(
        core::services::ConfigFilePath("orders-history.cfg"), &exists);
    if (!exists) return;
    std::vector<core::services::StateBlock> keep;
    for (auto& b : core::services::ParseStateBlocks(legacy)) {
        const std::string acct = core::services::GetString(b, "ACCOUNT", "");
        if (!acct.empty() && IsPaperAccountCode(acct) != live) keep.push_back(std::move(b));
    }
    g_OrdersWindow->LoadHistory(keep);
}

// ---- App-wide UI preferences persistence (Phase 17 Task #80) -----------------
//
// Stores font size, default trading style for newly-spawned charts, and the
// TWS Display Group sync toggle. Loaded once at app startup (before the main
// loop) so font scale is correct from the first frame. Saved on every
// Settings UI change.
//
// File: ~/.config/ibkr-trading-app/app-prefs.cfg
// Format (no INSTANCE: blocks — singleton settings):
//   FONT_PX:14                  # text size in px (10-24); older files have
//                               # FONT_SIZE:0/1/2 (Small/Medium/Large) instead
//   DEFAULT_TRADING_STYLE:2     # int enum value (Scalping=0..Free=4)
//   SYNC_TWS_DISPLAY_GROUPS:0
// Copy the live open/closed state into g_windowOpenPrefs (windows that don't
// exist keep their staged value). A closed Watchlist is destroyed, so "first
// watchlist open" means the first slot still holds a window.
static void StageWindowOpenPrefs() {
    auto& w = g_windowOpenPrefs;
    if (!g_chartEntries.empty()   && g_chartEntries[0].win)   w.chart   = g_chartEntries[0].win->open();
    if (!g_tradingEntries.empty() && g_tradingEntries[0].win) w.dom     = g_tradingEntries[0].win->open();
    if (!g_scannerEntries.empty() && g_scannerEntries[0].win) w.scanner = g_scannerEntries[0].win->open();
    if (!g_replayEntries.empty()  && g_replayEntries[0].win)  w.replay  = g_replayEntries[0].win->open();
    if (!g_watchlistEntries.empty())
        w.watchlist = g_watchlistEntries[0].win && g_watchlistEntries[0].win->open();
    if (g_PortfolioWindow) w.portfolio = g_PortfolioWindow->open();
    if (g_OrdersWindow)    w.orders    = g_OrdersWindow->open();
}

static void SaveAppPrefsFile() {
    using namespace core::services;
    StateBlock block;
    StageWindowOpenPrefs();
    SetBool(block, "CHART_OPEN",     g_windowOpenPrefs.chart);
    SetBool(block, "DOM_OPEN",       g_windowOpenPrefs.dom);
    SetBool(block, "SCANNER_OPEN",   g_windowOpenPrefs.scanner);
    SetBool(block, "REPLAY_OPEN",    g_windowOpenPrefs.replay);
    SetBool(block, "WATCHLIST_OPEN", g_windowOpenPrefs.watchlist);
    SetBool(block, "PORTFOLIO_OPEN", g_windowOpenPrefs.portfolio);
    SetBool(block, "ORDERS_OPEN",    g_windowOpenPrefs.orders);
    SetInt (block, "FONT_PX",                 g_fontPx);
    SetInt (block, "DEFAULT_TRADING_STYLE",   (int)g_defaultTradingStyle);
    SetBool(block, "SYNC_TWS_DISPLAY_GROUPS", g_twsGroupSync);
    for (int i = 0; i < core::services::kShortcutCount; ++i) {
        const auto& chord = ui::TradingShortcuts()[i];
        SetString(block, core::services::ShortcutPrefKey(i),
                  chord.empty() ? "none" : core::services::FormatChord(chord));
    }
    // Login form: the last choices, so the next start needs only Connect.
    SetBool  (block, "LOGIN_LIVE",      g_Login.isLive);
    SetInt   (block, "LOGIN_API",       (int)g_Login.apiType);
    SetString(block, "LOGIN_HOST",      g_Login.host);
    SetInt   (block, "LOGIN_PORT",      g_Login.port);
    SetInt   (block, "LOGIN_CLIENT_ID", g_Login.clientId);
    if (!g_activePreset.empty()) SetString(block, "LAST_PRESET", g_activePreset);
    for (const auto& [code, name] : g_accountNames)
        if (!code.empty() && !name.empty()) SetString(block, "ACCT_NAME_" + code, name);

    // News window visibility + group: prefer the live window when it exists,
    // else the value staged when the windows were last destroyed (disconnect).
    bool newsOpen  = g_newsOpenPref;
    int  newsGroup = g_newsGroupPref;
    if (!g_newsEntries.empty() && g_newsEntries[0].win) {
        newsOpen  = g_newsEntries[0].win->open();
        newsGroup = g_newsEntries[0].win->groupId();
    }
    SetBool(block, "NEWS_OPEN", newsOpen);
    if (newsGroup > 0) SetInt(block, "NEWS_GROUP", newsGroup);

    // Notifications (history) window visibility — singleton created in main().
    SetBool(block, "ALERTS_OPEN", g_alertsOpen);
    SetBool(block, "NOTIF_OPEN",
            g_NotificationsWindow ? g_NotificationsWindow->open() : g_notifOpenPref);

    // Strategy-analysis graph window visibility (singleton).
    SetBool(block, "ANALYSIS_OPEN",
            g_StrategyAnalysisWindow ? g_StrategyAnalysisWindow->open()
                                     : g_analysisOpenPref);

    // Snapshot the live OS-window geometry so the terminal reopens where the
    // user left it. Skip zero/degenerate sizes and iconified windows (GLFW may
    // report a 0×0 or off-screen box while minimised — persisting that would
    // reopen the app invisible).
    if (g_AppWindow && !glfwGetWindowAttrib(g_AppWindow, GLFW_ICONIFIED)) {
        int wx, wy, ww, wh;
        glfwGetWindowPos (g_AppWindow, &wx, &wy);
        glfwGetWindowSize(g_AppWindow, &ww, &wh);
        if (ww > 0 && wh > 0) {
            SetInt(block, "WIN_X", wx);
            SetInt(block, "WIN_Y", wy);
            SetInt(block, "WIN_W", ww);
            SetInt(block, "WIN_H", wh);
        }
    } else if (g_haveSavedWindowGeometry) {
        // No usable live window (called pre-create or while iconified) — keep
        // whatever was last loaded so we don't drop the saved geometry.
        SetInt(block, "WIN_X", g_savedWinX);
        SetInt(block, "WIN_Y", g_savedWinY);
        SetInt(block, "WIN_W", g_savedWinW);
        SetInt(block, "WIN_H", g_savedWinH);
    }

    std::string path = ConfigFilePath("app-prefs.cfg");
    if (path.empty()) return;
    AtomicWriteText(path, FormatStateBlocks({block}));
}

static void LoadAppPrefsFromFile() {
    using namespace core::services;
    std::string path = ConfigFilePath("app-prefs.cfg");
    if (path.empty()) return;
    bool exists = false;
    std::string contents = ReadTextFile(path, &exists);
    if (!exists) return;   // first launch — keep construction defaults
    auto blocks = ParseStateBlocks(contents);
    if (blocks.empty()) return;
    const StateBlock& b = blocks[0];   // single singleton block

    if (b.fields.count("FONT_PX")) {
        g_fontPx = GetInt(b, "FONT_PX", kFontPxBase, kFontPxMin, kFontPxMax);
    } else {
        // Files from before 1.5.85 saved Small / Medium / Large as 0 / 1 / 2.
        g_fontPx = kFontPxPresets[GetInt(b, "FONT_SIZE", 1, 0, 2)];
    }

    int ts = GetInt(b, "DEFAULT_TRADING_STYLE", (int)g_defaultTradingStyle,
                    0, (int)core::services::TradingStyle::Free);
    g_defaultTradingStyle = static_cast<core::services::TradingStyle>(ts);

    // Main OS-window geometry — only honoured when all four fields are present
    // and the size is sane. Applied after glfwCreateWindow in main().
    int ww = GetInt(b, "WIN_W", 0, 200, 30000);
    int wh = GetInt(b, "WIN_H", 0, 150, 30000);
    if (ww >= 200 && wh >= 150) {
        g_savedWinX = GetInt(b, "WIN_X", 0, -30000, 30000);
        g_savedWinY = GetInt(b, "WIN_Y", 0, -30000, 30000);
        g_savedWinW = ww;
        g_savedWinH = wh;
        g_haveSavedWindowGeometry = true;
    }

    g_activePreset  = GetString(b, "LAST_PRESET", g_activePreset);
    {
        static const std::string kPrefix = "ACCT_NAME_";
        for (const auto& [key, val] : b.fields)
            if (key.rfind(kPrefix, 0) == 0 && key.size() > kPrefix.size() && !val.empty())
                g_accountNames[key.substr(kPrefix.size())] = val;
    }
    g_twsGroupSync  = GetBool(b, "SYNC_TWS_DISPLAY_GROUPS", g_twsGroupSync);
    for (int i = 0; i < kShortcutCount; ++i) {
        const std::string text = GetString(b, ShortcutPrefKey(i), "");
        if (text == "none") { ui::TradingShortcuts()[i] = {}; continue; }
        if (const ShortcutChord chord = ParseChord(text); !chord.empty())
            ui::TradingShortcuts()[i] = chord;
    }
    g_Login.isLive   = GetBool(b, "LOGIN_LIVE", g_Login.isLive);
    g_Login.apiType  = static_cast<ApiType>(GetInt(b, "LOGIN_API", (int)g_Login.apiType,
                                                   (int)ApiType::TWS, (int)ApiType::Gateway));
    if (const std::string host = GetString(b, "LOGIN_HOST", ""); !host.empty())
        std::snprintf(g_Login.host, sizeof(g_Login.host), "%s", host.c_str());
    g_Login.port     = GetInt(b, "LOGIN_PORT", g_Login.port, 1, 65535);
    g_Login.clientId = GetInt(b, "LOGIN_CLIENT_ID", g_Login.clientId, 0, 999999999);
    g_newsOpenPref  = GetBool(b, "NEWS_OPEN",  g_newsOpenPref);
    g_newsGroupPref = GetInt (b, "NEWS_GROUP", g_newsGroupPref, 1, core::kNumGroups);
    g_notifOpenPref = GetBool(b, "NOTIF_OPEN", g_notifOpenPref);
    g_alertsOpen    = GetBool(b, "ALERTS_OPEN", g_alertsOpen);
    g_analysisOpenPref = GetBool(b, "ANALYSIS_OPEN", g_analysisOpenPref);
    auto& w = g_windowOpenPrefs;
    w.chart     = GetBool(b, "CHART_OPEN",     w.chart);
    w.dom       = GetBool(b, "DOM_OPEN",       w.dom);
    w.scanner   = GetBool(b, "SCANNER_OPEN",   w.scanner);
    w.replay    = GetBool(b, "REPLAY_OPEN",    w.replay);
    w.watchlist = GetBool(b, "WATCHLIST_OPEN", w.watchlist);
    w.portfolio = GetBool(b, "PORTFOLIO_OPEN", w.portfolio);
    w.orders    = GetBool(b, "ORDERS_OPEN",    w.orders);
    // Note: g_twsGroupSync's IB subscribe call requires a live connection, so
    // the actual SubscribeToGroupEvents fan-out is left to FinishConnect's
    // existing post-connect block (line ~2238) which already inspects the
    // global. Loading the global here just stages it for that hook to fire.
}

// Apply font-related app-prefs to the live ImGui style. Separated from
// LoadAppPrefsFromFile because the style must already be set up (g_baseStyle
// captured) before we re-scale. Caller invokes after g_baseStyle is snapshot.
static void ApplyAppPrefsToStyle() {
    const float scale = (float)std::clamp(g_fontPx, kFontPxMin, kFontPxMax) / kFontPxBase;
    ImGui::GetIO().FontGlobalScale = scale;
    ImGui::GetStyle() = g_baseStyle;
    ImGui::GetStyle().ScaleAllSizes(scale);
}

// Set the text size (clamped to kFontPxMin..kFontPxMax), re-scale and save.
static void SetFontPx(int px) {
    px = std::clamp(px, kFontPxMin, kFontPxMax);
    if (px == g_fontPx) return;
    g_fontPx = px;
    ApplyAppPrefsToStyle();
    SaveAppPrefsFile();
}

// Ctrl + = / Ctrl + - step the text size by 1 px, Ctrl + 0 resets it (keypad
// +, - and 0 work too; Ctrl + Shift + = covers keyboards where + needs Shift).
static void HandleFontShortcuts() {
    auto chord = [](ImGuiKeyChord c) { return ImGui::IsKeyChordPressed(c); };
    if (chord(ImGuiMod_Ctrl | ImGuiKey_Equal) ||
        chord(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_Equal) ||
        chord(ImGuiMod_Ctrl | ImGuiKey_KeypadAdd))
        SetFontPx(g_fontPx + 1);
    else if (chord(ImGuiMod_Ctrl | ImGuiKey_Minus) ||
             chord(ImGuiMod_Ctrl | ImGuiKey_KeypadSubtract))
        SetFontPx(g_fontPx - 1);
    else if (chord(ImGuiMod_Ctrl | ImGuiKey_0) ||
             chord(ImGuiMod_Ctrl | ImGuiKey_Keypad0))
        SetFontPx(kFontPxBase);
}

// ---- Replay window persistence ------------------------------------------------

static std::string ReplayWindowsFilePath() {
    return core::services::ConfigFilePath("replay-windows.cfg");
}

static void SaveReplayWindowsFile() {
    if (g_replayEntries.empty()) return;
    EnsureWatchlistConfigDir();
    std::string path = ReplayWindowsFilePath();
    std::string tmp  = path + ".tmp";
    {
        std::ofstream f(tmp);
        if (!f.is_open()) return;
        for (int i = 0; i < (int)g_replayEntries.size(); ++i) {
            const auto& re = g_replayEntries[i];
            if (!re.win || !re.win->open()) continue;
            std::string sym = re.win->getSymbol();
            if (sym.empty()) continue;
            f << "INSTANCE:"  << i << "\n";
            f << "GROUP:"     << re.win->groupId() << "\n";
            f << "SYMBOL:"    << sym << "\n";
            f << "DATE_FROM:" << re.win->getDateFromBuf() << "\n";
            f << "DATE_TO:"   << re.win->getDateToBuf() << "\n";
            f << "SESSION:"   << (int)re.win->getSession() << "\n";
            f << "TF:"       << (int)re.win->getTimeframe() << "\n";
            f << "SPEED:"    << re.win->getSpeed() << "\n";
            f << "MODE:"     << (int)re.win->getMode() << "\n";
            f << "CURSOR:"   << re.win->getCursorBarIdx() << "\n";
            f << "EQUITY:"   << re.win->getStartingCash() << "\n";
            // Indicator state — bit-packed flags + period values (replay-indicators plan §3g).
            const auto& ind = re.win->getIndicatorSettings();
            unsigned flags = 0;
            if (ind.sma20)     flags |= 1u;
            if (ind.sma50)     flags |= 2u;
            if (ind.ema20)     flags |= 4u;
            if (ind.bbands)    flags |= 8u;
            if (ind.vwap)      flags |= 16u;
            if (ind.vwapBands) flags |= 32u;
            if (ind.volume)    flags |= 64u;
            if (ind.rsi)       flags |= 128u;
            f << "IND_FLAGS:"     << flags << "\n";
            f << "IND_SMA1:"      << ind.smaPeriod1 << "\n";
            f << "IND_SMA2:"      << ind.smaPeriod2 << "\n";
            f << "IND_EMA:"       << ind.emaPeriod << "\n";
            f << "IND_BB_PERIOD:" << ind.bbPeriod << "\n";
            f << "IND_BB_SIGMA:"  << ind.bbSigma << "\n";
            f << "IND_RSI:"       << ind.rsiPeriod << "\n";
        }
    }
    AtomicReplaceFile(tmp, path);
    g_replayWindowsDirty = false;
}

static void SpawnReplayWindow(int idx);   // defined below; needed by the restore
                                          // pre-pass to spawn instances > 0.

static void LoadReplayWindowsFromFile() {
    std::ifstream f(ReplayWindowsFilePath());
    if (!f.is_open()) f.open(core::services::LegacyConfigFilePath("replay-windows.cfg"));
    if (!f.is_open()) return;

    struct ReplayBlock {
        int         instanceIdx = -1;
        int         groupId     = 1;
        std::string symbol;
        std::string dateFrom;
        std::string dateTo;
        int         session     = 1;    // Intraday
        int         tf          = 1;    // M5
        double      speed       = 1.0;
        int         mode        = 0;    // Analysis
        int         cursor      = 0;
        double      equity      = 100000.0;
        bool        indSet      = false;   // any IND_* line seen → apply on restore
        ui::ReplayWindow::IndicatorSettings ind;
    };
    std::vector<ReplayBlock> blocks;

    std::string line;
    while (std::getline(f, line)) {
        if (line.size() >= 9 && line.substr(0, 9) == "INSTANCE:") {
            ReplayBlock b;
            try { b.instanceIdx = std::stoi(line.substr(9)); } catch (...) {}
            blocks.push_back(std::move(b));
        } else if (!blocks.empty()) {
            auto& b = blocks.back();
            if (line.size() >= 6 && line.substr(0, 6) == "GROUP:")
                try { b.groupId = std::stoi(line.substr(6)); } catch (...) {}
            else if (line.size() >= 7 && line.substr(0, 7) == "SYMBOL:")
                b.symbol = line.substr(7);
            else if (line.size() >= 10 && line.substr(0, 10) == "DATE_FROM:")
                b.dateFrom = line.substr(10);
            else if (line.size() >= 8 && line.substr(0, 8) == "DATE_TO:")
                b.dateTo = line.substr(8);
            else if (line.size() >= 5 && line.substr(0, 5) == "DATE:") {
                // Legacy single-day config: map to both endpoints.
                b.dateFrom = line.substr(5);
                b.dateTo   = line.substr(5);
            }
            else if (line.size() >= 8 && line.substr(0, 8) == "SESSION:")
                try { b.session = std::stoi(line.substr(8)); } catch (...) {}
            else if (line.size() >= 3 && line.substr(0, 3) == "TF:")
                try { b.tf = std::stoi(line.substr(3)); } catch (...) {}
            else if (line.size() >= 6 && line.substr(0, 6) == "SPEED:")
                try { b.speed = std::stod(line.substr(6)); } catch (...) {}
            else if (line.size() >= 5 && line.substr(0, 5) == "MODE:")
                try { b.mode = std::stoi(line.substr(5)); } catch (...) {}
            else if (line.size() >= 7 && line.substr(0, 7) == "CURSOR:")
                try { b.cursor = std::stoi(line.substr(7)); } catch (...) {}
            else if (line.size() >= 7 && line.substr(0, 7) == "EQUITY:")
                try { b.equity = std::stod(line.substr(7)); } catch (...) {}
            // A legacy TICKFILLS: line (the removed tick-fills toggle) matches no
            // branch and is ignored.
            else if (line.size() >= 10 && line.substr(0, 10) == "IND_FLAGS:") {
                try {
                    unsigned f = static_cast<unsigned>(std::stoul(line.substr(10)));
                    b.ind.sma20     = (f & 1u)   != 0;
                    b.ind.sma50     = (f & 2u)   != 0;
                    b.ind.ema20     = (f & 4u)   != 0;
                    b.ind.bbands    = (f & 8u)   != 0;
                    b.ind.vwap      = (f & 16u)  != 0;
                    b.ind.vwapBands = (f & 32u)  != 0;
                    b.ind.volume    = (f & 64u)  != 0;
                    b.ind.rsi       = (f & 128u) != 0;
                    b.indSet = true;
                } catch (...) {}
            }
            else if (line.size() >= 9  && line.substr(0, 9)  == "IND_SMA1:")
                try { b.ind.smaPeriod1 = std::stoi(line.substr(9));  b.indSet = true; } catch (...) {}
            else if (line.size() >= 9  && line.substr(0, 9)  == "IND_SMA2:")
                try { b.ind.smaPeriod2 = std::stoi(line.substr(9));  b.indSet = true; } catch (...) {}
            else if (line.size() >= 8  && line.substr(0, 8)  == "IND_EMA:")
                try { b.ind.emaPeriod  = std::stoi(line.substr(8));  b.indSet = true; } catch (...) {}
            else if (line.size() >= 14 && line.substr(0, 14) == "IND_BB_PERIOD:")
                try { b.ind.bbPeriod   = std::stoi(line.substr(14)); b.indSet = true; } catch (...) {}
            else if (line.size() >= 13 && line.substr(0, 13) == "IND_BB_SIGMA:")
                try { b.ind.bbSigma    = std::stod(line.substr(13)); b.indSet = true; } catch (...) {}
            else if (line.size() >= 8  && line.substr(0, 8)  == "IND_RSI:")
                try { b.ind.rsiPeriod  = std::stoi(line.substr(8));  b.indSet = true; } catch (...) {}
        }
    }

    // Spawn missing instances so saved blocks beyond index 0 land.
    // CreateTradingWindows() only spawns replay instance 0; the other
    // per-window loaders (Task #86) do the same pre-pass for their types.
    int maxInst = -1;
    for (const auto& b : blocks)
        if (b.instanceIdx > maxInst) maxInst = b.instanceIdx;
    while (maxInst >= (int)g_replayEntries.size() &&
           (int)g_replayEntries.size() < kMaxMultiWin)
        SpawnReplayWindow((int)g_replayEntries.size());

    // Apply blocks to existing replay windows
    for (const auto& b : blocks) {
        if (b.instanceIdx < 0 || b.instanceIdx >= (int)g_replayEntries.size()) continue;
        auto& re = g_replayEntries[b.instanceIdx];
        if (!re.win || b.symbol.empty()) continue;

        re.win->setGroupId(b.groupId);
        re.win->SetSymbol(b.symbol);
        // Back-compat: if legacy DATE: produced both endpoints equal, this is
        // identical to setDate(). New configs supply DATE_FROM/DATE_TO directly.
        re.win->setDateFrom(b.dateFrom.c_str());
        re.win->setDateTo(b.dateTo.empty() ? b.dateFrom.c_str() : b.dateTo.c_str());

        if (b.session >= 0 && b.session <= 3)
            re.win->setSession(static_cast<core::services::ReplaySession>(b.session));
        if (b.tf >= 0 && b.tf <= 8)
            re.win->setTimeframe(static_cast<core::Timeframe>(b.tf));

        re.win->setSpeed(b.speed);
        re.win->setMode(b.mode == 1 ? ui::ReplayWindow::Mode::Operate
                                     : ui::ReplayWindow::Mode::Analysis);
        re.win->setCursorBarIdx(b.cursor);
        re.win->setStartingCash(b.equity);
        if (b.indSet) re.win->setIndicatorSettings(b.ind);
    }
}

static std::vector<WatchlistSaveBlock> LoadWatchlistsFromFile() {
    std::vector<WatchlistSaveBlock> result;
    std::ifstream f(WatchlistsFilePath());
    if (!f.is_open()) f.open(core::services::LegacyConfigFilePath("watchlists.cfg"));
    if (!f.is_open()) return result;

    std::string line;
    while (std::getline(f, line)) {
        if (line.size() >= 9 && line.substr(0, 9) == "INSTANCE:") {
            WatchlistSaveBlock b;
            try { b.instanceId = std::stoi(line.substr(9)); } catch (...) {}
            result.push_back(std::move(b));
        } else if (!result.empty() && line.size() >= 6 && line.substr(0, 6) == "GROUP:") {
            try { result.back().groupId = std::stoi(line.substr(6)); } catch (...) {}
        } else if (!result.empty() && line.size() >= 5 && line.substr(0, 5) == "OPEN:") {
            try { result.back().open = std::stoi(line.substr(5)) != 0; } catch (...) {}
        } else if (!result.empty() && line.size() >= 6 && line.substr(0, 6) == "WATCH:") {
            result.back().watchlists.push_back({line.substr(6), {}});
        } else if (!result.empty() && !result.back().watchlists.empty() && !line.empty()) {
            core::WatchlistItem item;
            std::istringstream ss(line);
            std::string tok;
            int col = 0;
            while (std::getline(ss, tok, ',')) {
                switch (col++) {
                    case 0: item.symbol      = tok; break;
                    case 1: item.secType     = tok; break;
                    case 2: item.primaryExch = tok; break;
                    case 3: item.currency    = tok; break;
                    case 4: try { item.conId = std::stoi(tok); } catch (...) {} break;
                    case 5: item.description = tok; break;
                }
            }
            if (!item.symbol.empty())
                result.back().watchlists.back().items.push_back(std::move(item));
        }
    }
    return result;
}

// Watchlist: an index row (IND, or a known index symbol) as a contract spec on
// its exchange. False for anything else (stock path).
static bool WatchlistIndexSpec(const std::string& sym, const std::string& secType,
                               const std::string& exch, core::ContractSpec& spec) {
    auto known = IndexExchanges().find(sym);
    if (secType != "IND" && known == IndexExchanges().end()) return false;
    spec = core::ContractSpec{};
    spec.symbol   = sym;
    spec.secType  = "IND";
    spec.currency = "USD";
    spec.exchange = !exch.empty() ? exch
                  : (known != IndexExchanges().end() ? known->second : std::string());
    return true;
}

static void SpawnWatchlistWindow(int idx) {
    WatchlistEntry e;
    e.win = new ui::WatchlistWindow();
    e.win->setInstanceId(idx + 1);
    e.win->setGroupId((idx % core::kNumGroups) + 1);
    e.win->setReqIdBase(WatchlistCdId(idx), WatchlistMktBase(idx));

    // An index (IND) must be requested on its own exchange — a bare symbol
    // resolves as a stock and IB answers 200 (no security definition).
    e.win->OnReqContractDetails = [idx](int reqId, const std::string& sym,
                                        const std::string& secType,
                                        const std::string& exch) {
        if (!g_IBClient || !g_IBClient->IsConnected()) return;
        if (core::ContractSpec spec; WatchlistIndexSpec(sym, secType, exch, spec))
            g_IBClient->ReqContractDetailsSpec(reqId, spec);
        else
            g_IBClient->ReqContractDetails(reqId, sym);
    };
    e.win->OnReqMktData = [](int reqId, const std::string& sym,
                              const std::string& secType, const std::string& exch,
                              const std::string& /*currency*/) {
        if (!g_IBClient || !g_IBClient->IsConnected()) return;
        if (core::ContractSpec spec; WatchlistIndexSpec(sym, secType, exch, spec))
            g_IBClient->ReqMarketDataSpec(reqId, spec, "165");   // no RTVolume for an index
        else
            g_IBClient->ReqMarketData(reqId, sym, "165,233");
    };
    e.win->OnCancelMktData = [](int reqId) {
        if (g_IBClient && g_IBClient->IsConnected())
            g_IBClient->CancelMarketData(reqId);
    };
    e.win->OnBroadcastSymbol = [idx](const std::string& sym) {
        if (idx < (int)g_watchlistEntries.size() && g_watchlistEntries[idx].win)
            BroadcastGroupSymbol(g_watchlistEntries[idx].win->groupId(), sym);
    };
    e.win->OnOpenChart = [](const std::string& sym) {
        int newIdx = (int)g_chartEntries.size();
        if (newIdx < kMaxMultiWin) {
            SpawnChartWindow(newIdx);
            if (!g_chartEntries.empty() && g_chartEntries.back().win)
                g_chartEntries.back().win->SetSymbol(sym);
        }
    };
    e.win->OnOpenOrderBook = [](const std::string& sym) {
        int newIdx = (int)g_tradingEntries.size();
        if (newIdx < kMaxMultiWin) {
            SpawnTradingWindow(newIdx);
            if (!g_tradingEntries.empty() && g_tradingEntries.back().win)
                ApplyTradingSymbol(g_tradingEntries.back(), sym);
        }
    };

    e.win->AddDefaultsIfEmpty();
    if (idx < (int)g_watchlistEntries.size() && !g_watchlistEntries[idx].win)
        g_watchlistEntries[idx] = std::move(e);   // reuse a slot freed by a close
    else
        g_watchlistEntries.push_back(std::move(e));
}

// First free slot, else one past the end. Slots are never erased — the
// per-instance callback lambdas capture their index by value, so shifting the
// vector would silently repoint them at the wrong window.
static int NextWatchlistSlot() {
    for (int i = 0; i < (int)g_watchlistEntries.size(); ++i)
        if (!g_watchlistEntries[i].win) return i;
    return (int)g_watchlistEntries.size();
}

// Closing a watchlist destroys the instance rather than just hiding it: a
// hidden-but-present window leaves an entry in the Windows menu that the user
// has no way to remove, and it comes back on every restart.
static void PruneClosedWatchlists() {
    for (auto& we : g_watchlistEntries) {
        if (!we.win || we.win->open()) continue;
        we.win->CancelAll();
        delete we.win;
        we.win = nullptr;
    }
}

// ---- Per-WatchlistWindow view settings (watchlist-settings.cfg) ------------
// Column visibility, sort column/direction, and active tab per instance. The
// watchlist *content* (symbols/tabs/group) lives in watchlists.cfg; this file
// carries only the view preferences, mirroring scanner-settings.cfg.
static size_t g_lastWatchlistSettingsHash = 0;

static std::string BuildWatchlistSettingsText() {
    if (g_watchlistEntries.empty()) return std::string();
    std::vector<core::services::StateBlock> blocks;
    blocks.reserve(g_watchlistEntries.size());
    for (int i = 0; i < (int)g_watchlistEntries.size(); ++i) {
        const auto& we = g_watchlistEntries[i];
        if (!we.win || !we.win->open()) continue;
        core::services::StateBlock b;
        b.instance = i;
        we.win->SerializeSettings(b);
        blocks.push_back(std::move(b));
    }
    return core::services::FormatStateBlocks(blocks);
}

static void SaveWatchlistSettingsFile() {
    std::string text = BuildWatchlistSettingsText();
    // Not text.empty(): with every window closed the file must still be
    // rewritten, or its stale blocks respawn the windows on restart.
    if (g_watchlistEntries.empty()) return;
    size_t h = std::hash<std::string>{}(text);
    if (h == g_lastWatchlistSettingsHash) return;
    std::string path = core::services::ConfigFilePath("watchlist-settings.cfg");
    if (path.empty()) return;
    if (core::services::AtomicWriteText(path, text))
        g_lastWatchlistSettingsHash = h;
}

static void LoadWatchlistSettingsFromFile() {
    using namespace core::services;
    std::string path = ConfigFilePath("watchlist-settings.cfg");
    if (path.empty()) return;
    bool exists = false;
    std::string contents = ReadTextFile(path, &exists);
    if (!exists) return;
    auto blocks = ParseStateBlocks(contents);
    // Spawn missing instances so saved blocks beyond index 0 land.
    int maxInst = -1;
    for (const auto& b : blocks)
        if (b.instance > maxInst) maxInst = b.instance;
    while (maxInst >= (int)g_watchlistEntries.size() &&
           (int)g_watchlistEntries.size() < kMaxMultiWin)
        SpawnWatchlistWindow((int)g_watchlistEntries.size());
    for (const auto& b : blocks) {
        if (b.instance < 0 || b.instance >= (int)g_watchlistEntries.size()) continue;
        auto& we = g_watchlistEntries[b.instance];
        if (!we.win) continue;
        we.win->ApplySettings(b);
    }
    g_lastWatchlistSettingsHash = std::hash<std::string>{}(contents);
}

// ---- Company long-name enrichment (Portfolio + Scanner) --------------------
// IB position feeds and scanner data carry no company long-name, so we resolve
// it over the socket API the same way the Watchlist does: reqContractDetails →
// contractDetails.longName. A symbol→name cache dedupes requests across windows;
// a throttled queue drains one request per frame (contract-details are cheap but
// a 50-row scan shouldn't fire 50 requests in one frame). reqId pool 20000–20999
// is unused elsewhere (chart pools stop at 16999, WSH ends at 8199, P&L at 9999).
static std::unordered_map<std::string, std::string> g_companyNames;   // symbol → long name
static std::unordered_set<std::string>              g_companyNameRequested;
static std::deque<std::string>                      g_companyNameQueue;
static std::unordered_map<int, std::string>         g_companyNameReqToSym;
static int g_nextCompanyNameReqId = 20000;

// Push a resolved name to every window that shows it.
static void ApplyCompanyName(const std::string& sym, const std::string& name) {
    if (g_PortfolioWindow) g_PortfolioWindow->SetCompanyName(sym, name);
    for (auto& se : g_scannerEntries)
        if (se.win) se.win->SetCompanyName(sym, name);
}

// Ensure a long-name lookup is scheduled for `sym`. Immediate no-op / push when
// already cached; otherwise queued for DrainCompanyNameQueue().
static void ResolveCompanyName(const std::string& sym) {
    if (sym.empty()) return;
    auto it = g_companyNames.find(sym);
    if (it != g_companyNames.end()) { ApplyCompanyName(sym, it->second); return; }
    if (g_companyNameRequested.count(sym)) return;   // request already in flight
    g_companyNameRequested.insert(sym);
    g_companyNameQueue.push_back(sym);
}

// Drain one queued name lookup per frame (called from RenderTradingUI).
static void DrainCompanyNameQueue() {
    if (!g_IBClient || g_companyNameQueue.empty()) return;
    std::string sym = g_companyNameQueue.front();
    g_companyNameQueue.pop_front();
    int reqId = g_nextCompanyNameReqId++;
    if (g_nextCompanyNameReqId > 20999) g_nextCompanyNameReqId = 20000;
    g_companyNameReqToSym[reqId] = sym;
    g_IBClient->ReqContractDetails(reqId, sym);
}

static int ReplayBaseReqId(int idx) { return 11000 + idx * 100; }

static void SpawnReplayWindow(int idx) {
    ReplayEntry e;
    e.baseReqId = ReplayBaseReqId(idx);
    e.histId    = e.baseReqId + 0;
    e.extId     = e.baseReqId + 1;
    e.win       = new ui::ReplayWindow();
    e.win->setInstanceId(idx + 1);
    e.win->setGroupId((idx % core::kNumGroups) + 1);

    e.win->OnDataRequest = [idx](const std::string& sym,
                                  const std::string& dateFrom,
                                  const std::string& dateTo,
                                  core::services::ReplaySession /*session*/,
                                  core::Timeframe tf) {
        if (!g_IBClient || !g_IBClient->IsConnected()) return;
        if (idx < 0 || idx >= (int)g_replayEntries.size()) return;
        auto& re = g_replayEntries[idx];
        // Only cancel if a prior request is in-flight (avoids spurious error 366)
        if (re.histActive)
            g_IBClient->CancelHistoricalData(re.histId);
        re.histActive = true;
        re.pendingBars = core::BarSeries{};
        re.pendingBars.symbol    = sym;
        re.pendingBars.timeframe = tf;

        // End-datetime in IB format: yyyymmdd-hh:mm:ss (UTC dash format).
        std::string cleanTo = dateTo.empty() ? dateFrom : dateTo;
        cleanTo.erase(std::remove(cleanTo.begin(), cleanTo.end(), '-'), cleanTo.end());
        std::string endDt = cleanTo + "-23:59:59";

        // Duration: compute span in days when range is multi-day; fall back to
        // the timeframe's default single-day-ish duration when from==to.
        auto parseYmd = [](const std::string& s) -> std::time_t {
            int y = 0, m = 0, d = 0;
            if (std::sscanf(s.c_str(), "%d-%d-%d", &y, &m, &d) != 3) return 0;
            std::tm tm{};
            tm.tm_year = y - 1900; tm.tm_mon = m - 1; tm.tm_mday = d;
            tm.tm_hour = 12;
            return core::services::Timegm(&tm);
        };
        std::string duration = core::TimeframeIBDuration(tf);
        if (!dateFrom.empty() && !dateTo.empty() && dateFrom != dateTo) {
            std::time_t tFrom = parseYmd(dateFrom);
            std::time_t tTo   = parseYmd(dateTo);
            if (tFrom > 0 && tTo > tFrom) {
                int spanDays = static_cast<int>((tTo - tFrom) / 86400) + 1;
                if (spanDays < 1) spanDays = 1;
                // IB caps " D" units at 365; longer spans must be expressed in years.
                if (spanDays > 365)
                    duration = std::to_string((spanDays + 364) / 365) + " Y";
                else
                    duration = std::to_string(spanDays) + " D";
            }
        }

        g_IBClient->ReqHistoricalData(re.histId, sym,
                                      duration,
                                      core::TimeframeIBBarSize(tf),
                                      true, endDt);
        g_replayWindowsDirty = true;
    };

    e.win->OnPaperOrderSubmit = [idx](const core::Order& o) -> int {
        if (idx < 0 || idx >= (int)g_replayEntries.size()) return -1;
        auto& re = g_replayEntries[idx];
        if (!re.win) return -1;
        int localId = re.win->nextLocalId();
        re.win->incNextLocalId();
        (void)o;
        return localId;
    };

    e.win->OnPaperOrderCancel = [idx](int localId) {
        (void)idx; (void)localId;
        // The window handles removal from its own m_book directly.
    };

    e.win->OnCursorMove = [idx](std::time_t cursorTime) {
        if (idx < 0 || idx >= (int)g_replayEntries.size()) return;
        auto& re = g_replayEntries[idx];
        if (!re.win) return;
        int gid = re.win->groupId();
        double now = ImGui::GetTime();
        auto it = g_lastReplayCursorBroadcast.find(gid);
        if (it != g_lastReplayCursorBroadcast.end() && now - it->second < 0.1)
            return;  // throttle 100ms
        g_lastReplayCursorBroadcast[gid] = now;
        BroadcastReplayCursor(gid, cursorTime, idx);
        g_replayWindowsDirty = true;
    };

    g_replayEntries.push_back(std::move(e));
}

// Place an order built by the Options Chain ticket. Combos record their
// Portfolio link (the opening legs).
static void SubmitChainOrder(const core::Order& o) {
    if (!g_IBClient || !g_IBClient->IsConnected()) return;
    core::Order order = o;
    order.orderId     = g_nextOrderId++;
    order.account     = g_selectedAccount;
    order.status      = core::OrderStatus::Pending;
    order.submittedAt = std::time(nullptr);
    for (auto& te : g_tradingEntries)
        if (te.win) te.win->SetNextOrderId(g_nextOrderId);
    g_liveOrders[order.orderId] = order;
    g_pendingLocalAccept.insert(order.orderId);
    if (g_OrdersWindow) g_OrdersWindow->OnOpenOrder(order);
    // Authoritative combo linkage: the app knows this combo's exact legs, so
    // record them (by conId) — the resulting positions then group with
    // certainty in the Portfolio instead of being guessed from net positions.
    if (g_PortfolioWindow && order.spec.comboLegs.size() >= 2) {
        auto ids = ComboLinkLegs(order);
        if (ids.size() >= 2) g_PortfolioWindow->RecordComboLink(ids);
    }
    PushWorkingComboLegs();
    g_IBClient->PlaceOrder(order);
}

static void CreateTradingWindows() {
    // Singleton windows
    delete g_PortfolioWindow;   g_PortfolioWindow   = new ui::PortfolioWindow();
    g_PortfolioWindow->AccountLabel = [](const std::string& a) { return AccountLabel(a); };
    g_PortfolioWindow->OnBroadcastSymbol = [](const std::string& sym) {
        BroadcastGroupSymbol(g_PortfolioWindow->groupId(), sym);
    };
    // Protect a held option position (Case B): place the TP/SL as standalone
    // closing orders (no parent), OCA-linked so one filling cancels the other.
    g_PortfolioWindow->OnAnalyze = [](const std::vector<long>& conIds,
                                      const std::string& label, const std::string& sym) {
        PinAnalysis(conIds, label, sym);
    };
    g_PortfolioWindow->OnRoll = [](const std::vector<core::Position>& legs) {
        if (g_OptionsChainWindow) g_OptionsChainWindow->StageRoll(legs);
    };
    g_PortfolioWindow->OnClose = [](const std::vector<core::Position>& legs) {
        if (g_OptionsChainWindow) g_OptionsChainWindow->StageClose(legs);
    };
    g_PortfolioWindow->OnProtectPosition = [](const std::vector<core::Order>& children) {
        if (!g_IBClient || !g_IBClient->IsConnected() || children.empty()) return;
        const std::time_t now = std::time(nullptr);
        const std::string oca = children.size() > 1
            ? ("OPR_" + std::to_string(g_nextOrderId)) : std::string{};
        for (const core::Order& src : children) {
            core::Order c = src;
            // Shares go through the plain stock path (as the chart / DOM send
            // them); a spec'd STK contract would need its primary exchange.
            if (c.spec.secType == "STK") c.spec = core::ContractSpec{};
            c.orderId     = g_nextOrderId++;
            c.parentId    = 0;                       // no parent — the position is the position
            c.ocaGroup    = oca;
            c.ocaType     = oca.empty() ? 0 : 1;
            c.transmit    = true;
            c.account     = g_selectedAccount;
            c.status      = core::OrderStatus::Pending;
            c.submittedAt = now;
            c.updatedAt   = now;
            g_liveOrders[c.orderId] = c;
            g_pendingLocalAccept.insert(c.orderId);
            if (g_OrdersWindow) g_OrdersWindow->OnOpenOrder(c);
            g_IBClient->PlaceOrder(c);
        }
        for (auto& te : g_tradingEntries)
            if (te.win) te.win->SetNextOrderId(g_nextOrderId);
    };
    delete g_OrdersWindow;      g_OrdersWindow      = new ui::OrdersWindow();
    delete g_OptionsChainWindow; g_OptionsChainWindow = new ui::OptionsChainWindow();
    delete g_StrategyAnalysisWindow;
    g_StrategyAnalysisWindow = new ui::StrategyAnalysisWindow();
    g_StrategyAnalysisWindow->open() = g_analysisOpenPref;
    g_StrategyAnalysisWindow->OnUnpin = []() { UnpinAnalysis(); };
    g_OptionsChainWindow->OnShowAnalysis = []() {
        UnpinAnalysis();   // the ticket's Analysis button returns to the cart
        if (g_StrategyAnalysisWindow) g_StrategyAnalysisWindow->open() = true;
    };
    g_OptionsChainWindow->OnBroadcastSymbol = [](const std::string& sym) {
        BroadcastGroupSymbol(g_OptionsChainWindow->groupId(), sym);
    };
    g_OptionsChainWindow->OnReqMatchingSymbols = [](const std::string& pattern) {
        if (g_IBClient) g_IBClient->ReqMatchingSymbols(8000, pattern);
    };
    // Confirm popup: ask IB for the margin impact (whatIf — nothing is placed).
    g_OptionsChainWindow->OnWhatIf = [](const core::Order& o) {
        if (!g_IBClient || !g_IBClient->IsConnected()) {
            g_OptionsChainWindow->SetWhatIfError("not connected");
            return;
        }
        core::Order w = o;
        w.orderId  = g_nextOrderId++;
        w.account  = g_selectedAccount;
        w.whatIf   = true;
        w.transmit = true;
        w.parentId = 0;
        w.ocaGroup.clear();
        w.ocaType  = 0;
        for (auto& te : g_tradingEntries)
            if (te.win) te.win->SetNextOrderId(g_nextOrderId);
        g_whatIfOrderId = w.orderId;
        g_whatIfIds.insert(w.orderId);
        g_IBClient->PlaceOrder(w);
    };
    g_OptionsChainWindow->OnOrderSubmit = [](const core::Order& o) { SubmitChainOrder(o); };
    // Bracket submit (native IB attached): entry + 0..2 protective children.
    // The children carry parentId = entryId and a shared OCA group; only the
    // last child transmits, so IB activates the whole bracket at once and holds
    // the children server-side (they survive an app restart and protect a
    // resting/unfilled entry). See options-brackets.md §4.
    g_OptionsChainWindow->OnBracketSubmit =
        [](const core::Order& entry, const std::vector<core::Order>& children) {
        if (!g_IBClient || !g_IBClient->IsConnected()) return;
        const std::time_t now = std::time(nullptr);

        // Stamp identity/account, mirror into the blotter, and submit one order.
        auto place = [&](const core::Order& src) {
            core::Order o = src;
            o.account     = g_selectedAccount;
            o.status      = core::OrderStatus::Pending;
            o.submittedAt = now;
            o.updatedAt   = now;
            g_liveOrders[o.orderId] = o;
            g_pendingLocalAccept.insert(o.orderId);
            if (g_OrdersWindow) g_OrdersWindow->OnOpenOrder(o);
            g_IBClient->PlaceOrder(o);
        };

        const bool hasChildren = !children.empty();

        // Parent (entry). transmit=false when it has children — the last child
        // transmit=true below activates the chain.
        core::Order e = entry;
        e.orderId  = g_nextOrderId++;
        e.parentId = 0;
        e.transmit = !hasChildren;
        place(e);

        // Authoritative combo linkage for the opening entry only (the closing
        // children reuse the same conIds, so recording them would be redundant).
        if (g_PortfolioWindow && e.spec.comboLegs.size() >= 2) {
            const auto ids = ComboLinkLegs(e);
            if (ids.size() >= 2) g_PortfolioWindow->RecordComboLink(ids);
        }
        PushWorkingComboLegs();

        if (hasChildren) {
            const std::string oca = "OBR_" + std::to_string(e.orderId);
            for (std::size_t i = 0; i < children.size(); ++i) {
                core::Order c = children[i];
                c.orderId  = g_nextOrderId++;
                c.parentId = e.orderId;
                c.ocaGroup = oca;
                c.ocaType  = 1;             // cancel-with-block: one fill cancels the sibling
                c.transmit = (i + 1 == children.size());
                place(c);
            }
        }

        for (auto& te : g_tradingEntries)
            if (te.win) te.win->SetNextOrderId(g_nextOrderId);
    };

    g_OptionsChainWindow->OnRequestUnderlying =
        [](const std::string& sym, const std::string& secType) {
        if (!g_IBClient || !g_IBClient->IsConnected() || sym.empty()) return;
        g_IBClient->CancelMarketData(ui::OptionsChainWindow::kUnderlyingMktId);
        g_tickerSymbols[ui::OptionsChainWindow::kUnderlyingMktId] = sym;
        if (secType == "IND") {
            // Cash-settled index: the underlying is an IND on its native
            // exchange (SMART does not resolve an index). Seed the common ones;
            // an empty exchange lets IB try to resolve the rest.
            const auto& kIdxExch = IndexExchanges();
            core::ContractSpec spec;
            spec.symbol   = sym;
            spec.secType  = "IND";
            spec.currency = "USD";
            auto it = kIdxExch.find(sym);
            if (it != kIdxExch.end()) spec.exchange = it->second;
            // conId first — reqSecDefOptParams cannot be issued without it.
            g_IBClient->ReqContractDetailsSpec(ui::OptionsChainWindow::kUnderlyingCdId, spec);
            g_IBClient->ReqMarketDataSpec(ui::OptionsChainWindow::kUnderlyingMktId, spec, "");
        } else {
            // Stocks / ETFs: proven bare-symbol path (STK/SMART).
            g_IBClient->ReqContractDetails(ui::OptionsChainWindow::kUnderlyingCdId, sym);
            g_IBClient->ReqMarketData(ui::OptionsChainWindow::kUnderlyingMktId, sym, "");
        }
    };

    // 1-year daily implied-volatility history for IV Rank / percentile.
    g_OptionsChainWindow->OnRequestIvHistory =
        [](int reqId, const std::string& sym, const std::string& secType) -> bool {
        if (!g_IBClient || !g_IBClient->IsConnected() || sym.empty()) return false;
        if (secType == "IND") {
            core::ContractSpec spec;
            spec.symbol   = sym;
            spec.secType  = "IND";
            spec.currency = "USD";
            auto it = IndexExchanges().find(sym);
            if (it != IndexExchanges().end()) spec.exchange = it->second;
            g_IBClient->ReqHistoricalDataSpec(reqId, spec, "1 Y", "1 day", true,
                                              "OPTION_IMPLIED_VOLATILITY");
        } else {
            g_IBClient->ReqHistoricalData(reqId, sym, "1 Y", "1 day", true, "",
                                          "OPTION_IMPLIED_VOLATILITY");
        }
        return true;
    };
    g_OptionsChainWindow->OnCancelIvHistory = [](int reqId) {
        if (g_IBClient && g_IBClient->IsConnected())
            g_IBClient->CancelHistoricalData(reqId);
    };

    g_OptionsChainWindow->OnReqOptionStrikes =
        [](int reqId, const std::string& sym, const std::string& expiry) {
            if (!g_IBClient || !g_IBClient->IsConnected()) return;
            // strike 0 + right "C" is a wildcard: IB returns every call strike
            // for this expiry (put strikes are the same set), which is the
            // authoritative tradeable strike list.
            core::ContractSpec spec;
            spec.symbol   = sym;
            spec.secType  = "OPT";
            spec.exchange = "SMART";
            spec.currency = "USD";
            spec.lastTradeDateOrContractMonth = expiry;
            spec.strike   = 0.0;
            spec.right    = "C";
            g_IBClient->ReqContractDetailsSpec(reqId, spec);
        };

    g_OptionsChainWindow->OnReqOptionLegConId =
        [](int reqId, const core::OptionContractKey& k, const std::string& tradingClass) {
            if (!g_IBClient || !g_IBClient->IsConnected()) return;
            // Full single-leg spec so reqContractDetails returns exactly this
            // contract and its conId (needed to build the BAG combo). For an
            // index the class (e.g. SPXW) disambiguates a dual-class expiry.
            core::ContractSpec spec;
            spec.symbol   = k.symbol;
            spec.secType  = "OPT";
            spec.exchange = "SMART";
            spec.currency = "USD";
            spec.lastTradeDateOrContractMonth = k.expiry;
            spec.strike   = k.strike;
            spec.right    = std::string(1, k.right);
            spec.tradingClass = tradingClass;
            g_IBClient->ReqContractDetailsSpec(reqId, spec);
        };

    g_OptionsChainWindow->OnAllocOptionReqId = []() { return AllocOptionMktId(); };
    g_OptionsChainWindow->OnSubscribeOption =
        [](int reqId, const core::OptionContractKey& k,
           const std::string& tradingClass, const std::string& multiplier) {
            if (!g_IBClient || !g_IBClient->IsConnected()) return;
            core::ContractSpec spec;
            spec.symbol       = k.symbol;
            spec.secType      = "OPT";
            spec.exchange     = "SMART";
            spec.currency     = "USD";
            spec.lastTradeDateOrContractMonth = k.expiry;
            spec.strike       = k.strike;
            spec.right        = std::string(1, k.right);
            spec.tradingClass = tradingClass;
            spec.multiplier   = multiplier.empty() ? "100" : multiplier;
            // 100/101 = call/put open interest, 106 = option implied vol (the
            // model computation the chain displays).
            g_IBClient->ReqMarketDataSpec(reqId, spec, "100,101,106");
        };
    g_OptionsChainWindow->OnCancelOption = [](int reqId) {
        if (g_IBClient && g_IBClient->IsConnected())
            g_IBClient->CancelMarketData(reqId);
    };
    g_OptionsChainWindow->OnReqSecDefOptParams =
        [](int reqId, const std::string& sym, const std::string& secType,
           int underlyingConId) {
            if (g_IBClient)
                g_IBClient->ReqSecDefOptParams(reqId, sym, "",
                                               secType.empty() ? "STK" : secType,
                                               underlyingConId);
        };

    delete g_WshCalendarWindow; g_WshCalendarWindow = new ui::WshCalendarWindow();

    g_WshCalendarWindow->OnReqWshEvents = [](int reqId, long conId) {
        if (g_IBClient && !g_wshDisabled) g_IBClient->ReqWshEventData(reqId, conId);
    };
    g_WshCalendarWindow->OnCancelWshEvents = [](int reqId) {
        if (g_IBClient) g_IBClient->CancelWshEventData(reqId);
    };
    g_WshCalendarWindow->OnBroadcastSymbol = [](const std::string& sym) {
        BroadcastGroupSymbol(1, sym);
    };

    // Spawn first instance of each multi-window type
    // Each comes back open or closed as the user left it (app-prefs.cfg). A
    // closed Watchlist isn't created at all: it would subscribe its defaults.
    SpawnChartWindow(0);
    SpawnTradingWindow(0);
    SpawnScannerWindow(0);
    SpawnNewsWindow(0);
    if (g_windowOpenPrefs.watchlist) SpawnWatchlistWindow(0);
    SpawnReplayWindow(0);
    g_chartEntries[0].win->open()   = g_windowOpenPrefs.chart;
    g_tradingEntries[0].win->open() = g_windowOpenPrefs.dom;
    g_scannerEntries[0].win->open() = g_windowOpenPrefs.scanner;
    g_replayEntries[0].win->open()  = g_windowOpenPrefs.replay;
    g_PortfolioWindow->open()       = g_windowOpenPrefs.portfolio;
    g_OrdersWindow->open()          = g_windowOpenPrefs.orders;

    // Wire OrdersWindow
    g_OrdersWindow->AccountLabel  = [](const std::string& a) { return AccountLabel(a); };
    g_OrdersWindow->OnBroadcastSymbol = [](const std::string& sym) {
        BroadcastGroupSymbol(g_OrdersWindow->groupId(), sym);
    };
    g_OrdersWindow->OnCancelOrder = [](int orderId) {
        if (RefuseExternalOrder(orderId)) return;
        if (g_IBClient) g_IBClient->CancelOrder(orderId);
    };
    g_OrdersWindow->OnModifyOrderFull = [](const core::Order& edited) {
        ApplyOrderModification(edited);
    };
    // Attach a TP/SL bracket to a live working order (Case A): submit the
    // children with parentId = the working order + a shared OCA group. IB holds
    // them dormant against the still-live parent and activates them on its fill.
    g_OrdersWindow->OnAttachBracket = AttachBracketToOrder;
    g_OrdersWindow->OnLoadHistory = [](const std::string& sym,
                                       const std::string& side,
                                       const std::string& dateFrom) {
        if (g_IBClient) g_IBClient->ReqExecutions(8001, sym, side, dateFrom);
    };
    // Price-ladder quote: subscribe to the edited order's own contract on the
    // reserved reqId; ticks route back via onTickPrice / onTickReqParams above.
    g_OrdersWindow->OnRequestQuote = [](const core::ContractSpec& spec) {
        if (!g_IBClient || !g_IBClient->IsConnected()) return;
        g_IBClient->CancelMarketData(ui::OrdersWindow::kQuoteReqId);
        // A futures order carries no spec; quote it as the future, not a stock.
        if (spec.secType == "STK" && core::services::IsFuturesSymbol(spec.symbol))
            g_IBClient->ReqMarketData(ui::OrdersWindow::kQuoteReqId, spec.symbol, "");
        else
            g_IBClient->ReqMarketDataSpec(ui::OrdersWindow::kQuoteReqId, spec, "");
    };
    // Combo (BAG) orders: subscribe one line per leg (reqId kLegQuoteBase+i);
    // OrdersWindow synthesizes the combo net from the legs.
    g_OrdersWindow->OnRequestLegQuotes = [](const std::vector<core::ContractSpec>& legs) {
        if (!g_IBClient || !g_IBClient->IsConnected()) return;
        for (int i = 0; i < (int)legs.size() && i < ui::OrdersWindow::kMaxLegQuotes; ++i) {
            const int rid = ui::OrdersWindow::kLegQuoteBase + i;
            g_IBClient->CancelMarketData(rid);
            g_IBClient->ReqMarketDataSpec(rid, legs[i], "");
        }
    };
    g_OrdersWindow->OnResolveComboLeg = [](long conId, const std::string& secType,
                                           const std::string& symbol) {
        if (!g_IBClient || !g_IBClient->IsConnected()) return;
        core::ContractSpec spec;
        spec.conId    = conId;
        spec.symbol   = symbol;
        spec.secType  = secType;
        spec.exchange = "SMART";
        spec.currency = "USD";
        g_IBClient->ReqContractDetailsSpec(AllocComboLegLookupId(), spec);
    };
    g_OrdersWindow->OnCancelQuote = []() {
        if (!g_IBClient) return;
        g_IBClient->CancelMarketData(ui::OrdersWindow::kQuoteReqId);
        for (int i = 0; i < ui::OrdersWindow::kMaxLegQuotes; ++i)
            g_IBClient->CancelMarketData(ui::OrdersWindow::kLegQuoteBase + i);
    };
}

// Walk every active subscription registered against the current IB session and
// queue an explicit cancel.  Called on both shutdown paths (user Disconnect
// menu click + app exit) BEFORE g_IBClient->Disconnect() so IB Gateway sees
// orderly cancels rather than pending writes against a closing socket — the
// "Can't write, socket client is closing" log line was IB reporting it had
// queued depth / market-data updates for our active subscriptions when our
// eDisconnect() torn down the TCP socket out from under them.
//
// Catches the dominant per-instance subscriptions (market data, depth, hist,
// tick-by-tick) plus the four /ES + /NQ futures health feeds.  Watchlist and
// WshCalendar windows own their cancels in their dtors via CancelAll().
// Singleton account-level subscriptions (account updates, PnL, etc.) are
// already cancelled by the Disconnect() caller.
// IB news bulletins: ones already shown (a reconnect replays the day's), and when
// the replay after a connect is over.
static std::unordered_set<std::string> g_seenBulletins;
static double g_bulletinQuietUntil = 0.0;
static constexpr double kBulletinReplaySec = 5.0;

static void CancelAllSubscriptions() {
    if (!g_IBClient) return;
    UnpinAnalysis();
    g_IBClient->CancelNewsBulletins();
    for (const auto& [sym, id] : g_alertFeedIds) g_IBClient->CancelMarketData(id);
    g_alertFeedIds.clear();
    g_alertFeedSyms.clear();

    for (auto& ce : g_chartEntries) {
        if (ce.mktId)  g_IBClient->CancelMarketData(ce.mktId);
        if (ce.histId) g_IBClient->CancelHistoricalData(ce.histId);
        if (ce.extStreamActive && ce.extId)
            g_IBClient->CancelHistoricalData(ce.extId);
    }

    for (auto& te : g_tradingEntries) {
        if (te.mktId)   g_IBClient->CancelMarketData(te.mktId);
        if (te.depthId) g_IBClient->CancelMktDepth(te.depthId,
                            te.win ? te.win->useL2() : false);
        if (te.tickId)  g_IBClient->CancelTickByTickData(te.tickId);
    }

    // Futures market health feeds (reqIds 140-143: /ES, /NQ front-month + Dec)
    if (g_futuresActive)
        for (int rid = 140; rid <= 143; ++rid)
            g_IBClient->CancelMarketData(rid);
    g_futuresActive = false;
    if (g_tickerSymbols.count(ui::OptionsChainWindow::kUnderlyingMktId)) {
        g_IBClient->CancelMarketData(ui::OptionsChainWindow::kUnderlyingMktId);
        g_tickerSymbols.erase(ui::OptionsChainWindow::kUnderlyingMktId);
    }

    for (const auto& [provider, f] : g_newsTopicFeeds)
        if (!f.failed) g_IBClient->CancelMarketData(f.reqId);
    g_newsTopicFeeds.clear();

    // Watchlist windows hold per-symbol market data subscriptions.  Their
    // CancelAll() walks the per-instance subs map and queues cancels.
    for (auto& we : g_watchlistEntries)
        if (we.win) we.win->CancelAll();

    // WSH calendar holds per-position WSH event subscriptions
    if (g_OptionsChainWindow) g_OptionsChainWindow->CancelAll();
    if (g_WshCalendarWindow) g_WshCalendarWindow->CancelAll();
}

static void DestroyTradingWindows() {
    UnpinAnalysis();
    g_pendingStyleSwitches.clear();   // a switch queued before Disconnect isn't for the next session's charts
    StageWindowOpenPrefs();   // remember open/closed for the exit-time save
    SaveWatchlistsFile();
    // Synchronous flush before the windows are torn down (hash-diff'd).
    SaveChartModesFile();
    // Per-chart UI settings (indicator toggles, auto-analysis, setup overlay,
    // etc.) — hash-diff means this is a no-op when nothing changed since the
    // last per-second flush.
    SaveChartSettingsFile();
    // Per-TradingWindow UI settings (L2 toggle, exchange filter, depth rows,
    // splitter ratios, click-to-trade, order-entry defaults) — same hash-diff.
    SaveTradingSettingsFile();
    // Per-ScannerWindow UI settings (asset class, preset, filter ranges + UI
    // buffers, column visibility, sort, auto-refresh) — same hash-diff.
    SaveScannerSettingsFile();
    // Per-singleton-window settings (Portfolio sort/columns, Orders filter,
    // WshCalendar filter/sort) — same hash-diff.
    SaveSingletonSettingsFile();
    // Portfolio NAV (equity) curve — build-forward history, flush on shutdown.
    if (g_PortfolioWindow) g_PortfolioWindow->SaveEquityCurve();
    // Orders History tab — persist terminal orders so it survives restart.
    SaveOrdersHistoryFile();
    // Per-WatchlistWindow view settings (column visibility, sort, active tab) —
    // same hash-diff. Must run before g_watchlistEntries is cleared below.
    SaveWatchlistSettingsFile();

    // Drop ticker-symbol slots before clearing entries — chart mktIds rotate
    // through AllocChartMktId(), so a static-range loop wouldn't catch them.
    for (auto& e : g_chartEntries)   g_tickerSymbols.erase(e.mktId);
    for (auto& e : g_tradingEntries) g_tickerSymbols.erase(e.mktId);
    for (auto& e : g_chartEntries)   { delete e.win; e.win = nullptr; }
    for (auto& e : g_tradingEntries) { delete e.win; e.win = nullptr; }
    for (auto& e : g_scannerEntries) { delete e.win; e.win = nullptr; }
    g_chartEntries.clear();
    g_tradingEntries.clear();
    g_scannerEntries.clear();

    // Stage News instance-0 visibility + group before the window is destroyed so
    // a later SaveAppPrefsFile (e.g. app exit after a disconnect) still records it.
    if (!g_newsEntries.empty() && g_newsEntries[0].win) {
        g_newsOpenPref  = g_newsEntries[0].win->open();
        g_newsGroupPref = g_newsEntries[0].win->groupId();
    }
    for (auto& ne : g_newsEntries) { delete ne.win; ne.win = nullptr; }
    g_newsEntries.clear();
    for (auto& we : g_watchlistEntries) { if (we.win) { we.win->CancelAll(); delete we.win; we.win = nullptr; } }
    g_watchlistEntries.clear();
    if (g_replayWindowsDirty) SaveReplayWindowsFile();
    for (auto& re : g_replayEntries) { delete re.win; re.win = nullptr; }
    g_replayEntries.clear();
    delete g_PortfolioWindow;   g_PortfolioWindow   = nullptr;
    delete g_OrdersWindow;      g_OrdersWindow      = nullptr;
    if (g_StrategyAnalysisWindow) g_analysisOpenPref = g_StrategyAnalysisWindow->open();
    delete g_StrategyAnalysisWindow; g_StrategyAnalysisWindow = nullptr;
    delete g_OptionsChainWindow; g_OptionsChainWindow = nullptr;
    delete g_WshCalendarWindow; g_WshCalendarWindow = nullptr;

    g_portfolioSymbols.clear();
    g_liveOrders.clear();
    g_positions.clear();
    g_optionPositions.clear();
    g_symbolCommissions.clear();
    g_seenExecIds.clear();
    g_execFilledQty.clear();
    g_scannerPrevClose.clear();
    g_scannerVolume.clear();
    // Clear all multi-window market-data ticker slots
    for (int i = 0; i < kMaxMultiWin; ++i) {
        g_tickerSymbols.erase(ChartMktId(i));
        g_tickerSymbols.erase(TradingMktId(i));
        for (int s = 0; s < ScannerEntry::kMktSlots; ++s)
            g_tickerSymbols.erase(ScannerMktBase(i) + s);
    }
}

static void EnsureNextOrderIdAtLeast(int minNextId);

// ============================================================================
// Post-account-selection connect setup (called once account is known)
// ============================================================================
static void FinishConnect(bool isReconnect);

// With the account list in hand: one account goes straight on, several wait for
// the user's pick in RenderAccountSelectorUI.
static void ContinueAfterConnect(bool isReconnect) {
    if (core::services::NextConnectStep(!g_selectedAccount.empty(), g_managedAccounts.size()) ==
        core::services::ConnectStep::PickAccount) {
        g_Login.state      = ConnectionState::SelectingAccount;
        g_pendingReconnect = isReconnect;
    } else {
        FinishConnect(isReconnect);
    }
}

// Forget the P&L subscription state. No IB calls: used when the client that
// held the subscriptions is gone (lost connection, disconnect), so the account
// P&L (onAccountValue) and per-position P&L (onPositionData) re-subscribe on
// the next client.
static void ResetPnLSubscriptionState() {
    g_pnlSubscribed = false;
    g_pnlSingleConIds.clear();
    g_pnlReqIdToSymbol.clear();
    g_pnlReqIdToConId.clear();
    g_pnlSingleNextReqId = 9001;
}

static void FinishConnect(bool isReconnect) {
    g_Login.state = ConnectionState::Connected;
    ResetFuturesMonthLookups();   // the old client's lookups died with it

    g_IBClient->ReqMarketDataType(g_Login.isLive ? 1 : 4);

    if (!isReconnect) {
        g_toasted354 = false;   // a new session may toast it again
        DestroyTradingWindows();
        CreateTradingWindows();

        // Restore persisted watchlists (overrides Mag 7 defaults if file exists)
        {
            auto saved = LoadWatchlistsFromFile();
            for (int i = 0; i < (int)saved.size(); ++i) {
                if (saved[i].watchlists.empty()) continue;
                // Written by a build that hid rather than destroyed on close;
                // treat it as removed instead of restoring a ghost entry.
                if (!saved[i].open) continue;
                if (i >= (int)g_watchlistEntries.size()) {
                    if ((int)g_watchlistEntries.size() >= kMaxMultiWin) break;
                    SpawnWatchlistWindow((int)g_watchlistEntries.size());
                }
                auto& we = g_watchlistEntries[i];
                if (!we.win) continue;
                we.win->setGroupId(saved[i].groupId);
                we.win->LoadWatchlists(saved[i].watchlists);
                we.win->open() = saved[i].open;
            }
        }

        // Restore persisted chart-mode selection (Phase 13). For each saved
        // block: stamp the chart's symbol, apply the style silently (sets
        // timeframe + auto/setup defaults, clears buffers), then issue the
        // historical+market-data subscription with the preset's history
        // horizon. Skips the regular AAPL seed below for any chart that was
        // restored from disk (tracked via `restoredCharts`).
        //
        // Spawn any missing instances so saved blocks beyond instance 0
        // (e.g. G2/G3 charts the user opened in a prior session) can land.
        std::vector<bool> restoredCharts;
        {
            auto savedModes = LoadChartModesFromFile();
            int  maxIdx = -1;
            for (const auto& b : savedModes)
                if (b.instanceIdx > maxIdx) maxIdx = b.instanceIdx;
            while (maxIdx >= (int)g_chartEntries.size() &&
                   (int)g_chartEntries.size() < kMaxMultiWin)
                SpawnChartWindow((int)g_chartEntries.size());

            restoredCharts.assign(g_chartEntries.size(), false);
            for (const auto& b : savedModes) {
                if (b.instanceIdx < 0 ||
                    b.instanceIdx >= (int)g_chartEntries.size()) continue;
                auto& ce = g_chartEntries[b.instanceIdx];
                if (!ce.win || b.symbol.empty()) continue;

                auto style  = static_cast<core::services::TradingStyle>(b.style);
                auto preset = core::services::GetPreset(style);

                // Apply style silently first — updates m_timeframe + settings
                // and clears every derived buffer, so the prefetch lands into
                // a clean slate. Note: setTradingStyle(Free) preserves the
                // chart's current m_timeframe; for restore we want the saved
                // TF if available, so we apply that after via setTimeframeFree.
                ce.win->setTradingStyle(style, /*silent=*/true);

                // Determine the effective TF + duration. Free mode honours the
                // saved per-chart TF (when present); other modes are bound to
                // the preset's TF.
                core::Timeframe tf       = preset.timeframe;
                std::string     duration = preset.historyDuration;
                if (style == core::services::TradingStyle::Free && b.timeframe >= 0) {
                    tf = static_cast<core::Timeframe>(b.timeframe);
                    ce.win->setTimeframeFree(tf, /*silent=*/true);
                    duration = core::TimeframeIBDuration(tf);
                } else if (style == core::services::TradingStyle::Free) {
                    // No saved TF: use whatever setTradingStyle preserved
                    // (the construction-default D1) and its dynamic duration.
                    tf       = ce.win->getTimeframe();
                    duration = core::TimeframeIBDuration(tf);
                }

                // Stamp the symbol without firing OnDataRequest — the
                // callback calls BroadcastGroupSymbol which would re-enter
                // SetSymbol on every sibling chart in the group, each of
                // which fires its own ReqChartData (default duration) +
                // BroadcastGroupSymbol chain.  With 3 charts in one group
                // that is 9+ redundant cancel→reissue cycles during connect,
                // overwhelming IB's socket with rapid-fire reqId rotations.
                // We suppress the callback and issue a single ReqChartData
                // with the correct preset duration below.
                {
                    auto saved = ce.win->OnDataRequest;
                    ce.win->OnDataRequest = nullptr;
                    ce.win->SetSymbol(b.symbol);
                    ce.win->OnDataRequest = saved;
                }
                // Daily / Weekly / Monthly bars: useRTH=true (no extended-
                // hours concept on those frames). Intraday: useRTH=false (the
                // m_useRTH default for a freshly created chart).
                bool isIntra = (tf != core::Timeframe::D1 &&
                                tf != core::Timeframe::W1 &&
                                tf != core::Timeframe::MN);
                ReqChartData(ce, b.symbol, tf,
                             /*useRTH=*/!isIntra,
                             ce.pendingBars, duration);
                restoredCharts[b.instanceIdx] = true;
            }
        }

        // Apply per-chart UI settings (indicator toggles, auto-analysis,
        // setup overlay, useRTH / showOvernight / showLegend, splitter
        // ratios) on top of the chart-modes restore. setTradingStyle in the
        // restore loop above stamps preset defaults onto IndicatorSettings /
        // AutoAnalysisSettings / SetupSettings; this load layers the user's
        // customisations over those defaults. Settings outside the preset
        // (useRTH/showOvernight/showLegend/splitter ratios) are also
        // restored here. m_useRTH may now differ from the value used in the
        // ReqChartData call above — that just means a few extra bars from
        // IB get filtered at render time, not a correctness bug.
        LoadChartSettingsFromFile();

        // Apply per-TradingWindow UI settings (L2 mode, exchange filter,
        // depth row count, splitter ratios, click-to-trade, order-entry
        // defaults). No subscription side effects — these only take effect
        // when the user types a symbol; the user-symbol path then issues
        // ReqMktDepth/ReqMarketData with the restored numDepthRows/useL2.
        const auto restoredTrading = LoadTradingSettingsFromFile();

        // Apply per-ScannerWindow UI settings (asset class, preset, filter
        // ranges + UI buffers, column visibility, sort, auto-refresh).
        // No scan side effects — RunScan is user-initiated.
        LoadScannerSettingsFromFile();
        // Singleton-window settings: Portfolio sort/columns, Orders filter,
        // WshCalendar filter/sort. Applied before the first account-data
        // fan-out so sort orders are correct from the first frame.
        LoadSingletonSettingsFromFile();
        // Portfolio NAV (equity) curve: restore the build-forward history so the
        // value-over-time chart shows past days immediately; new samples append
        // on top as account/P&L updates arrive.
        if (g_PortfolioWindow) g_PortfolioWindow->LoadEquityCurve(g_selectedAccount);
        // Orders History tab: reload persisted terminal orders so history is
        // present from launch (IB won't re-serve filled/cancelled orders). The
        // live reload below (reqAllOpenOrders / reqExecutions) owns anything
        // still open; LoadHistory never overwrites an id already present.
        LoadOrdersHistoryFromFile();
        // IB's id sequence can restart below ids used earlier (Gateway / TWS
        // reinstall); stay above the history rows so ids don't repeat.
        if (g_OrdersWindow) EnsureNextOrderIdAtLeast(g_OrdersWindow->maxOrderId() + 1);
        // Restore News window (instance 0) visibility + group. WshCalendar
        // visibility is restored by LoadSingletonSettingsFromFile above
        // (WSH_OPEN in its block).
        if (!g_newsEntries.empty() && g_newsEntries[0].win) {
            g_newsEntries[0].win->open() = g_newsOpenPref;
            if (g_newsGroupPref > 0) g_newsEntries[0].win->setGroupId(g_newsGroupPref);
        }
        // Watchlist view settings: column visibility, sort, active tab. Runs
        // after the watchlist content restore above so the active-tab clamp
        // sees the tabs that were actually loaded.
        LoadWatchlistSettingsFromFile();
        // Replay windows: symbol/date/session/TF/speed/mode/cursor/equity +
        // indicator settings. Restored last (after all other per-window
        // settings) per the documented load order, before account fan-out.
        LoadReplayWindowsFromFile();
        // The last-used window preset is NOT re-applied here: every window now
        // saves its own open/closed state, and re-applying the preset reopened
        // windows the user had closed (e.g. "Options" shows the Scanner).

        g_IBClient->ReqAccountUpdates(true, g_selectedAccount);
        g_IBClient->ReqPositions();
        g_IBClient->ReqAccountSummary(ACCT_SUMMARY_REQID, ACCT_SUMMARY_TAGS);
        g_IBClient->ReqOpenOrders();
        g_openOrdersLoaded = false;   // fresh snapshot — no link pruning until openOrderEnd
        g_IBClient->ReqAllOpenOrders();
        g_openOrderRefresh     = false;
        g_nextOpenOrderRefresh = glfwGetTime() + kOpenOrderRefreshSec;
        g_IBClient->ReqExecutions(8001);
        // IB requires the Wall Street Horizon meta-data request once per session
        // before any reqWshEventData; without it the WSH Calendar can't populate
        // even on an entitled account. (Returns error 10276 when WSH isn't
        // enabled for the account — harmless, the calendar just stays empty.)
        g_wshDisabled = false;   // ask again on each connect
        g_IBClient->ReqWshMetaData(8010);
        for (auto& se : g_scannerEntries)
            g_IBClient->CancelScannerData(se.activeScanId);

        const std::string sym = "AAPL";
        // A closed first Chart / Order Book doesn't load the AAPL default.
        if (!g_chartEntries.empty() && !restoredCharts[0] &&
            g_chartEntries[0].win && g_chartEntries[0].win->open()) {
            auto& ce = g_chartEntries[0];
            ce.pendingBars.symbol    = sym;
            ce.pendingBars.timeframe = core::Timeframe::D1;
            g_tickerSymbols[ce.mktId] = sym;
            g_IBClient->ReqHistoricalData(ce.histId, sym,
                                          core::TimeframeIBDuration(core::Timeframe::D1),
                                          core::TimeframeIBBarSize(core::Timeframe::D1),
                                          true);
            ce.histStreamActive = true;
            g_IBClient->ReqMarketData(ce.mktId, sym, MktDataTicks());
        }
        if (!g_tradingEntries.empty() && !restoredTrading.count(0) &&
            g_tradingEntries[0].win && g_tradingEntries[0].win->open())
            ApplyTradingSymbol(g_tradingEntries[0], sym);

        g_newsRtActive = false;   // SyncWindowStreams opens it while a News window is open
        for (int ni = 0; ni < (int)g_newsEntries.size(); ++ni)
            for (int i = 0; i < kMktSeedCount; ++i)
                g_IBClient->ReqContractDetails(NewsConIdMkt(ni) + i, kMktSeedSymbols[i]);

        g_futuresActive = false;  // SyncWindowStreams opens them while a chart is open
    } else {
        printf("[IB] Reconnected — re-subscribing all windows.\n");
        // The old client (and its P&L subscriptions) is gone.
        ResetPnLSubscriptionState();
        g_IBClient->ReqAccountUpdates(true, g_selectedAccount);
        g_IBClient->ReqPositions();
        g_IBClient->ReqAccountSummary(ACCT_SUMMARY_REQID, ACCT_SUMMARY_TAGS);
        g_IBClient->ReqOpenOrders();
        g_openOrdersLoaded = false;   // fresh snapshot — no link pruning until openOrderEnd
        g_IBClient->ReqAllOpenOrders();
        g_openOrderRefresh     = false;
        g_nextOpenOrderRefresh = glfwGetTime() + kOpenOrderRefreshSec;
        g_IBClient->ReqExecutions(8001);
        // IB requires the Wall Street Horizon meta-data request once per session
        // before any reqWshEventData; without it the WSH Calendar can't populate
        // even on an entitled account. (Returns error 10276 when WSH isn't
        // enabled for the account — harmless, the calendar just stays empty.)
        g_wshDisabled = false;   // ask again on each connect
        g_IBClient->ReqWshMetaData(8010);
        for (auto& se : g_scannerEntries)
            g_IBClient->CancelScannerData(se.activeScanId);

        for (auto& ce : g_chartEntries) {
            if (!ce.win || !ce.win->open()) continue;   // a closed window holds no streams
            std::string sym = ce.win->getSymbol();
            if (sym.empty()) continue;
            core::Timeframe tf = ce.win->getTimeframe();
            g_tickerSymbols[ce.mktId] = sym;
            ce.pendingBars.symbol    = sym;
            ce.pendingBars.timeframe = tf;
            ce.pendingBars.bars.clear();   // discard leftovers from pre-disconnect symbol
            g_IBClient->CancelHistoricalData(ce.extId);
            ce.extStreamActive  = false;
            ce.pendingExtBars   = core::BarSeries{};
            g_IBClient->ReqHistoricalData(ce.histId, sym,
                                          core::TimeframeIBDuration(tf),
                                          core::TimeframeIBBarSize(tf),
                                          true);
            ce.histStreamActive = true;
            g_IBClient->ReqMarketData(ce.mktId, sym, MktDataTicks());
        }
        for (auto& te : g_tradingEntries) {
            if (!te.win || !te.win->open()) continue;
            std::string sym = te.win->getSymbol();
            if (!sym.empty()) ApplyTradingSymbol(te, sym);
        }

        // The old client held every other subscription too. Forget them without
        // sending cancels (that client is gone) and open them again.
        for (auto& we : g_watchlistEntries)
            if (we.win && we.win->open()) we.win->ResubscribeAll();
        for (auto& se : g_scannerEntries)
            ReleaseScannerStreams(se, /*sendCancels=*/false);
        if (g_OptionsChainWindow && g_OptionsChainWindow->open() &&
            g_OptionsChainWindow->ResetQuotesAfterReconnect())
            ReqChainUnderlyingQuote(g_OptionsChainWindow->symbol(),
                                    g_OptionsChainWindow->underlyingSecType());
        if (g_analysisPin.active) ReqAnalysisUnderlying(g_analysisPin.symbol);

        g_newsRtActive = false;   // SyncWindowStreams opens it while a News window is open
        for (int ni = 0; ni < (int)g_newsEntries.size(); ++ni)
            for (int i = 0; i < kMktSeedCount; ++i)
                g_IBClient->ReqContractDetails(NewsConIdMkt(ni) + i, kMktSeedSymbols[i]);

        g_futuresActive = false;  // the old client's feeds are gone; SyncWindowStreams re-opens
    }

    // Re-subscribe to TWS display groups if sync was already enabled before (re)connect.
    if (g_twsGroupSync)
        for (int g = 1; g <= 4; ++g)
            g_IBClient->SubscribeToGroupEvents(8060 + g, g);

    // Ask IB which news providers this account is entitled to. The response
    // populates g_entitledNewsProviders; reqHistoricalNews call sites check it
    // before firing so we never request unsubscribed providers.
    g_entitledNewsProviders.clear();
    g_newsProvidersList.clear();
    g_newsTopicFeeds.clear();   // a new connection has no subscriptions yet
    g_IBClient->ReqNewsProviders();

    // IB news bulletins, today's so far included. What arrives in the first
    // seconds is that replay: it goes to the Notifications window without a toast.
    g_bulletinQuietUntil = ImGui::GetTime() + kBulletinReplaySec;
    g_IBClient->ReqNewsBulletins(/*allMsgs=*/true);
    RestartAlertFeeds();

    fprintf(stderr, "[main] FinishConnect done isReconnect=%d\n", isReconnect); fflush(stderr);
}

// Advance the global next-order-id monotonically and keep every TradingWindow's
// own counter (m_nextOrderId) in lockstep. IB's ReqAllOpenOrders returns orders
// from ALL client ids (prior sessions, TWS-placed, other API clients) whose ids
// can exceed nextValidId; without bumping past them the app reuses an id IB
// already holds → error 103 "Duplicate order id". Also guards against a
// reconnect nextValidId regressing the counter below already-used ids.
static void EnsureNextOrderIdAtLeast(int minNextId) {
    if (minNextId > g_nextOrderId) g_nextOrderId = minNextId;
    for (auto& te : g_tradingEntries)
        if (te.win) te.win->SetNextOrderId(g_nextOrderId);
}

// ============================================================================
// IB API connection wiring
// ============================================================================
static void WireIBCallbacks() {
    // ── Managed accounts (fires before nextValidId so account is known early) ─
    g_IBClient->onManagedAccounts = [](const std::vector<std::string>& accts) {
        g_managedAccounts = accts;
        if (accts.size() == 1)
            g_selectedAccount = accts[0];
        printf("[IB] Managed accounts: %zu account(s)\n", accts.size());
        if (g_awaitingAccounts) {   // the connection was ready before the list came
            g_awaitingAccounts = false;
            ContinueAfterConnect(g_pendingReconnect);
        }
    };

    // ── Connection state ──────────────────────────────────────────────────
    g_IBClient->onConnectionChanged = [](bool connected, const std::string& info) {
        if (connected) {
            bool isReconnect = (g_Login.state == ConnectionState::LostConnection);
            g_Login.connectedAs = g_Login.isLive ? "[LIVE]" : "[PAPER]";
            printf("[IB] %s\n", info.c_str());

            g_pendingReconnect = isReconnect;
            if (core::services::NextConnectStep(!g_selectedAccount.empty(), g_managedAccounts.size()) ==
                core::services::ConnectStep::WaitForAccounts) {
                // TWS sends the account list after this; the login window stays up.
                g_awaitingAccounts      = true;
                g_awaitingAccountsUntil = glfwGetTime() + kAwaitAccountsSec;
            } else {
                ContinueAfterConnect(isReconnect);
            }

            if (isReconnect && g_NotificationService) {
                g_NotificationService->Notify(
                    core::services::NotificationSeverity::Success,
                    core::services::NotificationCategory::Connection,
                    core::services::NotificationEvent::ConnectionRestored,
                    "Reconnected", "Session restored.");
            }
        } else {
            g_awaitingAccounts = false;
            // Any disconnect while not in the normal "initial Connecting" flow
            // → keep windows alive, null client, schedule a reconnect attempt.
            if (g_Login.state == ConnectionState::Connecting) {
                g_Login.state    = ConnectionState::Error;
                g_Login.errorMsg = info;
            } else if (g_connectInFlight) {
                // The socket dropped while the reconnect worker is still inside
                // Connect() on this client (a restarting Gateway accepts and
                // closes). Deleting the client now would free it under the
                // worker; PollConnectState ends the attempt once it returns.
                g_connectDropped = true;
            } else if (g_clientDeletePending) {
                // A dropped socket often reports twice (connectionClosed plus an
                // error); the first already scheduled the delete and toasted.
                return;
            } else {
                g_reconnectAttempts       = 0;
                // Defer the delete: we're running inside g_IBClient's own
                // ProcessMessages() dispatch, so deleting it here would free the
                // object whose method is on the stack (use-after-free on the
                // remaining batch + queue re-append). The main loop performs the
                // delete once ProcessMessages() has returned.
                g_clientDeletePending     = true;
                g_Login.state             = ConnectionState::LostConnection;
                g_reconnectNextAttempt    = glfwGetTime() + kReconnectIntervalSec;
                if (g_NotificationService) {
                    g_NotificationService->Notify(
                        core::services::NotificationSeverity::Warning,
                        core::services::NotificationCategory::Connection,
                        core::services::NotificationEvent::ConnectionLost,
                        "Disconnected", "Lost connection to IB Gateway.");
                }
            }
            printf("[IB] Disconnected: %s\n", info.c_str());
        }
    };

    // ── Historical bars (chart) ───────────────────────────────────────────
    g_IBClient->onBarData = [](int reqId, const core::Bar& bar, bool done, bool isLive) {
        // Options Chain IV history (IV Rank): close = that day's 30-day IV.
        if (reqId >= ui::OptionsChainWindow::kIvHistReqBase &&
            reqId <  ui::OptionsChainWindow::kIvHistReqBase +
                     ui::OptionsChainWindow::kIvHistReqCount) {
            if (g_OptionsChainWindow) {
                if (done) g_OptionsChainWindow->OnIvHistoryEnd(reqId);
                else      g_OptionsChainWindow->OnIvHistoryBar(reqId, bar.close);
            }
            return;
        }
        for (auto& ce : g_chartEntries) {
            if (reqId == ce.extId) {
                // Extend-history (pan-left) response — prepend to existing chart data.
                // Stream-active gate: drop bars that arrive after done=true so a
                // late or duplicate completion can't replay PrependHistoricalData.
                if (!ce.extStreamActive) return;
                if (!done) {
                    ce.pendingExtBars.bars.push_back(bar);
                } else if (ce.win) {
                    ce.win->PrependHistoricalData(ce.pendingExtBars);
                    ce.pendingExtBars.bars.clear();
                    ce.extStreamActive = false;
                }
                return;
            }
            if (reqId == ce.histId) {
                // Live updates (keepUpToDate) flow even after the historical
                // stream has ended, so they bypass the stream-active gate.
                if (isLive) {
                    if (ce.win) ce.win->UpdateLiveBar(bar);
                    return;
                }
                // Historical stream gate: drop late bars and duplicate done=true
                // packets so a phantom second SetHistoricalData(pendingBars) can't
                // wipe the chart with a 0/1-bar series. Symptom this prevents:
                // "everything erased and a single candle appears" on intraday
                // charts after a symbol switch.
                if (!ce.histStreamActive) return;
                if (!done) {
                    ce.pendingBars.bars.push_back(bar);
                } else if (ce.win) {
                    ce.win->SetHistoricalData(ce.pendingBars);
                    ce.pendingBars.bars.clear();
                    ce.histStreamActive = false;
                }
                return;
            }
        }
        // Replay entry historical data (reqIds 11000–11999)
        for (auto& re : g_replayEntries) {
            if (reqId == re.histId) {
                if (!done) {
                    re.pendingBars.bars.push_back(bar);
                } else if (re.win) {
                    // Build HistoricalDay from pending bars
                    core::HistoricalDay day;
                    day.symbol = re.pendingBars.symbol;
                    day.bars   = re.pendingBars.bars;
                    re.day     = day;
                    fprintf(stderr, "[replay] SetDay: %s %zu bars\n",
                            day.symbol.c_str(), day.bars.size());
                    re.win->SetDay(day);
                    re.pendingBars.bars.clear();
                    re.histActive = false;
                }
                return;
            }
        }
        // ── Scanner indicator history (reqIds 18000–18249) ────────────────
        auto hsIt = g_scannerHistSym.find(reqId);
        if (hsIt != g_scannerHistSym.end()) {
            if (!done) {
                g_scannerHistBars[reqId].push_back(bar);
                return;
            }
            const std::string sym  = hsIt->second;
            const auto&       bars = g_scannerHistBars[reqId];

            // Compute real RSI(14) / MACD(12,26,9) / ATR(14) from the daily bars.
            if (bars.size() >= 26) {
                std::vector<double> highs, lows, closes;
                highs.reserve(bars.size()); lows.reserve(bars.size()); closes.reserve(bars.size());
                for (const auto& b : bars) {
                    highs.push_back(b.high); lows.push_back(b.low); closes.push_back(b.close);
                }
                auto rsi  = core::services::RSI(closes, 14);
                auto atr  = core::services::ATR(highs, lows, closes, 14);
                auto emaF = core::services::EMA(closes, 12);
                auto emaS = core::services::EMA(closes, 26);
                std::vector<double> macdSeries;              // MACD line where EMA26 is seeded
                for (size_t i = 25; i < closes.size(); ++i)
                    macdSeries.push_back(emaF[i] - emaS[i]);
                double macdLine   = macdSeries.empty() ? 0.0 : macdSeries.back();
                double macdSignal = macdLine;
                if (macdSeries.size() >= 9) {
                    auto sig = core::services::EMA(macdSeries, 9);
                    macdSignal = sig.back();
                }
                double rsiV = rsi.empty() ? 50.0 : rsi.back();
                double atrV = atr.empty() ? 0.0  : atr.back();

                // Recent daily closes → real trend for the sparkline mini-chart.
                std::vector<float> spark;
                size_t sparkFrom = closes.size() > 30 ? closes.size() - 30 : 0;
                for (size_t i = sparkFrom; i < closes.size(); ++i)
                    spark.push_back(static_cast<float>(closes[i]));

                // 52-week high/low over the full year of bars.
                double high52 = 0.0, low52 = 0.0;
                for (double h : highs) if (h > high52) high52 = h;
                for (double l : lows)  if (l > 0.0 && (low52 == 0.0 || l < low52)) low52 = l;

                // Average daily volume over the last ~90 sessions.
                double avgVol = 0.0;
                {
                    size_t volFrom = bars.size() > 90 ? bars.size() - 90 : 0;
                    double sum = 0.0; size_t cnt = 0;
                    for (size_t i = volFrom; i < bars.size(); ++i) {
                        if (bars[i].volume > 0.0) { sum += bars[i].volume; ++cnt; }
                    }
                    if (cnt > 0) avgVol = sum / (double)cnt;
                }

                for (auto& se : g_scannerEntries) {
                    if (reqId >= se.histBase && reqId < se.histBase + ScannerEntry::kMktSlots) {
                        if (se.win) se.win->SetTechnicals(sym, rsiV, macdLine, macdSignal,
                                                          atrV, spark, high52, low52, avgVol);
                        break;
                    }
                }
            }
            g_scannerHistBars.erase(reqId);
            g_scannerHistSym.erase(reqId);
            return;
        }
    };

    // ── Market data ticks ─────────────────────────────────────────────────
    g_IBClient->onTickSize = [](int tickerId, int field, double size) {
        // Normalise delayed-data variants (paper / reqMarketDataType(3)) to standard fields.
        // DELAYED_BID_SIZE=69, DELAYED_ASK_SIZE=70, DELAYED_LAST_SIZE=71, DELAYED_VOLUME=74
        switch (field) {
            case 69: field = 0; break;
            case 70: field = 3; break;
            case 71: field = 5; break;
            case 74: field = 8; break;  // DELAYED_VOLUME → VOLUME
            default: break;
        }

        // Futures month probes (24100-24199): the day's volume decides.
        if (tickerId >= kFutProbeFirst && tickerId <= kFutProbeLast) {
            if (field == 8) OnFuturesProbeVolume(tickerId, size);
            return;
        }

        // Options chain underlying volume (reqId 21002, field 8).
        if (tickerId == ui::OptionsChainWindow::kUnderlyingMktId) {
            if (g_OptionsChainWindow && ChainUnderlyingFeedCurrent())
                g_OptionsChainWindow->OnUnderlyingSize(field, (double)size);
            return;
        }

        // Options chain market data (reqIds 22000–22999)
        if (tickerId >= 22000 && tickerId <= 22999) {
            if (g_OptionsChainWindow)
                g_OptionsChainWindow->OnOptionSize(tickerId, field, (double)size);
            return;
        }

        // Trading entry: NBBO sizes and LAST_SIZE
        for (auto& te : g_tradingEntries) {
            if (tickerId != te.mktId) continue;
            switch (field) {
                case 5: te.lastTickSize = size; break;
                case 0:  // BID_SIZE
                    te.nbboBidSz = size;
                    if (te.win) te.win->OnNBBO(te.nbboBid, te.nbboBidSz, te.nbboAsk, te.nbboAskSz);
                    break;
                case 3:  // ASK_SIZE
                    te.nbboAskSz = size;
                    if (te.win) te.win->OnNBBO(te.nbboBid, te.nbboBidSz, te.nbboAsk, te.nbboAskSz);
                    break;
                default: break;
            }
        }

        // Watchlist entries (reqIds 7000–7999) — self-routing by reqId
        if (tickerId >= 7000 && tickerId < 8000) {
            for (auto& we : g_watchlistEntries)
                if (we.win) we.win->OnTickSize(tickerId, field, size);
            return;
        }

        // Scanner entries: avg volume (87) and day volume (8)
        auto symIt = g_tickerSymbols.find(tickerId);
        if (symIt == g_tickerSymbols.end()) return;
        const std::string& sym = symIt->second;
        for (auto& se : g_scannerEntries) {
            if (tickerId < se.mktBase || tickerId >= se.mktBase + ScannerEntry::kMktSlots) continue;
            if (field == 87 && se.win)
                se.win->SetAvgVolume(sym, size);
            if (field == 8) {
                g_scannerVolume[sym] = size;
                if (se.win) se.win->OnQuoteUpdate(sym, 0.0, 0.0, 0.0, size);
            }
        }
    };

    // Fundamental ratios (generic tick 258 → tickString field 47): parse market
    // cap + trailing P/E for scanner rows. Value is "KEY=val;KEY=val;..." with
    // -99999.99 as the N/A sentinel. Keys: MKTCAP (millions), PEEXCLXOR (P/E).
    g_IBClient->onTickString = [](int tickerId, int field, const std::string& value) {
        if (field != 47 || value.empty()) return;
        // Fundamentals ride the dedicated 258 pool (fundBase..+kMktSlots).
        ScannerEntry* scanEntry = nullptr;
        for (auto& se : g_scannerEntries)
            if (tickerId >= se.fundBase && tickerId < se.fundBase + ScannerEntry::kMktSlots) {
                scanEntry = &se; break;
            }
        if (!scanEntry || !scanEntry->win) return;
        auto symIt = g_scannerFundSym.find(tickerId);
        if (symIt == g_scannerFundSym.end()) return;

        auto ratio = [&](const char* key) -> double {
            std::string k = std::string(key) + "=";
            size_t p = value.find(k);
            if (p == std::string::npos) return 0.0;
            p += k.size();
            size_t e = value.find(';', p);
            std::string tok = value.substr(p, e == std::string::npos ? std::string::npos : e - p);
            char* end = nullptr;
            double d = std::strtod(tok.c_str(), &end);
            if (end == tok.c_str() || d <= -99999.0) return 0.0;   // parse fail / N/A sentinel
            return d;
        };
        double mktCapM = ratio("MKTCAP");                 // already in millions
        double pe      = ratio("PEEXCLXOR");              // trailing P/E excl. extraordinary
        if (mktCapM > 0.0 || pe > 0.0)
            scanEntry->win->SetFundamentals(symIt->second, mktCapM, pe);
        // Ratios arrive once; cancel this subscription so it doesn't hold a
        // market-data line (fundamentals ride a separate sub from the quotes).
        if (g_IBClient) g_IBClient->CancelMarketData(tickerId);
        g_scannerFundSym.erase(tickerId);
    };

    g_IBClient->onTickPrice = [](int tickerId, int field, double price) {
        // Normalise delayed-data tick fields (paper / reqMarketDataType(3)) to their
        // standard equivalents so the switch below handles both live and paper accounts.
        // DELAYED_BID=66, DELAYED_ASK=67, DELAYED_LAST=68,
        // DELAYED_HIGH=72, DELAYED_LOW=73, DELAYED_OPEN=76
        switch (field) {
            case 66: field = 1;  break;  // DELAYED_BID
            case 67: field = 2;  break;  // DELAYED_ASK
            case 68: field = 4;  break;  // DELAYED_LAST
            case 72: field = 6;  break;  // DELAYED_HIGH
            case 73: field = 7;  break;  // DELAYED_LOW
            case 75: field = 9;  break;  // DELAYED_CLOSE (previous session close)
            case 76: field = 14; break;  // DELAYED_OPEN
            default: break;
        }

        // Price-alert feeds: last price only.
        if (auto af = g_alertFeedSyms.find(tickerId); af != g_alertFeedSyms.end()) {
            if (field == 4 && price > 0.0) {
                const std::string sym = af->second;   // the check may drop the feed
                CheckPriceAlerts(sym, price);
            }
            return;
        }

        // Pinned Strategy Analysis underlying (Portfolio -> Analyze).
        if (tickerId == kAnalysisUnderlyingReqId) {
            if (price > 0.0) {
                if      (field == 1) g_analysisPin.bid   = price;
                else if (field == 2) g_analysisPin.ask   = price;
                else if (field == 4) g_analysisPin.last  = price;
                else if (field == 9) g_analysisPin.close = price;
            }
            return;
        }
        // Order-modify price ladder quote (reqId 8002) — bid/ask/last for the
        // contract of the order whose price cell is being edited.
        if (tickerId == ui::OrdersWindow::kQuoteReqId) {
            if (g_OrdersWindow) g_OrdersWindow->OnQuoteTick(field, price);
            return;
        }
        if (tickerId >= ui::OrdersWindow::kLegQuoteBase &&
            tickerId <  ui::OrdersWindow::kLegQuoteBase + ui::OrdersWindow::kMaxLegQuotes) {
            if (g_OrdersWindow)
                g_OrdersWindow->OnLegQuoteTick(tickerId - ui::OrdersWindow::kLegQuoteBase,
                                               field, price);
            return;
        }

        // Options chain underlying quote (reqId 21002) — drives ATM detection,
        // moneyness shading and the expected-move strip.
        if (tickerId == ui::OptionsChainWindow::kUnderlyingMktId) {
            // 1=bid 2=ask 4=last 9=prev close (last/close drive ATM; bid/ask +
            // change feed the header strip). The window filters by field.
            if (g_OptionsChainWindow && ChainUnderlyingFeedCurrent())
                g_OptionsChainWindow->OnUnderlyingTick(field, price);
            return;
        }

        // Futures market health (reqIds 140-143 /ES, /NQ front+Dec) — fan out to all charts
        if (tickerId >= 140 && tickerId <= 143) {
            for (auto& ce : g_chartEntries)
                if (ce.win) ce.win->OnFuturesTick(tickerId, field, price);
            return;
        }

        // Watchlist entries (reqIds 7000–7999) — self-routing by reqId
        if (tickerId >= 7000 && tickerId < 8000) {
            for (auto& we : g_watchlistEntries)
                if (we.win) we.win->OnTickPrice(tickerId, field, price);
            return;
        }

        // Options chain market data (reqIds 22000–22999)
        if (tickerId >= 22000 && tickerId <= 22999) {
            if (g_OptionsChainWindow)
                g_OptionsChainWindow->OnOptionPrice(tickerId, field, price);
            return;
        }

        auto it = g_tickerSymbols.find(tickerId);
        if (it == g_tickerSymbols.end()) return;
        const std::string& sym = it->second;

        // Find which scanner entry owns this tickerId (if any)
        ScannerEntry* scanEntry = nullptr;
        for (auto& se : g_scannerEntries) {
            if (tickerId >= se.mktBase && tickerId < se.mktBase + ScannerEntry::kMktSlots) {
                scanEntry = &se;
                break;
            }
        }

        switch (field) {
            case 1:  // BID price — fire NBBO update
                for (auto& te : g_tradingEntries) {
                    if (tickerId == te.mktId) {
                        te.nbboBid = price;
                        if (te.win) te.win->OnNBBO(te.nbboBid, te.nbboBidSz, te.nbboAsk, te.nbboAskSz);
                    }
                }
                break;
            case 2:  // ASK price — fire NBBO update
                for (auto& te : g_tradingEntries) {
                    if (tickerId == te.mktId) {
                        te.nbboAsk = price;
                        if (te.win) te.win->OnNBBO(te.nbboBid, te.nbboBidSz, te.nbboAsk, te.nbboAskSz);
                    }
                }
                break;
            case 9: {  // CLOSE — previous session close price
                g_scannerPrevClose[sym] = price;
                if (scanEntry && scanEntry->win)
                    scanEntry->win->SetPrevClose(sym, price);
                break;
            }
            case 79: {  // IB_52_WK_HIGH (from generic tick 165)
                if (scanEntry && scanEntry->win)
                    scanEntry->win->Set52WHigh(sym, price);
                break;
            }
            case 80: {  // IB_52_WK_LOW (from generic tick 165)
                if (scanEntry && scanEntry->win)
                    scanEntry->win->Set52WLow(sym, price);
                break;
            }
            case 4: {  // LAST price
                // IB sends price = -1 as a "no last trade" sentinel (halted /
                // illiquid / pre-open). A real last price is always > 0. Drop
                // the sentinel so it can't corrupt position marketPrice / P&L
                // or the trading-window mid reference (the chart / NBBO paths
                // already guard internally).
                if (price <= 0.0) break;
                // Trading windows
                for (auto& te : g_tradingEntries) {
                    if (tickerId == te.mktId) {
                        bool isUp = (price >= te.lastTickPrice);
                        te.lastTickPrice = price;
                        if (te.win) {
                            te.win->UpdateMidPrice(price);
                            te.win->OnTick(price, te.lastTickSize, isUp);
                        }
                    }
                }
                // Chart windows
                for (auto& ce : g_chartEntries) {
                    if (tickerId == ce.mktId && ce.win && sym == ce.win->getSymbol()) {
                        ce.win->OnLastPrice(price);
                        ce.win->OnDayTick(4, price);
                    }
                }
                // Position market-price update
                auto pit = g_positions.find(ui::FuturesKey(sym));
                if (pit != g_positions.end()) {
                    pit->second.marketPrice = price;
                    UpdateAllChartPositions();
                }
                // Scanner: compute change/% from stored prevClose
                if (scanEntry && scanEntry->win) {
                    double prevC = 0.0;
                    auto pcIt = g_scannerPrevClose.find(sym);
                    if (pcIt != g_scannerPrevClose.end()) prevC = pcIt->second;
                    double chg    = prevC > 0.0 ? price - prevC : 0.0;
                    double chgPct = prevC > 0.0 ? (chg / prevC) * 100.0 : 0.0;
                    double vol    = 0.0;
                    auto vIt = g_scannerVolume.find(sym);
                    if (vIt != g_scannerVolume.end()) vol = vIt->second;
                    scanEntry->win->OnQuoteUpdate(sym, price, chg, chgPct, vol);
                }
                break;
            }
            case 6: {  // HIGH
                for (auto& ce : g_chartEntries)
                    if (tickerId == ce.mktId && ce.win && sym == ce.win->getSymbol())
                        ce.win->OnDayTick(6, price);
                break;
            }
            case 7: {  // LOW
                for (auto& ce : g_chartEntries)
                    if (tickerId == ce.mktId && ce.win && sym == ce.win->getSymbol())
                        ce.win->OnDayTick(7, price);
                break;
            }
            case 14: {  // OPEN
                for (auto& ce : g_chartEntries)
                    if (tickerId == ce.mktId && ce.win && sym == ce.win->getSymbol())
                        ce.win->OnDayTick(14, price);
                break;
            }
            default: break;
        }
    };

    // ── Market depth (Level II order book) ───────────────────────────────
    g_IBClient->onDepthUpdate = [](int id, bool isBid, int pos, int op,
                                   double price, double size,
                                   const std::string& exchange, bool isSmartDepth) {
        for (auto& te : g_tradingEntries)
            if (id == te.depthId && te.win)
                te.win->OnDepthUpdate(id, isBid, pos, op, price, size,
                                      exchange, isSmartDepth);
    };

    // ── Account values ────────────────────────────────────────────────────
    g_IBClient->onAccountValue = [](const std::string& key, const std::string& val,
                                    const std::string& currency,
                                    const std::string& acct) {
        // Only the selected account's values: a row of another account (still
        // arriving after an account switch) would overwrite the cards.
        if (g_PortfolioWindow && (acct.empty() || acct == g_selectedAccount))
            g_PortfolioWindow->OnAccountValue(key, val, currency, acct);
        EnsureAccountPnL();
    };

    // ── Account summary (base currency via reqAccountSummary) ─────────────
    // tag="Currency", value="USD" — this is the authoritative source.
    g_IBClient->onAccountSummary = [](const std::string& tag, const std::string& value,
                                      const std::string& currency,
                                      const std::string& account) {
        if (!g_PortfolioWindow) return;
        // The summary is requested for all managed accounts; rows of the other
        // accounts must not land on the selected account's Portfolio.
        if (account != g_selectedAccount) return;
        EnsureAccountPnL();
        // Route every financial tag through OnAccountValue so the portfolio
        // header always has live data even when reqAccountUpdates is slow or
        // delivers currency-suffixed variants on live accounts.
        g_PortfolioWindow->OnAccountValue(tag, value, currency, g_selectedAccount);
    };

    // ── Real-time P&L ─────────────────────────────────────────────────────
    g_IBClient->onPnL = [](int /*reqId*/, double daily, double unrealized, double realized) {
        if (g_PortfolioWindow) g_PortfolioWindow->OnPnL(daily, unrealized, realized);
    };

    g_IBClient->onPnLSingle = [](int reqId, double daily,
                                  double /*unrealized*/, double /*realized*/, double value) {
        auto sit = g_pnlReqIdToSymbol.find(reqId);
        if (sit == g_pnlReqIdToSymbol.end()) return;
        const std::string& sym = sit->second;
        // Update the shared position map so ChartWindow picks it up.
        // Only the underlying's own P&L — an option leg's reqId maps to the
        // same symbol but a different conId.
        auto cit = g_pnlReqIdToConId.find(reqId);
        auto pit = g_positions.find(sym);
        if (pit != g_positions.end() &&
            (cit == g_pnlReqIdToConId.end() || pit->second.conId == cit->second)) {
            core::Position& sp = pit->second;
            sp.dailyPnL = daily;
            // Price and unrealized P&L from this feed's market value (about
            // once a second), as the Portfolio does; updatePortfolio re-sends
            // them only every few minutes. g_positions keeps a future's
            // average cost in points, so the cost basis is qty x cost x size.
            double mult = 1.0;
            if (sp.assetClass == "FUT") {
                const double m = std::atof(sp.multiplier.c_str());
                if (m > 0.0) mult = m;
            }
            const double sized = sp.quantity * mult;
            if ((sp.assetClass == "STK" || sp.assetClass == "FUT") &&
                std::isfinite(value) && std::abs(value) < 1e15 &&
                std::abs(sized) > 1e-9 && value / sized > 0.0) {
                sp.marketPrice   = value / sized;
                sp.unrealizedPnL = value - sp.avgCost * sized;
            }
            UpdateAllChartPositions();
        }
        // Portfolio keys per-leg P&L by conId (option spreads share a symbol).
        if (g_PortfolioWindow && cit != g_pnlReqIdToConId.end())
            g_PortfolioWindow->OnPnLSingle(cit->second, daily, value);
    };

    // ── Symbol autocomplete ───────────────────────────────────────────────
    // ReqId MUST rotate. IB answers reqMatchingSymbols once per reqId — re-issuing
    // on an already-used id is silently ignored, so with a hardcoded 8000 only the
    // FIRST search of a session ever returned results and every later lookup showed
    // no dropdown. Same rotation pattern as the chart mkt/hist/ext ids.
    // Pool 8200–8299 (free: WSH calendar ends at 8199).
    ui::g_symbolSearchFn = [](const std::string& pattern) {
        if (!g_IBClient) return;
        static int s_symSearchId = 8200;
        if (++s_symSearchId > 8299) s_symSearchId = 8200;
        g_IBClient->ReqMatchingSymbols(s_symSearchId, pattern);
    };
    g_IBClient->onSecDefOptParams =
        [](const core::services::MsgSecDefOptParams& m) {
            if (g_OptionsChainWindow)
                g_OptionsChainWindow->OnSecDefOptParams(
                    m.reqId, m.tradingClass, m.multiplier, m.underlyingConId,
                    m.expirations, m.strikes);
        };
    g_IBClient->onTickOptionComputation =
        [](const core::services::MsgTickOptionComputation& m) {
            if (m.reqId < 22000 || m.reqId > 22999) return;
            if (g_OptionsChainWindow)
                g_OptionsChainWindow->OnOptionGreeks(m.reqId, m.tickType, m.impliedVol,
                                                     m.delta, m.gamma, m.vega, m.theta,
                                                     m.undPrice);
        };
    g_IBClient->onTickGeneric = [](int reqId, int tickType, double value) {
        if (reqId < 22000 || reqId > 22999) return;
        if (g_OptionsChainWindow)
            g_OptionsChainWindow->OnOptionGeneric(reqId, tickType, value);
    };
    g_IBClient->onSecDefOptParamsEnd = [](int reqId) {
        if (g_OptionsChainWindow) g_OptionsChainWindow->OnSecDefOptParamsEnd(reqId);
    };

    g_IBClient->onSymbolSamples = [](int /*reqId*/,
                                      const std::vector<core::services::ContractDesc>& results) {
        std::vector<ui::SymbolResult> out;
        out.reserve(results.size());
        for (const auto& r : results) {
            // IB returns some contracts (notably BONDs) with an empty symbol.
            // They render as blank autocomplete rows and, if selected, set an
            // empty symbol that then drives market-data / historical requests.
            // Drop them so the dropdown only offers selectable, tradable symbols.
            if (r.symbol.empty()) continue;
            out.push_back({r.symbol, r.secType, r.primaryExch, r.currency});
        }
        ui::UpdateSymbolSearchResults(std::move(out));
    };

    // ── Positions ─────────────────────────────────────────────────────────
    g_IBClient->onPositionData = [](const core::Position& pos, bool done) {
        // Rows per snapshot, for the log line at its end (a switch to an
        // account whose positions never appeared left nothing to go on).
        static int s_kept = 0, s_skipped = 0;
        if (done) {
            std::fprintf(stderr, "[positions] snapshot done: %d for %s, %d of other accounts\n",
                         s_kept, g_selectedAccount.c_str(), s_skipped);
            s_kept = s_skipped = 0;
        }
        // reqPositions covers every managed account; keep the selected one's.
        if (!done && !pos.account.empty() && pos.account != g_selectedAccount) { ++s_skipped; return; }
        if (!done) { ++s_kept; EnsurePnLSingle(pos); }
        else       EnsureAccountPnL();
        if (g_PortfolioWindow) {
            if (!done)
                g_PortfolioWindow->OnPositionUpdate(pos);
            else
                g_PortfolioWindow->OnAccountEnd();
        }
        // Mirror to g_positions so RecomputeUnguardedPositions sees this side
        // of the feed too. onPortfolioUpdate populates g_positions for held
        // symbols, but onPositionData is the canonical truth for quantity.
        if (!done && !IsSymbolLevelPosition(pos)) {
            // option leg — not a position in the underlying itself
        } else if (!done && std::abs(pos.quantity) > 1e-9) {
            const core::Position sp = SymbolLevelPosition(pos);
            auto pit = g_positions.find(sp.symbol);
            double savedDailyPnL = (pit != g_positions.end()) ? pit->second.dailyPnL : 0.0;
            g_positions[sp.symbol] = sp;
            g_positions[sp.symbol].dailyPnL = savedDailyPnL;
        } else if (!done && std::abs(pos.quantity) < 1e-9) {
            // Flat — drop from the cache so the warning clears.
            g_positions.erase(SymbolLevelPosition(pos).symbol);
            StopPnLSingle(pos.conId);
        }
        // Option legs are conId-keyed (they share the underlying symbol) so the
        // chain's per-strike pills stay distinct per contract.
        if (!done && pos.assetClass == "OPT" && pos.conId > 0) {
            if (std::abs(pos.quantity) > 1e-9) g_optionPositions[pos.conId] = pos;
            else                               g_optionPositions.erase(pos.conId);
            PushOptionPositionsToChain();
        }
        // Accumulate symbols; on done push to scanner and news window
        if (!done) {
            auto it = std::find(g_portfolioSymbols.begin(),
                                g_portfolioSymbols.end(), pos.symbol);
            if (it == g_portfolioSymbols.end())
                g_portfolioSymbols.push_back(pos.symbol);
            // Subscribe WSH events for this position (reqPositions feed).
            if (pos.conId > 0 && g_WshCalendarWindow)
                g_WshCalendarWindow->SubscribeConId(static_cast<int>(pos.conId), pos.symbol);
            // Resolve the company long-name for the Description column — stocks/
            // ETFs only (a bare-symbol reqContractDetails resolves as STK, which
            // would mis-name futures/options).
            if (pos.assetClass == "STK") ResolveCompanyName(pos.symbol);
        } else {
            for (auto& se : g_scannerEntries)
                if (se.win) se.win->SetPortfolioSymbols(g_portfolioSymbols);
            for (auto& ne : g_newsEntries)
                if (ne.win) ne.win->SetPortfolioSymbols(g_portfolioSymbols);
        }
        RecomputeUnguardedPositions();
    };

    // ── Portfolio updates (P&L etc.) ──────────────────────────────────────
    g_IBClient->onPortfolioUpdate = [](const core::Position& pos) {
        // Log, once per selected account, whose rows this feed delivers and
        // which it drops (an account came up empty after a switch).
        static std::string s_loggedFor, s_skipsFor;
        static std::unordered_set<std::string> s_loggedSkips;
        if (s_loggedFor != g_selectedAccount) s_loggedFor.clear();
        if (s_skipsFor != g_selectedAccount) { s_skipsFor = g_selectedAccount; s_loggedSkips.clear(); }
        // A row of the previous account can still arrive after an account switch.
        if (!pos.account.empty() && pos.account != g_selectedAccount) {
            if (s_loggedSkips.insert(pos.account).second)
                std::fprintf(stderr, "[portfolio] dropping rows of %s (selected %s)\n",
                             pos.account.c_str(), g_selectedAccount.c_str());
            return;
        }
        if (s_loggedFor.empty()) {
            s_loggedFor = g_selectedAccount;
            std::fprintf(stderr, "[portfolio] updates arriving for %s (row account '%s')\n",
                         g_selectedAccount.c_str(), pos.account.c_str());
        }
        if (g_PortfolioWindow) g_PortfolioWindow->OnPositionUpdate(pos);
        if (pos.assetClass == "STK") ResolveCompanyName(pos.symbol);  // long-name (stocks/ETFs only)
        // Preserve dailyPnL already populated by onPnLSingle before overwriting.
        if (IsSymbolLevelPosition(pos)) {
            const core::Position sp = SymbolLevelPosition(pos);
            auto it = g_positions.find(sp.symbol);
            double savedDailyPnL = (it != g_positions.end()) ? it->second.dailyPnL : 0.0;
            g_positions[sp.symbol] = sp;
            g_positions[sp.symbol].dailyPnL = savedDailyPnL;
        }
        // Option legs are conId-keyed for the chain's per-strike held-qty pills.
        if (pos.assetClass == "OPT" && pos.conId > 0) {
            if (std::abs(pos.quantity) > 1e-9) g_optionPositions[pos.conId] = pos;
            else                               g_optionPositions.erase(pos.conId);
            PushOptionPositionsToChain();
        }
        UpdateAllChartPositions();
        // Keep order book windows in sync with live position data
        if (IsSymbolLevelPosition(pos)) {
            const core::Position sp = SymbolLevelPosition(pos);
            for (auto& te : g_tradingEntries)
                if (te.win && ui::FuturesKey(te.win->getSymbol()) == sp.symbol)
                    te.win->SetPosition(sp.quantity, sp.avgCost);
        }
        // Subscribe per-position real-time P&L the first time we see a conId.
        const bool flatPos = std::abs(pos.quantity) < 1e-9;
        if (flatPos) StopPnLSingle(pos.conId);
        else         EnsurePnLSingle(pos);
        // Subscribe WSH events for this position in the calendar window.
        if (pos.conId > 0 && g_WshCalendarWindow)
            g_WshCalendarWindow->SubscribeConId(static_cast<int>(pos.conId), pos.symbol);
        RecomputeUnguardedPositions();
    };

    // ── Open orders (full detail on submit / reqOpenOrders) ───────────────
    g_IBClient->onWhatIf = [](const core::WhatIfResult& r) {
        if (r.orderId != g_whatIfOrderId) return;   // a stale check
        g_whatIfOrderId = -1;
        if (g_OptionsChainWindow) g_OptionsChainWindow->SetWhatIfResult(r);
    };
    g_IBClient->onOpenOrder = [](const core::Order& fromIb) {
        ModifyAnswered(fromIb.orderId);
        // IB's copy carries neither the time the order was first seen nor a
        // hold warning received earlier; keep both across the periodic re-read.
        core::Order order = fromIb;
        if (auto prev = g_liveOrders.find(order.orderId); prev != g_liveOrders.end()) {
            if (prev->second.submittedAt != 0) order.submittedAt = prev->second.submittedAt;
            if (order.holdReason.empty())      order.holdReason  = prev->second.holdReason;
        }
        if (order.external && g_openOrderRefresh) g_refreshSeenExternal.insert(order.orderId);
        g_liveOrders[order.orderId] = order;
        // Keep our id allocator ahead of every order IB knows about (incl.
        // orders from other client ids / prior sessions) to avoid reusing an
        // id → error 103. Resyncs TradingWindow counters too.
        EnsureNextOrderIdAtLeast(order.orderId + 1);
        if (g_OrdersWindow) g_OrdersWindow->OnOpenOrder(order);
        // Surface the order in the DOM blotter of any Order Book window that
        // streams its symbol (the window itself filters to its stock symbol).
        for (auto& te : g_tradingEntries)
            if (te.win) te.win->OnOpenOrder(order);
        UpdateAllChartPendingOrders();
        RecomputeUnguardedPositions();
        PushWorkingComboLegs();
        // IB acks a locally-placed order via onOpenOrder before
        // orderStatus arrives; fire the accept toast here so we don't miss
        // it if onOrderStatusChanged is delayed or coalesced. Idempotent.
        MaybeNotifyOrderAccepted(order.orderId);
        SyncBracketExitQty(order.orderId);
        PushWorkingComboLegs();
    };
    g_IBClient->onOpenOrderEnd = []() {
        // Open-order snapshot complete: combo links may now be pruned safely.
        g_openOrdersLoaded = true;
        // An order placed outside the app that the re-read no longer lists was
        // filled or cancelled there (IB doesn't say which): drop its row.
        if (g_openOrderRefresh) {
            g_openOrderRefresh = false;
            g_modifiedDuringRefresh.clear();
            std::vector<int> gone;
            for (const auto& [id, o] : g_liveOrders)
                if (o.external && !g_refreshSeenExternal.count(id)) gone.push_back(id);
            for (int id : gone) {
                g_liveOrders.erase(id);
                if (g_OrdersWindow) g_OrdersWindow->RemoveOrder(id);
                for (auto& te : g_tradingEntries)
                    if (te.win) te.win->RemoveOrder(id);
            }
            if (!gone.empty()) {
                UpdateAllChartPendingOrders();
                RecomputeUnguardedPositions();
            }
        }
        PushWorkingComboLegs();
    };

    // ── Order status ──────────────────────────────────────────────────────
    g_IBClient->onOrderStatusChanged = [](int orderId, core::OrderStatus status,
                                          double filled, double avgPrice) {
        if (g_whatIfIds.count(orderId)) return;   // what-if check, not an order
        ModifyAnswered(orderId);
        for (auto& te : g_tradingEntries)
            if (te.win) te.win->OnOrderStatus(orderId, status, filled, avgPrice);
        if (g_OrdersWindow)
            g_OrdersWindow->OnOrderStatus(orderId, status, filled, avgPrice);
        // Keep our local order map in sync for the chart overlay.
        auto it = g_liveOrders.find(orderId);
        if (it != g_liveOrders.end()) {
            it->second.status       = status;
            it->second.filledQty    = filled;
            it->second.avgFillPrice = avgPrice;
            if (status == core::OrderStatus::Filled && it->second.spec.secType == "BAG")
                g_comboFilledAt.emplace(orderId, std::time(nullptr));   // first Filled only
        }
        UpdateAllChartPendingOrders();
        RecomputeUnguardedPositions();

        // Fire the OrderWorking / OrderHeld toast on first observation of
        // an accepted state for a locally-placed order. Idempotent across
        // both onOpenOrder and onOrderStatusChanged — whichever IB fires
        // first wins. On terminal status (Filled / Cancelled / Rejected)
        // before any Working observation (rare but possible on instant
        // rejection), drop the id silently so we don't toast Working for
        // an order that never made it.
        if (status == core::OrderStatus::Filled    ||
            status == core::OrderStatus::Cancelled ||
            status == core::OrderStatus::Rejected) {
            g_pendingLocalAccept.erase(orderId);
            g_bracketExitTargetQty.erase(orderId);
        } else {
            MaybeNotifyOrderAccepted(orderId);
            SyncBracketExitQty(orderId);
        }

        // Bracket: LMT cancelled/rejected → forget pending STP
        if (status == core::OrderStatus::Cancelled ||
            status == core::OrderStatus::Rejected) {
            g_pendingBracketStops.erase(orderId);
        }

        // Cancel notification — fires on every Cancelled status, including
        // user-initiated cancels. Acts as confirmation that IB actually
        // processed the cancel request. Rejected is handled separately via
        // onError (which has the IB reason string).
        if (status == core::OrderStatus::Cancelled && g_NotificationService &&
            it != g_liveOrders.end()) {
            char body[160];
            std::snprintf(body, sizeof(body), "%s %s",
                          it->second.symbol.c_str(),
                          core::OrderTypeStr(it->second.type));
            g_NotificationService->Notify(
                core::services::NotificationSeverity::Warning,
                core::services::NotificationCategory::Orders,
                core::services::NotificationEvent::OrderCancelled,
                "Order cancelled", body);
        }
    };

    // ── Fills ─────────────────────────────────────────────────────────────
    g_IBClient->onFillReceived = [](const core::Fill& fill) {
        if (!fill.execId.empty() && !g_seenExecIds.insert(fill.execId).second) return;
        const double execFilled = (g_execFilledQty[fill.orderId] += fill.quantity);
        for (auto& te : g_tradingEntries)
            if (te.win && te.win->getSymbol() == fill.symbol) te.win->OnFill(fill);
        if (g_OrdersWindow) g_OrdersWindow->OnFill(fill);

        // Notification: full vs partial fill, derived from g_liveOrders.
        // IB reports a combo fill once per leg plus once for the combo, so a
        // combo order toasts only once.
        static std::unordered_set<int> s_comboFillToasted;
        auto cit = g_liveOrders.find(fill.orderId);
        const bool comboOrder = cit != g_liveOrders.end() && cit->second.spec.secType == "BAG";
        // Today's earlier executions (reqExecutions reply on connect) are
        // history, not news — no toast for them.
        if (comboOrder && g_NotificationService && !fill.historical &&
            s_comboFillToasted.insert(fill.orderId).second) {
            const core::Order& co = cit->second;
            char body[160];
            std::snprintf(body, sizeof(body), "%s %g %s combo (%zu legs)",
                          co.side == core::OrderSide::Buy ? "BUY" : "SELL",
                          co.quantity, co.symbol.c_str(), co.spec.comboLegs.size());
            g_NotificationService->Notify(
                core::services::NotificationSeverity::Success,
                core::services::NotificationCategory::Orders,
                core::services::NotificationEvent::OrderFilled,
                "Filled", body);
        }
        if (g_NotificationService && !comboOrder && !fill.historical) {
            auto oit = g_liveOrders.find(fill.orderId);
            const char* sideStr = (fill.side == core::OrderSide::Buy) ? "BUY" : "SELL";
            // A GTC order filled partly on an earlier day has executions this
            // session never saw; orderStatus's cumulative count covers those.
            const double filledNow = (oit != g_liveOrders.end())
                ? std::max(execFilled, oit->second.filledQty) : execFilled;
            const bool isPartial = (oit != g_liveOrders.end()) &&
                (filledNow + 1e-9 < oit->second.quantity);
            char body[160];
            if (isPartial) {
                std::snprintf(body, sizeof(body), "%g/%g %s @ $%.2f",
                              filledNow,
                              oit->second.quantity, fill.symbol.c_str(), fill.price);
                g_NotificationService->Notify(
                    core::services::NotificationSeverity::Success,
                    core::services::NotificationCategory::Orders,
                    core::services::NotificationEvent::OrderPartialFill,
                    "Partial fill", body);
            } else {
                std::snprintf(body, sizeof(body), "%s %g %s @ $%.2f",
                              sideStr, fill.quantity, fill.symbol.c_str(), fill.price);
                g_NotificationService->Notify(
                    core::services::NotificationSeverity::Success,
                    core::services::NotificationCategory::Orders,
                    core::services::NotificationEvent::OrderFilled,
                    "Filled", body);
            }
        }

        // Accumulate commission per symbol for the P&L strip
        g_symbolCommissions[fill.symbol] += fill.commission;
        if (g_PortfolioWindow) {
            core::TradeRecord tr;
            tr.tradeId    = fill.orderId;
            tr.symbol     = fill.symbol;
            tr.side       = fill.side == core::OrderSide::Buy ? "BUY" : "SELL";
            tr.quantity   = fill.quantity;
            tr.price      = fill.price;
            tr.commission = fill.commission;
            tr.realizedPnL = fill.realizedPnL;
            tr.executedAt  = fill.timestamp;
            tr.secType     = fill.secType;
            tr.strike      = fill.strike;
            tr.right       = fill.right;
            tr.expiry      = fill.expiry;
            tr.account     = fill.account;
            g_PortfolioWindow->OnTradeExecuted(tr);
        }
        UpdateAllChartPositions();

        // Bracket: LMT filled → submit the pending STP stop-loss (and TP take-profit
        // when present) as an OCA pair. ocaType=1 = cancel-with-block: when one
        // leg fills, IB cancels the survivor.
        // The exits are sized to what has filled so far: placed on the first
        // fill, raised (same order ids) on each later one. A fill replayed after
        // a reconnect counts too: the entry may have filled while the connection
        // was down, and an execution already handled never gets here (execId
        // check above).
        auto bit = g_pendingBracketStops.find(fill.orderId);
        if (bit != g_pendingBracketStops.end()) {
            auto& p = bit->second;
            const auto step = core::services::NextBracketFillStep(
                p.filledQty, fill.quantity, p.qty, p.stopOrderId != 0);
            if (step.exitQty > 0.0) {
            p.filledQty = step.exitQty;
            if (!step.placeNew) {
                for (int exitId : { p.stopOrderId, p.tpOrderId }) {
                    auto lit = g_liveOrders.find(exitId);
                    if (exitId == 0 || lit == g_liveOrders.end()) continue;
                    const core::OrderStatus st = lit->second.status;
                    if (st != core::OrderStatus::Pending && st != core::OrderStatus::Working &&
                        st != core::OrderStatus::PartialFill) continue;   // no longer live
                    // IB refuses a change to an order it hasn't acknowledged yet
                    // (103, duplicate order id), so the new size is sent once
                    // the exit is accepted (SyncBracketExitQty).
                    g_bracketExitTargetQty[exitId] = step.exitQty;
                    SyncBracketExitQty(exitId);
                }
            } else {
            std::string ocaTag = p.tpPrice > 0.0
                ? ("BRK_" + std::to_string(fill.orderId))
                : std::string{};
            std::time_t now = std::time(nullptr);

            int stopId = g_nextOrderId++;
            core::Order stop;
            stop.orderId    = stopId;
            stop.symbol     = p.symbol;
            stop.side       = p.stopSide;
            stop.type       = p.useStopLmt ? core::OrderType::StopLimit : core::OrderType::Stop;
            stop.quantity   = step.exitQty;
            stop.stopPrice  = p.stopPrice;
            if (p.useStopLmt) {
                // Offset the limit slightly past the stop so a fast move through
                // the level still fills.  For a long (SELL stop): limit = stop - 0.1%.
                // For a short (BUY stop):  limit = stop + 0.1%.
                // On the contract's grid so IB doesn't reject with error 110: a
                // future's tick, rounded away from the stop; else a cent.
                double pad = p.stopPrice * 0.001;
                double raw = (p.stopSide == core::OrderSide::Sell)
                    ? p.stopPrice - pad : p.stopPrice + pad;
                stop.limitPrice = ui::FuturesTickAt(p.symbol, raw) > 0.0
                    ? ui::SnapFuturesPrice(p.symbol, raw,
                                           p.stopSide == core::OrderSide::Sell ? -1 : 1)
                    : core::services::RoundToTick(raw, 0.01);
            }
            stop.tif        = core::TimeInForce::GTC;
            // Stop triggers are evaluated by IB only when outsideRth=true outside
            // RTH (for instruments that allow ext-hours stops). For an intra-RTH
            // bracket this stays false; for an ext-hours bracket the caller already
            // set p.outsideRth=true so the stop is eligible to fire pre/post-market.
            stop.outsideRth = p.outsideRth;
            stop.account    = g_selectedAccount;
            stop.ocaGroup   = ocaTag;
            stop.ocaType    = ocaTag.empty() ? 0 : 1;
            stop.status     = core::OrderStatus::Pending;
            stop.submittedAt = now;
            stop.updatedAt   = now;
            p.stopOrderId = stopId;
            g_liveOrders[stopId] = stop;
            g_pendingLocalAccept.insert(stopId);
            if (g_OrdersWindow) g_OrdersWindow->OnOpenOrder(stop);
            g_IBClient->PlaceOrder(stop);

            if (p.tpPrice > 0.0) {
                int tpId = g_nextOrderId++;
                core::Order tp;
                tp.orderId    = tpId;
                tp.symbol     = p.symbol;
                tp.side       = p.stopSide;             // same side as stop (close leg)
                tp.type       = core::OrderType::Limit;
                tp.quantity   = step.exitQty;
                tp.limitPrice = p.tpPrice;
                tp.tif        = core::TimeInForce::GTC;
                tp.outsideRth = p.outsideRth;
                tp.account    = g_selectedAccount;
                tp.ocaGroup   = ocaTag;
                tp.ocaType    = 1;
                tp.status     = core::OrderStatus::Pending;
                tp.submittedAt = now;
                tp.updatedAt   = now;
                p.tpOrderId = tpId;
                g_liveOrders[tpId] = tp;
                g_pendingLocalAccept.insert(tpId);
                if (g_OrdersWindow) g_OrdersWindow->OnOpenOrder(tp);
                g_IBClient->PlaceOrder(tp);
            }

            }
            UpdateAllChartPendingOrders();
            }
            if (step.done) g_pendingBracketStops.erase(bit);
        }
    };
    g_IBClient->onQueriedFill = [](const core::Fill& fill) {
        if (g_OrdersWindow) g_OrdersWindow->OnQueriedFill(fill);
    };
    g_IBClient->onTickByTick = [](int reqId, const core::Tick& tick) {
        for (auto& te : g_tradingEntries) {
            if (te.tickId != reqId || !te.win) continue;
            te.win->OnTickByTick(tick);
            // CVD: which side started the trade, from the Order Book's quote.
            const int side = core::services::ClassifyAggressor(
                tick.price, te.nbboBid, te.nbboAsk, te.aggPrevPrice, te.aggPrevSide);
            te.aggPrevPrice = tick.price;
            te.aggPrevSide  = side;
            if (side == 0 || tick.size <= 0.0) break;
            // Only the first open Order Book on a symbol feeds the charts, so
            // two on the same symbol don't count each trade twice.
            const std::string sym = te.win->getSymbol();
            const TradingEntry* feeder = nullptr;
            for (const auto& o : g_tradingEntries)
                if (o.win && o.win->open() && o.win->getSymbol() == sym) { feeder = &o; break; }
            if (feeder != &te) break;
            for (auto& ce : g_chartEntries)
                if (ce.win && ce.win->getSymbol() == sym)
                    ce.win->OnAggressorTrade(tick.timestamp, side * tick.size);
            break;
        }
    };
    // ── Smart components / exchange routing ───────────────────────────────
    // reqId 8040–8049 = chart instances; 8050–8059 = trading instances.
    g_IBClient->onTickReqParams = [](int tickerId, const std::string& bboExchange,
                                     double minTick) {
        // Order-modify price ladder wants the contract's real tick.
        if (tickerId == ui::OrdersWindow::kQuoteReqId) {
            if (g_OrdersWindow) g_OrdersWindow->OnQuoteParams(minTick);
            return;
        }
        if (tickerId >= ui::OrdersWindow::kLegQuoteBase &&
            tickerId <  ui::OrdersWindow::kLegQuoteBase + ui::OrdersWindow::kMaxLegQuotes) {
            if (g_OrdersWindow)
                g_OrdersWindow->OnLegQuoteParams(tickerId - ui::OrdersWindow::kLegQuoteBase,
                                                 minTick);
            return;
        }
        // Options chain quotes (rotating pool 22000–22999, AllocOptionMktId):
        // the contract's min tick, so the order ticket snaps prices onto a grid
        // IB accepts (a $0.01 price is off-grid for nickel/dime classes → 110).
        if (tickerId >= 22000 && tickerId <= 22999) {
            if (g_OptionsChainWindow) g_OptionsChainWindow->OnOptionMinTick(tickerId, minTick);
            return;
        }
        auto applyToWindow = [&](auto& entries, int reqBase) {
            for (int i = 0; i < (int)entries.size(); ++i) {
                auto& e = entries[i];
                if (e.mktId != tickerId) continue;
                e.bboExchange = bboExchange;
                // An index isn't smart-routed: IB answers 321 to the lookup.
                if (bboExchange.empty() ||
                    (e.win && core::services::IsKnownIndexSymbol(e.win->getSymbol())))
                    return true;
                auto it = g_smartComponents.find(bboExchange);
                if (it != g_smartComponents.end()) {
                    std::vector<std::string> exch = {"SMART"};
                    for (const auto& r : it->second)
                        if (RoutableExchange(r.exchange)) exch.push_back(r.exchange);
                    if (e.win) e.win->SetExchangeList(exch);
                } else if (g_IBClient) {
                    g_IBClient->ReqSmartComponents(reqBase + i, bboExchange);
                }
                return true;
            }
            return false;
        };
        if (!applyToWindow(g_chartEntries,   8040))
              applyToWindow(g_tradingEntries, 8050);
    };
    g_IBClient->onNewsBulletin = [](int msgId, int msgType, const std::string& message,
                                    const std::string& exchange) {
        // A reconnect replays the day's bulletins.
        if (!g_seenBulletins.insert(std::to_string(msgId) + "|" + message).second) return;
        if (!g_NotificationService) return;
        g_NotificationService->NotifySilent(
            msgType == 2 ? core::services::NotificationSeverity::Warning
                         : core::services::NotificationSeverity::Info,
            core::services::NotificationCategory::Bulletins,
            core::services::NotificationEvent::IbBulletin,
            core::services::NewsBulletinTitle(msgType),
            exchange.empty() ? message : "[" + exchange + "] " + message,
            /*allowToast=*/ImGui::GetTime() >= g_bulletinQuietUntil);
    };
    g_IBClient->onSmartComponents = [](int reqId,
                                        const std::vector<core::SmartRoute>& routes) {
        std::vector<std::string> exch = {"SMART"};
        for (const auto& r : routes)
            if (RoutableExchange(r.exchange)) exch.push_back(r.exchange);

        auto apply = [&](auto& entries, int reqBase) {
            int idx = reqId - reqBase;
            if (idx < 0 || idx >= (int)entries.size()) return false;
            auto& e = entries[idx];
            if (e.win) e.win->SetExchangeList(exch);
            if (!e.bboExchange.empty())
                g_smartComponents[e.bboExchange] = routes;
            return true;
        };
        if (!apply(g_chartEntries,   8040))
              apply(g_tradingEntries, 8050);
    };
    g_IBClient->onWshEvent = [](int reqId, const std::string& data) {
        // Chart per-symbol markers (8020–8029)
        WshData::WshEvent ev = WshData::ParseWshEvent(data);
        for (int ci = 0; ci < (int)g_chartEntries.size(); ++ci)
            if (reqId == ChartWshId(ci) && g_chartEntries[ci].win)
                g_chartEntries[ci].win->OnWshEvent(ev);
        // Calendar window aggregate view (8070–8199)
        if (reqId >= ui::WshCalendarWindow::kReqBase &&
            reqId <= ui::WshCalendarWindow::kReqEnd  && g_WshCalendarWindow)
            g_WshCalendarWindow->OnWshEvent(reqId, data);
    };

    // ── Scanner ───────────────────────────────────────────────────────────
    g_IBClient->onScanItem = [](int reqId, const core::ScanResult& result) {
        for (auto& se : g_scannerEntries) {
            if (reqId != se.activeScanId) continue;
            // Dedupe by symbol. Futures scans return several contract-months of
            // the same base symbol (HO, HOIL, ...); our quote/technicals routing
            // is symbol-keyed, so the extra rows can never receive their own
            // live quote and render as dead 0.00 duplicates. Keep the first
            // occurrence (highest-ranked → front month / most active). Stocks
            // never duplicate, so this is a no-op for them.
            bool dup = false;
            for (const auto& r : se.pendingResults)
                if (r.symbol == result.symbol) { dup = true; break; }
            if (!dup) se.pendingResults.push_back(result);
        }
    };
    g_IBClient->onScanEnd = [](int reqId) {
        for (auto& se : g_scannerEntries) {
            if (reqId != se.activeScanId || !se.win) continue;

            // Cancel previously-subscribed market data slots before (re)subscribing.
            // Without this, a rapid rescan reuses the same reqIds while the farm still has
            // them active → "Duplicate ticker id" errors for each slot.
            for (int i = 0; i < ScannerEntry::kMktSlots; ++i) {
                int rid = se.mktBase + i;
                if (g_tickerSymbols.count(rid)) {
                    g_IBClient->CancelMarketData(rid);
                    g_tickerSymbols.erase(rid);
                }
                // Cancel any fundamentals sub still open on the reused slot.
                int fid = se.fundBase + i;
                if (g_scannerFundSym.count(fid)) {
                    g_IBClient->CancelMarketData(fid);
                    g_scannerFundSym.erase(fid);
                }
            }

            // Deliver results (empty vector clears m_scanning without wiping the table).
            se.win->OnScanData(reqId, se.pendingResults);

            // Closed while the scan ran: no quotes for a hidden table, and the
            // scan subscription itself is dropped.
            if (!se.win->open()) {
                if (se.subActive) g_IBClient->CancelScannerData(se.activeScanId);
                se.subActive = false;
                se.pendingResults.clear();
                break;
            }

            // Resolve company long-names for the Company column (IB scanner data
            // usually returns an empty longName). Throttled one-per-frame. Only
            // for stock/ETF scans — a bare-symbol reqContractDetails resolves as
            // STK, which is wrong for futures (CC → "Chemours" instead of Cocoa)
            // and fails outright for indexes (IB error 200).
            if (se.win->assetClass() == core::AssetClass::Stocks ||
                se.win->assetClass() == core::AssetClass::ETFs) {
                for (const auto& r : se.pendingResults)
                    ResolveCompanyName(r.symbol);
            }

            // Subscribe market data for each result so price/change/volume
            // columns live-update. The scanner captured the full ContractSpec
            // (secType + native exchange) per row, so Indexes (IND) and Futures
            // (FUT) now subscribe correctly instead of being forced to STK/SMART
            // (which returned no data — the "no values" symptom). Generic ticks
            // (165) only ride the STK subscription; IND/FUT compute everything
            // from history and would risk a whole-subscription rejection on 165.
            int slot = 0;
            for (const auto& r : se.pendingResults) {
                if (slot >= ScannerEntry::kMktSlots) break;
                int rid = se.mktBase + slot;
                g_tickerSymbols[rid] = r.symbol;
                bool isStk = (r.spec.secType.empty() || r.spec.secType == "STK");
                g_IBClient->ReqMarketDataSpec(rid, r.spec,
                                              isStk ? MktDataTicks() : "");
                ++slot;
            }

            // Fetch ~1 year of daily bars per symbol to compute real
            // RSI(14)/MACD(12,26,9)/ATR(14) AND the 52-week hi/lo + avg volume
            // (which the delayed/paper feed never sends via tick 165). Now runs
            // for every asset class — Futures and Indexes have TRADES bars too;
            // an index simply reports volume 0. Throttled per-symbol so an
            // auto-refresh reusing the same names doesn't re-hit IB pacing —
            // the window keeps its cached values meanwhile.
            {
                std::time_t nowS = std::time(nullptr);
                int hslot = 0;
                for (const auto& r : se.pendingResults) {
                    if (hslot >= ScannerEntry::kMktSlots) break;
                    auto fit = g_scannerHistFetched.find(r.symbol);
                    if (fit != g_scannerHistFetched.end() &&
                        (double)(nowS - fit->second) < kScannerHistCacheSec) {
                        ++hslot; continue;   // cached — window re-applies on OnScanData
                    }
                    int hid = se.histBase + hslot;
                    g_scannerHistSym[hid]        = r.symbol;
                    g_scannerHistBars[hid].clear();
                    g_scannerHistFetched[r.symbol] = nowS;
                    g_IBClient->ReqHistoricalDataSpec(hid, r.spec, "1 Y", "1 day",
                                                      true, "TRADES");
                    ++hslot;
                }

                // Fundamentals (MktCap / P/E) on a SEPARATE 258 subscription so
                // a not-entitled rejection can't drop the quote stream. Only for
                // stocks/ETFs (secType STK) — Indexes and Futures have no Reuters
                // fundamentals. Skipped entirely once the session hits its first
                // 10358, or when both the Mkt Cap and P/E columns are hidden on
                // this scanner (nothing would display the data). Each sub is
                // cancelled as soon as its ratios arrive.
                if (!g_scannerFundDisabled && se.win && se.win->wantsFundamentals()) {
                    int fslot = 0;
                    for (const auto& r : se.pendingResults) {
                        if (fslot >= ScannerEntry::kMktSlots) break;
                        bool isStk = (r.spec.secType.empty() || r.spec.secType == "STK");
                        if (!isStk) { ++fslot; continue; }
                        auto ff = g_scannerFundFetched.find(r.symbol);
                        if (ff != g_scannerFundFetched.end() &&
                            (double)(nowS - ff->second) < kScannerHistCacheSec) {
                            ++fslot; continue;
                        }
                        int fid = se.fundBase + fslot;
                        g_scannerFundSym[fid]          = r.symbol;
                        g_scannerFundFetched[r.symbol] = nowS;
                        g_IBClient->ReqMarketDataSpec(fid, r.spec, ScannerFundTicks());
                        ++fslot;
                    }
                }
            }

            se.pendingResults.clear();
            break;
        }
    };

    // ── News — real-time (tickNews fires for subscribed market data) ──────
    g_IBClient->onNewsItem = [](std::time_t ts, const std::string& provider,
                                const std::string& articleId,
                                const std::string& headline) {
        core::NewsItem item;
        item.id        = ++g_newsItemId;
        item.headline  = headline;
        item.source    = provider;
        item.summary   = articleId;   // transport: window extracts → m_itemArticleIds
        item.timestamp = ts;
        item.sentiment = core::NewsSentiment::Neutral;
        item.category  = core::NewsCategory::Market;
        if (auto f = g_newsTopicFeeds.find(provider); f != g_newsTopicFeeds.end())
            f->second.live = true;
        for (auto& ne : g_newsEntries)
            if (ne.win) ne.win->OnMarketNewsItem(item);
    };

    // ── News — contract details → historical news chain ───────────────────
    g_IBClient->onContractDetailsFull =
        [](const core::services::MsgContractConId& m) {
            // A futures root's listed months (24000-24099).
            if (m.reqId >= kFutLookupFirst && m.reqId <= kFutLookupLast) {
                auto it = g_futLookupReq.find(m.reqId);
                if (it != g_futLookupReq.end() && m.secType == "FUT")
                    g_futLookupRaw[it->second].push_back(core::services::FuturesMonth{
                        m.contractMonth, m.expiry, m.localSymbol, m.tradingClass, m.conId,
                        m.minTick,
                        core::services::PickMarketRuleId(m.marketRuleIds, m.validExchanges,
                                                         m.exchange),
                        std::atof(m.multiplier.c_str())});
                return;
            }
            // Per-expiry option strike enumeration (reqId 21003). The message
            // carries the expiry, so responses self-route without a mapping.
            if (m.reqId == ui::OptionsChainWindow::kStrikeEnumReqId &&
                g_OptionsChainWindow && m.strike > 0.0)
                g_OptionsChainWindow->OnStrikeEnum(m.expiry, m.strike, m.tradingClass);
            // Combo-leg conId resolution (reqIds kLegConIdBase .. +kMaxLegs).
            else if (g_OptionsChainWindow &&
                     m.reqId >= ui::OptionsChainWindow::kLegConIdBase &&
                     m.reqId <  ui::OptionsChainWindow::kLegConIdBase +
                                ui::OptionsChainWindow::kMaxLegs)
            {
                g_OptionsChainWindow->OnLegConId(m.reqId, m.expiry, m.strike,
                                                 m.right, m.conId);
                // The Orders blotter can name the combo straight away.
                if (g_OrdersWindow && m.conId > 0)
                    g_OrdersWindow->SetComboLegInfo(m.conId, "OPT", m.expiry,
                                                    m.strike, m.right);
            }
            // Combo-order leg lookup for the Orders blotter label.
            else if (m.reqId >= kComboLegLookupFirst && m.reqId <= kComboLegLookupLast &&
                     g_OrdersWindow && m.conId > 0)
                g_OrdersWindow->SetComboLegInfo(m.conId, m.secType, m.expiry,
                                                m.strike, m.right);
        };

    g_IBClient->onContractDetailsEnd = [](int reqId) {
        if (reqId == ui::OptionsChainWindow::kStrikeEnumReqId) {
            if (g_OptionsChainWindow) g_OptionsChainWindow->OnStrikeEnumEnd(true);
            return;
        }
        auto it = g_futLookupReq.find(reqId);
        if (it == g_futLookupReq.end()) return;
        const std::string root = it->second;
        g_futLookupReq.erase(it);
        StartFuturesProbes(root);
    };
    g_IBClient->onMarketRule = [](int ruleId, const core::services::MarketRule& rule) {
        ui::MarketRuleCache()[ruleId] = rule;
        std::string steps;
        for (const auto& st : rule)
            steps += " " + std::to_string(st.lowEdge) + ":" + std::to_string(st.increment);
        fprintf(stderr, "[futures] market rule %d:%s\n", ruleId, steps.c_str());
    };
    g_IBClient->futuresMonthFor = [](const std::string& root) {
        return ui::ActiveFuturesMonth(root);
    };

    g_IBClient->onContractConId = [](int reqId, long conId,
                                      const std::string& description,
                                      const std::string& secType,
                                      const std::string& primaryExch,
                                      const std::string& currency) {
        if (!g_IBClient) return;
        if (reqId >= kFutLookupFirst && reqId <= kFutLookupLast) return;   // onContractDetailsFull
        // IB may call contractDetails multiple times (one per exchange match).
        // Only use the first conId per reqId so we don't issue duplicate requests.

        // Options chain underlying (reqId 21001): the conId that
        // reqSecDefOptParams needs. First match wins.
        if (reqId == ui::OptionsChainWindow::kUnderlyingCdId) {
            if (g_OptionsChainWindow && conId > 0)
                g_OptionsChainWindow->OnUnderlyingConId((int)conId);
            return;
        }

        // Company long-name enrichment (reqIds 20000–20999) for Portfolio /
        // Scanner. `description` here is contractDetails.longName. First match
        // wins — erase the mapping so later exchange duplicates are ignored.
        {
            auto nit = g_companyNameReqToSym.find(reqId);
            if (nit != g_companyNameReqToSym.end()) {
                std::string sym = nit->second;
                g_companyNameReqToSym.erase(nit);
                if (!description.empty()) {
                    g_companyNames[sym] = description;
                    ApplyCompanyName(sym, description);
                }
                return;
            }
        }

        // Cache symbol → conId for display-group outbound sync.
        for (const auto& ce : g_chartEntries)
            if (reqId == ce.wshId && ce.win)
                g_symbolConIds[ce.win->getSymbol()] = conId;

        // Watchlist contract details (reqIds 6900–6909, one per instance)
        for (int wi = 0; wi < (int)g_watchlistEntries.size(); ++wi) {
            if (reqId == WatchlistCdId(wi)) {
                auto& we = g_watchlistEntries[wi];
                if (we.win)
                    we.win->SetContractDetails(reqId, conId, description,
                                               secType, primaryExch, currency);
                return;
            }
        }

        // Chart WSH event markers (reqIds 8020–8029)
        for (int ci = 0; ci < (int)g_chartEntries.size(); ++ci) {
            auto& ce = g_chartEntries[ci];
            if (reqId == ChartWshId(ci)) {
                if (ce.wshConIdFired) return;
                ce.wshConIdFired = true;
                if (!g_wshDisabled) g_IBClient->ReqWshEventData(reqId, (int)conId);
                // Also subscribe this symbol in the calendar aggregate view.
                if (g_WshCalendarWindow && ce.win)
                    g_WshCalendarWindow->SubscribeConId(
                        static_cast<int>(conId), ce.win->getSymbol());
                return;
            }
        }

        // Suppress historical-news requests when the account has no news
        // entitlements — IB returns error 321/502 with the full provider list.
        // The entitled list is populated asynchronously by ReqNewsProviders;
        // until it arrives, calls fall through and clear the loading state on
        // the news window. (g_entitledNewsProviders.empty() == "list not yet
        // received" OR "no entitlements at all" — both are non-firing cases.)
        const std::string& providers = g_entitledNewsProviders;
        for (int ni = 0; ni < (int)g_newsEntries.size(); ++ni) {
            auto& ne = g_newsEntries[ni];
            if (reqId == NewsStockConId(ni)) {
                if (ne.newsConIdFired[reqId]) return;
                ne.newsConIdFired[reqId] = true;
                if (providers.empty()) {
                    if (ne.win) ne.win->OnHistoricalNewsEnd(NewsHistStock(ni));
                } else {
                    g_IBClient->ReqHistoricalNews(NewsHistStock(ni), (int)conId, 30, providers);
                }
                return;
            }
            if (reqId >= NewsPortConId(ni) && reqId < NewsPortConId(ni) + 20) {
                if (ne.newsConIdFired[reqId]) return;
                ne.newsConIdFired[reqId] = true;
                int histId = NewsHistPort(ni) + (reqId - NewsPortConId(ni));
                if (providers.empty()) {
                    if (ne.win) ne.win->OnHistoricalNewsEnd(histId);
                } else {
                    g_IBClient->ReqHistoricalNews(histId, (int)conId, 10, providers);
                }
                return;
            }
            if (reqId >= NewsConIdMkt(ni) && reqId < NewsConIdMkt(ni) + kMktSeedCount) {
                if (ne.newsConIdFired[reqId]) return;
                ne.newsConIdFired[reqId] = true;
                int histId = NewsHistMkt(ni) + (reqId - NewsConIdMkt(ni));
                if (providers.empty()) {
                    if (ne.win) ne.win->OnHistoricalNewsEnd(histId);
                } else {
                    g_IBClient->ReqHistoricalNews(histId, (int)conId, 20, providers);
                }
                return;
            }
        }
    };

    g_IBClient->onHistoricalNews = [](int reqId, std::time_t ts,
                                      const std::string& provider,
                                      const std::string& articleId,
                                      const std::string& headline) {
        for (int ni = 0; ni < (int)g_newsEntries.size(); ++ni) {
            auto& ne = g_newsEntries[ni];
            if (!ne.win) continue;
            core::NewsCategory cat;
            bool found = false;
            if (reqId == NewsHistStock(ni)) {
                cat = core::NewsCategory::Stock; found = true;
            } else if (reqId >= NewsHistMkt(ni) && reqId < NewsHistMkt(ni) + kMktSeedCount) {
                cat = core::NewsCategory::Market; found = true;
            } else if (reqId >= NewsHistPort(ni) && reqId < NewsHistPort(ni) + 20) {
                cat = core::NewsCategory::Portfolio; found = true;
            }
            if (!found) continue;
            core::NewsItem item;
            item.id        = ++g_histNewsId;
            item.headline  = headline;
            item.source    = provider;
            item.summary   = articleId;
            item.timestamp = ts;
            item.sentiment = core::NewsSentiment::Neutral;
            item.category  = cat;
            ne.win->OnHistoricalNewsItem(reqId, item);
            return;
        }
    };

    g_IBClient->onHistoricalNewsEnd = [](int reqId) {
        for (int ni = 0; ni < (int)g_newsEntries.size(); ++ni) {
            auto& ne = g_newsEntries[ni];
            if (!ne.win) continue;
            if (reqId == NewsHistStock(ni) ||
                (reqId >= NewsHistMkt(ni)  && reqId < NewsHistMkt(ni)  + kMktSeedCount) ||
                (reqId >= NewsHistPort(ni) && reqId < NewsHistPort(ni) + 20)) {
                ne.win->OnHistoricalNewsEnd(reqId);
                return;
            }
        }
    };

    g_IBClient->onNewsArticle = [](int reqId, int /*articleType*/,
                                   const std::string& text) {
        for (auto& ne : g_newsEntries) {
            auto it = ne.artReqToItemId.find(reqId);
            if (it == ne.artReqToItemId.end()) continue;
            int itemId = it->second;
            ne.artReqToItemId.erase(it);
            if (ne.win) ne.win->OnArticleReceived(itemId, text);
            return;
        }
    };

    g_IBClient->onNewsProviders =
        [](const std::vector<std::pair<std::string, std::string>>& providers) {
            g_newsProvidersList = providers;
            // Drop stale entries from the disabled set — IB removed an
            // entitlement, so user's "disabled" preference for it is moot.
            for (auto it = g_disabledNewsProviders.begin();
                 it != g_disabledNewsProviders.end(); ) {
                bool stillEntitled = false;
                for (const auto& [code, _] : providers)
                    if (code == *it) { stillEntitled = true; break; }
                if (stillEntitled) ++it;
                else               it = g_disabledNewsProviders.erase(it);
            }
            RebuildEntitledNewsProviders();
            fprintf(stderr, "[news] entitled providers (%d), filtered to (%d): %s\n",
                    (int)providers.size(),
                    (int)(providers.size() - g_disabledNewsProviders.size()),
                    g_entitledNewsProviders.c_str());
            // News requests answered before this list arrived found no
            // providers and came back empty: ask again now that it is known.
            for (int ni = 0; ni < (int)g_newsEntries.size(); ++ni) {
                auto& ne = g_newsEntries[ni];
                if (!ne.win) continue;
                ne.newsConIdFired.clear();
                for (int i = 0; i < kMktSeedCount; ++i)
                    g_IBClient->ReqContractDetails(NewsConIdMkt(ni) + i, kMktSeedSymbols[i]);
                ne.win->ReloadHistorical();
            }
        };

    // ── Errors ────────────────────────────────────────────────────────────
    g_IBClient->onError = [](int reqId, int code, const std::string& msg) {
        // The what-if check is not a real order: report its errors in the
        // confirm popup and keep them out of the blotter / toasts.
        if (reqId > 0 && g_whatIfIds.count(reqId)) {
            fprintf(stderr, "[whatIf %d] code=%d %s\n", reqId, code, msg.c_str());
            if (code < 2000 && reqId == g_whatIfOrderId && g_OptionsChainWindow) {
                g_whatIfOrderId = -1;
                g_OptionsChainWindow->SetWhatIfError(msg);
            }
            return;
        }
        if (OnNewsTopicError(reqId, code, msg)) return;
        // Futures month lookup / volume probe.
        if (code < 2000 && reqId >= kFutLookupFirst && reqId <= kFutLookupLast) {
            auto it = g_futLookupReq.find(reqId);
            if (it != g_futLookupReq.end()) {
                fprintf(stderr, "[futures] /%s lookup: code=%d %s\n",
                        it->second.c_str(), code, msg.c_str());
                const std::string root = it->second;
                g_futLookupReq.erase(it);
                g_futLookupRaw.erase(root);
                FinishFuturesMonths(root, false);
            }
            return;
        }
        if (code < 2000 && reqId >= kFutProbeFirst && reqId <= kFutProbeLast) {
            OnFuturesProbeVolume(reqId, 0.0);
            return;
        }
        // Skip logging codes IB sends purely to acknowledge a cancel or an
        // already-torn-down subscription — the app cancels defensively on symbol
        // switch / id rotation / teardown, so these are expected and handled
        // below (or need no handling). Suppressing them keeps stderr signal-only.
        //   162 = "API scanner subscription cancelled"
        //   300 = "Can't find EId with tickerId" (mkt-data / tick-by-tick cancel)
        //   310 = "Can't find the subscribed market depth" (depth cancel)
        //   365 = "No scanner subscription found for ticker id"
        //   366 = "No historical data query found for ticker id"
        switch (code) {
            case 162: case 300: case 310: case 365: case 366: break;
            default:
                // Option-chain subscriptions (22000-22999) legitimately get 200
                // on strike/expiry combos that do not trade; that is handled
                // via OnOptionError + the window status line, so keep it out of
                // stderr where it would spam on every ALL-strikes load.
                //
                // reqPnLSingle (9001-9999) gets 2150 "Invalid position trade
                // derived value" for positions IB can't derive a per-position
                // daily P&L for (option legs / combo-netted positions). The
                // position still shows; only that leg's Day P&L stays blank. It
                // fires once per such leg on subscribe, so suppress the spam.
                if (!(code == 200  && reqId >= 22000 && reqId <= 22999) &&
                    !(code == 2150 && reqId >= 9001  && reqId <= 9999))
                    fprintf(stderr, "[IB Error reqId=%d code=%d] %s\n",
                            reqId, code, msg.c_str());
        }

        // Options chain: secDefOptParams (21000) and option market-data
        // subscriptions (22000-22999). Error 200 ("no security definition") is
        // expected here — IB's flat strikes x flat expiries includes combos
        // that do not trade — so tell the window to drop that contract, and put
        // a one-line status up rather than only logging to stderr.
        if (g_OptionsChainWindow) {
            if (reqId == ui::OptionsChainWindow::kSecDefReqId) {
                g_OptionsChainWindow->OnChainError(code, msg);
            } else if (reqId == ui::OptionsChainWindow::kStrikeEnumReqId) {
                if (code < 2000) g_OptionsChainWindow->OnStrikeEnumEnd(false);
            } else if (reqId >= ui::OptionsChainWindow::kIvHistReqBase &&
                       reqId <  ui::OptionsChainWindow::kIvHistReqBase +
                                ui::OptionsChainWindow::kIvHistReqCount) {
                if (code < 2000) g_OptionsChainWindow->OnIvHistoryError(reqId, code, msg);
            } else if (reqId >= 22000 && reqId <= 22999) {
                g_OptionsChainWindow->OnOptionError(reqId, code, msg);
            }
        }

        // A chart's history request refused (no such contract, no data
        // permission, pacing): show IB's reason instead of "Loading" forever.
        if (code < 2000 && reqId > 0)
            for (auto& ce : g_chartEntries)
                if (ce.win && reqId == ce.histId) ce.win->SetDataError(msg);

        // IB <-> server link state. The API socket itself stays up; 1100 and
        // 1102 are status only (a real socket drop arrives as connectionClosed).
        if (code == 1100 || code == 1102) {
            if (g_NotificationService) {
                if (code == 1100)
                    g_NotificationService->Notify(
                        core::services::NotificationSeverity::Warning,
                        core::services::NotificationCategory::Connection,
                        core::services::NotificationEvent::ConnectionLost,
                        "IB servers unreachable",
                        "The Gateway is still connected and will reconnect by itself; quotes and orders may be stale.");
                else
                    g_NotificationService->Notify(
                        core::services::NotificationSeverity::Success,
                        core::services::NotificationCategory::Connection,
                        core::services::NotificationEvent::ConnectionRestored,
                        "IB servers reachable again", "Data was maintained.");
            }
            return;
        }

        // WSH not enabled (10276 on the meta 8010, a chart 8020-8029 or the
        // calendar 8070-8199): no more WSH requests this session.
        if (code == 10276 && (reqId == 8010 || (reqId >= 8020 && reqId <= 8029) ||
                              (reqId >= 8070 && reqId <= 8199)))
            g_wshDisabled = true;

        // Fundamentals not entitled (10358) on a scanner 258 subscription:
        // disable the feature for the session and cancel any in-flight fund
        // subs so we don't spam 25 errors on every rescan. MktCap/P/E stay "—".
        if (code == 10358) {
            bool isFundReq = false;
            for (auto& se : g_scannerEntries)
                if (reqId >= se.fundBase && reqId < se.fundBase + ScannerEntry::kMktSlots) {
                    isFundReq = true; break;
                }
            if (isFundReq) {
                g_scannerFundDisabled = true;
                if (g_IBClient)
                    for (const auto& [fid, sym] : g_scannerFundSym) {
                        (void)sym;
                        g_IBClient->CancelMarketData(fid);
                    }
                g_scannerFundSym.clear();
                return;
            }
        }

        // ── Informational hold warnings ──────────────────────────────────────
        // IB sends these as error() but the order is still live — it's just
        // being held (typically until RTH open) or has had an attribute
        // adjusted by the routing engine. Stamp them onto the order's
        // holdReason so the UI can show a "(held)" tag without flipping the
        // order to Rejected.
        //  399  — order message warning (general info modifier)
        //  404  — order held until market open
        //  2109 — outside RTH attribute ignored on non-routed order
        //  2148 — order held: routed but not yet eligible
        //  10311 — order has a constraint but is not rejected
        const bool isHoldWarning =
            code == 399  || code == 404  || code == 2109 ||
            code == 2148 || code == 10311;
        if (isHoldWarning) {
            auto hit = g_liveOrders.find(reqId);
            if (hit != g_liveOrders.end() &&
                hit->second.status != core::OrderStatus::Filled    &&
                hit->second.status != core::OrderStatus::Cancelled &&
                hit->second.status != core::OrderStatus::Rejected) {
                hit->second.holdReason = "[" + std::to_string(code) + "] " + msg;
                // OrdersWindow is the global blotter; refresh it via OnOpenOrder
                // which preserves any commission / fill info already received.
                // TradingWindow's per-instance blotter only tracks locally-
                // submitted orders so we skip it here — chart overlay covers
                // the bracket case where the stop/TP legs were submitted by
                // main.cpp on entry fill.
                if (g_OrdersWindow) g_OrdersWindow->OnOpenOrder(hit->second);
                UpdateAllChartPendingOrders();
                if (g_NotificationService) {
                    const std::string body = hit->second.symbol + " " +
                                             core::OrderTypeStr(hit->second.type) + " — " + msg;
                    g_NotificationService->Notify(
                        core::services::NotificationSeverity::Warning,
                        core::services::NotificationCategory::Orders,
                        core::services::NotificationEvent::OrderHeld,
                        "Order held", body);
                }
            }
            return;  // do NOT fall through to the rejection path
        }

        // 2000-2999 are warnings, not rejections: e.g. 2161 ("we will cap the
        // price of your Limit Order to …") arrives on an order IB keeps working
        // and then fills. Surface it, but never mark the order Rejected.
        if (code >= 2000 && code < 3000) {
            auto wit = g_liveOrders.find(reqId);
            if (wit != g_liveOrders.end() && g_NotificationService) {
                std::string text  = msg;
                for (char& ch : text) if (ch == '\n') ch = ' ';
                const std::string body = wit->second.symbol + " order " + std::to_string(reqId) +
                                         ": [" + std::to_string(code) + "] " + text;
                g_NotificationService->Notify(
                    core::services::NotificationSeverity::Warning,
                    core::services::NotificationCategory::Orders,
                    core::services::NotificationEvent::IbError,
                    "IB order warning", body);
            }
            return;
        }

        // Cancel of an order IB doesn't have (it never accepted it — e.g. it
        // sat behind a Gateway confirmation dialog that was dismissed): it is
        // not working anywhere, so close it here as Cancelled.
        //   135   = "Can't find order with id"
        //   10147 = "OrderId ... that needs to be cancelled is not found"
        if (code == 135 || code == 10147) {
            auto nit = g_liveOrders.find(reqId);
            if (nit != g_liveOrders.end() &&
                nit->second.status != core::OrderStatus::Filled &&
                nit->second.status != core::OrderStatus::Cancelled &&
                nit->second.status != core::OrderStatus::Rejected) {
                nit->second.status = core::OrderStatus::Cancelled;
                const std::string why = "Not found at IB (never accepted)";
                if (g_OrdersWindow)
                    g_OrdersWindow->OnOrderStatus(reqId, core::OrderStatus::Cancelled,
                                                  nit->second.filledQty,
                                                  nit->second.avgFillPrice, why);
                for (auto& te : g_tradingEntries)
                    if (te.win) te.win->OnOrderStatus(reqId, core::OrderStatus::Cancelled,
                                                      nit->second.filledQty,
                                                      nit->second.avgFillPrice);
                g_pendingLocalAccept.erase(reqId);
                g_modifyInFlight.erase(reqId);
                UpdateAllChartPendingOrders();
                PushWorkingComboLegs();
            }
            return;
        }

        // A change to a live order was refused (e.g. 103 duplicate id, 10147,
        // a bad price): the order itself is untouched at IB. Say so, and
        // re-read the open orders so the blotter shows IB's real price again
        // instead of the refused edit — never mark the order Rejected.
        if (code < 2000 && g_modifyInFlight.erase(reqId)) {
            auto mit = g_liveOrders.find(reqId);
            if (g_NotificationService && mit != g_liveOrders.end()) {
                const std::string body = mit->second.symbol + " order " + std::to_string(reqId) +
                                         ": [" + std::to_string(code) + "] " + msg;
                g_NotificationService->Notify(
                    core::services::NotificationSeverity::Warning,
                    core::services::NotificationCategory::Orders,
                    core::services::NotificationEvent::IbError,
                    "Change not accepted", body);
            }
            if (g_IBClient) {
                g_openOrdersLoaded = false;
                g_IBClient->ReqAllOpenOrders();
            }
            return;
        }

        // Order-related error: mark the order as Rejected in all windows and
        // capture the reason. IB sends error() for rejections alongside (or
        // instead of) orderStatus().
        //
        // Two arrival orders must both be handled:
        //  (a) error() arrives while the order is still Pending/Working/PartialFill
        //      — the normal case (e.g. outside-RTH rejections after IB set Working).
        //  (b) IB sends orderStatus(Cancelled) FIRST, then error() with the reason
        //      (e.g. code 201 margin rejection, code 200 no-security). Without the
        //      Cancelled branch the reason was dropped and Orders/History showed
        //      "canceled / reject: -". `isRejectCode` gates this so a plain
        //      user/host cancel (code 202) never gets re-flagged as a rejection.
        const bool isRejectCode =
            code == 200 || code == 201 || code == 203 || code == 321;
        auto it = g_liveOrders.find(reqId);
        const bool liveRejectable =
            it != g_liveOrders.end() &&
            (it->second.status == core::OrderStatus::Pending  ||
             it->second.status == core::OrderStatus::Working  ||
             it->second.status == core::OrderStatus::PartialFill) &&
             it->second.status != core::OrderStatus::PendingCancel;
        const bool rejectAfterCancel =
            it != g_liveOrders.end() && isRejectCode &&
            (it->second.status == core::OrderStatus::Cancelled ||
             it->second.status == core::OrderStatus::Rejected) &&
            it->second.rejectReason.empty();
        if (liveRejectable || rejectAfterCancel) {
            // Whole message: a link at the end must survive.
            const std::string reason = "[" + std::to_string(code) + "] " + msg;
            it->second.status       = core::OrderStatus::Rejected;
            it->second.rejectReason = reason;
            if (g_OrdersWindow)
                g_OrdersWindow->OnOrderStatus(reqId, core::OrderStatus::Rejected, 0, 0, reason);
            for (auto& te : g_tradingEntries)
                if (te.win) te.win->OnOrderStatus(reqId, core::OrderStatus::Rejected, 0, 0);
            UpdateAllChartPendingOrders();

            // Notify on order rejection — distinct from generic IB-error toasts.
            // Only for a fresh rejection: when the reason surfaces after IB has
            // already cancelled the order, the cancel toast already alerted the
            // user, so we just backfill the reason silently.
            if (liveRejectable && g_NotificationService) {
                const std::string body = it->second.symbol + " " +
                                         core::OrderTypeStr(it->second.type) + " — " + msg;
                g_NotificationService->Notify(
                    core::services::NotificationSeverity::Error,
                    core::services::NotificationCategory::Orders,
                    core::services::NotificationEvent::OrderRejected,
                    "Order rejected", body);
            }
        }

        // Curated IB-error allowlist: only surface these as toasts. Everything
        // else stays in the log (filtered by the lambda above for order-status
        // tracking but not for user-facing alert).
        //
        // Code 202 ("Order Canceled - Reason: ...") is deliberately NOT in
        // this list: IB sends it alongside orderStatus(Cancelled) for every
        // cancel, and the orderStatus path below already fires an
        // OrderCancelled toast with proper user-cancel dedup. Surfacing 202
        // here as IbError would double-toast every cancel.
        if (g_NotificationService) {
            const bool surface =
                code == 110   ||   // price does not conform to min tick
                code == 201   ||   // order rejected
                code == 321   ||   // server validation error
                code == 354   ||   // not subscribed
                code == 10148 ||   // can't modify cancelled order
                code == 10149;     // can't cancel — order in terminal state
            // Skip if we already rendered the order-rejected toast above, or
            // if the order is already in a terminal Cancelled state (the
            // OrderCancelled toast handles those), to avoid duplicate noise.
            const bool alreadyHandled = (it != g_liveOrders.end()) &&
                (it->second.status == core::OrderStatus::Rejected ||
                 it->second.status == core::OrderStatus::Cancelled);
            // 354: once per session, then only the log line above.
            const bool repeat354 = (code == 354 && g_toasted354);
            if (surface && !alreadyHandled && !repeat354) {
                if (code == 354) g_toasted354 = true;
                char title[64];
                std::snprintf(title, sizeof(title), "IB error %d", code);
                g_NotificationService->Notify(
                    core::services::NotificationSeverity::Error,
                    core::services::NotificationCategory::Orders,
                    core::services::NotificationEvent::IbError,
                    title, msg);
            }
        }

        // News errors: if reqHistoricalNews or reqContractDetails fails (e.g. no news
        // subscription, code 321/10197), IB sends an error instead of historicalNewsEnd.
        // Clear the loading state so the UI doesn't hang on "Loading..." indefinitely.
        for (int ni = 0; ni < (int)g_newsEntries.size(); ++ni) {
            auto& ne = g_newsEntries[ni];
            if (!ne.win) continue;
            if (reqId == NewsHistStock(ni) || reqId == NewsStockConId(ni)) {
                ne.win->OnHistoricalNewsEnd(NewsHistStock(ni));
                break;
            }
            if (reqId >= NewsHistPort(ni) && reqId < NewsHistPort(ni) + 20) {
                ne.win->OnHistoricalNewsEnd(reqId);
                break;
            }
            if (reqId >= NewsPortConId(ni) && reqId < NewsPortConId(ni) + 20) {
                ne.win->OnHistoricalNewsEnd(NewsHistPort(ni) + (reqId - NewsPortConId(ni)));
                break;
            }
        }

        // Subscription errors for market data (NBBO) and Level II depth per trading entry.
        // 354 = not subscribed, 10090 = partial, 10092 = deep book not allowed, 322 = no perms
        for (auto& te : g_tradingEntries) {
            if (!te.win) continue;
            if (reqId == te.mktId && (code == 354 || code == 10090))
                te.win->OnMktDataError(code);
            if (reqId == te.depthId && (code == 354 || code == 10090 || code == 10092 || code == 322))
                te.win->OnDepthError(code);
        }
    };

    // ── IB TWS Display Group sync ─────────────────────────────────────────
    g_IBClient->onDisplayGroupList = [](int /*reqId*/, const std::string& groups) {
        printf("[IB] Display groups available: %s\n", groups.c_str());
    };
    g_IBClient->onDisplayGroupUpdated = [](int reqId, const std::string& contractInfo) {
        // reqId 8061–8064 maps to G1–G4
        int groupId = reqId - 8060;  // 8061→1, 8062→2, ...
        if (groupId < 1 || groupId > 4) return;
        // Parse "symbol:secType:exchange:conId" — extract first colon-delimited field
        auto colon = contractInfo.find(':');
        std::string sym = (colon != std::string::npos)
                          ? contractInfo.substr(0, colon)
                          : contractInfo;
        if (!sym.empty())
            BroadcastGroupSymbol(groupId, sym);
    };

    // ── Next valid order id ───────────────────────────────────────────────
    g_IBClient->onNextValidId = [](int id) {
        // Monotonic: never regress below already-used ids (e.g. a reconnect
        // nextValidId that lags orders we placed this session). Resyncs windows.
        EnsureNextOrderIdAtLeast(id);
        printf("[IB] Next valid order ID: %d\n", id);
    };
}

// ============================================================================
// Connect / Disconnect
// ============================================================================
// Spawn the blocking eConnect on a worker thread. The UI thread stays
// responsive (showing "Connecting…") and PollConnectState() picks up the
// result. Shared by the initial connect and the silent auto-reconnect.
static void LaunchConnectWorker(bool isReconnect) {
    if (g_connectThread.joinable()) g_connectThread.join();   // reap a finished prior worker

    delete g_IBClient;
    g_IBClient = new core::services::IBKRClient();
    WireIBCallbacks();

    g_connectIsReconnect = isReconnect;
    g_connectResult.store(0);        // pending
    g_connectInFlight = true;
    g_connectCancelled = false;
    g_connectDropped   = false;

    // Capture the client pointer + connection params by value so a stale
    // global can never be dereferenced from the worker.
    auto*       client = g_IBClient;
    std::string host   = g_Login.host;
    int         port   = g_Login.port;
    int         cid    = g_Login.clientId;
    g_connectThread = std::thread([client, host, port, cid]() {
        bool ok = client->Connect(host, port, cid);
        g_connectResult.store(ok ? 1 : 2);
    });
}

// Polled once per frame from the main loop. Transitions the connection state
// once the worker thread reports success/failure. Never blocks.
static void PollConnectState() {
    if (!g_connectInFlight) return;
    int r = g_connectResult.load();
    if (r == 0) return;                         // still connecting

    if (g_connectThread.joinable()) g_connectThread.join();
    g_connectInFlight = false;

    // User cancelled with Esc: the worker has now returned (success or failure).
    // Tear the client down cleanly and stay on the login form — never advance
    // to Connected or Error.
    if (g_connectCancelled) {
        g_connectCancelled = false;
        if (g_IBClient) {
            g_IBClient->Disconnect();   // joins reader/send threads if they started
            delete g_IBClient;
            g_IBClient = nullptr;
        }
        g_Login.state = ConnectionState::Disconnected;
        return;
    }

    // The socket dropped during the handshake (see onConnectionChanged): the
    // attempt failed whatever Connect() returned. The worker is joined, so the
    // client can go now.
    if (g_connectDropped) {
        g_connectDropped = false;
        if (g_IBClient) g_IBClient->Disconnect();   // joins reader/send threads if they started
        r = 2;
    }

    if (r == 1) {
        // eConnect succeeded and the reader thread is up. The async
        // onConnectionChanged / nextValidId callbacks drive the transition to
        // Connected (initial) or the re-subscribe (reconnect). Nothing to do.
        return;
    }

    // r == 2: eConnect failed (host unreachable / connection refused / socket error).
    if (g_connectIsReconnect) {
        delete g_IBClient;
        g_IBClient             = nullptr;
        g_reconnectNextAttempt = glfwGetTime() + kReconnectIntervalSec;
        if (ShouldLogReconnect())
            printf("[IB] Reconnect failed (attempt %d) - retrying every %.0fs.\n",
                   g_reconnectAttempts, kReconnectIntervalSec);
    } else {
        g_Login.state    = ConnectionState::Error;
        g_Login.errorMsg = std::string("Cannot reach ") + g_Login.host +
                           ":" + std::to_string(g_Login.port) +
                           " — is IB Gateway / TWS running and this IP trusted?";
        delete g_IBClient;
        g_IBClient = nullptr;
    }
}

// Abort an in-flight connect (login screen Esc). Force-closes the socket so a
// hung handshake unblocks; PollConnectState reaps the worker + deletes the
// client on a later frame (safe — never deletes while the worker may still be
// inside Connect()).
static void CancelConnect() {
    if (!g_connectInFlight) return;
    g_connectCancelled = true;
    if (g_IBClient) g_IBClient->AbortConnect();
    g_Login.state = ConnectionState::Disconnected;
    g_Login.errorMsg.clear();
    printf("[IB] Connect cancelled by user.\n");
}

static void StartConnect() {
    g_Login.state    = ConnectionState::Connecting;
    g_Login.errorMsg.clear();

    printf("[IB] Connecting to %s:%d  clientId=%d  account=%s\n",
           g_Login.host, g_Login.port, g_Login.clientId,
           g_Login.isLive ? "LIVE" : "PAPER");

    LaunchConnectWorker(false);
}

// Silent background reconnect — called from the main loop when LostConnection.
// State stays LostConnection until onConnectionChanged fires with connected=true.
static void StartSilentReconnect() {
    ++g_reconnectAttempts;
    if (ShouldLogReconnect())
        printf("[IB] Auto-reconnect attempt %d to %s:%d...\n",
               g_reconnectAttempts, g_Login.host, g_Login.port);
    LaunchConnectWorker(true);
    g_clientDeletePending = false;   // this path rebuilt the client itself
}

static void Disconnect() {
    // A connect (e.g. the auto-reconnect) may still be inside Connect() on the
    // worker: abort and reap it before the client is touched or deleted.
    if (g_connectInFlight) {
        if (g_IBClient) g_IBClient->AbortConnect();
        if (g_connectThread.joinable()) g_connectThread.join();
        g_connectInFlight  = false;
        g_connectCancelled = false;
        if (g_IBClient) {
            g_IBClient->Disconnect();
            delete g_IBClient;
            g_IBClient = nullptr;
        }
    }
    if (g_IBClient) {
        CancelAllSubscriptions();   // flush per-instance cancels before socket close
        g_IBClient->ReqAccountUpdates(false);
        if (g_pnlSubscribed)
            g_IBClient->CancelPnL(9000);
        for (auto& [conId, rid] : g_pnlSingleConIds)
            g_IBClient->CancelPnLSingle(rid);
        g_IBClient->Disconnect();
        delete g_IBClient;
        g_IBClient = nullptr;
    }
    g_clientDeletePending = false;   // this path already tore the client down
    g_awaitingAccounts = false;
    g_managedAccounts.clear();
    g_selectedAccount.clear();
    g_pendingReconnect = false;
    ResetPnLSubscriptionState();
    ui::g_symbolSearchFn = nullptr;
    g_Login.state       = ConnectionState::Disconnected;
    g_Login.connectedAs.clear();
    g_Login.errorMsg.clear();
    g_scannerPrevClose.clear();
    g_scannerVolume.clear();
    g_tickerSymbols.clear();
    DestroyTradingWindows();
    printf("[IB] Disconnected.\n");
}

// ============================================================================
// Login Window
// ============================================================================
static void RenderLoginWindow() {
    ImGuiViewport* vp  = ImGui::GetMainViewport();
    const float    W   = vp->Size.x;
    const float    H   = vp->Size.y - kTitleBarH;
    const float    leftW  = W * 0.42f;
    const float    rightW = W - leftW;

    // ── Full-screen host window (below custom title bar) ──────────────────────
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x, vp->Pos.y + kTitleBarH));
    ImGui::SetNextWindowSize(ImVec2(W, H));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,  ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.051f, 0.067f, 0.090f, 1.0f));

    ImGui::Begin("##login", nullptr,
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus |
        ImGuiWindowFlags_NoScrollbar  | ImGuiWindowFlags_NoScrollWithMouse);

    ImDrawList* dl  = ImGui::GetWindowDrawList();
    ImVec2      wp  = ImGui::GetWindowPos();

    // ── Left panel background + decorations ──────────────────────────────────
    dl->AddRectFilled(wp, ImVec2(wp.x + leftW, wp.y + H), IM_COL32(7, 10, 16, 255));

    // Subtle grid overlay
    for (int i = 1; i < 9; i++) {
        float x = wp.x + leftW * (i / 9.0f);
        dl->AddLine(ImVec2(x, wp.y), ImVec2(x, wp.y + H), IM_COL32(0, 180, 216, 7));
    }
    for (int i = 1; i < 12; i++) {
        float y = wp.y + H * (i / 12.0f);
        dl->AddLine(ImVec2(wp.x, y), ImVec2(wp.x + leftW, y), IM_COL32(0, 180, 216, 7));
    }

    // Top-left corner accent brackets
    const float bk = 28.0f, bkT = 2.0f, bkOff = 32.0f;
    dl->AddRectFilled(ImVec2(wp.x + bkOff,      wp.y + bkOff),
                      ImVec2(wp.x + bkOff + bk,  wp.y + bkOff + bkT), IM_COL32(0,180,216,180));
    dl->AddRectFilled(ImVec2(wp.x + bkOff,      wp.y + bkOff),
                      ImVec2(wp.x + bkOff + bkT, wp.y + bkOff + bk),  IM_COL32(0,180,216,180));
    // Bottom-right corner accent brackets (relative to left panel)
    dl->AddRectFilled(ImVec2(wp.x + leftW - bkOff - bk, wp.y + H - bkOff - bkT),
                      ImVec2(wp.x + leftW - bkOff,       wp.y + H - bkOff),       IM_COL32(0,180,216,180));
    dl->AddRectFilled(ImVec2(wp.x + leftW - bkOff - bkT, wp.y + H - bkOff - bk),
                      ImVec2(wp.x + leftW - bkOff,        wp.y + H - bkOff),      IM_COL32(0,180,216,180));

    // Thin cyan separator between panels
    dl->AddRectFilled(ImVec2(wp.x + leftW - 1, wp.y),
                      ImVec2(wp.x + leftW + 1, wp.y + H), IM_COL32(0, 180, 216, 70));

    // ── Left child: branding ──────────────────────────────────────────────────
    ImGui::SetCursorPos(ImVec2(0.0f, 0.0f));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
    ImGui::BeginChild("##lp", ImVec2(leftW, H), false,
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

    ImDrawList* ldl  = ImGui::GetWindowDrawList();
    ImVec2      lwp  = ImGui::GetWindowPos();

    // Vertical cyan accent bar left of brand text
    const float brandTopY = H * 0.36f;
    ldl->AddRectFilled(ImVec2(lwp.x + 58.0f, lwp.y + brandTopY),
                       ImVec2(lwp.x + 62.0f, lwp.y + brandTopY + 72.0f),
                       IM_COL32(0, 180, 216, 220));

    // Large IBKR logotype
    ImGui::SetCursorPos(ImVec2(76.0f, brandTopY));
    ImGui::SetWindowFontScale(2.6f);
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.0f, 0.706f, 0.847f, 1.0f));
    ImGui::Text("IBKR");
    ImGui::PopStyleColor();
    ImGui::SetWindowFontScale(1.0f);

    ImGui::SetCursorPos(ImVec2(78.0f, brandTopY + 42.0f));
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.902f, 0.929f, 0.953f, 0.92f));
    ImGui::Text("TRADING TERMINAL");
    ImGui::PopStyleColor();

    ImGui::SetCursorPos(ImVec2(78.0f, brandTopY + 62.0f));
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.420f, 0.471f, 0.522f, 1.0f));
    ImGui::Text("Professional Market Access");
    ImGui::PopStyleColor();

    // Horizontal rule below tagline
    float ruleY = lwp.y + brandTopY + 82.0f;
    ldl->AddLine(ImVec2(lwp.x + 78.0f, ruleY),
                 ImVec2(lwp.x + leftW * 0.72f, ruleY),
                 IM_COL32(0, 180, 216, 55), 1.0f);

    // Bottom attribution — version line above the LLC credit, cyan to match the accent
    ImGui::SetCursorPos(ImVec2(78.0f, H - 50.0f));
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.0f, 0.706f, 0.847f, 0.80f));
    ImGui::Text("%s", kAppVersion);
    ImGui::PopStyleColor();

    ImGui::SetCursorPos(ImVec2(78.0f, H - 32.0f));
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.25f, 0.30f, 0.35f, 1.0f));
    ImGui::Text("Interactive Brokers LLC");
    ImGui::PopStyleColor();

    ImGui::EndChild();
    ImGui::PopStyleColor(); // ChildBg

    // ── Right panel: covers the full right side ──────────────────────────────
    const float formW    = std::min(380.0f, rightW - 80.0f);
    const float estFormH = 355.0f;
    const float formX    = (rightW - formW) * 0.5f;
    const float formY    = std::max(50.0f, (H - estFormH) * 0.5f);

    ImGui::SetCursorPos(ImVec2(leftW, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.051f, 0.067f, 0.090f, 1.0f));
    ImGui::BeginChild("##rp", ImVec2(rightW, H), false,
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

    // Form inner child — explicitly positioned at the visual center
    ImGui::SetCursorPos(ImVec2(formX, formY));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,   ImVec2(8.0f, 8.0f));
    ImGui::BeginChild("##form", ImVec2(formW, H - formY - 20.0f), false,
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

    ImDrawList* fdl = ImGui::GetWindowDrawList();

    // Section title + cyan underline
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.420f, 0.471f, 0.522f, 1.0f));
    ImGui::Text("CONNECT TO IBKR");
    ImGui::PopStyleColor();
    {
        ImVec2 sp = ImGui::GetCursorScreenPos();
        fdl->AddLine(ImVec2(sp.x, sp.y), ImVec2(sp.x + formW, sp.y),
                     IM_COL32(0, 180, 216, 60), 1.0f);
    }
    ImGui::Spacing();
    ImGui::Spacing();

    bool isConnecting = (g_Login.state == ConnectionState::Connecting);
    if (isConnecting) ImGui::BeginDisabled();

    bool changedType = false;

    // Segmented Paper | Live toggle
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 3.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 8.0f));
    const float segW = (formW - 2.0f) * 0.5f;
    auto segBtn = [&](const char* label, bool selected, bool isLiveBtn) -> bool {
        ImVec4 bg, bgH, bgA, fg;
        if (selected && isLiveBtn) {
            bg = bgH = bgA = ImVec4(0.451f, 0.094f, 0.094f, 1.0f);
            fg = ImVec4(1.000f, 0.420f, 0.420f, 1.0f);
        } else if (selected) {
            bg = bgH = bgA = ImVec4(0.000f, 0.353f, 0.424f, 1.0f);
            fg = ImVec4(0.000f, 0.706f, 0.847f, 1.0f);
        } else {
            bg  = ImVec4(0.039f, 0.055f, 0.075f, 1.0f);
            bgH = ImVec4(0.094f, 0.129f, 0.176f, 1.0f);
            bgA = ImVec4(0.059f, 0.094f, 0.141f, 1.0f);
            fg  = ImVec4(0.420f, 0.471f, 0.522f, 1.0f);
        }
        ImGui::PushStyleColor(ImGuiCol_Button,        bg);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, bgH);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive,  bgA);
        ImGui::PushStyleColor(ImGuiCol_Text,          fg);
        bool clicked = ImGui::Button(label, ImVec2(segW, 28.0f));
        ImGui::PopStyleColor(4);
        return clicked;
    };
    if (segBtn("  Paper  ", !g_Login.isLive, false)) { g_Login.isLive = false; changedType = true; }
    ImGui::SameLine(0.0f, 2.0f);
    if (segBtn("  Live   ",  g_Login.isLive, true))  { g_Login.isLive = true;  changedType = true; }
    ImGui::PopStyleVar(2);

    ImGui::Spacing();

    // API row
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.420f, 0.471f, 0.522f, 1.0f));
    ImGui::Text("API");
    ImGui::PopStyleColor();
    ImGui::SameLine(0.0f, 16.0f);
    int apiIdx = (int)g_Login.apiType;
    if (ImGui::RadioButton("TWS",        &apiIdx, 0)) { g_Login.apiType = ApiType::TWS;     changedType = true; }
    ImGui::SameLine();
    if (ImGui::RadioButton("IB Gateway", &apiIdx, 1)) { g_Login.apiType = ApiType::Gateway; changedType = true; }
    if (changedType) g_Login.UpdatePort();

    ImGui::Spacing();
    {
        ImVec2 sp = ImGui::GetCursorScreenPos();
        fdl->AddLine(ImVec2(sp.x, sp.y), ImVec2(sp.x + formW, sp.y),
                     IM_COL32(48, 55, 62, 255), 1.0f);
    }
    ImGui::Spacing();
    ImGui::Spacing();

    // HOST label + input
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.420f, 0.471f, 0.522f, 1.0f));
    ImGui::Text("HOST");
    ImGui::PopStyleColor();
    ImGui::SetNextItemWidth(-1);
    ImGui::InputText("##host", g_Login.host, sizeof(g_Login.host));
    ImGui::Spacing();

    // PORT + CLIENT ID side by side
    const float halfW = (formW - 12.0f) * 0.5f;
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.420f, 0.471f, 0.522f, 1.0f));
    ImGui::Text("PORT");
    ImGui::SameLine(0.0f, halfW - ImGui::CalcTextSize("PORT").x + 12.0f);
    ImGui::Text("CLIENT ID");
    ImGui::PopStyleColor();
    ImGui::SetNextItemWidth(halfW);
    ImGui::InputInt("##port", &g_Login.port, 0);
    ImGui::SameLine(0.0f, 12.0f);
    ImGui::SetNextItemWidth(halfW);
    ImGui::InputInt("##cid", &g_Login.clientId, 1);

    if (isConnecting) ImGui::EndDisabled();

    ImGui::Spacing();
    ImGui::Spacing();

    // Info note
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.300f, 0.355f, 0.400f, 1.0f));
    ImGui::PushTextWrapPos(formW);
    ImGui::TextWrapped("IB Gateway or TWS must be running with API enabled. "
                       "Credentials are managed by TWS/Gateway.");
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
    ImGui::Spacing();

    // Error banner
    if (g_Login.state == ConnectionState::Error) {
        ImVec2 bMin = ImGui::GetCursorScreenPos();
        ImVec2 bMax = ImVec2(bMin.x + formW, bMin.y + 28.0f);
        fdl->AddRectFilled(bMin, bMax, IM_COL32(110, 18, 18, 200), 3.0f);
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.45f, 0.45f, 1.0f));
        ImGui::Text("  ! %s", g_Login.errorMsg.c_str());
        ImGui::PopStyleColor();
        ImGui::Spacing();
    }

    // Connect button / progress bar
    ImGui::Spacing();
    if (isConnecting) {
        using namespace std::chrono;
        static auto s_connectStart = steady_clock::now();
        float t = std::fmod((float)duration_cast<milliseconds>(
            steady_clock::now() - s_connectStart).count() / 1500.0f, 1.0f);
        ImGui::PushStyleColor(ImGuiCol_PlotHistogram, ImVec4(0.0f, 0.706f, 0.847f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_FrameBg,       ImVec4(0.039f, 0.055f, 0.075f, 1.0f));
        ImGui::ProgressBar(t, ImVec2(-1, 36.0f), "Connecting...");
        ImGui::PopStyleColor(2);

        // Cancel: button or Esc. Lets the user bail out of a stuck attempt
        // (e.g. wrong TWS/Gateway selection) without killing the app.
        ImGui::Spacing();
        bool cancel = ImGui::Button("Cancel", ImVec2(-1, 28.0f));
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) cancel = true;
        if (cancel) CancelConnect();
    } else {
        bool live = g_Login.isLive;
        ImVec4 bC = live ? ImVec4(0.55f,0.12f,0.00f,1.0f) : ImVec4(0.00f,0.353f,0.424f,1.0f);
        ImVec4 bH = live ? ImVec4(0.75f,0.18f,0.00f,1.0f) : ImVec4(0.00f,0.471f,0.565f,1.0f);
        ImVec4 bA = live ? ImVec4(0.38f,0.08f,0.00f,1.0f) : ImVec4(0.00f,0.235f,0.282f,1.0f);
        ImGui::PushStyleColor(ImGuiCol_Button,        bC);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, bH);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive,  bA);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 4.0f);
        const char* lbl = live ? "Connect  —  Live Account" : "Connect  —  Paper Account";
        // An earlier attempt cancelled with Esc can still be inside connect();
        // starting another would wait for it on this thread and freeze the window.
        ImGui::BeginDisabled(g_connectInFlight);
        bool doConnect = ImGui::Button(lbl, ImVec2(-1, 38.0f));
        ImGui::EndDisabled();
        if (g_connectInFlight && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("The previous attempt is still closing.");
        ImGui::PopStyleColor(3);
        ImGui::PopStyleVar();

        // Enter (main or keypad) submits the form, same as clicking Connect.
        // Only while the login form isn't mid-connect; Enter that commits an
        // InputText/InputInt edit also connects, which is the expected form UX.
        if (ImGui::IsKeyPressed(ImGuiKey_Enter, false) ||
            ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false))
            doConnect = true;

        if (doConnect && !g_connectInFlight) {
            SaveAppPrefsFile();   // remember the form for the next start
            StartConnect();
        }

        if (live) {
            ImGui::Spacing();
            ImVec2 wMin = ImGui::GetCursorScreenPos();
            ImVec2 wMax = ImVec2(wMin.x + formW, wMin.y + 28.0f);
            fdl->AddRectFilled(wMin, wMax, IM_COL32(75, 38, 0, 180), 3.0f);
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.65f, 0.0f, 1.0f));
            ImGui::Text("  ! LIVE — real orders will be executed");
            ImGui::PopStyleColor();
        }
    }

    ImGui::EndChild();
    ImGui::PopStyleVar(2);  // form WindowPadding + ItemSpacing

    ImGui::EndChild();
    ImGui::PopStyleColor(); // ChildBg (##rp)
    ImGui::PopStyleVar();   // ##rp WindowPadding

    ImGui::End();
    ImGui::PopStyleColor(); // WindowBg
    ImGui::PopStyleVar(2);  // WindowPadding + WindowBorderSize

    // Poll IB messages while connecting (connection is async)
    if (g_Login.state == ConnectionState::Connecting && g_IBClient)
        g_IBClient->ProcessMessages();
}

// ============================================================================
// Window presets
// ============================================================================
static const core::WindowPreset kBuiltinPresets[] = {
    // name           chart       trading     news        scanner     portfolio   orders      watchlist   optChain    strategyAnl
    { "Trading Focus",{true,  1}, {true,  1}, {false, 0}, {false, 0}, {false, 0}, {true,  1}, {false, 0}, {false, 0}, {false, 0} },
    { "Research",     {true,  1}, {false, 0}, {true,  1}, {true,  1}, {false, 0}, {false, 0}, {false, 0}, {false, 0}, {false, 0} },
    { "Full Desk",    {true,  1}, {true,  1}, {true,  2}, {true,  2}, {true,  0}, {true,  1}, {true,  1}, {true,  0}, {true,  0} },
    { "Options",      {false, 0}, {false, 0}, {false, 0}, {true,  1}, {true,  0}, {true,  0}, {true,  1}, {true,  0}, {true,  0} },
};
static constexpr int kNumBuiltinPresets = static_cast<int>(
    sizeof(kBuiltinPresets) / sizeof(kBuiltinPresets[0]));

static void ApplyPreset(const core::WindowPreset& p) {
    g_activePreset = p.name ? p.name : "";
    // Apply to first instance of each multi-instance type
    if (!g_chartEntries.empty() && g_chartEntries[0].win) {
        g_chartEntries[0].win->open()       = p.chart.visible;
        g_chartEntries[0].win->setGroupId(p.chart.groupId);
    }
    if (!g_tradingEntries.empty() && g_tradingEntries[0].win) {
        g_tradingEntries[0].win->open()     = p.trading.visible;
        g_tradingEntries[0].win->setGroupId(p.trading.groupId);
    }
    if (!g_scannerEntries.empty() && g_scannerEntries[0].win) {
        g_scannerEntries[0].win->open()     = p.scanner.visible;
        g_scannerEntries[0].win->setGroupId(p.scanner.groupId);
    }
    if (!g_newsEntries.empty() && g_newsEntries[0].win) {
        g_newsEntries[0].win->open() = p.news.visible;
        g_newsEntries[0].win->setGroupId(p.news.groupId);
    }
    // A closed first Watchlist is never created at startup; a preset that
    // shows it creates it.
    if (p.watchlist.visible && g_watchlistEntries.empty() &&
        g_Login.state == ConnectionState::Connected)
        SpawnWatchlistWindow(0);
    if (!g_watchlistEntries.empty() && g_watchlistEntries[0].win) {
        g_watchlistEntries[0].win->open() = p.watchlist.visible;
        g_watchlistEntries[0].win->setGroupId(p.watchlist.groupId);
    }
    if (g_PortfolioWindow)        { g_PortfolioWindow->open()        = p.portfolio.visible; }
    if (g_OrdersWindow)           { g_OrdersWindow->open()           = p.orders.visible; }
    if (g_OptionsChainWindow)     { g_OptionsChainWindow->open()     = p.optionsChain.visible; }
    if (g_StrategyAnalysisWindow) { g_StrategyAnalysisWindow->open() = p.strategyAnalysis.visible; }
    // Reset group state so the next symbol change re-broadcasts correctly
    for (auto& gs : g_groups) gs.symbol.clear();
    // Remember the choice so it's restored on next app open.
    SaveAppPrefsFile();
}

// ---- User-saved layouts (window-presets.cfg) --------------------------------
// Windows > Presets > Save current layout... stores ImGui's layout text
// (positions, sizes, docking) plus every window's open state and group.
// Applying sets the windows at once and loads the layout before the next
// NewFrame (ImGui can't reload it in the middle of a frame).
static std::vector<core::services::CustomWindowPreset> g_customPresets;
static std::string g_pendingLayout;          // loaded before the next NewFrame
static bool        g_layoutPending = false;
static bool        g_openSavePresetPopup = false;
static std::string g_deletePresetRequest;    // name to confirm deleting

static std::string WindowPresetsFilePath() {
    return core::services::ConfigFilePath("window-presets.cfg");
}

static void LoadCustomPresets() {
    const std::string path = WindowPresetsFilePath();
    if (path.empty()) return;
    g_customPresets = core::services::ParseCustomPresets(core::services::ReadTextFile(path));
}

static void SaveCustomPresets() {
    const std::string path = WindowPresetsFilePath();
    if (path.empty() || !core::services::AtomicWriteText(
            path, core::services::FormatCustomPresets(g_customPresets)))
        std::fprintf(stderr, "[presets] could not write %s\n", path.c_str());
}

static bool IsBuiltinPresetName(const std::string& name) {
    for (const auto& p : kBuiltinPresets)
        if (name == p.name) return true;
    return false;
}

template <class Entries>
static void CapturePresetEntries(std::vector<core::services::PresetWindow>& out,
                                 const char* kind, const Entries& v) {
    for (int i = 0; i < (int)v.size(); ++i)
        if (v[i].win) out.push_back({ kind, i, v[i].win->open(), v[i].win->groupId() });
}

static core::services::CustomWindowPreset CaptureCustomPreset(const std::string& name) {
    core::services::CustomWindowPreset p;
    p.name   = name;
    p.layout = ImGui::SaveIniSettingsToMemory();
    CapturePresetEntries(p.windows, "chart",     g_chartEntries);
    CapturePresetEntries(p.windows, "dom",       g_tradingEntries);
    CapturePresetEntries(p.windows, "scanner",   g_scannerEntries);
    CapturePresetEntries(p.windows, "news",      g_newsEntries);
    CapturePresetEntries(p.windows, "watchlist", g_watchlistEntries);
    CapturePresetEntries(p.windows, "replay",    g_replayEntries);
    if (g_PortfolioWindow)
        p.windows.push_back({ "portfolio", 0, g_PortfolioWindow->open(), g_PortfolioWindow->groupId() });
    if (g_OptionsChainWindow)
        p.windows.push_back({ "optionschain", 0, g_OptionsChainWindow->open(), g_OptionsChainWindow->groupId() });
    if (g_OrdersWindow)
        p.windows.push_back({ "orders", 0, g_OrdersWindow->open(), g_OrdersWindow->groupId() });
    if (g_StrategyAnalysisWindow) p.windows.push_back({ "analysis", 0, g_StrategyAnalysisWindow->open(), 0 });
    if (g_WshCalendarWindow)      p.windows.push_back({ "wsh",      0, g_WshCalendarWindow->open(), 0 });
    if (g_NotificationsWindow)    p.windows.push_back({ "notifications", 0, g_NotificationsWindow->open(), 0 });
    return p;
}

// Open / close / regroup one window kind as saved. Instances the preset shows
// open but that don't exist are created (only while connected). `canClose` is
// false for watchlists: closing one destroys it and its symbols.
template <class Entries, class Spawn>
static void ApplyPresetEntries(const core::services::CustomWindowPreset& p, const char* kind,
                               Entries& v, Spawn spawn, bool canClose = true) {
    using core::services::FindPresetWindow;
    if (g_Login.state == ConnectionState::Connected) {
        int maxOpen = -1;
        for (const auto& w : p.windows)
            if (w.kind == kind && w.open) maxOpen = std::max(maxOpen, w.index);
        maxOpen = std::min(maxOpen, kMaxMultiWin - 1);
        for (int i = 0; i < (int)v.size() && i <= maxOpen; ++i)   // a freed watchlist slot
            if (!v[i].win) { const auto* w = FindPresetWindow(p, kind, i); if (w && w->open) spawn(i); }
        while ((int)v.size() <= maxOpen) spawn((int)v.size());
    }
    for (int i = 0; i < (int)v.size(); ++i) {
        if (!v[i].win) continue;
        const auto* w = FindPresetWindow(p, kind, i);
        if (w && (w->open || canClose)) {
            v[i].win->open() = w->open;
            if (w->group >= 1 && w->group <= core::kNumGroups) v[i].win->setGroupId(w->group);
        } else if (!w && canClose) {
            v[i].win->open() = false;
        }
    }
}

static void ApplyCustomPreset(const core::services::CustomWindowPreset& p) {
    using core::services::FindPresetWindow;
    ApplyPresetEntries(p, "chart",     g_chartEntries,     [](int i) { SpawnChartWindow(i); });
    ApplyPresetEntries(p, "dom",       g_tradingEntries,   [](int i) { SpawnTradingWindow(i); });
    ApplyPresetEntries(p, "scanner",   g_scannerEntries,   [](int i) { SpawnScannerWindow(i); });
    ApplyPresetEntries(p, "news",      g_newsEntries,      [](int i) { SpawnNewsWindow(i); });
    ApplyPresetEntries(p, "watchlist", g_watchlistEntries, [](int i) { SpawnWatchlistWindow(i); },
                       /*canClose=*/false);
    ApplyPresetEntries(p, "replay",    g_replayEntries,    [](int i) { SpawnReplayWindow(i); });
    auto single = [&](const char* kind, bool& open) -> const core::services::PresetWindow* {
        const auto* w = FindPresetWindow(p, kind, 0);
        open = w && w->open;
        return w;
    };
    auto group = [](const core::services::PresetWindow* w, auto* win) {
        if (w && w->group >= 1 && w->group <= core::kNumGroups) win->setGroupId(w->group);
    };
    if (g_PortfolioWindow)    group(single("portfolio",    g_PortfolioWindow->open()),    g_PortfolioWindow);
    if (g_OptionsChainWindow) group(single("optionschain", g_OptionsChainWindow->open()), g_OptionsChainWindow);
    if (g_OrdersWindow)       group(single("orders",       g_OrdersWindow->open()),       g_OrdersWindow);
    if (g_StrategyAnalysisWindow) single("analysis",      g_StrategyAnalysisWindow->open());
    if (g_WshCalendarWindow)      single("wsh",           g_WshCalendarWindow->open());
    if (g_NotificationsWindow)    single("notifications", g_NotificationsWindow->open());

    g_pendingLayout = p.layout;
    g_layoutPending = !p.layout.empty();
    for (auto& gs : g_groups) gs.symbol.clear();
    g_activePreset = p.name;
    SaveAppPrefsFile();
}

// Before NewFrame: load a preset's layout picked last frame.
static void ApplyPendingLayout() {
    if (!g_layoutPending) return;
    g_layoutPending = false;
    ImGui::LoadIniSettingsFromMemory(g_pendingLayout.c_str(), g_pendingLayout.size());
    if (const char* ini = ImGui::GetIO().IniFilename) ImGui::SaveIniSettingsToDisk(ini);
    g_pendingLayout.clear();
}

// Save-as and delete-confirm modals, opened from the Presets menu.
static void DrawCustomPresetPopups() {
    static char s_name[64] = {};
    static std::string s_deleteName;
    const float fs = ImGui::GetFontSize();

    if (g_openSavePresetPopup) {
        g_openSavePresetPopup = false;
        // Start from the active custom preset's name so re-saving it is one click.
        const bool custom = !g_activePreset.empty() && !IsBuiltinPresetName(g_activePreset);
        std::snprintf(s_name, sizeof(s_name), "%s", custom ? g_activePreset.c_str() : "");
        ImGui::OpenPopup("Save layout preset");
    }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing,
                            ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("Save layout preset", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted("Saves window positions, sizes, docking and which windows are open.");
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ImGui::SetNextItemWidth(fs * 20.0f);
        const bool enter = ImGui::InputText("Name", s_name, sizeof(s_name),
                                            ImGuiInputTextFlags_EnterReturnsTrue);
        std::string name = s_name;
        name.erase(0, name.find_first_not_of(" \t"));
        name.erase(name.find_last_not_of(" \t") + 1);
        const bool builtin = IsBuiltinPresetName(name);
        const bool exists = std::any_of(g_customPresets.begin(), g_customPresets.end(),
                                        [&](const auto& q) { return q.name == name; });
        if (builtin)
            ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.45f, 1.0f), "That name belongs to a built-in preset.");
        else if (exists)
            ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.3f, 1.0f), "A preset with this name exists. Save replaces it.");
        else
            ImGui::TextUnformatted(" ");
        const bool ok = !name.empty() && !builtin;
        ImGui::BeginDisabled(!ok);
        if (ImGui::Button("Save", ImVec2(fs * 6.0f, 0)) || (enter && ok)) {
            core::services::UpsertCustomPreset(g_customPresets, CaptureCustomPreset(name));
            SaveCustomPresets();
            g_activePreset = name;
            SaveAppPrefsFile();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(fs * 6.0f, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape))
            ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    if (!g_deletePresetRequest.empty()) {
        s_deleteName = g_deletePresetRequest;
        g_deletePresetRequest.clear();
        ImGui::OpenPopup("Delete layout preset");
    }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing,
                            ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("Delete layout preset", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("Delete the preset \"%s\"?", s_deleteName.c_str());
        if (ImGui::Button("Delete", ImVec2(fs * 6.0f, 0))) {
            if (core::services::RemoveCustomPreset(g_customPresets, s_deleteName)) SaveCustomPresets();
            if (g_activePreset == s_deleteName) { g_activePreset.clear(); SaveAppPrefsFile(); }
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(fs * 6.0f, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape))
            ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
}

// ============================================================================
// Trading UI (post-login)
// ============================================================================
// ============================================================================
// Window resize (borderless window — manual edge/corner drag)
// ============================================================================
static void HandleWindowResize() {
    // Drag/resize state needs to be visible early so we can let an in-progress
    // resize continue when the cursor crosses out of the main window.
    static bool  s_resizing = false;
    static int   s_edge     = 0;
    static float s_startMX  = 0, s_startMY = 0;
    static int   s_startWX  = 0, s_startWY = 0, s_startWW = 0, s_startWH = 0;

    // No resize while the title bar is being dragged, or when maximized
    if (g_tbDragging) return;
    if (glfwGetWindowAttrib(g_AppWindow, GLFW_MAXIMIZED)) return;

    // ImGuiConfigFlags_ViewportsEnable lets ImGui detach windows into separate
    // OS-level GLFW windows. glfwGetCursorPos still returns coordinates
    // relative to the main window, so the edge math below would mis-fire when
    // a floating viewport sits over (or past) the main window's border —
    // dragging the floating window would resize the main window instead.
    // GLFW_HOVERED is false whenever another window is between the cursor
    // and the main window's content. Skip in that case, but let an
    // already-running resize finish even if the cursor leaves the window.
    const bool mainHovered = glfwGetWindowAttrib(g_AppWindow, GLFW_HOVERED) == GLFW_TRUE;
    if (!mainHovered && !s_resizing) {
        glfwSetCursor(g_AppWindow, nullptr); // clear any leftover resize cursor
        return;
    }

    constexpr int kEdge   = 5;  // px — edge-only detection zone
    constexpr int kCorner = 16; // px — corner detection zone (must be > kEdge)

    double mx, my;
    glfwGetCursorPos(g_AppWindow, &mx, &my);  // cursor relative to window client area

    int ww, wh;
    glfwGetWindowSize(g_AppWindow, &ww, &wh);

    // Edge flags (narrow zone)
    const bool nearL = (mx < kEdge);
    const bool nearR = (mx > ww - kEdge);
    const bool nearB = (my > wh - kEdge);
    // Top edge excluded — title bar owns it (would conflict with drag-to-move).

    // Corner flags (wider zone) — checked first so corners take priority over edges
    const bool cnrL = (mx < kCorner);
    const bool cnrR = (mx > ww - kCorner);
    const bool cnrB = (my > wh - kCorner);

    // bit0=Left, bit1=Right, bit3=Bottom — corners use the wider zone
    int edge = 0;
    if      (cnrR && cnrB) edge = 2 | 8; // BR
    else if (cnrL && cnrB) edge = 1 | 8; // BL
    else if (nearR)        edge = 2;      // right edge
    else if (nearL)        edge = 1;      // left edge
    else if (nearB)        edge = 8;      // bottom edge

    // Resize cursors — GLFW 3.4 names with 3.3 fallback
    static GLFWcursor* s_curEW = glfwCreateStandardCursor(
#ifdef GLFW_RESIZE_EW_CURSOR
        GLFW_RESIZE_EW_CURSOR
#else
        GLFW_HRESIZE_CURSOR
#endif
    );
    static GLFWcursor* s_curNS = glfwCreateStandardCursor(
#ifdef GLFW_RESIZE_NS_CURSOR
        GLFW_RESIZE_NS_CURSOR
#else
        GLFW_VRESIZE_CURSOR
#endif
    );
#ifdef GLFW_RESIZE_NWSE_CURSOR
    static GLFWcursor* s_curNWSE = glfwCreateStandardCursor(GLFW_RESIZE_NWSE_CURSOR);
    static GLFWcursor* s_curNESW = glfwCreateStandardCursor(GLFW_RESIZE_NESW_CURSOR);
#else
    static GLFWcursor* s_curNWSE = s_curEW;
    static GLFWcursor* s_curNESW = s_curEW;
#endif

    // Update cursor shape when not already dragging
    if (!s_resizing) {
        GLFWcursor* cur = nullptr;
        switch (edge) {
            case 1: case 2:  cur = s_curEW;   break; // L / R
            case 8:          cur = s_curNS;   break; // B
            case 9:          cur = s_curNESW; break; // BL
            case 10:         cur = s_curNWSE; break; // BR
            default:         cur = nullptr;   break;
        }
        glfwSetCursor(g_AppWindow, cur);
    }

    // Resize math uses global mouse coords (io.MousePos = screen space).
    const ImGuiIO& io = ImGui::GetIO();
    const bool lmb         = ImGui::IsMouseDown(ImGuiMouseButton_Left);
    // Only START a resize on the click frame — never on "LMB happens to be
    // held while the cursor entered the edge zone." Otherwise mid-drag of an
    // ImGui floating viewport toward a screen edge will cause the OS to clamp
    // the floating window, the cursor exits it onto the main app's edge zone,
    // and we'd flip into resize mode — shrinking the main window every frame
    // and pulling the docking drop-target rectangles out from under the cursor.
    const bool lmbClicked  = ImGui::IsMouseClicked(ImGuiMouseButton_Left);

    if (!lmb) {
        s_resizing = false;
        s_edge     = 0;
    }

    if (!s_resizing && lmbClicked && edge != 0) {
        s_resizing = true;
        s_edge     = edge;
        s_startMX  = io.MousePos.x;
        s_startMY  = io.MousePos.y;
        glfwGetWindowPos (g_AppWindow, &s_startWX, &s_startWY);
        glfwGetWindowSize(g_AppWindow, &s_startWW, &s_startWH);
    }

    if (s_resizing) {
        constexpr int kMinW = 640, kMinH = 400;
        const int dx = (int)(io.MousePos.x - s_startMX);
        const int dy = (int)(io.MousePos.y - s_startMY);

        int nx = s_startWX, ny = s_startWY;
        int nw = s_startWW, nh = s_startWH;

        if (s_edge & 2) nw = std::max(kMinW, s_startWW + dx);  // right
        if (s_edge & 8) nh = std::max(kMinH, s_startWH + dy);  // bottom
        if (s_edge & 1) {                                        // left
            nw = std::max(kMinW, s_startWW - dx);
            nx = s_startWX + (s_startWW - nw);
        }

        glfwSetWindowPos (g_AppWindow, nx, ny);
        glfwSetWindowSize(g_AppWindow, nw, nh);
    }
}

// ============================================================================
// Custom Title Bar
// ============================================================================
static void RenderCustomTitleBar() {
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGuiIO&       io = ImGui::GetIO();

    ImGui::SetNextWindowPos(vp->Pos);
    ImGui::SetNextWindowSize(ImVec2(vp->Size.x, kTitleBarH));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,   ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.016f, 0.020f, 0.031f, 1.0f)); // #040508

    ImGui::Begin("##titlebar", nullptr,
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove       |
        ImGuiWindowFlags_NoScrollbar  | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNav |
        ImGuiWindowFlags_NoDocking);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2  wp = ImGui::GetWindowPos();
    float   W  = vp->Size.x;

    // Bottom border line
    dl->AddLine(ImVec2(wp.x, wp.y + kTitleBarH - 1.0f),
                ImVec2(wp.x + W, wp.y + kTitleBarH - 1.0f),
                IM_COL32(0, 180, 216, 50), 1.0f);

    // ── Left: branding ────────────────────────────────────────────────────────
    // Cyan accent bar
    dl->AddRectFilled(ImVec2(wp.x + 10.0f, wp.y + 9.0f),
                      ImVec2(wp.x + 13.0f, wp.y + kTitleBarH - 9.0f),
                      IM_COL32(0, 180, 216, 240));

    float textY = (kTitleBarH - ImGui::GetFontSize()) * 0.5f;
    ImGui::SetCursorPos(ImVec2(20.0f, textY));
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.0f, 0.706f, 0.847f, 1.0f));
    ImGui::Text("IBKR");
    ImGui::PopStyleColor();
    ImGui::SameLine(0.0f, 6.0f);
    ImGui::SetCursorPosY(textY);
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.55f, 0.61f, 0.67f, 1.0f));
    ImGui::Text("TRADING TERMINAL");
    ImGui::PopStyleColor();

    // ── Right: window control buttons ────────────────────────────────────────
    const float btnW = 46.0f;
    const float btnH = kTitleBarH;
    float btnX = W - btnW * 3.0f;

    // Returns true if clicked; fills outHovered
    auto ctrlBtn = [&](const char* id, float x, bool isClose,
                       bool& outHovered) -> bool {
        ImGui::SetCursorPos(ImVec2(x, 0.0f));
        ImGui::InvisibleButton(id, ImVec2(btnW, btnH));
        outHovered       = ImGui::IsItemHovered();
        bool active      = ImGui::IsItemActive();
        bool clicked     = ImGui::IsItemClicked();
        ImU32 bg = 0;
        if      (active)       bg = isClose ? IM_COL32(180, 28, 28, 255)
                                            : IM_COL32(55, 68, 85, 255);
        else if (outHovered)   bg = isClose ? IM_COL32(198, 40, 40, 230)
                                            : IM_COL32(38, 50, 65, 255);
        if (bg)
            dl->AddRectFilled(ImVec2(wp.x + x, wp.y),
                              ImVec2(wp.x + x + btnW, wp.y + btnH), bg);
        return clicked;
    };

    bool hMin = false, hMax = false, hClose = false;

    // Minimize
    if (ctrlBtn("##min", btnX, false, hMin))
        glfwIconifyWindow(g_AppWindow);
    {
        ImU32 ic = hMin ? IM_COL32(220, 230, 240, 255) : IM_COL32(140, 155, 170, 190);
        float cx = wp.x + btnX + btnW * 0.5f;
        float cy = wp.y + btnH * 0.5f + 2.0f;
        dl->AddLine(ImVec2(cx - 5.0f, cy), ImVec2(cx + 5.0f, cy), ic, 1.5f);
    }

    // Maximize / restore
    btnX += btnW;
    if (ctrlBtn("##max", btnX, false, hMax)) {
        if (glfwGetWindowAttrib(g_AppWindow, GLFW_MAXIMIZED))
            glfwRestoreWindow(g_AppWindow);
        else
            glfwMaximizeWindow(g_AppWindow);
    }
    {
        ImU32 ic = hMax ? IM_COL32(220, 230, 240, 255) : IM_COL32(140, 155, 170, 190);
        float cx = wp.x + btnX + btnW * 0.5f;
        float cy = wp.y + btnH * 0.5f;
        bool maximized = glfwGetWindowAttrib(g_AppWindow, GLFW_MAXIMIZED);
        if (maximized) {
            // Restore icon: two overlapping squares
            dl->AddRect(ImVec2(cx - 3.0f, cy - 5.0f),
                        ImVec2(cx + 5.0f, cy + 3.0f), ic, 0.0f, 0, 1.0f);
            dl->AddRect(ImVec2(cx - 5.0f, cy - 3.0f),
                        ImVec2(cx + 3.0f, cy + 5.0f), ic, 0.0f, 0, 1.0f);
        } else {
            // Maximize icon: single square
            dl->AddRect(ImVec2(cx - 5.0f, cy - 5.0f),
                        ImVec2(cx + 5.0f, cy + 5.0f), ic, 0.0f, 0, 1.0f);
        }
    }

    // Close
    btnX += btnW;
    if (ctrlBtn("##close", btnX, true, hClose))
        glfwSetWindowShouldClose(g_AppWindow, GLFW_TRUE);
    {
        ImU32 ic = hClose ? IM_COL32(255, 255, 255, 255) : IM_COL32(140, 155, 170, 190);
        float cx = wp.x + btnX + btnW * 0.5f;
        float cy = wp.y + btnH * 0.5f;
        dl->AddLine(ImVec2(cx - 5.0f, cy - 5.0f),
                    ImVec2(cx + 5.0f, cy + 5.0f), ic, 1.5f);
        dl->AddLine(ImVec2(cx + 5.0f, cy - 5.0f),
                    ImVec2(cx - 5.0f, cy + 5.0f), ic, 1.5f);
    }

    // ── Drag to move ─────────────────────────────────────────────────────────
    static float s_dragStartMX = 0, s_dragStartMY = 0;
    static int   s_dragStartWX = 0, s_dragStartWY = 0;

    bool overBtns = (io.MousePos.x >= wp.x + W - btnW * 3.0f);

    if (!overBtns && ImGui::IsWindowHovered() &&
        ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        g_tbDragging   = true;
        s_dragStartMX  = io.MousePos.x;
        s_dragStartMY  = io.MousePos.y;
        glfwGetWindowPos(g_AppWindow, &s_dragStartWX, &s_dragStartWY);
    }
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
        g_tbDragging = false;
    if (g_tbDragging) {
        glfwSetWindowPos(g_AppWindow,
            s_dragStartWX + (int)(io.MousePos.x - s_dragStartMX),
            s_dragStartWY + (int)(io.MousePos.y - s_dragStartMY));
    }

    // Double-click to maximize / restore
    if (!overBtns && ImGui::IsWindowHovered() &&
        ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        if (glfwGetWindowAttrib(g_AppWindow, GLFW_MAXIMIZED))
            glfwRestoreWindow(g_AppWindow);
        else
            glfwMaximizeWindow(g_AppWindow);
    }

    ImGui::End();
    ImGui::PopStyleColor(); // WindowBg
    ImGui::PopStyleVar(2);  // WindowPadding + WindowBorderSize
}

// ============================================================================
// Settings window
// ============================================================================
// Subscribe / unsubscribe from IB TWS display groups G1–G4 (reqIds 8061–8064).
static void SetTwsGroupSync(bool enable) {
    g_twsGroupSync = enable;
    if (!g_IBClient || !g_IBClient->IsConnected()) return;
    if (enable) {
        for (int g = 1; g <= 4; ++g)
            g_IBClient->SubscribeToGroupEvents(8060 + g, g);
    } else {
        for (int g = 1; g <= 4; ++g)
            g_IBClient->UnsubscribeFromGroupEvents(8060 + g);
    }
}

static void RenderSettingsWindow() {
    if (!g_settingsOpen) return;
    ImGui::SetNextWindowSize(ImVec2(300, 180), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(),
                            ImGuiCond_FirstUseEver, ImVec2(0.5f, 0.5f));
    if (!ImGui::Begin("Settings", &g_settingsOpen,
            ImGuiWindowFlags_NoFocusOnAppearing)) {
        ImGui::End();
        return;
    }

    ImGui::SeparatorText("Font Size");
    ImGui::Spacing();

    // The new size applies when the slider is released, so the window
    // doesn't re-layout under the mouse while dragging.
    {
        static int  sliderPx     = kFontPxBase;
        static bool sliderActive = false;
        if (!sliderActive) sliderPx = g_fontPx;
        ImGui::SetNextItemWidth(180);
        ImGui::SliderInt("##font_px", &sliderPx, kFontPxMin, kFontPxMax, "%d px");
        sliderActive = ImGui::IsItemActive();
        if (ImGui::IsItemDeactivatedAfterEdit()) SetFontPx(sliderPx);
    }
    static const char* kLabels[] = { "Small", "Medium", "Large" };
    for (int i = 0; i < 3; ++i) {
        if (i > 0) ImGui::SameLine(0, 8);
        const bool on = g_fontPx == kFontPxPresets[i];
        if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
        char lbl[32];
        std::snprintf(lbl, sizeof(lbl), "%s (%d)", kLabels[i], kFontPxPresets[i]);
        if (ImGui::SmallButton(lbl)) SetFontPx(kFontPxPresets[i]);
        if (on) ImGui::PopStyleColor();
    }
    ImGui::TextDisabled("Ctrl + =  /  Ctrl + -  : 1 px larger / smaller");
    ImGui::TextDisabled("Ctrl + 0  : back to %d px", kFontPxBase);

    ImGui::Spacing();
    ImGui::SeparatorText("Default Trading Style (new charts)");
    ImGui::Spacing();

    {
        using TS = core::services::TradingStyle;
        static const TS kOrder[] = { TS::Scalping, TS::DayTrading,
                                     TS::Swing,    TS::Investment, TS::Free };
        int curIdx = 0;
        for (int i = 0; i < 5; ++i)
            if (kOrder[i] == g_defaultTradingStyle) { curIdx = i; break; }
        const char* curLabel = core::services::TradingStyleLabel(kOrder[curIdx]);
        ImGui::SetNextItemWidth(180);
        if (ImGui::BeginCombo("##default_trading_style", curLabel)) {
            for (int i = 0; i < 5; ++i) {
                bool sel = (i == curIdx);
                if (ImGui::Selectable(core::services::TradingStyleLabel(kOrder[i]), sel)) {
                    g_defaultTradingStyle = kOrder[i];
                    SaveAppPrefsFile();
                }
                if (sel) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip(
                "Applies only to newly-spawned chart windows.\n"
                "Existing charts keep their own style (saved per-chart).");
    }

    ImGui::Spacing();
    ImGui::SeparatorText("Keyboard Shortcuts");
    ImGui::Spacing();
    {
        using namespace core::services;
        static int         s_capturing = -1;   // action waiting for a key
        static std::string s_note;
        auto& map = ui::TradingShortcuts();
        for (int i = 0; i < kShortcutCount; ++i) {
            ImGui::PushID(i);
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(ShortcutActionLabel(i));
            ImGui::SameLine(ImGui::GetFontSize() * 10.0f);
            const std::string text = map[i].empty() ? "Not set" : FormatChord(map[i]);
            if (ImGui::Button(s_capturing == i ? "Press a key..." : text.c_str(),
                              ImVec2(ImGui::GetFontSize() * 9.0f, 0))) {
                s_capturing = (s_capturing == i) ? -1 : i;
                s_note.clear();
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Clear")) {
                map[i] = {};
                if (s_capturing == i) s_capturing = -1;
                s_note.clear();
                SaveAppPrefsFile();
            }
            ImGui::PopID();
        }
        if (s_capturing >= 0 && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            s_capturing = -1;
        } else if (s_capturing >= 0) {
            const ShortcutChord chord = ui::CaptureShortcutChord();
            if (!chord.empty()) {
                const int other = FindShortcutConflict(map, s_capturing, chord);
                if (IsReservedShortcut(chord)) {
                    s_note = FormatChord(chord) + " is already used by the app.";
                } else if (other >= 0) {
                    s_note = FormatChord(chord) + " is already " + ShortcutActionLabel(other) + ".";
                } else {
                    map[s_capturing] = chord;
                    s_capturing = -1;
                    s_note.clear();
                    SaveAppPrefsFile();
                }
            }
        }
        if (ImGui::SmallButton("Reset to defaults")) {
            map = DefaultShortcuts();
            s_capturing = -1;
            s_note.clear();
            SaveAppPrefsFile();
        }
        if (!s_note.empty()) {
            ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.3f, 1.0f), "%s", s_note.c_str());
        } else {
            ImGui::TextDisabled("Work in the focused window and from its Qty / price fields. Esc disarms a chart.");
        }
        ImGui::TextDisabled("Fixed: Ctrl / Shift + arrows. Up / down changes the size, left / right the price.");
    }

    ImGui::Spacing();
    ImGui::SeparatorText("TWS Integration");
    ImGui::Spacing();

    bool syncVal = g_twsGroupSync;
    if (ImGui::Checkbox("Sync with TWS Display Groups", &syncVal)) {
        SetTwsGroupSync(syncVal);
        SaveAppPrefsFile();
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip(
            "When ON: this app's G1–G4 groups stay in sync with\n"
            "TWS linked-window groups 1–4 (bidirectional).\n"
            "Requires IB Gateway / TWS with API access enabled.");

    // ── Notifications ────────────────────────────────────────────────────────
    if (g_NotificationService) {
        ImGui::Spacing();
        ImGui::SeparatorText("Notifications");
        ImGui::Spacing();

        auto s = g_NotificationService->settings();
        bool dirty = false;

        if (ImGui::Checkbox("Enable notifications##n_master", &s.masterEnable)) dirty = true;

        ImGui::BeginDisabled(!s.masterEnable);

        ImGui::SetNextItemWidth(180.0f);
        if (ImGui::SliderInt("Volume##n_vol", &s.masterVolume, 0, 100, "%d"))
            dirty = true;

        ImGui::TextDisabled("Surfaces:");
        if (ImGui::Checkbox("Alert tones##n_tones",   &s.enableTones))   dirty = true;
        ImGui::SameLine(0, 16);
        if (ImGui::Checkbox("Voice phrases##n_voice", &s.enableVoice))   dirty = true;
        ImGui::SameLine(0, 16);
        if (ImGui::Checkbox("Visual toasts##n_toast", &s.enableToasts))  dirty = true;

        ImGui::TextDisabled("Categories:");
        FlexRow cats;   // wraps when the window is narrow
        cats.item(FlexRow::checkboxW("Order events"), 16);
        if (ImGui::Checkbox("Order events##n_ord",   &s.enableOrders))     dirty = true;
        cats.item(FlexRow::checkboxW("Connection events"), 16);
        if (ImGui::Checkbox("Connection events##n_conn", &s.enableConnection)) dirty = true;
        cats.item(FlexRow::checkboxW("Signal events"), 16);
        if (ImGui::Checkbox("Signal events##n_sig",  &s.enableSignals))    dirty = true;
        cats.item(FlexRow::checkboxW("IB bulletins"), 16);
        if (ImGui::Checkbox("IB bulletins##n_bul",   &s.enableBulletins))  dirty = true;
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Exchange notices from IB, without sound.\n"
                              "Not your account's Message Center.");
        cats.item(FlexRow::checkboxW("Price alerts"), 16);
        if (ImGui::Checkbox("Price alerts##n_alert", &s.enableAlerts))     dirty = true;
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Alerts set on a chart, when the price reaches them.");

        ImGui::Spacing();
        if (ImGui::Button("Test tone##n_t1")) {
            g_NotificationService->NotifyForce(
                core::services::NotificationSeverity::Info,
                core::services::NotificationCategory::System,
                core::services::NotificationEvent::Test,
                "Test tone", "",
                /*playTone=*/true, /*playVoice=*/false, /*showToast=*/false);
        }
        ImGui::SameLine();
        if (ImGui::Button("Test voice##n_t2")) {
            g_NotificationService->NotifyForce(
                core::services::NotificationSeverity::Info,
                core::services::NotificationCategory::System,
                core::services::NotificationEvent::Test,
                "Test voice", "",
                /*playTone=*/false, /*playVoice=*/true, /*showToast=*/false);
        }
        ImGui::SameLine();
        if (ImGui::Button("Test toast##n_t3")) {
            g_NotificationService->NotifyForce(
                core::services::NotificationSeverity::Info,
                core::services::NotificationCategory::System,
                core::services::NotificationEvent::Test,
                "Test", "Notifications working.",
                /*playTone=*/false, /*playVoice=*/false, /*showToast=*/true);
        }

        ImGui::EndDisabled();

        if (dirty) g_NotificationService->setSettings(s);
    }

    // ── Accounts ────────────────────────────────────────────────────────────
    // A name per account, shown next to its code in the menu bar, the account
    // selector and the Orders window.
    if (!g_managedAccounts.empty()) {
        ImGui::Spacing();
        ImGui::SeparatorText("Accounts");
        ImGui::Spacing();
        static std::unordered_map<std::string, std::array<char, 40>> s_nameBufs;
        for (const auto& acct : g_managedAccounts) {
            auto [it, fresh] = s_nameBufs.try_emplace(acct);
            if (fresh) {
                it->second.fill('\0');
                auto nit = g_accountNames.find(acct);
                if (nit != g_accountNames.end())
                    std::snprintf(it->second.data(), it->second.size(), "%s", nit->second.c_str());
            }
            ImGui::PushID(acct.c_str());
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(acct.c_str());
            ImGui::SameLine(em(110));
            ImGui::SetNextItemWidth(180);
            ImGui::InputTextWithHint("##acctname", "name (optional)",
                                     it->second.data(), it->second.size());
            if (ImGui::IsItemDeactivatedAfterEdit()) {
                std::string name = it->second.data();
                // Trim: the prefs file drops surrounding spaces anyway.
                const auto b0 = name.find_first_not_of(" \t");
                const auto b1 = name.find_last_not_of(" \t");
                name = b0 == std::string::npos ? "" : name.substr(b0, b1 - b0 + 1);
                if (name.empty()) g_accountNames.erase(acct);
                else              g_accountNames[acct] = name;
                SaveAppPrefsFile();
            }
            ImGui::PopID();
        }
    }

    // ── News providers ──────────────────────────────────────────────────────
    ImGui::Spacing();
    ImGui::SeparatorText("News providers");
    ImGui::Spacing();

    if (g_newsProvidersList.empty()) {
        ImGui::TextDisabled(g_IBClient && g_IBClient->IsConnected()
            ? "Waiting for IB to return entitled providers…"
            : "Connect to IB to load entitled providers.");
    } else {
        ImGui::TextDisabled("%d entitled · %d enabled",
                            (int)g_newsProvidersList.size(),
                            (int)(g_newsProvidersList.size() - g_disabledNewsProviders.size()));
        ImGui::SameLine(0, 16);
        if (ImGui::SmallButton("All##news_all")) {
            g_disabledNewsProviders.clear();
            RebuildEntitledNewsProviders();
            SaveDisabledNewsProviders();
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("None##news_none")) {
            for (const auto& [code, _] : g_newsProvidersList)
                g_disabledNewsProviders.insert(code);
            RebuildEntitledNewsProviders();
            SaveDisabledNewsProviders();
        }

        // Fill the remaining Settings-window height so the provider list grows
        // when the user enlarges the window — no scrolling needed for a long
        // entitled list (floored so a tiny window still shows a usable box).
        // Reserve space for the version footer pinned below.
        float footerH  = ImGui::GetFrameHeightWithSpacing();
        float listH    = ImGui::GetContentRegionAvail().y - footerH;
        float minListH = ImGui::GetFontSize() * 6.0f;   // ~6 rows floor
        if (listH < minListH) listH = minListH;
        ImGui::BeginChild("##news_provider_list",
                          ImVec2(0, listH), ImGuiChildFlags_Borders);
        for (const auto& [code, name] : g_newsProvidersList) {
            bool enabled = g_disabledNewsProviders.count(code) == 0;
            char label[256];
            std::snprintf(label, sizeof(label), "%s — %s##np_%s",
                          code.c_str(), name.c_str(), code.c_str());
            if (ImGui::Checkbox(label, &enabled)) {
                if (enabled) g_disabledNewsProviders.erase(code);
                else         g_disabledNewsProviders.insert(code);
                RebuildEntitledNewsProviders();
                SaveDisabledNewsProviders();
            }
            // State of this provider's market-wide live feed (Market tab).
            if (auto f = g_newsTopicFeeds.find(code); f != g_newsTopicFeeds.end()) {
                ImGui::SameLine();
                if (f->second.failed) {
                    ImGui::TextDisabled("no live feed");
                    if (ImGui::IsItemHovered())
                        ImGui::SetTooltip("IB did not accept a market-wide feed for this provider.\n%s",
                                          f->second.error.c_str());
                } else if (f->second.live) {
                    ImGui::TextColored(ImVec4(0.30f, 0.85f, 0.40f, 1.0f), "live");
                } else {
                    ImGui::TextDisabled("subscribed");
                    if (ImGui::IsItemHovered())
                        ImGui::SetTooltip("Market-wide feed requested; no headline yet.");
                }
            }
        }
        ImGui::EndChild();
    }

    // ── Version footer ───────────────────────────────────────────────────────
    ImGui::Separator();
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.42f, 0.47f, 0.52f, 1.0f));
    ImGui::Text("IBKR Trading Terminal %s", kAppVersion);
    ImGui::PopStyleColor();

    ImGui::End();
}

// ============================================================================
// Trading UI
// ============================================================================
static void RenderTradingUI() {
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x, vp->Pos.y + kTitleBarH));
    ImGui::SetNextWindowSize(ImVec2(vp->Size.x, vp->Size.y - kTitleBarH));
    ImGui::SetNextWindowBgAlpha(0.0f);

    ImGuiWindowFlags hostFlags =
        ImGuiWindowFlags_NoDecoration  | ImGuiWindowFlags_NoResize     |
        ImGuiWindowFlags_NoMove        | ImGuiWindowFlags_NoBringToFrontOnFocus |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_MenuBar;

    // Taller menu bar via FramePadding — scale with font size so Large mode doesn't clip
    const float kMenuBarScale = ImGui::GetFontSize() / 13.0f;
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,
                        ImVec2(6.0f * kMenuBarScale, 9.0f * kMenuBarScale));
    ImGui::PushStyleColor(ImGuiCol_MenuBarBg, ImVec4(0.020f, 0.027f, 0.039f, 1.0f)); // #050709

    if (ImGui::Begin("##TradingHost", nullptr, hostFlags)) {
        if (ImGui::BeginMenuBar()) {
            if (ImGui::BeginMenu("File")) {
                if (ImGui::MenuItem("Disconnect")) Disconnect();
                ImGui::Separator();
                if (ImGui::MenuItem("Exit")) glfwSetWindowShouldClose(g_AppWindow, GLFW_TRUE);
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("Windows")) {
                    ImGui::PushItemFlag(ImGuiItemFlags_AutoClosePopups, false);
                    // Per-instance chart windows
                    for (auto& ce : g_chartEntries) {
                        if (!ce.win) continue;
                        char lbl[64];
                        const std::string sym = ce.win->getSymbol();
                        const int gid = ce.win->groupId();
                        std::snprintf(lbl, sizeof(lbl), "Chart %s %s###chart_menu_%d",
                            sym.empty() ? "--" : sym.c_str(),
                            gid > 0 ? ("G" + std::to_string(gid)).c_str() : "G-",
                            ce.win->instanceId());
                        ImGui::MenuItem(lbl, nullptr, &ce.win->open());
                    }
                    if ((int)g_chartEntries.size() < kMaxMultiWin) {
                        if (ImGui::MenuItem("+ New Chart"))
                            SpawnChartWindow((int)g_chartEntries.size());
                    }
                    ImGui::Separator();
                    // Per-instance trading windows
                    for (auto& te : g_tradingEntries) {
                        if (!te.win) continue;
                        char lbl[64];
                        const std::string sym = te.win->getSymbol();
                        const int gid = te.win->groupId();
                        std::snprintf(lbl, sizeof(lbl), "Order Book %s %s###ob_menu_%d",
                            sym.empty() ? "--" : sym.c_str(),
                            gid > 0 ? ("G" + std::to_string(gid)).c_str() : "G-",
                            te.win->instanceId());
                        ImGui::MenuItem(lbl, nullptr, &te.win->open());
                    }
                    if ((int)g_tradingEntries.size() < kMaxMultiWin) {
                        if (ImGui::MenuItem("+ New Order Book"))
                            OpenNewOrderBook();
                    }
                    ImGui::Separator();
                    // Options Chain (singleton) sits directly under Order Book.
                    if (g_OptionsChainWindow) {
                        char lbl[64];
                        std::snprintf(lbl, sizeof(lbl), "Options Chain G%d",
                                      g_OptionsChainWindow->groupId());
                        ImGui::MenuItem(lbl, nullptr, &g_OptionsChainWindow->open());
                    }
                    if (g_StrategyAnalysisWindow)
                        ImGui::MenuItem("Strategy Analysis", nullptr,
                                        &g_StrategyAnalysisWindow->open());
                    ImGui::Separator();
                    // Per-instance scanner windows
                    for (auto& se : g_scannerEntries) {
                        if (!se.win) continue;
                        char lbl[64];
                        const int gid = se.win->groupId();
                        std::snprintf(lbl, sizeof(lbl), "Scanner %s %s###sc_menu_%d",
                            se.win->getPresetLabel(),
                            gid > 0 ? ("G" + std::to_string(gid)).c_str() : "G-",
                            se.win->instanceId());
                        ImGui::MenuItem(lbl, nullptr, &se.win->open());
                    }
                    if ((int)g_scannerEntries.size() < kMaxMultiWin) {
                        if (ImGui::MenuItem("+ New Scanner"))
                            SpawnScannerWindow((int)g_scannerEntries.size());
                    }
                    ImGui::Separator();
                    // Per-instance news windows
                    for (auto& ne : g_newsEntries) {
                        if (!ne.win) continue;
                        char lbl[64];
                        const char* sym = ne.win->getSymbol();
                        const int gid = ne.win->groupId();
                        char grp[8];
                        if (gid > 0) std::snprintf(grp, sizeof(grp), "G%d", gid);
                        else         std::strncpy(grp, "G-", sizeof(grp));
                        std::snprintf(lbl, sizeof(lbl), "News %s %s###news_menu_%d",
                            sym[0] == '\0' ? "--" : sym, grp, ne.win->instanceId());
                        ImGui::MenuItem(lbl, nullptr, &ne.win->open());
                    }
                    if ((int)g_newsEntries.size() < kMaxMultiWin) {
                        if (ImGui::MenuItem("+ New News"))
                            SpawnNewsWindow((int)g_newsEntries.size());
                    }
                    ImGui::Separator();
                    // Per-instance watchlist windows
                    for (auto& we : g_watchlistEntries) {
                        if (!we.win) continue;
                        char lbl[64];
                        const int gid = we.win->groupId();
                        std::snprintf(lbl, sizeof(lbl), "Watchlist %d %s###wl_menu_%d",
                            we.win->instanceId(),
                            gid > 0 ? ("G" + std::to_string(gid)).c_str() : "G-",
                            we.win->instanceId());
                        ImGui::MenuItem(lbl, nullptr, &we.win->open());
                    }
                    if (NextWatchlistSlot() < kMaxMultiWin) {
                        if (ImGui::MenuItem("+ New Watchlist"))
                            SpawnWatchlistWindow(NextWatchlistSlot());
                    }
                    ImGui::Separator();
                    // Per-instance replay windows
                    for (auto& re : g_replayEntries) {
                        if (!re.win) continue;
                        char lbl[64];
                        const std::string sym = re.win->getSymbol();
                        const int gid = re.win->groupId();
                        std::snprintf(lbl, sizeof(lbl), "Replay %s %s###replay_menu_%d",
                            sym.empty() ? "--" : sym.c_str(),
                            gid > 0 ? ("G" + std::to_string(gid)).c_str() : "G-",
                            re.win->instanceId());
                        ImGui::MenuItem(lbl, nullptr, &re.win->open());
                    }
                    if ((int)g_replayEntries.size() < kMaxMultiWin) {
                        if (ImGui::MenuItem("+ New Replay"))
                            SpawnReplayWindow((int)g_replayEntries.size());
                    }
                    ImGui::Separator();
                    // Singleton windows
                    if (g_OrdersWindow)       ImGui::MenuItem("Orders",        nullptr, &g_OrdersWindow->open());
                    if (g_PortfolioWindow)    ImGui::MenuItem("Portfolio",     nullptr, &g_PortfolioWindow->open());
                    if (g_WshCalendarWindow)  ImGui::MenuItem("WSH Calendar",  nullptr, &g_WshCalendarWindow->open());
                    if (g_NotificationsWindow) ImGui::MenuItem("Notifications", nullptr, &g_NotificationsWindow->open());
                    ImGui::MenuItem("Price Alerts", nullptr, &g_alertsOpen);
                    ImGui::PopItemFlag();
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("Presets")) {
                for (int i = 0; i < kNumBuiltinPresets; i++) {
                    const bool active = (g_activePreset == kBuiltinPresets[i].name);
                    if (ImGui::MenuItem(kBuiltinPresets[i].name, nullptr, active))
                        ApplyPreset(kBuiltinPresets[i]);
                }
                if (!g_customPresets.empty()) ImGui::Separator();
                for (int i = 0; i < (int)g_customPresets.size(); i++) {
                    ImGui::PushID(i);
                    const auto& cp = g_customPresets[i];
                    if (ImGui::MenuItem(cp.name.c_str(), nullptr, g_activePreset == cp.name)) {
                        const auto copy = cp;   // applying saves prefs; don't hold a reference
                        ApplyCustomPreset(copy);
                    }
                    ImGui::PopID();
                }
                ImGui::Separator();
                if (ImGui::MenuItem("Save current layout..."))
                    g_openSavePresetPopup = true;
                if (ImGui::BeginMenu("Delete preset", !g_customPresets.empty())) {
                    for (int i = 0; i < (int)g_customPresets.size(); i++) {
                        ImGui::PushID(i);
                        if (ImGui::MenuItem(g_customPresets[i].name.c_str()))
                            g_deletePresetRequest = g_customPresets[i].name;
                        ImGui::PopID();
                    }
                    ImGui::EndMenu();
                }
                ImGui::EndMenu();
            }
            if (ImGui::MenuItem("Settings"))
                g_settingsOpen = !g_settingsOpen;

            // Status indicator (right-aligned): [acct v]  DISCONNECTED  [LIVE]/[PAPER]
            const std::string& who = g_Login.connectedAs;
            bool lostConn = (g_Login.state == ConnectionState::LostConnection);
            static const char* kDiscLabel = " DISCONNECTED ";
            float discW = lostConn ? ImGui::CalcTextSize(kDiscLabel).x + 8.0f : 0.0f;
            float whoW  = ImGui::CalcTextSize(who.c_str()).x;

            // Account label/selector width
            std::string acctMenuLabel;
            float acctW = 0.0f;
            if (!g_selectedAccount.empty()) {
                // "###" keeps the menu's identity when the account or its name changes.
                if (g_managedAccounts.size() > 1)
                    acctMenuLabel = AccountLabel(g_selectedAccount) + " v###acctmenu";
                else
                    acctMenuLabel = AccountLabel(g_selectedAccount);
                acctW = ImGui::CalcTextSize(acctMenuLabel.c_str(), nullptr, true).x + 10.0f;
            }

            float totalR = discW + (acctW > 0 ? acctW + 6.0f : 0.0f) + whoW + 12.0f;
            ImGui::SameLine(ImGui::GetContentRegionAvail().x - totalR);

            if (lostConn) {
                // The menu bar's tall frame padding moves text below the cursor,
                // so lay the label out unseen and draw both at its real position.
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
                ImGui::TextUnformatted(kDiscLabel);
                ImGui::PopStyleColor();
                ImVec2 tMin = ImGui::GetItemRectMin();
                ImVec2 tMax = ImGui::GetItemRectMax();
                float pad = 4.0f;
                ImDrawList* dl = ImGui::GetWindowDrawList();
                dl->AddRectFilled(
                    ImVec2(tMin.x - pad, tMin.y - 1),
                    ImVec2(tMax.x + pad, tMax.y + 1),
                    IM_COL32(180, 60, 0, 220), 3.0f);
                dl->AddText(tMin, IM_COL32(255, 217, 77, 255), kDiscLabel);
                ImGui::SameLine();
            }

            if (!g_selectedAccount.empty()) {
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.6f, 0.8f, 1.0f, 1.0f));
                if (g_managedAccounts.size() > 1) {
                    if (ImGui::BeginMenu(acctMenuLabel.c_str())) {
                        for (const auto& acct : g_managedAccounts) {
                            bool sel = (acct == g_selectedAccount);
                            const std::string itemLbl = AccountLabel(acct) + "##" + acct;
                            if (ImGui::MenuItem(itemLbl.c_str(), nullptr, sel) && !sel) {
                                g_selectedAccount = acct;
                                // Clear the previous account's positions / net-liq
                                // before re-subscribing: reqAccountUpdates(true,new)
                                // only adds the new account's positions, so without
                                // this the old account's data lingers and mixes in.
                                g_positions.clear();
                                // The chain's held-leg pills and open / close
                                // tags come from this map too.
                                g_optionPositions.clear();
                                PushOptionPositionsToChain();
                                if (g_PortfolioWindow) {
                                    g_PortfolioWindow->ResetAccountData();
                                    // Swap the NAV series to the new account's
                                    // file (persists the old one first).
                                    g_PortfolioWindow->LoadEquityCurve(g_selectedAccount);
                                }
                                RecomputeUnguardedPositions();
                                std::fprintf(stderr, "[acct] switched to %s\n", g_selectedAccount.c_str());
                                if (g_IBClient) {
                                    g_IBClient->ReqAccountUpdates(false, "");
                                    g_IBClient->ReqAccountUpdates(true, g_selectedAccount);
                                    // reqAccountUpdates alone left an account
                                    // with no positions at times. Ask for the
                                    // positions snapshot too (every account,
                                    // filtered in onPositionData); its end marker
                                    // also tells the Portfolio the list is complete.
                                    g_IBClient->CancelPositions();
                                    g_IBClient->ReqPositions();
                                    // The same for the account values (net liq,
                                    // margin, buying power): the summary was
                                    // asked once at connect, and IB re-sends a
                                    // value only when it changes (about every
                                    // 3 minutes), so the new account's cards
                                    // waited that long when its account updates
                                    // were slow. A fresh request answers at once.
                                    g_IBClient->CancelAccountSummary(ACCT_SUMMARY_REQID);
                                    g_IBClient->ReqAccountSummary(ACCT_SUMMARY_REQID,
                                                                  ACCT_SUMMARY_TAGS);
                                    if (g_pnlSubscribed) {
                                        g_IBClient->CancelPnL(9000);
                                        g_pnlSubscribed = false;  // per-frame check re-subscribes for the new account
                                    }
                                    // Cancel the old account's per-position PnL
                                    // singles and clear the maps so the new
                                    // account's positions re-subscribe cleanly.
                                    for (auto& [conId, rid] : g_pnlSingleConIds)
                                        g_IBClient->CancelPnLSingle(rid);
                                }
                                g_pnlSingleConIds.clear();
                                g_pnlReqIdToSymbol.clear();
                                g_pnlReqIdToConId.clear();
                            }
                        }
                        ImGui::EndMenu();
                    }
                } else {
                    ImGui::TextUnformatted(acctMenuLabel.c_str());
                }
                ImGui::PopStyleColor();
                ImGui::SameLine();
            }

            ImGui::PushStyleColor(ImGuiCol_Text,
                g_Login.isLive ? ImVec4(1.0f, 0.4f, 0.4f, 1.0f)
                               : ImVec4(0.4f, 1.0f, 0.5f, 1.0f));
            ImGui::Text("%s", who.c_str());
            ImGui::PopStyleColor();

            ImGui::EndMenuBar();
            DrawCustomPresetPopups();

            // Cyan accent line at the bottom of the menu bar
            {
                ImVec2 cs = ImGui::GetCursorScreenPos();
                ImGui::GetWindowDrawList()->AddLine(
                    ImVec2(ImGui::GetWindowPos().x, cs.y),
                    ImVec2(ImGui::GetWindowPos().x + ImGui::GetWindowWidth(), cs.y),
                    IM_COL32(0, 180, 216, 80), 1.0f);
            }
        }
        ImGui::PopStyleVar();   // FramePadding

        ImGuiID dockId = ImGui::GetID("TradingDock");
        ImGui::DockSpace(dockId, ImVec2(0, 0), ImGuiDockNodeFlags_PassthruCentralNode);
    }
    ImGui::PopStyleColor(); // MenuBarBg
    ImGui::End();


    // Push the unguarded-position warning hints once per frame using each
    // chart's freshly-detected S/R. Cheap (positions × charts is small).
    PushUnguardedHintsToWindows();
    PushAlertsToCharts();
    PushCvdTapeToCharts();

    // Re-feed the chain's held-position pills when its underlying changes (the
    // position feeds push on data change; this catches a bare symbol switch).
    if (g_OptionsChainWindow) {
        static std::string s_lastChainSym;
        if (g_OptionsChainWindow->symbol() != s_lastChainSym) {
            s_lastChainSym = g_OptionsChainWindow->symbol();
            PushOptionPositionsToChain();
        }
    }

    // Render all window instances
    for (auto& ce : g_chartEntries)   if (ce.win) ce.win->Render();
    for (auto& te : g_tradingEntries) if (te.win) te.win->Render();
    for (auto& se : g_scannerEntries) if (se.win) se.win->Render();
    for (auto& ne : g_newsEntries)    if (ne.win) ne.win->Render();
    for (auto& we : g_watchlistEntries) if (we.win) we.win->Render();
    for (auto& re : g_replayEntries)    if (re.win) re.win->Render();
    // replay-windows.cfg is dirty-gated (not hash-diff'd), and a bare group
    // change or close fires no other dirty trigger — detect them here so the
    // change survives restart (a closed replay left in the file respawns).
    // Seeded to the live value on first pass (-1) so connect doesn't force a
    // spurious save.
    for (auto& re : g_replayEntries) {
        if (!re.win) continue;
        int gid = re.win->groupId();
        if (re.lastGroupId != -1 && re.lastGroupId != gid) g_replayWindowsDirty = true;
        re.lastGroupId = gid;
        int open = re.win->open() ? 1 : 0;
        if (re.lastOpen != -1 && re.lastOpen != open) g_replayWindowsDirty = true;
        re.lastOpen = open;
    }
    SyncWindowStreams();
    PruneClosedWatchlists();
    if (g_PortfolioWindow)   g_PortfolioWindow->Render();
    if (g_OrdersWindow)      g_OrdersWindow->Render();
    if (g_WshCalendarWindow) g_WshCalendarWindow->Render();
    if (g_OptionsChainWindow) g_OptionsChainWindow->Render();
    if (g_StrategyAnalysisWindow) {
        // Closing the window ends a pinned view (and its underlying stream).
        if (g_analysisPin.active && !g_StrategyAnalysisWindow->open()) UnpinAnalysis();
        if (g_StrategyAnalysisWindow->open()) {
            ui::StrategyAnalysisWindow::Input in;
            if (g_analysisPin.active && g_PortfolioWindow) {
                // Pinned to held legs. Once positions are loaded, a leg that is
                // gone (closed / expired) ends the pin; before that, wait.
                if (!g_PortfolioWindow->BuildAnalysisInput(
                        g_analysisPin.conIds, g_analysisPin.spot(),
                        g_analysisPin.label, in) &&
                    g_PortfolioWindow->positionsLoaded())
                    UnpinAnalysis();
                else if (in.valid)
                    AddChainOrderToAnalysis(in);
            }
            // Otherwise keep the payoff graph live off the chain's staged cart.
            if (!g_analysisPin.active && g_OptionsChainWindow)
                g_OptionsChainWindow->BuildAnalysisInput(in);
            g_StrategyAnalysisWindow->SetInput(in);
        }
        g_StrategyAnalysisWindow->Render();
    }
    if (g_NotificationsWindow && g_NotificationService)
        g_NotificationsWindow->Render(*g_NotificationService);
    RenderAlertsWindow();
    RenderSettingsWindow();
}

// ============================================================================
// Top-level UI dispatcher
// ============================================================================
static void RenderAccountSelectorUI() {
    // Centred on the app window, and kept in it: with multi-viewport on,
    // positions are screen coordinates, so io.DisplaySize alone put the picker
    // relative to the screen's corner, and a window outside the main one
    // becomes its own OS window.
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowViewport(vp->ID);
    ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(340, 0), ImGuiCond_Always);
    ImGui::Begin("Select Account##acctsel",
                 nullptr,
                 ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize |
                 ImGuiWindowFlags_NoMove     | ImGuiWindowFlags_NoSavedSettings |
                 ImGuiWindowFlags_NoDocking);

    ImGui::TextUnformatted("Multiple accounts found. Select one to continue:");
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    for (const auto& acct : g_managedAccounts) {
        const std::string btnLbl = AccountLabel(acct) + "##" + acct;
        if (ImGui::Button(btnLbl.c_str(), ImVec2(-1, 0))) {
            g_selectedAccount = acct;
            FinishConnect(g_pendingReconnect);
        }
    }
    ImGui::End();
}

// Timed work that needs no ImGui frame (no ImGui:: call, clocks are glfwGetTime /
// steady_clock / time()). Runs once per main-loop iteration, also while the
// window is minimised, so alert / fill sounds, the open-order re-read and the
// config saves don't wait for the window to be restored.
// Windows dragged out of the main window are their own OS windows. While the
// main window is minimised nothing is drawn, so they would stay on screen
// frozen; minimise them with it and bring them back when it is restored.
// Only the ones minimised here are restored (one the user minimised on its
// own stays down).
static void SyncDetachedWindowsMinimised() {
    static bool s_mainWasIconified = false;
    static std::vector<GLFWwindow*> s_minimisedByUs;
    const bool iconified = glfwGetWindowAttrib(g_AppWindow, GLFW_ICONIFIED) != 0;
    if (iconified == s_mainWasIconified) return;
    s_mainWasIconified = iconified;

    ImGuiPlatformIO& pio = ImGui::GetPlatformIO();
    if (iconified) {
        s_minimisedByUs.clear();
        for (int i = 1; i < pio.Viewports.Size; ++i) {
            auto* w = static_cast<GLFWwindow*>(pio.Viewports[i]->PlatformHandle);
            if (!w || w == g_AppWindow || glfwGetWindowAttrib(w, GLFW_ICONIFIED)) continue;
            glfwIconifyWindow(w);
            s_minimisedByUs.push_back(w);
        }
    } else {
        for (GLFWwindow* w : s_minimisedByUs) {
            bool alive = false;   // the viewport may have gone (window re-docked or closed)
            for (int i = 1; i < pio.Viewports.Size; ++i)
                if (pio.Viewports[i]->PlatformHandle == w) { alive = true; break; }
            if (alive) glfwRestoreWindow(w);
        }
        s_minimisedByUs.clear();
        if (!glfwGetWindowAttrib(g_AppWindow, GLFW_ICONIFIED)) glfwFocusWindow(g_AppWindow);
    }
}

// Idle frame cap. The screen is redrawn at the display rate (vsync) while the
// user is working with the app, and at kIdleFps when there has been no mouse or
// keyboard input for kIdleAfterSec. Only drawing slows: IB messages, sounds and
// the timed work run on every loop pass, before this check, either way.
constexpr double kIdleFps      = 15.0;
constexpr double kIdleAfterSec = 1.0;

static bool ShouldDrawFrame() {
    static double s_lastInput = 0.0;
    static double s_lastDraw  = 0.0;
    const double now = glfwGetTime();

    // Anything GLFW delivered since the last frame (mouse move, click, wheel,
    // key, focus change) waits in ImGui's input queue until NewFrame.
    if (GImGui && GImGui->InputEventsQueue.Size > 0) s_lastInput = now;

    const ImGuiIO& io = ImGui::GetIO();
    bool busy = now - s_lastInput < kIdleAfterSec;
    for (bool down : io.MouseDown) busy |= down;        // a drag held still
    busy |= ImGui::IsAnyItemActive();                   // typing, held -/+ button
    for (const auto& re : g_replayEntries)              // smooth replay playback
        if (re.win && re.win->open() && re.win->isPlaying()) { busy = true; break; }

    if (busy || now - s_lastDraw >= 1.0 / kIdleFps) {
        s_lastDraw = now;
        return true;
    }
    return false;
}

static void RunBackgroundTasks() {
    if (g_NotificationService) g_NotificationService->Tick();

    if (g_Login.state != ConnectionState::Connected &&
        g_Login.state != ConnectionState::LostConnection)
        return;

    // Drain at most one trading-style switch per second so a bulk-mode-change
    // doesn't blow past IB's per-contract pacing limit.
    DrainStyleSwitchQueue();
    TickFuturesMonths();

    // Once-per-second flush of chart-modes.cfg (hash-diff'd).
    {
        double now = glfwGetTime();
        if (now - g_lastChartModesSave > 1.0) {
            SaveChartModesFile();
            g_lastChartModesSave = now;
        }
    }

    // Once-per-second flush of replay-windows.cfg
    if (g_replayWindowsDirty) {
        double now = glfwGetTime();
        if (now - g_lastReplayWindowsSave > 1.0) {
            SaveReplayWindowsFile();
            g_lastReplayWindowsSave = now;
        }
    }

    // Once-per-second flush of chart-settings.cfg. Internally hash-diff'd
    // against the last write so unchanged frames don't touch disk.
    {
        static double s_lastChartSettingsSave = 0.0;
        double now = glfwGetTime();
        if (now - s_lastChartSettingsSave > 1.0) {
            SaveChartSettingsFile();
            s_lastChartSettingsSave = now;
        }
    }

    // Once-per-second flush of trading-settings.cfg (hash-diff'd).
    {
        static double s_lastTradingSettingsSave = 0.0;
        double now = glfwGetTime();
        if (now - s_lastTradingSettingsSave > 1.0) {
            SaveTradingSettingsFile();
            s_lastTradingSettingsSave = now;
        }
    }

    // Once-per-second flush of scanner-settings.cfg (hash-diff'd).
    {
        static double s_lastScannerSettingsSave = 0.0;
        double now = glfwGetTime();
        if (now - s_lastScannerSettingsSave > 1.0) {
            SaveScannerSettingsFile();
            s_lastScannerSettingsSave = now;
        }
    }

    // Once-per-second flush of singleton-settings.cfg (hash-diff'd).
    {
        static double s_lastSingletonSettingsSave = 0.0;
        double now = glfwGetTime();
        if (now - s_lastSingletonSettingsSave > 1.0) {
            SaveSingletonSettingsFile();
            SaveOrdersHistoryFile();
            s_lastSingletonSettingsSave = now;
        }
    }

    // Once-per-second flush of watchlists.cfg + watchlist-settings.cfg (hash-diff'd).
    {
        static double s_lastWatchlistSettingsSave = 0.0;
        double now = glfwGetTime();
        if (now - s_lastWatchlistSettingsSave > 1.0) {
            SaveWatchlistsFile();
            SaveWatchlistSettingsFile();
            s_lastWatchlistSettingsSave = now;
        }
    }

    // Periodic flush of the Portfolio NAV curve when new samples landed. The
    // curve is dirty-gated (samples throttle to ~1/min), so a 15 s cadence keeps
    // the file current without churning disk.
    {
        static double s_lastEquityCurveSave = 0.0;
        double now = glfwGetTime();
        if (g_PortfolioWindow && g_PortfolioWindow->equityDirty() &&
            now - s_lastEquityCurveSave > 15.0) {
            g_PortfolioWindow->SaveEquityCurve();
            s_lastEquityCurveSave = now;
        }
    }

    // Drain one queued company long-name lookup per frame (Portfolio / Scanner).
    DrainCompanyNameQueue();
    CheckUnacknowledgedOrders();
    RefreshOpenOrdersIfDue();
}

static void RenderMainUI() {
    // IB never sent the account list: go on rather than sit on the login window.
    if (g_awaitingAccounts && glfwGetTime() >= g_awaitingAccountsUntil) {
        g_awaitingAccounts = false;
        fprintf(stderr, "[main] no account list from IB after %.0f s\n", kAwaitAccountsSec);
        FinishConnect(g_pendingReconnect);
    }

    if (g_Login.state == ConnectionState::Connected ||
        g_Login.state == ConnectionState::LostConnection)
        RenderTradingUI();
    else if (g_Login.state == ConnectionState::SelectingAccount)
        RenderAccountSelectorUI();
    else
        RenderLoginWindow();

    // Toast overlay sits above everything but the title bar so the × close
    // button on the title bar still wins for hit-testing.
    if (g_NotificationService)
        ui::RenderNotificationOverlay(*g_NotificationService);

    RenderCustomTitleBar(); // always last so it renders on top of everything
}

// ============================================================================
// main
// ============================================================================
#if defined(__APPLE__)
void SetMacDockIcon();   // src/platform/MacAppIcon.mm
#endif

// Where the app's output goes. The Windows build is a windowed program
// (WIN32_EXECUTABLE) with no console; on Linux / macOS a start from the desktop,
// Finder or a launcher has no terminal either. In those cases everything it
// prints goes to app.log in the config folder, started fresh each launch, with
// the previous run kept as app.prev.log. Started from a terminal (Linux /
// macOS), output stays there. --console keeps it on the terminal, and on
// Windows opens a console window.
#if defined(_WIN32)
// A write to a stream the C runtime considers invalid would otherwise end the
// process silently; with this handler the write just fails.
static void IgnoreInvalidCrtParameter(const wchar_t*, const wchar_t*, const wchar_t*,
                                      unsigned int, uintptr_t) {}
#endif

static void RouteOutput(int argc, char* argv[]) {
    bool console = false;
    for (int i = 1; i < argc; ++i)
        if (std::strcmp(argv[i], "--console") == 0) console = true;
#if defined(_WIN32)
    if (console) {
        if (AllocConsole()) {
            FILE* f = nullptr;
            freopen_s(&f, "CONOUT$", "w", stdout);
            freopen_s(&f, "CONOUT$", "w", stderr);
        }
        return;
    }
#else
    if (console || isatty(STDERR_FILENO)) return;
#endif
    const std::string path = core::services::ConfigFilePath("app.log");
    if (path.empty()) return;
    std::error_code ec;
    std::filesystem::rename(path, core::services::ConfigFilePath("app.prev.log"), ec);
#if defined(_WIN32)
    // A windowed program starts with no usable stdout / stderr. Open the log
    // once on stdout, give stderr a real descriptor (NUL), then point that
    // descriptor at the log too. Both unbuffered, so lines stay in order and
    // nothing is lost on a crash. A failure is noted in the log and no longer
    // ends the app (1.5.97 quit at its first stderr line).
    _set_invalid_parameter_handler(IgnoreInvalidCrtParameter);
    FILE* f = nullptr;
    const errno_t outErr = freopen_s(&f, path.c_str(), "w", stdout);
    errno_t errErr = freopen_s(&f, "NUL", "w", stderr);
    if (outErr == 0 && errErr == 0 && _dup2(_fileno(stdout), _fileno(stderr)) != 0)
        errErr = errno;
    setvbuf(stdout, nullptr, _IONBF, 0);
    setvbuf(stderr, nullptr, _IONBF, 0);
    if (outErr != 0 || errErr != 0)
        std::printf("[log] redirect: stdout %d, stderr %d\n", (int)outErr, (int)errErr);
#else
    { std::ofstream truncate(path, std::ios::trunc); }
    // Both streams append to the same file, unbuffered, so their lines
    // interleave in order and nothing is lost if the app crashes.
    if (std::freopen(path.c_str(), "a", stdout)) setvbuf(stdout, nullptr, _IONBF, 0);
    if (std::freopen(path.c_str(), "a", stderr)) setvbuf(stderr, nullptr, _IONBF, 0);
#endif
}

// Window icon on Linux (X11 shows it; Wayland ignores it and uses the desktop
// file). Windows takes the GLFW_ICON resource, macOS the Dock icon.
static void SetAppIcon(GLFWwindow* window) {
#if defined(__APPLE__)
    (void)window;
    SetMacDockIcon();
#elif !defined(_WIN32)
    static constexpr int kSizes[] = { 16, 32, 48, 64, 128, 256 };
    std::vector<std::vector<uint8_t>> pixels;
    std::vector<GLFWimage> images;
    for (int s : kSizes) pixels.push_back(ui::DrawAppIconRGBA(s));
    for (size_t i = 0; i < std::size(kSizes); ++i)
        images.push_back(GLFWimage{ kSizes[i], kSizes[i], pixels[i].data() });
    glfwSetWindowIcon(window, static_cast<int>(images.size()), images.data());
#else
    (void)window;
#endif
}

int main(int argc, char* argv[]) {
    (void)argc; (void)argv;
    RouteOutput(argc, argv);

    std::cout << "============================================\n"
              << "Interactive Brokers Trading Application\n"
              << "Version: " APP_VERSION "   Build: " << __DATE__ << " " << __TIME__ << "\n"
              << "============================================\n";

#if defined(__APPLE__)
    // macOS has no native Vulkan. We ship MoltenVK + the Vulkan loader next
    // to the binary (see CMakeLists.txt APPLE block) and point the loader at
    // our bundled ICD JSON via VK_ICD_FILENAMES *before* any Vulkan call.
    // VK_DRIVER_FILES is the newer (1.3.207+) loader env var; setting both
    // covers the entire range of loader versions a brew/SDK install might
    // bring along. Resolves the "Vulkan not supported" failure on stock
    // macOS without requiring the user to install the LunarG SDK.
    {
        std::filesystem::path exeDir;
        try {
            uint32_t bufSize = 0;
            _NSGetExecutablePath(nullptr, &bufSize);
            std::string buf(bufSize, '\0');
            if (_NSGetExecutablePath(buf.data(), &bufSize) == 0) {
                std::error_code ec;
                exeDir = std::filesystem::canonical(buf, ec).parent_path();
            }
        } catch (...) {}
        if (!exeDir.empty()) {
            std::error_code ec;
            auto icd = exeDir / "vulkan" / "icd.d" / "MoltenVK_icd.json";
            if (std::filesystem::exists(icd, ec)) {
                std::string s = icd.string();
                setenv("VK_ICD_FILENAMES", s.c_str(), 1);
                setenv("VK_DRIVER_FILES",  s.c_str(), 1);
            } else {
                fprintf(stderr,
                    "[vulkan] bundled MoltenVK_icd.json not found at %s — "
                    "falling back to system Vulkan ICD search\n",
                    icd.string().c_str());
            }
        }
    }
#endif

    glfwSetErrorCallback(glfw_error_callback);
    if (!glfwInit()) { std::cerr << "Failed to initialise GLFW\n"; return 1; }
    if (!glfwVulkanSupported()) {
        std::cerr << "Vulkan not supported\n"; glfwTerminate(); return 1;
    }

    ImVector<const char*> extensions;
    uint32_t ext_count = 0;
    const char** glfw_exts = glfwGetRequiredInstanceExtensions(&ext_count);
    for (uint32_t i = 0; i < ext_count; i++) extensions.push_back(glfw_exts[i]);
    SetupVulkan(extensions);

    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
    glfwWindowHint(GLFW_RESIZABLE,  GLFW_TRUE);
    glfwWindowHint(GLFW_DECORATED,  GLFW_FALSE); // custom title bar replaces OS decoration
    g_AppWindow = glfwCreateWindow(1920, 1080, "IBKR Trading Terminal", nullptr, nullptr);
    if (!g_AppWindow) {
        std::cerr << "Failed to create window\n";
        CleanupVulkan(); glfwTerminate(); return 1;
    }
    SetAppIcon(g_AppWindow);

    VkSurfaceKHR surface;
    VkResult err = glfwCreateWindowSurface(g_Instance, g_AppWindow, g_Allocator, &surface);
    check_vk_result(err);

    int fb_w, fb_h;
    glfwGetFramebufferSize(g_AppWindow, &fb_w, &fb_h);
    ImGui_ImplVulkanH_Window* wd = &g_MainWindowData;
    SetupVulkanWindow(wd, surface, fb_w, fb_h);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImPlot::CreateContext();

    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    io.ConfigFlags |= ImGuiConfigFlags_ViewportsEnable;

    // Point ImGui's auto-persisted settings at our config dir so window
    // positions, sizes, dock arrangement, splitter regions, and table column
    // widths survive across launches regardless of where the binary is invoked
    // from. ImGui defaults to "imgui.ini" in CWD, which is unstable (terminal
    // launch != desktop launch). The pointer must outlive ImGui — keep it
    // static so it lives for the duration of main().
    static const std::string g_imguiIniPath =
        core::services::ConfigFilePath("imgui.ini");
    if (!g_imguiIniPath.empty())
        io.IniFilename = g_imguiIniPath.c_str();

    // Font sizes are applied via FontGlobalScale at runtime (no atlas rebuild needed).
    // We load a TTF with extended Unicode coverage so IB-returned strings
    // (e.g. "BRFG — Briefing.com General Market Columns") and our own UI
    // strings (em dash, bullet, arrows, multiplication ×, sigma σ, ±) render
    // properly instead of '?' fallback glyphs from ProggyClean.
    {
        // Glyph range: ASCII + Latin-1 + General Punctuation + Arrows
        // + Mathematical Operators + Greek (for σ). Static so the array
        // outlives the AddFontFromFileTTF call (ImGui doesn't copy it).
        static const ImWchar kRanges[] = {
            0x0020, 0x00FF,   // Basic Latin + Latin-1 Supplement
            0x0370, 0x03FF,   // Greek (σ, µ, …)
            0x2010, 0x205F,   // General Punctuation (em/en dash, bullets, quotes, ellipsis)
            0x2190, 0x21FF,   // Arrows
            0x2200, 0x22FF,   // Mathematical Operators (×, ±, ≥, ≤, …)
            0,
        };

        // Try several common system TTFs in priority order; fall back to
        // ImGui's bundled ProggyClean if none are present (renders '?' for
        // out-of-ASCII glyphs but keeps the app launching on minimal systems).
        const char* kCandidates[] = {
            "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
            "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
            "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",
            "/Library/Fonts/Arial.ttf",                                 // macOS
            "C:\\Windows\\Fonts\\segoeui.ttf",                          // Windows
        };
        ImFont* loaded = nullptr;
        for (const char* path : kCandidates) {
            if (std::filesystem::exists(path)) {
                loaded = io.Fonts->AddFontFromFileTTF(path, 14.0f, nullptr, kRanges);
                if (loaded) {
                    fprintf(stderr, "[font] loaded %s\n", path);
                    break;
                }
            }
        }
        if (!loaded) {
            fprintf(stderr, "[font] no TTF candidate found; non-ASCII glyphs will render as '?'\n");
            io.Fonts->AddFontDefault();
        }
    }

    // ── Terminal Dark theme ───────────────────────────────────────────────────
    ImGui::StyleColorsDark();
    {
        ImGuiStyle& s = ImGui::GetStyle();

        // Geometry
        s.WindowRounding    = 4.0f;
        s.ChildRounding     = 4.0f;
        s.FrameRounding     = 2.0f;
        s.PopupRounding     = 4.0f;
        s.ScrollbarRounding = 2.0f;
        s.GrabRounding      = 2.0f;
        s.TabRounding       = 2.0f;
        s.WindowBorderSize  = 1.0f;
        s.FrameBorderSize   = 0.0f;
        s.PopupBorderSize   = 1.0f;
        s.WindowPadding     = ImVec2(10.0f, 8.0f);
        s.FramePadding      = ImVec2(6.0f, 3.0f);
        s.ItemSpacing       = ImVec2(6.0f, 4.0f);
        s.ItemInnerSpacing  = ImVec2(4.0f, 4.0f);
        s.ScrollbarSize     = 10.0f;
        s.GrabMinSize       = 8.0f;
        s.IndentSpacing     = 14.0f;

        // Palette
        //   bg0  = near-black window bg
        //   bg1  = panel / child bg (slightly lighter)
        //   bg2  = frame / input bg
        //   fg0  = primary text
        //   fg1  = dimmed text
        //   acc  = cyan accent
        //   bdr  = border
        ImVec4* c = s.Colors;

        c[ImGuiCol_WindowBg]             = ImVec4(0.051f, 0.067f, 0.090f, 1.000f); // #0D1117
        c[ImGuiCol_ChildBg]              = ImVec4(0.086f, 0.106f, 0.141f, 1.000f); // #161B24
        c[ImGuiCol_PopupBg]              = ImVec4(0.063f, 0.082f, 0.110f, 1.000f); // #10151C
        c[ImGuiCol_Border]               = ImVec4(0.188f, 0.216f, 0.243f, 1.000f); // #30373E
        c[ImGuiCol_BorderShadow]         = ImVec4(0.000f, 0.000f, 0.000f, 0.000f);

        c[ImGuiCol_FrameBg]              = ImVec4(0.039f, 0.055f, 0.075f, 1.000f); // #0A0E13
        c[ImGuiCol_FrameBgHovered]       = ImVec4(0.094f, 0.129f, 0.176f, 1.000f);
        c[ImGuiCol_FrameBgActive]        = ImVec4(0.059f, 0.094f, 0.141f, 1.000f);

        c[ImGuiCol_TitleBg]              = ImVec4(0.039f, 0.055f, 0.078f, 1.000f); // #0A0E14
        c[ImGuiCol_TitleBgActive]        = ImVec4(0.000f, 0.176f, 0.243f, 1.000f); // #002D3E (cyan-dark)
        c[ImGuiCol_TitleBgCollapsed]     = ImVec4(0.039f, 0.055f, 0.078f, 0.800f);
        c[ImGuiCol_MenuBarBg]            = ImVec4(0.027f, 0.039f, 0.055f, 1.000f); // #070A0E

        c[ImGuiCol_ScrollbarBg]          = ImVec4(0.039f, 0.055f, 0.075f, 1.000f);
        c[ImGuiCol_ScrollbarGrab]        = ImVec4(0.188f, 0.216f, 0.243f, 1.000f);
        c[ImGuiCol_ScrollbarGrabHovered] = ImVec4(0.000f, 0.706f, 0.847f, 0.600f);
        c[ImGuiCol_ScrollbarGrabActive]  = ImVec4(0.000f, 0.706f, 0.847f, 1.000f);

        // Cyan accent: #00B4D8
        c[ImGuiCol_CheckMark]            = ImVec4(0.000f, 0.706f, 0.847f, 1.000f);
        c[ImGuiCol_SliderGrab]           = ImVec4(0.000f, 0.600f, 0.720f, 1.000f);
        c[ImGuiCol_SliderGrabActive]     = ImVec4(0.000f, 0.706f, 0.847f, 1.000f);

        c[ImGuiCol_Button]               = ImVec4(0.000f, 0.353f, 0.424f, 1.000f);
        c[ImGuiCol_ButtonHovered]        = ImVec4(0.000f, 0.471f, 0.565f, 1.000f);
        c[ImGuiCol_ButtonActive]         = ImVec4(0.000f, 0.235f, 0.282f, 1.000f);

        c[ImGuiCol_Header]               = ImVec4(0.000f, 0.353f, 0.424f, 0.700f);
        c[ImGuiCol_HeaderHovered]        = ImVec4(0.000f, 0.471f, 0.565f, 0.800f);
        c[ImGuiCol_HeaderActive]         = ImVec4(0.000f, 0.706f, 0.847f, 1.000f);

        c[ImGuiCol_Separator]            = ImVec4(0.188f, 0.216f, 0.243f, 1.000f);
        c[ImGuiCol_SeparatorHovered]     = ImVec4(0.000f, 0.706f, 0.847f, 0.600f);
        c[ImGuiCol_SeparatorActive]      = ImVec4(0.000f, 0.706f, 0.847f, 1.000f);

        c[ImGuiCol_ResizeGrip]           = ImVec4(0.000f, 0.353f, 0.424f, 0.400f);
        c[ImGuiCol_ResizeGripHovered]    = ImVec4(0.000f, 0.706f, 0.847f, 0.600f);
        c[ImGuiCol_ResizeGripActive]     = ImVec4(0.000f, 0.706f, 0.847f, 0.900f);

        c[ImGuiCol_Tab]                  = ImVec4(0.051f, 0.082f, 0.118f, 1.000f);
        c[ImGuiCol_TabHovered]           = ImVec4(0.000f, 0.471f, 0.565f, 1.000f);
        c[ImGuiCol_TabSelected]          = ImVec4(0.000f, 0.353f, 0.424f, 1.000f);
        c[ImGuiCol_TabSelectedOverline]  = ImVec4(0.000f, 0.706f, 0.847f, 1.000f);
        c[ImGuiCol_TabDimmed]            = ImVec4(0.039f, 0.055f, 0.078f, 1.000f);
        c[ImGuiCol_TabDimmedSelected]    = ImVec4(0.051f, 0.082f, 0.118f, 1.000f);
        c[ImGuiCol_TabDimmedSelectedOverline] = ImVec4(0.000f, 0.353f, 0.424f, 1.000f);

        c[ImGuiCol_DockingPreview]       = ImVec4(0.000f, 0.706f, 0.847f, 0.400f);
        c[ImGuiCol_DockingEmptyBg]       = ImVec4(0.027f, 0.039f, 0.055f, 1.000f);

        c[ImGuiCol_PlotLines]            = ImVec4(0.000f, 0.706f, 0.847f, 1.000f);
        c[ImGuiCol_PlotLinesHovered]     = ImVec4(1.000f, 0.600f, 0.000f, 1.000f);
        c[ImGuiCol_PlotHistogram]        = ImVec4(0.000f, 0.600f, 0.720f, 1.000f);
        c[ImGuiCol_PlotHistogramHovered] = ImVec4(1.000f, 0.600f, 0.000f, 1.000f);

        c[ImGuiCol_TableHeaderBg]        = ImVec4(0.027f, 0.043f, 0.063f, 1.000f);
        c[ImGuiCol_TableBorderStrong]    = ImVec4(0.188f, 0.216f, 0.243f, 1.000f);
        c[ImGuiCol_TableBorderLight]     = ImVec4(0.102f, 0.122f, 0.153f, 1.000f);
        c[ImGuiCol_TableRowBg]           = ImVec4(0.000f, 0.000f, 0.000f, 0.000f);
        c[ImGuiCol_TableRowBgAlt]        = ImVec4(1.000f, 1.000f, 1.000f, 0.030f);

        c[ImGuiCol_TextLink]             = ImVec4(0.000f, 0.706f, 0.847f, 1.000f);
        c[ImGuiCol_TextSelectedBg]       = ImVec4(0.000f, 0.706f, 0.847f, 0.300f);

        c[ImGuiCol_DragDropTarget]       = ImVec4(1.000f, 0.600f, 0.000f, 0.900f);
        c[ImGuiCol_NavCursor]            = ImVec4(0.000f, 0.706f, 0.847f, 1.000f);
        c[ImGuiCol_NavWindowingHighlight]= ImVec4(1.000f, 1.000f, 1.000f, 0.700f);
        c[ImGuiCol_NavWindowingDimBg]    = ImVec4(0.800f, 0.800f, 0.800f, 0.200f);
        c[ImGuiCol_ModalWindowDimBg]     = ImVec4(0.000f, 0.000f, 0.000f, 0.600f);

        c[ImGuiCol_Text]                 = ImVec4(0.902f, 0.929f, 0.953f, 1.000f); // #E6EDF3
        c[ImGuiCol_TextDisabled]         = ImVec4(0.420f, 0.471f, 0.522f, 1.000f); // #6B7885
    }
    g_baseStyle = ImGui::GetStyle(); // snapshot before any scaling

    // Restore persisted app-wide prefs (font size, default trading style for
    // new charts, TWS Display Group sync toggle) before the first frame
    // renders. Font scale applies immediately via ApplyAppPrefsToStyle.
    LoadAppPrefsFromFile();
    LoadPriceAlertsFromFile();
    ApplyAppPrefsToStyle();
    LoadCustomPresets();

    // Restore the OS-window position/size the user last left (borderless host
    // window isn't covered by imgui.ini). Set size first, then position.
    if (g_haveSavedWindowGeometry) {
        glfwSetWindowSize(g_AppWindow, g_savedWinW, g_savedWinH);
        glfwSetWindowPos (g_AppWindow, g_savedWinX, g_savedWinY);
    }

    ImGui_ImplGlfw_InitForVulkan(g_AppWindow, true);

    // Force ImGui's own hovered-viewport heuristic for docking drag-and-drop.
    // The GLFW backend sets ImGuiBackendFlags_HasMouseHoveredViewport and reports
    // the dragged viewport itself as hovered (because OS hit-testing sees the
    // floating window on top), which makes the dock-target highlight track the
    // wrong viewport — the blue marks shift away from the cursor and the window
    // snaps to the wrong dock node on release. The Win32 WndProc hook in the
    // GLFW backend doesn't fully fix this either, and on Linux GLFW < 3.4 has
    // no GLFW_MOUSE_PASSTHROUGH at all, so the misreport happens on every OS.
    // Clearing the flag makes ImGui ignore the backend value and call
    // FindHoveredViewportFromPlatformWindowStack(), which skips
    // ImGuiViewportFlags_NoInputs viewports and correctly returns the dock
    // target underneath the dragged window.
    io.BackendFlags &= ~ImGuiBackendFlags_HasMouseHoveredViewport;

    ImGui_ImplVulkan_InitInfo init_info = {};
    init_info.Instance              = g_Instance;
    init_info.PhysicalDevice        = g_PhysicalDevice;
    init_info.Device                = g_Device;
    init_info.QueueFamily           = g_QueueFamily;
    init_info.Queue                 = g_Queue;
    init_info.PipelineCache         = g_PipelineCache;
    init_info.DescriptorPool        = g_DescriptorPool;
    init_info.MinImageCount         = g_MinImageCount;
    init_info.ImageCount            = wd->ImageCount;
    init_info.Allocator             = g_Allocator;
    init_info.CheckVkResultFn       = check_vk_result;
    init_info.PipelineInfoMain.RenderPass  = wd->RenderPass;
    init_info.PipelineInfoMain.Subpass     = 0;
    init_info.PipelineInfoMain.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
    ImGui_ImplVulkan_Init(&init_info);

    // Notifications service. Audio init failure is non-fatal — the service
    // still queues toasts; PlayNow becomes a no-op when no audio device is
    // available (headless CI, Wayland-without-pulse, etc.).
    g_NotificationService = std::make_unique<core::services::NotificationService>();
    {
        // Cross-platform "where is my executable" lookup. Each branch returns
        // an absolute path to the running binary; we then take parent_path()
        // for the assets-dir search. Falls through to an empty path on
        // failure — the resolver below then only tries CWD.
        std::filesystem::path exeDir;
        try {
#if defined(_WIN32)
            wchar_t buf[32768] = {};
            DWORD n = GetModuleFileNameW(nullptr, buf, 32768);
            if (n > 0 && n < 32768)
                exeDir = std::filesystem::path(buf).parent_path();
#elif defined(__APPLE__)
            uint32_t bufSize = 0;
            _NSGetExecutablePath(nullptr, &bufSize);   // first call: size query
            std::string buf(bufSize, '\0');
            if (_NSGetExecutablePath(buf.data(), &bufSize) == 0) {
                std::error_code ec;
                exeDir = std::filesystem::canonical(buf, ec).parent_path();
            }
#else  // Linux, BSDs with procfs
            std::error_code ec;
            exeDir = std::filesystem::canonical("/proc/self/exe", ec).parent_path();
#endif
        } catch (...) {}

        // Asset directory resolution. Candidates ordered most-specific first:
        //   1. <exe>/assets/sounds      — shipped layout (binary + assets siblings)
        //   2. <exe>/../assets/sounds  — dev layout (build/ → repo)
        //   3. <cwd>/assets/sounds     — last-resort when exe-dir lookup failed
        std::vector<std::filesystem::path> candidates;
        if (!exeDir.empty()) {
            candidates.push_back(exeDir / "assets" / "sounds");
            candidates.push_back(exeDir / ".." / "assets" / "sounds");
        }
        try {
            candidates.push_back(std::filesystem::current_path() / "assets" / "sounds");
        } catch (...) {}

        bool resolved = false;
        for (const auto& c : candidates) {
            std::error_code ec;
            if (std::filesystem::exists(c, ec)) {
                std::filesystem::path canon = std::filesystem::weakly_canonical(c, ec);
                std::string dir = ec ? c.string() : canon.string();
                g_NotificationService->SetAssetDir(dir);
                fprintf(stderr, "[notify] assets: %s\n", dir.c_str());
                resolved = true;
                break;
            }
        }
        if (!resolved)
            fprintf(stderr, "[notify] no assets/sounds dir found — audio disabled\n");
    }

    // History window — independent of IB connection lifetime so the user can
    // re-read events that fired before / during a disconnect.
    g_NotificationsWindow = new ui::NotificationsWindow();
    // Restore its open/closed state (persisted in app-prefs.cfg). LoadAppPrefs
    // ran earlier in main(), so g_notifOpenPref already reflects the saved value.
    g_NotificationsWindow->open() = g_notifOpenPref;

    // Load saved news-provider disabled set so the filter is respected on
    // first connect (before IB even returns the entitled list).
    LoadDisabledNewsProviders();

    ImVec4 clear_color = ImVec4(0.08f, 0.08f, 0.08f, 1.0f);
    printf("Application running. Close window to exit.\n");


    // ── Main loop ──────────────────────────────────────────────────────────
    while (!glfwWindowShouldClose(g_AppWindow)) {
        glfwPollEvents();

        // Resolve an in-flight async connect (see LaunchConnectWorker).
        PollConnectState();

        // Drain IB message queue each frame (when connected)
        if (g_IBClient) g_IBClient->ProcessMessages();

        // Deferred client teardown: a disconnect dispatched during the
        // ProcessMessages() above set this flag instead of deleting the client
        // mid-dispatch. Safe to delete now that the call has fully returned.
        if (g_clientDeletePending) {
            delete g_IBClient;
            g_IBClient            = nullptr;
            g_clientDeletePending = false;
        }

        // Auto-reconnect when connection was lost unexpectedly (never while an
        // attempt is already in flight).
        if (g_Login.state == ConnectionState::LostConnection && !g_IBClient &&
            !g_connectInFlight && glfwGetTime() >= g_reconnectNextAttempt)
            StartSilentReconnect();

        int cur_w, cur_h;
        glfwGetFramebufferSize(g_AppWindow, &cur_w, &cur_h);
        if (cur_w > 0 && cur_h > 0 &&
            (g_SwapChainRebuild || wd->Width != cur_w || wd->Height != cur_h)) {
            ImGui_ImplVulkan_SetMinImageCount(g_MinImageCount);
            ImGui_ImplVulkanH_CreateOrResizeWindow(
                g_Instance, g_PhysicalDevice, g_Device, wd,
                g_QueueFamily, g_Allocator, cur_w, cur_h, g_MinImageCount, 0);
            wd->FrameIndex     = 0;
            g_SwapChainRebuild = false;
        }
        RunBackgroundTasks();
        SyncDetachedWindowsMinimised();
        if (glfwGetWindowAttrib(g_AppWindow, GLFW_ICONIFIED)) {
            ImGui_ImplGlfw_Sleep(10);
            continue;
        }
        if (!ShouldDrawFrame()) {
            ImGui_ImplGlfw_Sleep(5);   // keep draining IB messages between drawn frames
            continue;
        }

        ApplyPendingLayout();
        ImGui_ImplVulkan_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        HandleWindowResize(); // override cursor after ImGui sets it
        ImGui::NewFrame();
        HandleFontShortcuts();

        RenderMainUI();

        ImGui::Render();
        ImDrawData* draw_data = ImGui::GetDrawData();
        const bool minimized = (draw_data->DisplaySize.x <= 0.0f ||
                                 draw_data->DisplaySize.y <= 0.0f);

        wd->ClearValue.color.float32[0] = clear_color.x * clear_color.w;
        wd->ClearValue.color.float32[1] = clear_color.y * clear_color.w;
        wd->ClearValue.color.float32[2] = clear_color.z * clear_color.w;
        wd->ClearValue.color.float32[3] = clear_color.w;

        if (!minimized) FrameRender(wd, draw_data);

        if (io.ConfigFlags & ImGuiConfigFlags_ViewportsEnable) {
            ImGui::UpdatePlatformWindows();
            ImGui::RenderPlatformWindowsDefault();
        }
        if (!minimized) FramePresent(wd);
    }

    // Persist the final window geometry (position/size) before teardown so the
    // next launch reopens where the user left it. SaveAppPrefsFile snapshots the
    // live GLFW window while it still exists.
    SaveAppPrefsFile();

    // Cleanup
    // If a connect worker is still mid-eConnect at shutdown, detach it and leak
    // the client (the process is exiting) rather than deleting an object the
    // worker is still dereferencing — a join could hang on a stuck handshake and
    // a delete would be a use-after-free.
    if (g_connectInFlight) {
        if (g_connectThread.joinable()) g_connectThread.detach();
        g_IBClient = nullptr;   // orphan: the worker still holds its own pointer
    } else if (g_connectThread.joinable()) {
        g_connectThread.join();
    }

    if (g_IBClient) {
        CancelAllSubscriptions();   // flush per-instance cancels before socket close
        g_IBClient->Disconnect();
        delete g_IBClient;
        g_IBClient = nullptr;
    }
    DestroyTradingWindows();

    err = vkDeviceWaitIdle(g_Device);
    check_vk_result(err);

    delete g_NotificationsWindow; g_NotificationsWindow = nullptr;
    g_NotificationService.reset();
    ImGui_ImplVulkan_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImPlot::DestroyContext();
    ImGui::DestroyContext();

    CleanupVulkanWindow(wd);
    CleanupVulkan();

    glfwDestroyWindow(g_AppWindow);
    glfwTerminate();

    std::cout << "Application terminated successfully.\n";
    return 0;
}
