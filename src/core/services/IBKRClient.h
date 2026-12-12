#pragma once

#include <string>
#include <functional>
#include <memory>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <vector>
#include <set>
#include <atomic>
#include <variant>
#include <ctime>
#include <unordered_map>

// IB TWS API
#include "DefaultEWrapper.h"
#include "EClientSocket.h"
#include "EReaderOSSignal.h"
#include "EReader.h"

// Our domain models
#include "core/models/MarketData.h"
#include "core/models/NewsData.h"
#include "core/models/OrderData.h"
#include "core/models/ScannerData.h"
#include "core/services/MarketRule.h"
#include "core/models/PortfolioData.h"
#include "core/models/SmartRouting.h"
#include "core/models/ReplayData.h"

// Forward-declare IB API types we use only in the .cpp
struct Bar;
struct Contract;
struct ContractDetails;
struct Execution;
struct Order;
struct OrderCancel;
struct OrderState;
struct NewsProvider;
struct TickAttribLast;
struct TickAttribBidAsk;
struct WshEventData;

namespace core::services {

// ── Thread-safe message types (EReader thread → UI thread) ─────────────────

struct MsgConnection  { bool connected; std::string info; };
struct MsgBar         { int reqId; ::core::Bar bar; bool done; bool isLive; };
struct MsgTickPrice   { int tickerId; int field; double price; };
struct MsgTickSize    { int tickerId; int field; double size; };
struct MsgTickString  { int tickerId; int field; std::string value; };
struct MsgAccountVal  { std::string key, val, currency, account; };
struct MsgPosition    { ::core::Position pos; bool done; };
struct MsgPortfolio   { ::core::Position pos; };
struct MsgOrderStatus { int orderId; ::core::OrderStatus status;
                        double filled; double avgPrice; };
struct MsgFill        { ::core::Fill fill; bool fromQuery = false; };
struct MsgDepth       { int id; bool isBid; int pos; int op;
                        double price; double size;
                        std::string exchange; bool isSmartDepth = false; };
struct MsgScanItem    { int reqId; ::core::ScanResult result; };
struct MsgScanEnd     { int reqId; };
struct MsgNews        { std::time_t ts; std::string provider;
                        std::string articleId; std::string headline; };
struct MsgError       { int reqId; int code; std::string msg; };
struct MsgNextOrderId { int orderId; };
struct MsgOpenOrder      { ::core::Order order; };
struct MsgOpenOrderEnd   {};
struct MsgWhatIf         { ::core::WhatIfResult result; };
struct MsgContractConId  { int reqId; long conId;
                           std::string description, secType, primaryExch, currency;
                           // Populated for OPT/FUT contract details; 0/"" otherwise.
                           double      strike = 0.0;
                           std::string expiry, right, multiplier, tradingClass;
                           // Futures: "YYYYMM", "CLF7", listing exchange, tick
                           // and IB's market rule ids (comma-separated, per
                           // valid exchange).
                           std::string contractMonth, localSymbol, exchange;
                           double      minTick = 0.0;
                           std::string marketRuleIds, validExchanges; };
struct MsgContractDetailsEnd { int reqId; };
struct MsgHistoricalNews { int reqId; std::time_t ts; std::string provider;
                           std::string articleId; std::string headline; };
struct MsgHistoricalNewsEnd { int reqId; };
struct MsgNewsArticle    { int reqId; std::string text; };
struct MsgNewsProviders  { std::vector<std::pair<std::string, std::string>> providers; };  // {code, name}

// Historical tick data (reqHistoricalTicks) — aggregates TRADES, BID_ASK,
// and MIDPOINT callbacks into a single variant. Each callback converts its
// IB-native struct → core::HistoricalTick and pushes one message per batch.
struct MsgHistoricalTick   { int reqId; std::vector<core::HistoricalTick> ticks; bool done; };
struct MsgAcctSummary    { std::string tag; std::string value; std::string currency;
                           std::string account; };
struct MsgPnL       { int reqId; double daily, unrealized, realized; };
struct MsgPnLSingle { int reqId; double daily, unrealized, realized, value; };
struct MsgManagedAccts   { std::vector<std::string> accounts; };
struct MsgPositionMulti  { int reqId; std::string account, modelCode;
                           ::core::Position pos; bool done; };
struct MsgAccountUpdateMulti { int reqId; std::string account, modelCode,
                                key, val, currency; bool done; };

// Symbol-search result (subset of IB ContractDescription)
struct ContractDesc {
    std::string symbol;
    std::string secType;
    std::string primaryExch;
    std::string currency;
};
struct MsgSymbolSamples { int reqId; std::vector<ContractDesc> results; };

// Option chain definition — IB fires one of these per exchange that lists the
// underlying, then a single MsgSecDefOptParamsEnd. Expirations and strikes
// arrive from IB as std::set; we hand them on as sorted vectors because every
// consumer wants indexed access, and dedup across exchanges is the caller's job.
struct MsgSecDefOptParams {
    int         reqId;
    std::string exchange;
    int         underlyingConId;
    std::string tradingClass;
    std::string multiplier;
    std::vector<std::string> expirations;   // "YYYYMMDD", ascending
    std::vector<double>      strikes;       // ascending
};
struct MsgSecDefOptParamsEnd { int reqId; };

// Option greeks + implied vol for one contract. tickType distinguishes which
// computation IB is reporting: 10=bid, 11=ask, 12=last, 13=model. The chain
// display wants 13 (model) — it does not jitter with every bid/ask flicker.
// IB sends DBL_MAX for fields it has no value for; we normalise those to 0.
struct MsgTickOptionComputation {
    int    reqId;
    int    tickType;
    int    tickAttrib;
    double impliedVol, delta, optPrice, pvDividend, gamma, vega, theta, undPrice;
};

// Generic numeric tick (reqMktData genericTickList). Option open interest
// arrives here: tickType 100 = call OI, 101 = put OI.
struct MsgTickGeneric { int reqId; int tickType; double value; };

// WSH (Wall Street Horizon) corporate event — one JSON blob per event
struct MsgWshEvent { int reqId; std::string data; };

// Tick-by-tick trade (AllLast / Last) — Time & Sales tape
struct MsgTickByTick {
    int         reqId;
    double      price;
    double      size;
    std::time_t time;
    std::string exchange;
    std::string specialConds;
    bool        isUptick  = true;
    bool        isNeutral = false;
};

// Tick request params — fires once per reqMktData subscription, delivers bboExchange.
struct MsgTickReqParams {
    int         tickerId;
    std::string bboExchange;
    double      minTick = 0.0;   // contract's min price increment (from IB)
};

// A market rule's price steps (reqMarketRule).
struct MsgMarketRule { int ruleId; MarketRule rule; };

// Smart components: exchange routing destinations for a given bboExchange code.
// reqId range 8050–8059 (one per TradingWindow instance).
struct MsgSmartComponents {
    int                          reqId;
    std::vector<core::SmartRoute> routes;
};

// IB TWS Display Group sync (linked windows in TWS).
// queryDisplayGroups reqId: 8060; subscriptions G1–G4: 8061–8064.
struct MsgDisplayGroupList    { int reqId; std::string groups; };
// contractInfo format returned by IB: "symbol:secType:exchange:conId"
struct MsgDisplayGroupUpdated { int reqId; std::string contractInfo; };

// IB news bulletins (exchange notices), account-wide, no reqId.
struct MsgNewsBulletin { int msgId; int msgType; std::string message; std::string exchange; };

using IBMessage = std::variant<
    MsgConnection, MsgBar, MsgTickPrice, MsgTickSize, MsgTickString,
    MsgAccountVal, MsgPosition, MsgPortfolio, MsgOrderStatus,
    MsgFill, MsgDepth, MsgScanItem, MsgScanEnd, MsgNews,
    MsgError, MsgNextOrderId,
    MsgOpenOrder, MsgOpenOrderEnd, MsgWhatIf,
    MsgContractConId, MsgContractDetailsEnd, MsgHistoricalNews, MsgHistoricalNewsEnd, MsgNewsArticle,
    MsgNewsProviders,
    MsgHistoricalTick,
    MsgAcctSummary, MsgPnL, MsgPnLSingle, MsgSymbolSamples,
    MsgManagedAccts, MsgPositionMulti, MsgAccountUpdateMulti,
    MsgTickByTick, MsgWshEvent,
    MsgTickReqParams, MsgMarketRule, MsgSmartComponents,
    MsgDisplayGroupList, MsgDisplayGroupUpdated,
    MsgSecDefOptParams, MsgSecDefOptParamsEnd,
    MsgTickOptionComputation, MsgTickGeneric,
    MsgNewsBulletin
>;

// ============================================================================
// IBKRClient
//   Bridges the IB C++ API (EWrapper/EClientSocket pattern) with our UI.
//   EWrapper callbacks run on the EReader thread and push messages into a
//   thread-safe queue.  Call ProcessMessages() once per UI frame to drain
//   the queue and deliver data to window callbacks (all on the UI thread).
// ============================================================================
class IBKRClient : public DefaultEWrapper {
public:
    IBKRClient();
    ~IBKRClient() override;

    // ── Connection ────────────────────────────────────────────────────────
    bool Connect(const std::string& host, int port, int clientId);
    void Disconnect();
    // Force-close the socket to unblock a Connect() that is hung inside the IB
    // API version handshake (wrong port / pending trusted-IP approval). Safe to
    // call from the UI thread while the worker is blocked in Connect() — closing
    // the fd makes eConnect()'s blocking read return an error so Connect()
    // returns false. Used by the login screen's Esc-to-cancel.
    void AbortConnect();
    bool IsConnected() const;
    // The Gateway's server version (0 until connected). 228+ takes an order's
    // includeEarly flag (IB's EARLY session, 20:00-21:00 ET, US stocks).
    int  ServerVersion() const { return m_serverVersion.load(); }
    bool SupportsIncludeEarly() const { return ServerVersion() >= UNIFIED_VERSION_EARLY_SESSION; }

    // ── Outgoing requests ─────────────────────────────────────────────────
    void ReqHistoricalData(int reqId, const std::string& symbol,
                           const std::string& duration    = "6 M",
                           const std::string& barSize     = "1 day",
                           bool               useRTH      = true,
                           const std::string& endDateTime = "",   // "" = now
                           const std::string& whatToShow  = "TRADES");
    void CancelHistoricalData(int reqId);

    // Historical tick-by-tick data. whatToShow: "TRADES", "BID_ASK", or "MIDPOINT".
    // ibkr-trading-app convention: reqId range 11000+ (see replay ReqId layout).
    void ReqHistoricalTicks(int reqId, const std::string& symbol,
                            const std::string& whatToShow,
                            const std::string& startDateTime,
                            const std::string& endDateTime = "",
                            int numberOfTicks = 1000,
                            bool useRTH = true, bool ignoreSize = false);

    // Contract lookup (needed for reqHistoricalNews which takes conId, not symbol)
    void ReqContractDetails(int reqId, const std::string& symbol);
    // Contract details for a fully-qualified spec — e.g. all option strikes for
    // one (symbol, expiry, right) when strike is left 0. Fires onContractConId
    // and onContractDetailsFull once per matching contract.
    void ReqContractDetailsSpec(int reqId, const ::core::ContractSpec& spec);
    // Every listed month of a futures root ("/CL", "/SIL"): contract details
    // for the FUT on its exchange with no month. One onContractDetailsFull per
    // month, then onContractDetailsEnd.
    void ReqFuturesMonths(int reqId, const std::string& root);
    // The price steps of a market rule id (from contract details'
    // marketRuleIds). Answered by onMarketRule.
    void ReqMarketRule(int ruleId);

    // Historical news headlines for a specific contract.
    // providerCodes: colon-separated, e.g. "BRFUPDN:BRFG:DJ-N". Required —
    // empty input is rejected (logged and dropped) because IB returns
    // error 321 / 502 ("Not subscribed for '<list>' provider") whenever the
    // call includes a code this account isn't entitled to. Caller should
    // pass the cached output of ReqNewsProviders() (host-side filter).
    void ReqHistoricalNews(int reqId, int conId, int totalResults = 25,
                           const std::string& providerCodes = "");

    // Subscribe to real-time news ticks (fires tickNews / onNewsItem).
    // Uses "mdoff;292:PROVIDERS" so no market-data subscription is required.
    // Call once after connection; cancel with CancelMarketData(reqId).
    void SubscribeToNews(int reqId, const std::string& symbol = "AAPL");

    // A provider's whole live feed ("broad tape"), not tied to one stock:
    // a NEWS contract named <topic> on exchange <provider>, e.g.
    // "BRFG:BRFG_ALL" on "BRFG". Headlines arrive through tickNews /
    // onNewsItem; cancel with CancelMarketData(reqId).
    void SubscribeToNewsTopic(int reqId, const std::string& provider,
                              const std::string& topic);

    // Full article body for an articleId returned by historicalNews / tickNews
    void ReqNewsArticle(int reqId, const std::string& providerCode,
                        const std::string& articleId);

    // Ask IB which news providers this account is entitled to. Fires
    // onNewsProviders once with the {code, name} list. No reqId — IB's
    // newsProviders() callback is parameter-less.
    void ReqNewsProviders();

    // Market data type:
    //   1 = Live (requires active subscription)
    //   2 = Frozen (last available real-time)
    //   3 = Delayed (15-20 min, free — use for paper accounts)
    //   4 = Delayed-Frozen
    void ReqMarketDataType(int type);

    // genericTickList: pass "" for paper/delayed mode (type 3/4) — the gateway
    // rejects ALL generic ticks for delayed data. Pass "165" for live mode to
    // receive 52-week hi/lo (fields 79/80). Standard price/volume ticks always arrive.
    void ReqMarketData(int reqId, const std::string& symbol,
                       const std::string& genericTickList = "");
    void CancelMarketData(int reqId);

    // Contract-aware variants used by the scanner so Indexes (IND) and Futures
    // (FUT) subscribe with the correct secType + native exchange instead of
    // being forced to STK/SMART (which silently returns no data for them).
    void ReqMarketDataSpec(int reqId, const ::core::ContractSpec& spec,
                           const std::string& genericTickList = "");
    void ReqHistoricalDataSpec(int reqId, const ::core::ContractSpec& spec,
                               const std::string& duration    = "6 M",
                               const std::string& barSize     = "1 day",
                               bool               useRTH      = true,
                               const std::string& whatToShow  = "TRADES",
                               const std::string& endDateTime = "");

    void ReqMktDepth(int reqId, const std::string& symbol, int numRows = 10,
                      bool isSmartDepth = false);
    void CancelMktDepth(int reqId, bool isSmartDepth = false);

    // Futures market data for index health indicators (/ES, /NQ, etc.)
    void ReqFuturesMarketData(int reqId, const std::string& symbol);
    void CancelFuturesMarketData(int reqId) { CancelMarketData(reqId); }

    void ReqAccountUpdates(bool subscribe, const std::string& acctCode = "");
    void ReqPositions();
    void CancelPositions();

    // Symbol autocomplete — fires onSymbolSamples with up to 16 matches.
    // IB matches both ticker prefix and company-name fragment.
    // reqId 8000 (cancel-before-reissue: just call again with the same reqId).
    void ReqMatchingSymbols(int reqId, const std::string& pattern);

    // Option chain definition for an underlying. Needs the underlying's conId
    // (obtainable via the existing reqContractDetails flow). futFopExchange is
    // empty for equity options; underlyingSecType is "STK" for stocks/ETFs.
    // Fires onSecDefOptParams once per listing exchange, then onSecDefOptParamsEnd.
    void ReqSecDefOptParams(int reqId, const std::string& underlyingSymbol,
                            const std::string& futFopExchange,
                            const std::string& underlyingSecType,
                            int underlyingConId);

    // Multi-account position and account-update subscriptions.
    // reqId: multi-positions 8030, multi-account-updates 8031–8040.
    void ReqPositionsMulti(int reqId, const std::string& account,
                           const std::string& modelCode = "");
    void CancelPositionsMulti(int reqId);
    void ReqAccountUpdatesMulti(int reqId, const std::string& account,
                                const std::string& modelCode = "",
                                bool ledgerAndNLV = false);
    void CancelAccountUpdatesMulti(int reqId);

    // Real-time P&L subscriptions (account-level and per-position).
    // reqPnL reqId: 9000. reqPnLSingle reqIds: 9001–9999.
    void ReqPnL(int reqId, const std::string& account, const std::string& modelCode = "");
    void CancelPnL(int reqId);
    void ReqPnLSingle(int reqId, const std::string& account, const std::string& modelCode, int conId);
    void CancelPnLSingle(int reqId);

    // Request account summary (reliable base-currency retrieval).
    // tags: comma-separated AccountSummaryTags, e.g. "Currency" or "Currency,NetLiquidation"
    void ReqAccountSummary(int reqId, const std::string& tags = "Currency");
    void CancelAccountSummary(int reqId);

    void ReqScannerData(int reqId,
                        const std::string& scanCode     = "TOP_PERC_GAIN",
                        const std::string& instrument   = "STK",
                        const std::string& locationCode = "STK.US.MAJOR");
    void CancelScannerData(int reqId);

    void PlaceOrder(const ::core::Order& order);
    void CancelOrder(int orderId);
    void ReqOpenOrders();
    // Returns all open orders across all client IDs (including previous sessions).
    void ReqAllOpenOrders();
    // Same request, queued behind any order still waiting to be sent, so the
    // answer never describes an order as it was before a change sent earlier.
    void RefreshOpenOrders();
    // Requests execution (fill) history for the current day. reqId 8001.
    // Empty filter = all executions → results arrive via onFillReceived.
    // Non-empty filter (symbol/side/dateFrom) → results arrive via onQueriedFill.
    // dateFrom: "YYYYMMDD" (auto-expanded to UTC "YYYYMMDD-00:00:00" since IB
    // 10.x requires a time component) or a full "YYYYMMDD HH:MM:SS" / "YYYYMMDD-HH:MM:SS".
    // WSH (Wall Street Horizon) corporate event calendar.
    // reqWshMetaData: describe available event types (reqId 8010).
    // reqWshEventData: fetch events for a conId (reqId range 8020–8029 per chart instance).
    void ReqWshMetaData(int reqId);
    void CancelWshMetaData(int reqId);
    void ReqWshEventData(int reqId, long conId, int totalLimit = 50);
    void CancelWshEventData(int reqId);

    // Tick-by-tick real-time tape (Time & Sales). tickType: "AllLast", "Last", "BidAsk", "MidPoint".
    // numberOfTicks=0 = continuous stream. ignoreSize=true = ignore odd-lot-only prints.
    // reqId range 130–139 (one per TradingWindow instance).
    void ReqTickByTickData(int reqId, const std::string& symbol,
                           const std::string& tickType = "AllLast",
                           int numberOfTicks = 0, bool ignoreSize = true);
    void CancelTickByTickData(int reqId);

    void ReqExecutions(int reqId, const std::string& symbol = "",
                       const std::string& side = "",
                       const std::string& dateFrom = "");

    // Smart components: exchange routing destinations for a bboExchange code.
    // bboExchange arrives via onTickReqParams after ReqMarketData.
    // reqId range 8050–8059 (one per TradingWindow instance).
    void ReqSmartComponents(int reqId, const std::string& bboExchange);
    // allMsgs: today's bulletins so far as well as new ones.
    void ReqNewsBulletins(bool allMsgs);
    void CancelNewsBulletins();

    // IB TWS Display Group sync (linked windows in TWS).
    // queryDisplayGroups reqId: 8060; subscriptions G1–G4: reqId 8061–8064.
    void QueryDisplayGroups(int reqId);
    void SubscribeToGroupEvents(int reqId, int groupId);
    void UpdateDisplayGroup(int reqId, const std::string& contractInfo);
    void UnsubscribeFromGroupEvents(int reqId);

    // ── UI-thread pump ────────────────────────────────────────────────────
    // Call once per frame from the render loop.
    void ProcessMessages();

    // ── Callbacks (set once before/after Connect) ─────────────────────────
    std::function<void(bool connected, const std::string& info)>            onConnectionChanged;
    std::function<void(int reqId, const ::core::Bar&, bool done, bool isLive)> onBarData;
    std::function<void(int tickerId, int field, double price)>              onTickPrice;
    std::function<void(int tickerId, int field, double size)>               onTickSize;
    std::function<void(int tickerId, int field, const std::string& value)>  onTickString;
    std::function<void(const std::string& key, const std::string& val,
                       const std::string& currency,
                       const std::string& acct)>                            onAccountValue;
    std::function<void(const ::core::Position&, bool done)>                 onPositionData;
    std::function<void(const ::core::Position&)>                            onPortfolioUpdate;
    std::function<void(int orderId, ::core::OrderStatus,
                       double filled, double avgPrice)>                     onOrderStatusChanged;
    std::function<void(const ::core::Fill&)>                                onFillReceived;
    // Fills from a user-triggered filtered reqExecutions (distinct tint in OrdersWindow)
    std::function<void(const ::core::Fill&)>                                onQueriedFill;

    // Tick-by-tick trades (AllLast) routed by reqId to the owning TradingWindow
    std::function<void(int reqId, const ::core::Tick&)>                     onTickByTick;

    // WSH corporate event (one raw JSON blob per event; parse with WshData::ParseWshEvent)
    std::function<void(int reqId, const std::string& data)>                 onWshEvent;
    std::function<void(int id, bool isBid, int pos, int op,
                       double price, double size,
                       const std::string& exchange,
                       bool isSmartDepth)>                                      onDepthUpdate;
    std::function<void(int reqId, const ::core::ScanResult&)>              onScanItem;
    std::function<void(int reqId)>                                          onScanEnd;
    std::function<void(std::time_t, const std::string& provider,
                       const std::string& id,
                       const std::string& headline)>                        onNewsItem;

    // Account summary (e.g. tag="Currency", value="USD"). The request covers
    // every managed account, so each row names the account it belongs to.
    std::function<void(const std::string& tag, const std::string& value,
                       const std::string& currency,
                       const std::string& account)>                         onAccountSummary;
    std::function<void(int reqId, int code, const std::string& msg)>        onError;
    std::function<void(int nextOrderId)>                                    onNextValidId;

    // Open orders (fired by reqOpenOrders and on submission confirmation)
    std::function<void(const ::core::Order&)>                               onOpenOrder;
    // Result of an order placed with whatIf=true (nothing was placed).
    std::function<void(const ::core::WhatIfResult&)>                        onWhatIf;
    std::function<void()>                                                   onOpenOrderEnd;

    // Contract details (fired once per request; carries conId plus description/secType/exchange)
    std::function<void(int reqId, long conId, const std::string& description,
                       const std::string& secType, const std::string& primaryExch,
                       const std::string& currency)>                       onContractConId;

    // Historical news headlines
    std::function<void(int reqId, std::time_t ts, const std::string& provider,
                       const std::string& articleId,
                       const std::string& headline)>                        onHistoricalNews;
    std::function<void(int reqId)>                                          onHistoricalNewsEnd;

    // Full article body (articleType 0 = plain text, 1 = HTML)
    std::function<void(int reqId, int articleType,
                       const std::string& text)>                            onNewsArticle;

    // Entitled news providers — callback fires once after ReqNewsProviders().
    // Pairs are {providerCode, providerName}. The colon-joined provider-code
    // string is the only valid input to historicalNews / newsArticle requests
    // for this account; using anything else triggers IB error 321 / 502.
    std::function<void(
        const std::vector<std::pair<std::string, std::string>>& providers)> onNewsProviders;

    // Historical tick data — one batch per reqHistoricalTicks callback
    std::function<void(int reqId,
                       const std::vector<core::HistoricalTick>&,
                       bool done)>                                          onHistoricalTicks;

    // Real-time P&L (account-level and per-position)
    std::function<void(int reqId, double daily,
                       double unrealized, double realized)>                 onPnL;
    std::function<void(int reqId, double daily,
                       double unrealized, double realized,
                       double value)>                                       onPnLSingle;

    // Full contract details (option strike enumeration et al). Fires for every
    // contractDetails alongside onContractConId; consumers filter by reqId.
    std::function<void(const MsgContractConId&)>                            onContractDetailsFull;
    // contractDetailsEnd for any contract-details request.
    std::function<void(int reqId)>                                          onContractDetailsEnd;
    // The month to use for a futures symbol given without one ("/CL"): the
    // caller's default (by volume), or "" to fall back to the quarterly rule.
    std::function<std::string(const std::string& root)>                     futuresMonthFor;

    // Symbol autocomplete results (from reqMatchingSymbols)
    std::function<void(int reqId,
                       const std::vector<ContractDesc>&)>                   onSymbolSamples;

    // Option chain definition (from ReqSecDefOptParams).
    std::function<void(const MsgSecDefOptParams&)>                          onSecDefOptParams;
    std::function<void(int reqId)>                                          onSecDefOptParamsEnd;

    // Option greeks / implied vol for one option contract.
    std::function<void(const MsgTickOptionComputation&)>                    onTickOptionComputation;

    // Generic numeric tick (open interest et al).
    std::function<void(int reqId, int tickType, double value)>              onTickGeneric;

    // Tick request params — fires once per reqMktData subscription.
    // Delivers bboExchange code used to call ReqSmartComponents.
    std::function<void(int tickerId, const std::string& bboExchange, double minTick)> onTickReqParams;
    std::function<void(int ruleId, const MarketRule& rule)>                  onMarketRule;

    // Smart components: exchange routing destinations (reqId 8050–8059).
    std::function<void(int reqId,
                       const std::vector<core::SmartRoute>&)>                onSmartComponents;

    // IB news bulletins.
    std::function<void(int msgId, int msgType, const std::string& message,
                       const std::string& exchange)>                         onNewsBulletin;

    // IB TWS Display Group sync.
    std::function<void(int reqId, const std::string& groups)>                onDisplayGroupList;
    // contractInfo: "symbol:secType:exchange:conId" (parse first field for symbol).
    std::function<void(int reqId, const std::string& contractInfo)>          onDisplayGroupUpdated;

    // Managed accounts list (fires early during connection for FA / multi-account setups)
    std::function<void(const std::vector<std::string>& accounts)>           onManagedAccounts;

    // Multi-account position stream (reqPositionsMulti)
    std::function<void(int reqId, const std::string& account,
                       const std::string& modelCode,
                       const ::core::Position&, bool done)>                 onPositionMulti;

    // Multi-account value stream (reqAccountUpdatesMulti)
    std::function<void(int reqId, const std::string& account,
                       const std::string& modelCode,
                       const std::string& key, const std::string& val,
                       const std::string& currency, bool done)>             onAccountUpdateMulti;

private:
    // ── IB API handles ────────────────────────────────────────────────────
    EReaderOSSignal          m_signal;
    EClientSocket*           m_client;
    std::atomic<int>         m_serverVersion{0};   // set in nextValidId
    std::unique_ptr<EReader> m_reader;
    std::thread              m_readerThread;
    std::atomic<bool>        m_running{false};

    // ── Incoming message queue (EReader thread → UI thread) ──────────────
    std::mutex             m_queueMutex;
    std::vector<IBMessage> m_queue;

    // Serializes every write to the EClientSocket. The UI thread issues the
    // Req*/Cancel* requests directly while the send thread drains queued
    // PlaceOrder/CancelOrder work — both encode into m_client's single send
    // buffer, which is NOT safe for concurrent writes (interleaved encodings
    // corrupt the outgoing wire message). Every send holds this lock, and so
    // does our reader thread around processMsgs(), whose onSend() flushes the
    // same buffer.
    std::mutex             m_socketMutex;

protected:
    // Exposed as protected so test subclasses can inject messages directly.
    void Push(IBMessage msg) {
        std::lock_guard<std::mutex> lk(m_queueMutex);
        m_queue.push_back(std::move(msg));
    }

private:
    // ── Outgoing send thread (prevents PlaceOrder blocking the UI thread) ─
    // EClientSocket is not thread-safe for concurrent sends, so all outgoing
    // IB calls go through a single dedicated send thread via this queue.
    std::mutex                             m_sendMutex;
    std::condition_variable                m_sendCv;
    std::vector<std::function<void()>>     m_sendQueue;
    std::thread                            m_sendThread;
    std::atomic<bool>                      m_sendRunning{false};

    void PostSend(std::function<void()> cmd);
    void SendLoop();

    // Fills cached by execId until commissionReport arrives to complete them.
    // bool = fromQuery: true when fill originates from a filtered reqExecutions call.
    std::mutex                                                          m_fillsMutex;
    std::unordered_map<std::string,
        std::pair<::core::Fill, bool>>                                  m_pendingFills;
    std::atomic<int>                                                    m_filterReqId{-1};  // set on the UI thread, read by the reader

    // Orders placed outside this client (TWS, another session) all arrive with
    // order id 0. Each gets a local negative id by its permId so they stay
    // separate rows. Touched only from the EWrapper callbacks.
    std::unordered_map<long long, int>                                  m_externalOrderIds;
    int LocalOrderId(long orderId, long long permId);

    // Open orders are re-read every few seconds; an [openOrder] / [orderStatus]
    // line is logged only when it differs from the last one for that order.
    std::unordered_map<int, std::string>                                m_lastOpenOrderLog;
    std::unordered_map<int, std::string>                                m_lastOrderStatusLog;

    // Last trade price per tick-by-tick reqId — for uptick/downtick classification
    std::unordered_map<int, double>                                     m_lastTickPrice;

    // ── Helpers ───────────────────────────────────────────────────────────
    Contract MakeStockContract(const std::string& symbol) const;
    Contract MakeFuturesContract(const std::string& symbol) const;
    Contract MakeSymbolContract(const std::string& symbol) const;
    Contract MakeContractFromSpec(const ::core::ContractSpec& spec) const;

    // ── EWrapper overrides (only non-trivial ones) ────────────────────────
    void connectAck() override;
    void connectionClosed() override;
    void nextValidId(OrderId orderId) override;

    void error(int id, long long errorTimeMs, int errorCode,
               const std::string& errorString,
               const std::string& advancedOrderRejectJson) override;

    void marketDataType(TickerId reqId, int marketDataType) override;
    void tickPrice(TickerId tickerId, ::TickType field, double price,
                   const TickAttrib& attrib) override;
    void tickSize(TickerId tickerId, ::TickType field, Decimal size) override;
    void tickString(TickerId tickerId, ::TickType field, const std::string& value) override;

    void updateMktDepth(TickerId id, int position, int operation, int side,
                        double price, Decimal size) override;
    void updateMktDepthL2(TickerId id, int position,
                          const std::string& marketMaker,
                          int operation, int side, double price,
                          Decimal size, bool isSmartDepth) override;

    void historicalData(TickerId reqId, const ::Bar& bar) override;
    void historicalDataEnd(int reqId, const std::string& startDate,
                           const std::string& endDate) override;
    void historicalDataUpdate(TickerId reqId, const ::Bar& bar) override;

    void updateAccountValue(const std::string& key, const std::string& val,
                            const std::string& currency,
                            const std::string& accountName) override;
    void updatePortfolio(const Contract& contract, Decimal position,
                         double marketPrice, double marketValue,
                         double averageCost, double unrealizedPNL,
                         double realizedPNL,
                         const std::string& accountName) override;

    void position(const std::string& account, const Contract& contract,
                  Decimal pos, double avgCost) override;
    void positionEnd() override;

    void orderStatus(OrderId orderId, const std::string& status,
                     Decimal filled, Decimal remaining, double avgFillPrice,
                     long long permId, int parentId, double lastFillPrice,
                     int clientId, const std::string& whyHeld,
                     double mktCapPrice) override;

    void execDetails(int reqId, const Contract& contract,
                     const Execution& execution) override;
    void commissionAndFeesReport(const CommissionAndFeesReport& report) override;

    void scannerData(int reqId, int rank,
                     const ContractDetails& contractDetails,
                     const std::string& distance,
                     const std::string& benchmark,
                     const std::string& projection,
                     const std::string& legsStr) override;
    void scannerDataEnd(int reqId) override;

    void tickNews(int tickerId, long long timeStampMs,
                  const std::string& providerCode,
                  const std::string& articleId,
                  const std::string& headline,
                  const std::string& extraData) override;

    void openOrder(OrderId orderId, const Contract&,
                   const ::Order&, const ::OrderState&) override;
    void openOrderEnd() override;

    void contractDetails(int reqId, const ContractDetails& cd) override;
    void contractDetailsEnd(int reqId) override;

    void historicalNews(int requestId, const std::string& time,
                        const std::string& providerCode,
                        const std::string& articleId,
                        const std::string& headline) override;
    void historicalNewsEnd(int requestId, bool hasMore) override;

    void historicalTicks(int reqId, const std::vector<::HistoricalTick>& ticks,
                         bool done) override;
    void historicalTicksBidAsk(int reqId,
                               const std::vector<::HistoricalTickBidAsk>& ticks,
                               bool done) override;
    void historicalTicksLast(int reqId,
                             const std::vector<::HistoricalTickLast>& ticks,
                             bool done) override;

    void newsArticle(int requestId, int articleType,
                     const std::string& articleText) override;

    void newsProviders(const std::vector<NewsProvider>& providers) override;

    void accountSummary(int reqId, const std::string& account, const std::string& tag,
                        const std::string& value, const std::string& currency) override;
    void accountSummaryEnd(int reqId) override;

    void tickByTickAllLast(int reqId, int tickType, long long time, double price,
                           Decimal size, const TickAttribLast& attrib,
                           const std::string& exchange,
                           const std::string& specialConditions) override;

    void tickReqParams(int tickerId, double minTick,
                       const std::string& bboExchange,
                       int snapshotPermissions) override;
    void smartComponents(int reqId, const SmartComponentsMap& theMap) override;
    void marketRule(int marketRuleId, const std::vector<PriceIncrement>& priceIncrements) override;
    void updateNewsBulletin(int msgId, int msgType, const std::string& newsMessage,
                            const std::string& originExch) override;
    void displayGroupList(int reqId, const std::string& groups) override;
    void displayGroupUpdated(int reqId, const std::string& contractInfo) override;

    void wshMetaData(int reqId, const std::string& dataJson) override;
    void wshEventData(int reqId, const std::string& dataJson) override;

    void pnl(int reqId, double dailyPnL, double unrealizedPnL,
              double realizedPnL) override;
    void pnlSingle(int reqId, Decimal pos, double dailyPnL,
                   double unrealizedPnL, double realizedPnL, double value) override;

    void securityDefinitionOptionalParameter(int reqId, const std::string& exchange,
                                             int underlyingConId,
                                             const std::string& tradingClass,
                                             const std::string& multiplier,
                                             const std::set<std::string>& expirations,
                                             const std::set<double>& strikes) override;
    void securityDefinitionOptionalParameterEnd(int reqId) override;
    void tickOptionComputation(int reqId, ::TickType tickType, int tickAttrib,
                               double impliedVol, double delta, double optPrice,
                               double pvDividend, double gamma, double vega,
                               double theta, double undPrice) override;
    void tickGeneric(int reqId, ::TickType tickType, double value) override;
    void symbolSamples(int reqId,
                       const std::vector<ContractDescription>& contractDescriptions) override;

    void managedAccounts(const std::string& accountsList) override;

    void positionMulti(int reqId, const std::string& account,
                       const std::string& modelCode, const Contract& contract,
                       Decimal pos, double avgCost) override;
    void positionMultiEnd(int reqId) override;

    void accountUpdateMulti(int reqId, const std::string& account,
                            const std::string& modelCode, const std::string& key,
                            const std::string& value,
                            const std::string& currency) override;
    void accountUpdateMultiEnd(int reqId) override;
};

} // namespace core::services
