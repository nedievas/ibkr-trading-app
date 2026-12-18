#include "core/services/IBKRClient.h"
#include "core/services/IBKRUtils.h"
#include <cfloat>

// IB API implementation headers
#include "EClientSocket.h"
#include "Contract.h"
#include "Order.h"
#include "OrderCancel.h"
#include "OrderState.h"
#include "Execution.h"
#include "CommissionAndFeesReport.h"
#include "ScannerSubscription.h"
#include "TagValue.h"
#include "CommonDefs.h"
#include "Decimal.h"
#include "bar.h"
#include "TickAttribLast.h"
#include "TickAttribBidAsk.h"
#include "WshEventData.h"
#include "HistoricalTick.h"
#include "HistoricalTickBidAsk.h"
#include "HistoricalTickLast.h"

#include <cstring>
#include <ctime>
#include <sstream>
#include <iomanip>
#include <cassert>
#include <chrono>
#include <cmath>

// For shutdown() in AbortConnect — the only reliable way to unblock a thread
// blocked in recv() inside eConnect()'s handshake (close() alone does not).
#ifdef _WIN32
  #include <winsock2.h>
#else
  #include <sys/socket.h>
#endif

namespace core::services {

// ============================================================================
// Construction / Destruction
// ============================================================================

IBKRClient::IBKRClient()
    : m_signal(2000)
    , m_client(new EClientSocket(this, &m_signal))
{}

IBKRClient::~IBKRClient() {
    Disconnect();
    delete m_client;
}

// ============================================================================
// Connection
// ============================================================================

bool IBKRClient::Connect(const std::string& host, int port, int clientId) {
    if (m_client->isConnected()) return true;

    bool ok = m_client->eConnect(host.c_str(), port, clientId, false);
    // eConnect() registers a short-lived EReader of its own and leaves the
    // socket pointing at it after it is gone. Clear it, so a later
    // eDisconnect() can't call stop() on a dead object (see Disconnect()).
    m_client->registerEReader(nullptr);
    if (!ok) return false;

    m_reader = std::make_unique<EReader>(m_client, &m_signal);
    m_reader->start();
    m_running.store(true);

    m_readerThread = std::thread([this]() {
        while (m_running.load() && m_client->isConnected()) {
            m_signal.waitForSignal();
            // processMsgs() starts with onSend(), which writes the socket's
            // pending out-buffer (a partial or blocked earlier send) - the
            // same buffer every Req*/Cancel* and the send thread append to
            // under m_socketMutex. Hold it here too, or the two threads can
            // corrupt an outgoing message. Safe: the callbacks it runs only
            // Push() (m_queueMutex) and never send or take this lock.
            if (m_running.load()) {
                std::lock_guard<std::mutex> sk(m_socketMutex);
                m_reader->processMsgs();
            }
        }
    });

    // Start the dedicated send thread so PlaceOrder/CancelOrder never block
    // the UI/render thread on a slow socket write.
    m_sendRunning.store(true);
    m_sendThread = std::thread(&IBKRClient::SendLoop, this);

    return true;
}

void IBKRClient::AbortConnect() {
    // Force the socket closed to break a hung eConnect() handshake. Unlike
    // Disconnect() this does NOT gate on isConnected() — during the handshake
    // eConnect() has an open fd but isConnected() still reports false, so the
    // gated path would be a no-op and the worker would stay blocked. Closing
    // the fd here makes the blocking read in eConnect() return with an error.
    m_running.store(false);
    m_sendRunning.store(false);
    m_sendCv.notify_all();
    // shutdown() the socket BEFORE eDisconnect(): a plain close() does not wake
    // a recv() blocked on another thread (the worker stuck in eConnect()'s
    // version handshake), so the worker would hang forever and the next connect
    // attempt would deadlock joining it. shutdown(SHUT_RDWR) forces the blocked
    // recv() to return, so eConnect() fails and the worker exits promptly.
    SOCKET fd = m_client->fd();
#ifdef _WIN32
    if (fd != INVALID_SOCKET) ::shutdown(fd, SD_BOTH);
#else
    if (fd >= 0) ::shutdown(fd, SHUT_RDWR);
#endif
    // Unregistered first: with a reader registered, eDisconnect() joins its
    // thread, and this runs on the main thread while the worker may still be
    // inside eConnect() - its temporary reader's thread is the worker itself.
    m_client->registerEReader(nullptr);
    m_client->eDisconnect();
    m_signal.issueSignal();
}

void IBKRClient::Disconnect() {
    // Stop send thread first so no new orders are sent while disconnecting.
    m_sendRunning.store(false);
    m_sendCv.notify_all();
    if (m_sendThread.joinable())
        m_sendThread.join();

    // Stop our message thread before the reader goes: it calls
    // m_reader->processMsgs(). The signal wait times out after 2 s anyway.
    m_running.store(false);
    m_signal.issueSignal();
    if (m_readerThread.joinable())
        m_readerThread.join();

    // IB's reader thread must be joined exactly once. eDisconnect() joins it
    // when the reader is registered with the socket, and ~EReader joins it
    // again and calls eDisconnect() - a second and third pthread_join of a
    // finished thread, undefined on POSIX (ASan aborts on it at exit). So the
    // reader is unregistered and its destructor does the one join, then
    // closes the socket.
    m_client->registerEReader(nullptr);
    if (m_reader)
        m_reader.reset();
    else if (m_client->isConnected())
        m_client->eDisconnect();
}

// ── Send thread ────────────────────────────────────────────────────────────

void IBKRClient::SendLoop() {
    while (m_sendRunning.load()) {
        std::vector<std::function<void()>> batch;
        {
            std::unique_lock<std::mutex> lk(m_sendMutex);
            m_sendCv.wait(lk, [this] {
                return !m_sendQueue.empty() || !m_sendRunning.load();
            });
            if (!m_sendRunning.load() && m_sendQueue.empty()) break;
            batch.swap(m_sendQueue);
        }
        // Hold the socket lock while draining so order sends never interleave
        // with a UI-thread Req*/Cancel* write into m_client's send buffer.
        std::lock_guard<std::mutex> sk(m_socketMutex);
        for (auto& fn : batch)
            if (m_client->isConnected()) fn();
    }
}

void IBKRClient::PostSend(std::function<void()> cmd) {
    {
        std::lock_guard<std::mutex> lk(m_sendMutex);
        m_sendQueue.push_back(std::move(cmd));
    }
    m_sendCv.notify_one();
}

bool IBKRClient::IsConnected() const {
    return m_client->isConnected();
}

// ============================================================================
// Outgoing Requests
// ============================================================================

Contract IBKRClient::MakeStockContract(const std::string& symbol) const {
    Contract c;
    c.symbol      = symbol;
    c.secType     = "STK";
    c.currency    = "USD";
    c.exchange    = "SMART";
    c.primaryExchange = "NASDAQ";
    return c;
}

// A bare symbol from the UI: futures ("/ES", "NQ 202612"), a known cash-settled
// index (IND on its listing exchange), else a stock.
Contract IBKRClient::MakeSymbolContract(const std::string& symbol) const {
    if (IsFuturesSymbol(symbol)) return MakeFuturesContract(symbol);
    auto idx = KnownIndexExchanges().find(symbol);
    if (idx != KnownIndexExchanges().end()) {
        Contract c;
        c.symbol   = symbol;
        c.secType  = "IND";
        c.currency = "USD";
        c.exchange = idx->second;
        return c;
    }
    return MakeStockContract(symbol);
}

Contract IBKRClient::MakeFuturesContract(const std::string& symbol) const {
    // Parse base symbol and optional contract month.
    //   "ES"        → base="ES", month=""       → auto front-month
    //   "NQ 202612" → base="NQ", month="202612" → explicit contract
    std::string base, contractMonth;
    ParseFuturesSymbol(symbol, base, contractMonth);
    Contract c;
    FuturesIbName ib = FuturesIbNameFor(base);
    c.symbol   = ib.symbol;
    c.tradingClass = ib.tradingClass;
    c.secType  = "FUT";
    c.currency = "USD";
    c.exchange = FuturesExchange(base);
    if (contractMonth.empty() && futuresMonthFor) contractMonth = futuresMonthFor(base);
    c.lastTradeDateOrContractMonth = contractMonth.empty()
        ? FuturesFrontMonth() : contractMonth;
    return c;
}

void IBKRClient::ReqMarketRule(int ruleId) {
    std::lock_guard<std::mutex> _sk(m_socketMutex);
    m_client->reqMarketRule(ruleId);
}

void IBKRClient::marketRule(int marketRuleId, const std::vector<PriceIncrement>& priceIncrements) {
    MsgMarketRule m{marketRuleId, {}};
    for (const PriceIncrement& p : priceIncrements)
        m.rule.push_back(PriceStep{p.lowEdge, p.increment});
    Push(std::move(m));
}

void IBKRClient::ReqFuturesMonths(int reqId, const std::string& root) {
    std::lock_guard<std::mutex> _sk(m_socketMutex);
    std::string base, month;
    ParseFuturesSymbol(root, base, month);
    Contract c;
    FuturesIbName ib = FuturesIbNameFor(base);
    c.symbol       = ib.symbol;
    c.tradingClass = ib.tradingClass;
    c.secType      = "FUT";
    c.currency     = "USD";
    c.exchange     = FuturesExchange(base);
    m_client->reqContractDetails(reqId, c);
}

void IBKRClient::ReqHistoricalData(int reqId, const std::string& symbol,
                                    const std::string& duration,
                                    const std::string& barSize,
                                    bool useRTH,
                                    const std::string& endDateTime,
                                    const std::string& whatToShow) {
    std::lock_guard<std::mutex> _sk(m_socketMutex);
    Contract c = MakeSymbolContract(symbol);
    TagValueListSPtr empty;
    // formatDate=2 → IB always returns Unix timestamps.
    // keepUpToDate only for intraday bars — IB doesn't support it for daily/weekly/monthly
    // and returns corrupt/zero timestamps for those when enabled.
    bool isIntraday = (barSize.find("day")   == std::string::npos &&
                       barSize.find("week")  == std::string::npos &&
                       barSize.find("month") == std::string::npos);
    // When endDateTime is provided (extend-history request), disable keepUpToDate
    // regardless of bar size — historical range requests can't use keepUpToDate.
    bool keepUpToDate = isIntraday && endDateTime.empty();
    m_client->reqHistoricalData(reqId, c, endDateTime, duration, barSize,
                                whatToShow, useRTH ? 1 : 0, 2, keepUpToDate, empty);
}

void IBKRClient::CancelHistoricalData(int reqId) {
    std::lock_guard<std::mutex> _sk(m_socketMutex);
    m_client->cancelHistoricalData(reqId);
}

void IBKRClient::ReqContractDetails(int reqId, const std::string& symbol) {
    std::lock_guard<std::mutex> _sk(m_socketMutex);
    Contract c = MakeSymbolContract(symbol);
    m_client->reqContractDetails(reqId, c);
}

void IBKRClient::ReqContractDetailsSpec(int reqId, const ::core::ContractSpec& spec) {
    std::lock_guard<std::mutex> _sk(m_socketMutex);
    // MakeContractFromSpec leaves strike at Contract's UNSET_DOUBLE default when
    // spec.strike == 0, which reqContractDetails encodes as an empty field (IB's
    // wildcard) via ENCODE_FIELD_MAX — returning every strike for the
    // (symbol, expiry, right). Do NOT re-assign c.strike here: writing a literal
    // 0.0 back would filter for a strike-0 contract and IB answers with error 200.
    Contract c = MakeContractFromSpec(spec);
    m_client->reqContractDetails(reqId, c);
}

void IBKRClient::ReqHistoricalTicks(int reqId, const std::string& symbol,
                                    const std::string& whatToShow,
                                    const std::string& startDateTime,
                                    const std::string& endDateTime,
                                    int numberOfTicks, bool useRTH, bool ignoreSize) {
    std::lock_guard<std::mutex> _sk(m_socketMutex);
    Contract c = MakeStockContract(symbol);
    TagValueListSPtr empty;
    m_client->reqHistoricalTicks(reqId, c, startDateTime, endDateTime,
                                 numberOfTicks, whatToShow, useRTH ? 1 : 0,
                                 ignoreSize, empty);
}

void IBKRClient::ReqHistoricalNews(int reqId, int conId, int totalResults,
                                    const std::string& providerCodes) {
    std::lock_guard<std::mutex> _sk(m_socketMutex);
    if (providerCodes.empty()) {
        // Caller must pass an entitled-providers string. Issuing a wildcard
        // request triggers IB error 321 / 502 ("Not subscribed for ... provider")
        // for any code the account isn't entitled to — cleaner to drop.
        std::fprintf(stderr,
            "[IBKR] ReqHistoricalNews(reqId=%d) skipped: empty providerCodes\n", reqId);
        return;
    }
    TagValueListSPtr empty;
    m_client->reqHistoricalNews(reqId, conId, providerCodes, "", "", totalResults, empty);
}

void IBKRClient::SubscribeToNews(int reqId, const std::string& symbol) {
    std::lock_guard<std::mutex> _sk(m_socketMutex);
    // "292" (Wide_news) is the only valid generic tick for news ticks on this gateway.
    // "mdoff" and provider-list suffixes ("292:BRFUPDN+...") are rejected with error 321.
    Contract c = MakeStockContract(symbol);
    TagValueListSPtr empty;
    m_client->reqMktData(reqId, c, "292", false, false, empty);
}

void IBKRClient::SubscribeToNewsTopic(int reqId, const std::string& provider,
                                      const std::string& topic) {
    std::lock_guard<std::mutex> _sk(m_socketMutex);
    Contract c;
    c.symbol   = topic;
    c.secType  = "NEWS";
    c.exchange = provider;
    TagValueListSPtr empty;
    // "mdoff" = no price data, news ticks only (IB's documented broad-tape form).
    m_client->reqMktData(reqId, c, "mdoff,292", false, false, empty);
}

void IBKRClient::ReqNewsArticle(int reqId, const std::string& providerCode,
                                 const std::string& articleId) {
    std::lock_guard<std::mutex> _sk(m_socketMutex);
    TagValueListSPtr empty;
    m_client->reqNewsArticle(reqId, providerCode, articleId, empty);
}

void IBKRClient::ReqNewsProviders() {
    std::lock_guard<std::mutex> _sk(m_socketMutex);
    m_client->reqNewsProviders();
}

void IBKRClient::ReqMarketDataType(int type) {
    std::lock_guard<std::mutex> _sk(m_socketMutex);
    m_client->reqMarketDataType(type);
}

void IBKRClient::ReqMarketData(int reqId, const std::string& symbol,
                                const std::string& genericTickList) {
    std::lock_guard<std::mutex> _sk(m_socketMutex);
    Contract c = MakeSymbolContract(symbol);
    TagValueListSPtr empty;
    m_client->reqMktData(reqId, c, genericTickList, false, false, empty);
}

void IBKRClient::ReqFuturesMarketData(int reqId, const std::string& symbol) {
    std::lock_guard<std::mutex> _sk(m_socketMutex);
    Contract c = MakeFuturesContract(symbol);
    TagValueListSPtr empty;
    m_client->reqMktData(reqId, c, "", false, false, empty);
}

Contract IBKRClient::MakeContractFromSpec(const ::core::ContractSpec& s) const {
    Contract c;
    // conId alone uniquely identifies the contract; pass it plus a routing
    // exchange and IB resolves the rest. We still fill the descriptive fields
    // so a conId-less spec (shouldn't happen from the scanner) still works.
    if (s.conId > 0) c.conId = s.conId;
    c.symbol   = s.symbol;
    c.secType  = s.secType.empty() ? "STK" : s.secType;
    c.currency = s.currency.empty() ? "USD" : s.currency;
    if (c.secType == "STK") {
        // Stocks + ETFs route through SMART; primaryExchange disambiguates
        // dual-listed tickers.
        c.exchange        = "SMART";
        c.primaryExchange = s.primaryExchange.empty() ? "NASDAQ"
                                                      : s.primaryExchange;
    } else if (c.secType == "OPT") {
        // Equity options route through SMART. Strike + right + expiry +
        // tradingClass disambiguate the contract; tradingClass matters for
        // weeklies, where several classes share one underlying symbol.
        c.exchange = s.exchange.empty() ? "SMART" : s.exchange;
        // Leave strike at Contract's UNSET_DOUBLE default when 0 — that is IB's
        // wildcard (returns every strike). Writing a literal 0.0 instead filters
        // for a strike-0 contract and reqContractDetails answers with error 200.
        // The per-expiry strike enumeration relies on this.
        if (s.strike > 0.0)          c.strike       = s.strike;
        if (!s.right.empty())        c.right        = s.right;
        if (!s.tradingClass.empty()) c.tradingClass = s.tradingClass;
    } else if (c.secType == "BAG") {
        // Multi-leg combo (e.g. a vertical spread). IB references the legs by
        // conId only; the contract itself just names the underlying + SMART.
        c.exchange = s.exchange.empty() ? "SMART" : s.exchange;
    } else {
        // Indexes / Futures / etc. must use their native exchange — SMART
        // routing does not apply and yields no data.
        c.exchange = s.exchange.empty()
                         ? (s.primaryExchange.empty() ? "SMART" : s.primaryExchange)
                         : s.exchange;
    }
    if (!s.lastTradeDateOrContractMonth.empty())
        c.lastTradeDateOrContractMonth = s.lastTradeDateOrContractMonth;
    // Not on a BAG: IB's combo contract is symbol / secType / currency /
    // exchange / legs only. A multiplier on it was present when IB Gateway's
    // combo-strategy validator crashed (NullPointerException in
    // jcomb.strategy.validator) and silently dropped the order.
    if (!s.multiplier.empty() && c.secType != "BAG") c.multiplier = s.multiplier;
    if (c.secType == "BAG" && !s.comboLegs.empty()) {
        c.comboLegs.reset(new Contract::ComboLegList());
        for (const auto& L : s.comboLegs) {
            ComboLegSPtr leg(new ComboLeg());
            leg->conId    = static_cast<int>(L.conId);
            leg->ratio    = L.ratio;
            leg->action   = L.action;
            leg->exchange = L.exchange.empty() ? "SMART" : L.exchange;
            c.comboLegs->push_back(leg);
        }
    }
    return c;
}

void IBKRClient::ReqMarketDataSpec(int reqId, const ::core::ContractSpec& spec,
                                   const std::string& genericTickList) {
    std::lock_guard<std::mutex> _sk(m_socketMutex);
    Contract c = MakeContractFromSpec(spec);
    TagValueListSPtr empty;
    m_client->reqMktData(reqId, c, genericTickList, false, false, empty);
}

void IBKRClient::ReqHistoricalDataSpec(int reqId, const ::core::ContractSpec& spec,
                                       const std::string& duration,
                                       const std::string& barSize,
                                       bool               useRTH,
                                       const std::string& whatToShow,
                                       const std::string& endDateTime) {
    std::lock_guard<std::mutex> _sk(m_socketMutex);
    Contract c = MakeContractFromSpec(spec);
    TagValueListSPtr empty;
    bool isIntraday = (barSize.find("day")   == std::string::npos &&
                       barSize.find("week")  == std::string::npos &&
                       barSize.find("month") == std::string::npos);
    bool keepUpToDate = isIntraday && endDateTime.empty();
    m_client->reqHistoricalData(reqId, c, endDateTime, duration, barSize,
                                whatToShow, useRTH ? 1 : 0, 2, keepUpToDate, empty);
}

void IBKRClient::CancelMarketData(int reqId) {
    std::lock_guard<std::mutex> _sk(m_socketMutex);
    m_client->cancelMktData(reqId);
}

void IBKRClient::ReqMktDepth(int reqId, const std::string& symbol, int numRows,
                              bool isSmartDepth) {
    std::lock_guard<std::mutex> _sk(m_socketMutex);
    Contract c = MakeSymbolContract(symbol);
    TagValueListSPtr empty;
    m_client->reqMktDepth(reqId, c, numRows, isSmartDepth, empty);
}

void IBKRClient::CancelMktDepth(int reqId, bool isSmartDepth) {
    std::lock_guard<std::mutex> _sk(m_socketMutex);
    m_client->cancelMktDepth(reqId, isSmartDepth);
}

void IBKRClient::ReqTickByTickData(int reqId, const std::string& symbol,
                                    const std::string& tickType,
                                    int numberOfTicks, bool ignoreSize) {
    std::lock_guard<std::mutex> _sk(m_socketMutex);
    Contract c = MakeSymbolContract(symbol);
    m_client->reqTickByTickData(reqId, c, tickType, numberOfTicks, ignoreSize);
}

void IBKRClient::CancelTickByTickData(int reqId) {
    std::lock_guard<std::mutex> _sk(m_socketMutex);
    m_client->cancelTickByTickData(reqId);
}

void IBKRClient::ReqWshMetaData(int reqId) {
    std::lock_guard<std::mutex> _sk(m_socketMutex);
    m_client->reqWshMetaData(reqId);
}
void IBKRClient::CancelWshMetaData(int reqId) {
    std::lock_guard<std::mutex> _sk(m_socketMutex);
    m_client->cancelWshMetaData(reqId);
}
void IBKRClient::ReqWshEventData(int reqId, long conId, int totalLimit) {
    std::lock_guard<std::mutex> _sk(m_socketMutex);
    WshEventData d(static_cast<int>(conId),
                   false, false, false,   // fillWatchlist/Portfolio/Competitors
                   "", "",                 // startDate, endDate (all)
                   totalLimit);
    m_client->reqWshEventData(reqId, d);
}
void IBKRClient::CancelWshEventData(int reqId) {
    std::lock_guard<std::mutex> _sk(m_socketMutex);
    m_client->cancelWshEventData(reqId);
}

void IBKRClient::ReqAccountUpdates(bool subscribe, const std::string& acctCode) {
    std::lock_guard<std::mutex> _sk(m_socketMutex);
    m_client->reqAccountUpdates(subscribe, acctCode);
}

void IBKRClient::ReqPositions() {
    std::lock_guard<std::mutex> _sk(m_socketMutex);
    m_client->reqPositions();
}

void IBKRClient::CancelPositions() {
    std::lock_guard<std::mutex> _sk(m_socketMutex);
    m_client->cancelPositions();
}

void IBKRClient::ReqAccountSummary(int reqId, const std::string& tags) {
    std::lock_guard<std::mutex> _sk(m_socketMutex);
    m_client->reqAccountSummary(reqId, "All", tags);
}

void IBKRClient::CancelAccountSummary(int reqId) {
    std::lock_guard<std::mutex> _sk(m_socketMutex);
    m_client->cancelAccountSummary(reqId);
}

void IBKRClient::ReqScannerData(int reqId, const std::string& scanCode,
                                 const std::string& instrument,
                                 const std::string& locationCode) {
    std::lock_guard<std::mutex> _sk(m_socketMutex);
    ScannerSubscription sub;
    sub.instrument   = instrument;
    sub.locationCode = locationCode;
    sub.scanCode     = scanCode;
    sub.numberOfRows = 25;
    TagValueListSPtr empty;
    m_client->reqScannerSubscription(reqId, sub, empty, empty);
}

void IBKRClient::CancelScannerData(int reqId) {
    std::lock_guard<std::mutex> _sk(m_socketMutex);
    m_client->cancelScannerSubscription(reqId);
}

void IBKRClient::PlaceOrder(const ::core::Order& o) {
    // Ids at or below 0 are local stand-ins for orders placed outside this
    // client; sending one would create a new order instead of changing it.
    if (o.orderId <= 0) {
        std::fprintf(stderr, "[placeOrder %d] not sent - not this client's order\n", o.orderId);
        return;
    }
    // The contract is built here, on the caller's (UI) thread: a future's
    // default month comes from futuresMonthFor, which reads UI state.
    // Empty secType == plain order from a chart / Order Book: a futures symbol
    // ("/ES", "/ES 202612") is a FUT on its exchange and month - never a stock,
    // or IB matches "/ES" to the ES stock - else the old stock path.
    // A populated spec routes options / combos / indexes as before.
    Contract c;
    if (!o.spec.secType.empty()) {
        c = MakeContractFromSpec(o.spec);
    } else if (IsFuturesSymbol(o.symbol)) {
        std::string base, month;
        ParseFuturesSymbol(o.symbol, base, month);
        if (month.empty() && futuresMonthFor) month = futuresMonthFor(base);
        if (month.empty()) {
            // No quarterly guess for an order: it could be the wrong contract.
            std::fprintf(stderr, "[placeOrder %d] not sent - no contract month for %s\n",
                         o.orderId, o.symbol.c_str());
            Push(MsgError{o.orderId, 201,
                          "Not sent: the contract month of " + o.symbol +
                          " isn't known yet. Pick a month on the chart or try again."});
            return;
        }
        c = MakeFuturesContract(FormatFuturesSymbol(base, month));
    } else {
        c = MakeStockContract(o.symbol);
    }
    // Capture order and contract by value so the UI thread can mutate o after
    // this call returns.
    PostSend([o, c, this]() mutable {
        ::Order ibOrder;
        ibOrder.action        = ::core::OrderSideStr(o.side);
        ibOrder.totalQuantity = DecimalFunctions::doubleToDecimal(o.quantity);
        ibOrder.orderType     = ::core::OrderTypeStr(o.type);
        ibOrder.outsideRth    = o.outsideRth;

        // TIF
        // OVERNIGHT was retired by IB on 6 Dec 2026: DAY + Outside RTH covers
        // the night session, so an order still carrying it goes out that way.
        static constexpr const char* kTIFs[] = {"DAY", "GTC", "IOC", "FOK", "DAY", "OPG"};
        ibOrder.tif = kTIFs[static_cast<int>(o.tif)];
        if (o.tif == ::core::TimeInForce::Overnight) ibOrder.outsideRth = true;
        // EARLY (20:00-21:00 ET) is a flag, not a TIF. The API refuses the
        // order when the Gateway is older than server version 228, so the
        // flag is only sent to one that takes it; futures have no EARLY.
        // IB also refuses it on any TIF but DAY (10052 "Invalid time in force").
        if (o.includeEarly) {
            const bool stock = c.secType == "STK";
            const bool day   = ibOrder.tif == "DAY";
            if (stock && day && SupportsIncludeEarly()) ibOrder.includeEarly = true;
            else std::fprintf(stderr, "[placeOrder %d] includeEarly dropped (%s)\n", o.orderId,
                              !stock ? "not a stock" : !day ? "TIF not DAY" : "Gateway too old");
        }

        // Price fields per order type
        switch (o.type) {
            case ::core::OrderType::Market:
            case ::core::OrderType::MOC:
            case ::core::OrderType::MTL:
                break;  // no price fields

            case ::core::OrderType::Limit:
            case ::core::OrderType::LOC:
                ibOrder.lmtPrice = o.limitPrice;
                break;

            case ::core::OrderType::Stop:
                ibOrder.auxPrice = o.stopPrice;
                break;

            case ::core::OrderType::StopLimit:
                ibOrder.auxPrice = o.stopPrice;
                ibOrder.lmtPrice = o.limitPrice;
                break;

            case ::core::OrderType::Trail:
                if (o.trailingPercent > 0.0)
                    ibOrder.trailingPercent = o.trailingPercent;
                else
                    ibOrder.auxPrice = o.auxPrice;       // trailing amount $
                if (o.trailStopPrice > 0.0)
                    ibOrder.trailStopPrice = o.trailStopPrice;
                break;

            case ::core::OrderType::TrailLimit:
                if (o.trailingPercent > 0.0)
                    ibOrder.trailingPercent = o.trailingPercent;
                else
                    ibOrder.auxPrice = o.auxPrice;       // trailing amount $
                ibOrder.lmtPriceOffset = o.lmtPriceOffset;
                if (o.trailStopPrice > 0.0)
                    ibOrder.trailStopPrice = o.trailStopPrice;
                else
                    printf("[IBKR] Warning: TRAIL LIMIT submitted without trailStopPrice. Symbols: %s\n", o.symbol.c_str());
                break;

            case ::core::OrderType::MIT:
                ibOrder.auxPrice = o.auxPrice;           // trigger price
                break;

            case ::core::OrderType::LIT:
                ibOrder.auxPrice = o.auxPrice;           // trigger price
                ibOrder.lmtPrice = o.limitPrice;
                break;

            case ::core::OrderType::Midprice:
                if (o.limitPrice > 0.0)
                    ibOrder.lmtPrice = o.limitPrice;     // optional price cap
                break;

            case ::core::OrderType::Relative:
                if (o.limitPrice > 0.0)
                    ibOrder.lmtPrice = o.limitPrice;     // absolute cap
                if (o.auxPrice > 0.0)
                    ibOrder.auxPrice = o.auxPrice;       // peg offset
                break;
        }

        if (!o.account.empty())
            ibOrder.account = o.account;

        // A future stays on its own exchange (CME, COMEX...): the chart and
        // Order Book stamp "SMART", which is for stocks.
        if (!o.exchange.empty() && c.secType != "FUT")
            c.exchange = o.exchange;

        if (o.parentId != 0)
            ibOrder.parentId = o.parentId;
        if (!o.ocaGroup.empty()) {
            ibOrder.ocaGroup = o.ocaGroup;
            ibOrder.ocaType  = o.ocaType > 0 ? o.ocaType : 1;
        }
        ibOrder.transmit = o.transmit;
        ibOrder.whatIf   = o.whatIf;

        // Stock+option combos (collar / covered call / conversion) are
        // non-guaranteed: IB requires this routing param or the order is not
        // accepted (it sits PENDING). All-option spreads leave the flag false so
        // they stay guaranteed (atomic) combos.
        if (c.secType == "BAG" && o.spec.nonGuaranteed) {
            ibOrder.smartComboRoutingParams.reset(new TagValueList());
            ibOrder.smartComboRoutingParams->push_back(
                TagValueSPtr(new TagValue("NonGuaranteed", "1")));
        }

        std::fprintf(stderr,
            "[placeOrder %d] %s %s secType=%s type=%s side=%s qty=%.0f lmt=%.2f "
            "legs=%zu nonGuar=%d transmit=%d exch=%s\n",
            o.orderId, c.symbol.c_str(), c.lastTradeDateOrContractMonth.c_str(),
            c.secType.c_str(), ibOrder.orderType.c_str(),
            ibOrder.action.c_str(),
            DecimalFunctions::decimalToDouble(ibOrder.totalQuantity),
            (ibOrder.lmtPrice == UNSET_DOUBLE ? 0.0 : ibOrder.lmtPrice),
            (c.comboLegs ? c.comboLegs->size() : 0),
            (ibOrder.smartComboRoutingParams &&
             !ibOrder.smartComboRoutingParams->empty()) ? 1 : 0,
            ibOrder.transmit ? 1 : 0, c.exchange.c_str());
        if (c.comboLegs)
            for (const auto& lg : *c.comboLegs)
                if (lg) std::fprintf(stderr, "    leg conId=%d ratio=%d %s @ %s\n",
                                     lg->conId, lg->ratio, lg->action.c_str(),
                                     lg->exchange.c_str());
        m_client->placeOrder(o.orderId, c, ibOrder);
    });
}

void IBKRClient::CancelOrder(int orderId) {
    if (orderId <= 0) return;   // placed outside this client - IB would refuse
    PostSend([=, this]() {
        OrderCancel oc;
        m_client->cancelOrder(orderId, oc);
    });
}

void IBKRClient::ReqOpenOrders() {
    std::lock_guard<std::mutex> _sk(m_socketMutex);
    m_client->reqOpenOrders();
}

void IBKRClient::ReqAllOpenOrders() {
    std::lock_guard<std::mutex> _sk(m_socketMutex);
    m_client->reqAllOpenOrders();
}

void IBKRClient::RefreshOpenOrders() {
    PostSend([this]() { m_client->reqAllOpenOrders(); });
}

int IBKRClient::LocalOrderId(long orderId, long long permId) {
    if (orderId > 0 || permId == 0) return static_cast<int>(orderId);
    auto [it, added] = m_externalOrderIds.try_emplace(permId, 0);
    if (added) it->second = -static_cast<int>(m_externalOrderIds.size());
    return it->second;
}

void IBKRClient::ReqExecutions(int reqId, const std::string& symbol,
                                const std::string& side, const std::string& dateFrom) {
    std::lock_guard<std::mutex> _sk(m_socketMutex);
    ExecutionFilter filter;
    if (!symbol.empty())   filter.m_symbol = symbol;
    if (!side.empty())     filter.m_side   = side;
    if (!dateFrom.empty()) {
        // IB 10.x ExecutionFilter.m_time REQUIRES a time component; a bare
        // "yyyymmdd" is rejected with error 10314. Expand a date-only value to
        // IB's UTC notation "yyyymmdd-00:00:00" (the dash marks UTC and avoids
        // the deprecated local-timezone path). Values that already carry a time
        // (a space- or dash-separated form) pass through unchanged.
        std::string t = dateFrom;
        bool bareDate = (t.size() == 8);
        for (char c : t) { if (c < '0' || c > '9') { bareDate = false; break; } }
        if (bareDate) t += "-00:00:00";
        filter.m_time = t;
    }
    // Track whether this call is a user-triggered filtered query
    bool isFiltered = (!symbol.empty() || !side.empty() || !dateFrom.empty());
    m_filterReqId = isFiltered ? reqId : -1;
    m_client->reqExecutions(reqId, filter);
}

void IBKRClient::ReqPnL(int reqId, const std::string& account, const std::string& modelCode) {
    std::lock_guard<std::mutex> _sk(m_socketMutex);
    m_client->reqPnL(reqId, account, modelCode);
}
void IBKRClient::CancelPnL(int reqId) {
    std::lock_guard<std::mutex> _sk(m_socketMutex);
    m_client->cancelPnL(reqId);
}
void IBKRClient::ReqPnLSingle(int reqId, const std::string& account,
                               const std::string& modelCode, int conId) {
    std::lock_guard<std::mutex> _sk(m_socketMutex);
    m_client->reqPnLSingle(reqId, account, modelCode, conId);
}
void IBKRClient::CancelPnLSingle(int reqId) {
    std::lock_guard<std::mutex> _sk(m_socketMutex);
    m_client->cancelPnLSingle(reqId);
}

void IBKRClient::ReqMatchingSymbols(int reqId, const std::string& pattern) {
    std::lock_guard<std::mutex> _sk(m_socketMutex);
    m_client->reqMatchingSymbols(reqId, pattern);
}

void IBKRClient::ReqSecDefOptParams(int reqId, const std::string& underlyingSymbol,
                                    const std::string& futFopExchange,
                                    const std::string& underlyingSecType,
                                    int underlyingConId) {
    std::lock_guard<std::mutex> _sk(m_socketMutex);
    m_client->reqSecDefOptParams(reqId, underlyingSymbol, futFopExchange,
                                 underlyingSecType, underlyingConId);
}

void IBKRClient::ReqPositionsMulti(int reqId, const std::string& account,
                                    const std::string& modelCode) {
    std::lock_guard<std::mutex> _sk(m_socketMutex);
    m_client->reqPositionsMulti(reqId, account, modelCode);
}
void IBKRClient::CancelPositionsMulti(int reqId) {
    std::lock_guard<std::mutex> _sk(m_socketMutex);
    m_client->cancelPositionsMulti(reqId);
}
void IBKRClient::ReqAccountUpdatesMulti(int reqId, const std::string& account,
                                         const std::string& modelCode,
                                         bool ledgerAndNLV) {
    std::lock_guard<std::mutex> _sk(m_socketMutex);
    m_client->reqAccountUpdatesMulti(reqId, account, modelCode, ledgerAndNLV);
}
void IBKRClient::CancelAccountUpdatesMulti(int reqId) {
    std::lock_guard<std::mutex> _sk(m_socketMutex);
    m_client->cancelAccountUpdatesMulti(reqId);
}

// ============================================================================
// UI-thread pump
// ============================================================================

void IBKRClient::ProcessMessages() {
    std::vector<IBMessage> batch;
    {
        std::lock_guard<std::mutex> lk(m_queueMutex);
        batch.swap(m_queue);
    }

    // 5 ms time budget per frame: prevents a Level-II depth flood from stalling
    // the render loop. Unprocessed messages are re-queued at the front for the
    // next frame so no data is lost.
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(5);
    std::size_t processed = 0;

    for (auto& msg : batch) {
        std::visit([this](auto&& m) {
            using T = std::decay_t<decltype(m)>;

            if constexpr (std::is_same_v<T, MsgConnection>) {
                if (onConnectionChanged) onConnectionChanged(m.connected, m.info);

            } else if constexpr (std::is_same_v<T, MsgBar>) {
                if (onBarData) onBarData(m.reqId, m.bar, m.done, m.isLive);

            } else if constexpr (std::is_same_v<T, MsgTickPrice>) {
                if (onTickPrice) onTickPrice(m.tickerId, m.field, m.price);

            } else if constexpr (std::is_same_v<T, MsgTickSize>) {
                if (onTickSize) onTickSize(m.tickerId, m.field, m.size);

            } else if constexpr (std::is_same_v<T, MsgTickString>) {
                if (onTickString) onTickString(m.tickerId, m.field, m.value);

            } else if constexpr (std::is_same_v<T, MsgAccountVal>) {
                if (onAccountValue) onAccountValue(m.key, m.val, m.currency, m.account);

            } else if constexpr (std::is_same_v<T, MsgPosition>) {
                if (onPositionData) onPositionData(m.pos, m.done);

            } else if constexpr (std::is_same_v<T, MsgPortfolio>) {
                if (onPortfolioUpdate) onPortfolioUpdate(m.pos);

            } else if constexpr (std::is_same_v<T, MsgOrderStatus>) {
                if (onOrderStatusChanged)
                    onOrderStatusChanged(m.orderId, m.status, m.filled, m.avgPrice);

            } else if constexpr (std::is_same_v<T, MsgFill>) {
                if (m.fromQuery) {
                    if (onQueriedFill) onQueriedFill(m.fill);
                } else {
                    if (onFillReceived) onFillReceived(m.fill);
                }

            } else if constexpr (std::is_same_v<T, MsgDepth>) {
                if (onDepthUpdate)
                    onDepthUpdate(m.id, m.isBid, m.pos, m.op, m.price, m.size,
                                  m.exchange, m.isSmartDepth);

            } else if constexpr (std::is_same_v<T, MsgScanItem>) {
                if (onScanItem) onScanItem(m.reqId, m.result);

            } else if constexpr (std::is_same_v<T, MsgScanEnd>) {
                if (onScanEnd) onScanEnd(m.reqId);

            } else if constexpr (std::is_same_v<T, MsgNews>) {
                if (onNewsItem) onNewsItem(m.ts, m.provider, m.articleId, m.headline);

            } else if constexpr (std::is_same_v<T, MsgError>) {
                if (onError) onError(m.reqId, m.code, m.msg);

            } else if constexpr (std::is_same_v<T, MsgNextOrderId>) {
                if (onNextValidId) onNextValidId(m.orderId);

            } else if constexpr (std::is_same_v<T, MsgOpenOrder>) {
                if (onOpenOrder) onOpenOrder(m.order);

            } else if constexpr (std::is_same_v<T, MsgWhatIf>) {
                if (onWhatIf) onWhatIf(m.result);

            } else if constexpr (std::is_same_v<T, MsgOpenOrderEnd>) {
                if (onOpenOrderEnd) onOpenOrderEnd();

            } else if constexpr (std::is_same_v<T, MsgContractConId>) {
                if (onContractDetailsFull) onContractDetailsFull(m);
                if (onContractConId) onContractConId(m.reqId, m.conId,
                                                     m.description, m.secType,
                                                     m.primaryExch, m.currency);

            } else if constexpr (std::is_same_v<T, MsgMarketRule>) {
                if (onMarketRule) onMarketRule(m.ruleId, m.rule);

            } else if constexpr (std::is_same_v<T, MsgContractDetailsEnd>) {
                if (onContractDetailsEnd) onContractDetailsEnd(m.reqId);

            } else if constexpr (std::is_same_v<T, MsgHistoricalNews>) {
                if (onHistoricalNews)
                    onHistoricalNews(m.reqId, m.ts, m.provider, m.articleId, m.headline);

            } else if constexpr (std::is_same_v<T, MsgHistoricalNewsEnd>) {
                if (onHistoricalNewsEnd) onHistoricalNewsEnd(m.reqId);

            } else if constexpr (std::is_same_v<T, MsgHistoricalTick>) {
                if (onHistoricalTicks)
                    onHistoricalTicks(m.reqId, m.ticks, m.done);

            } else if constexpr (std::is_same_v<T, MsgNewsArticle>) {
                if (onNewsArticle) onNewsArticle(m.reqId, 0, m.text);

            } else if constexpr (std::is_same_v<T, MsgNewsProviders>) {
                if (onNewsProviders) onNewsProviders(m.providers);

            } else if constexpr (std::is_same_v<T, MsgAcctSummary>) {
                if (onAccountSummary) onAccountSummary(m.tag, m.value, m.currency, m.account);

            } else if constexpr (std::is_same_v<T, MsgPnL>) {
                if (onPnL) onPnL(m.reqId, m.daily, m.unrealized, m.realized);

            } else if constexpr (std::is_same_v<T, MsgPnLSingle>) {
                if (onPnLSingle) onPnLSingle(m.reqId, m.daily, m.unrealized, m.realized, m.value);

            } else if constexpr (std::is_same_v<T, MsgSymbolSamples>) {
                if (onSymbolSamples) onSymbolSamples(m.reqId, m.results);

            } else if constexpr (std::is_same_v<T, MsgSecDefOptParams>) {
                if (onSecDefOptParams) onSecDefOptParams(m);

            } else if constexpr (std::is_same_v<T, MsgSecDefOptParamsEnd>) {
                if (onSecDefOptParamsEnd) onSecDefOptParamsEnd(m.reqId);

            } else if constexpr (std::is_same_v<T, MsgTickOptionComputation>) {
                if (onTickOptionComputation) onTickOptionComputation(m);

            } else if constexpr (std::is_same_v<T, MsgTickGeneric>) {
                if (onTickGeneric) onTickGeneric(m.reqId, m.tickType, m.value);

            } else if constexpr (std::is_same_v<T, MsgManagedAccts>) {
                if (onManagedAccounts) onManagedAccounts(m.accounts);

            } else if constexpr (std::is_same_v<T, MsgPositionMulti>) {
                if (onPositionMulti)
                    onPositionMulti(m.reqId, m.account, m.modelCode, m.pos, m.done);

            } else if constexpr (std::is_same_v<T, MsgAccountUpdateMulti>) {
                if (onAccountUpdateMulti)
                    onAccountUpdateMulti(m.reqId, m.account, m.modelCode,
                                         m.key, m.val, m.currency, m.done);

            } else if constexpr (std::is_same_v<T, MsgTickByTick>) {
                if (onTickByTick) {
                    ::core::Tick t;
                    t.price        = m.price;
                    t.size         = m.size;
                    t.timestamp    = m.time;
                    t.isUptick     = m.isUptick;
                    t.isNeutral    = m.isNeutral;
                    t.exchange     = m.exchange;
                    t.specialConds = m.specialConds;
                    onTickByTick(m.reqId, t);
                }

            } else if constexpr (std::is_same_v<T, MsgWshEvent>) {
                if (onWshEvent) onWshEvent(m.reqId, m.data);

            } else if constexpr (std::is_same_v<T, MsgTickReqParams>) {
                if (onTickReqParams) onTickReqParams(m.tickerId, m.bboExchange, m.minTick);

            } else if constexpr (std::is_same_v<T, MsgSmartComponents>) {
                if (onSmartComponents) onSmartComponents(m.reqId, m.routes);

            } else if constexpr (std::is_same_v<T, MsgNewsBulletin>) {
                if (onNewsBulletin) onNewsBulletin(m.msgId, m.msgType, m.message, m.exchange);

            } else if constexpr (std::is_same_v<T, MsgDisplayGroupList>) {
                if (onDisplayGroupList) onDisplayGroupList(m.reqId, m.groups);

            } else if constexpr (std::is_same_v<T, MsgDisplayGroupUpdated>) {
                if (onDisplayGroupUpdated) onDisplayGroupUpdated(m.reqId, m.contractInfo);
            }
        }, msg);

        ++processed;
        // Check clock every 64 messages to amortise the syscall cost.
        if ((processed & 63) == 0 &&
            std::chrono::steady_clock::now() >= deadline) {
            break;
        }
    }

    // Re-queue any messages that were not reached within the time budget.
    if (processed < batch.size()) {
        std::lock_guard<std::mutex> lk(m_queueMutex);
        // Remaining tail of this batch goes to the front so ordering is kept.
        std::vector<IBMessage> remaining(
            std::make_move_iterator(batch.begin() + processed),
            std::make_move_iterator(batch.end()));
        remaining.insert(remaining.end(),
                         std::make_move_iterator(m_queue.begin()),
                         std::make_move_iterator(m_queue.end()));
        m_queue = std::move(remaining);
    }
}

// ============================================================================
// EWrapper callbacks (EReader thread → push into queue)
// ============================================================================

void IBKRClient::connectAck() {
    // Nothing to do; we wait for nextValidId as the "ready" signal
}

void IBKRClient::connectionClosed() {
    m_running.store(false);
    Push(MsgConnection{false, "Connection closed by remote host"});
}

void IBKRClient::nextValidId(OrderId orderId) {
    // nextValidId signals that the connection is fully ready
    const int sv = m_client->EClient::serverVersion();
    if (sv != m_serverVersion.exchange(sv))
        std::fprintf(stderr, "[ib] server version %d (EARLY session orders %s)\n", sv,
                     sv >= UNIFIED_VERSION_EARLY_SESSION ? "supported" : "need a newer Gateway");
    Push(MsgNextOrderId{static_cast<int>(orderId)});
    Push(MsgConnection{true, "Connected"});
}

void IBKRClient::error(int id, long long /*errorTimeMs*/, int errorCode,
                        const std::string& errorString,
                        const std::string& /*advancedOrderRejectJson*/) {
    // Filter pure informational codes (market data farm connection status, etc.)
    // 10148: order already in PendingCancel — duplicate cancel, not a rejection.
    // 10149: cancel attempt on PreSubmitted/Submitted order in transition — same.
    static const int info_codes[] = {
        2100, 2103, 2104, 2105, 2106, 2107, 2108, 2119, 2157, 2158, 10182,
        10148, 10149
    };
    for (int c : info_codes) {
        if (errorCode == c) return;
    }
    // Fatal connection errors
    // 1100 / 1102 only report the IB-server link: the socket is still up, so
    // they go to the UI as ordinary errors. 1101 (data lost) and 1300 (port
    // changed) end the connection so the reconnect path re-subscribes everything.
    const ConnectivityAction act = ConnectivityActionFor(errorCode);
    if (act == ConnectivityAction::Resubscribe || act == ConnectivityAction::Reconnect ||
        (id == -1 && errorCode >= 500 && errorCode < 600)) {
        Push(MsgConnection{false, errorString});
        return;
    }
    Push(MsgError{id, errorCode, errorString});
}

// ── Market data ────────────────────────────────────────────────────────────

void IBKRClient::marketDataType(TickerId /*reqId*/, int /*marketDataType*/) {
    // No-op: IB fires this once per subscribed ticker. The app doesn't act on
    // the reported type, so logging it here just floods stderr on a busy desk.
}

void IBKRClient::tickPrice(TickerId tickerId, ::TickType field, double price,
                            const TickAttrib& /*attrib*/) {
    Push(MsgTickPrice{static_cast<int>(tickerId), static_cast<int>(field), price});
}

void IBKRClient::tickSize(TickerId tickerId, ::TickType field, Decimal size) {
    Push(MsgTickSize{static_cast<int>(tickerId),
                     static_cast<int>(field),
                     DecimalFunctions::decimalToDouble(size)});
}

void IBKRClient::tickString(TickerId tickerId, ::TickType field,
                            const std::string& value) {
    // Field 47 = fundamental ratios (generic tick 258). Others (e.g. 45
    // last-timestamp, 48 RTVolume) also arrive here; consumers filter by field.
    Push(MsgTickString{static_cast<int>(tickerId),
                       static_cast<int>(field), value});
}

// ── Market depth ───────────────────────────────────────────────────────────

void IBKRClient::updateMktDepth(TickerId id, int position, int operation,
                                 int side, double price, Decimal size) {
    Push(MsgDepth{static_cast<int>(id),
                  side == 1,  // 1=bid, 0=ask
                  position, operation,
                  price,
                  DecimalFunctions::decimalToDouble(size),
                  "",     // exchange (empty = SMART aggregated)
                  false}); // isSmartDepth = false — L1 aggregated depth
}

void IBKRClient::updateMktDepthL2(TickerId id, int position,
                                   const std::string& marketMaker,
                                   int operation, int side, double price,
                                   Decimal size, bool isSmartDepth) {
    Push(MsgDepth{static_cast<int>(id),
                  side == 1,
                  position, operation,
                  price,
                  DecimalFunctions::decimalToDouble(size),
                  marketMaker,
                  isSmartDepth});
}

// ── Historical data ────────────────────────────────────────────────────────

void IBKRClient::historicalData(TickerId reqId, const ::Bar& bar) {
    ::core::Bar b;
    b.timestamp = static_cast<double>(ParseIBTime(bar.time));
    b.open      = bar.open;
    b.high      = bar.high;
    b.low       = bar.low;
    b.close     = bar.close;
    b.volume    = DecimalFunctions::decimalToDouble(bar.volume);
    Push(MsgBar{static_cast<int>(reqId), b, false, false});
}

void IBKRClient::historicalDataEnd(int reqId, const std::string& /*startDate*/,
                                    const std::string& /*endDate*/) {
    Push(MsgBar{reqId, {}, true, false});  // sentinel: done=true, not a live bar
}

void IBKRClient::historicalDataUpdate(TickerId reqId, const ::Bar& bar) {
    // Live bar: forming bar update — push with isLive=true so chart updates in place
    ::core::Bar b;
    b.timestamp = static_cast<double>(ParseIBTime(bar.time));
    b.open      = bar.open;
    b.high      = bar.high;
    b.low       = bar.low;
    b.close     = bar.close;
    b.volume    = DecimalFunctions::decimalToDouble(bar.volume);
    Push(MsgBar{static_cast<int>(reqId), b, false, true});
}

// ── Account / Portfolio ────────────────────────────────────────────────────

void IBKRClient::updateAccountValue(const std::string& key,
                                     const std::string& val,
                                     const std::string& currency,
                                     const std::string& accountName) {
    Push(MsgAccountVal{key, val, currency, accountName});
}

void IBKRClient::updatePortfolio(const Contract& contract, Decimal position,
                                  double marketPrice, double marketValue,
                                  double averageCost, double unrealizedPNL,
                                  double realizedPNL,
                                  const std::string& accountName) {
    ::core::Position pos;
    pos.account       = accountName;
    pos.symbol        = contract.symbol;
    pos.assetClass    = contract.secType;
    pos.exchange      = contract.exchange;
    pos.currency      = contract.currency;
    pos.conId         = contract.conId;
    // Options, futures and futures options carry their expiry, size and
    // local symbol (a future's "ESZ6" names its month; see FuturesContractSymbol).
    if (contract.secType == "OPT" || contract.secType == "FOP" || contract.secType == "FUT") {
        if (contract.secType != "FUT") {
            pos.strike = contract.strike;
            pos.right  = contract.right;
        }
        pos.expiry       = contract.lastTradeDateOrContractMonth;
        pos.multiplier   = contract.multiplier;
        pos.localSymbol  = contract.localSymbol;
        pos.tradingClass = contract.tradingClass;
    }
    pos.quantity      = DecimalFunctions::decimalToDouble(position);
    pos.avgCost       = averageCost;
    pos.marketPrice   = marketPrice;
    pos.marketValue   = marketValue;
    pos.priced        = true;
    pos.unrealizedPnL = unrealizedPNL;
    pos.realizedPnL   = realizedPNL;
    pos.costBasis     = pos.quantity * averageCost;
    // P&L% from the P&L IB already gives us, not (mktPrice - avgCost)/avgCost:
    // for options IB's averageCost is per contract (premium × multiplier) while
    // marketPrice is per share, so that ratio was nonsense. This form is right
    // for stocks and options alike.
    if (std::fabs(pos.costBasis) > 1e-9)
        pos.unrealizedPct = unrealizedPNL / std::fabs(pos.costBasis) * 100.0;
    Push(MsgPortfolio{pos});
}

// ── Positions ──────────────────────────────────────────────────────────────

void IBKRClient::position(const std::string& account,
                           const Contract& contract,
                           Decimal pos, double avgCost) {
    ::core::Position p;
    p.account    = account;
    p.symbol     = contract.symbol;
    p.assetClass = contract.secType;
    p.exchange   = contract.exchange;
    p.currency   = contract.currency;
    p.conId      = contract.conId;
    // Options, futures and futures options carry their expiry, size and
    // local symbol (a future's "ESZ6" names its month; see FuturesContractSymbol).
    if (contract.secType == "OPT" || contract.secType == "FOP" || contract.secType == "FUT") {
        if (contract.secType != "FUT") {
            p.strike = contract.strike;
            p.right  = contract.right;
        }
        p.expiry       = contract.lastTradeDateOrContractMonth;
        p.multiplier   = contract.multiplier;
        p.localSymbol  = contract.localSymbol;
        p.tradingClass = contract.tradingClass;
    }
    p.quantity   = DecimalFunctions::decimalToDouble(pos);
    p.avgCost    = avgCost;
    Push(MsgPosition{p, false});
}

void IBKRClient::positionEnd() {
    Push(MsgPosition{{}, true});
}

// ── Managed accounts / multi-account ──────────────────────────────────────

void IBKRClient::managedAccounts(const std::string& accountsList) {
    std::vector<std::string> accts;
    std::istringstream ss(accountsList);
    std::string tok;
    while (std::getline(ss, tok, ',')) {
        // trim whitespace
        tok.erase(0, tok.find_first_not_of(" \t"));
        tok.erase(tok.find_last_not_of(" \t") + 1);
        if (!tok.empty()) accts.push_back(tok);
    }
    Push(MsgManagedAccts{std::move(accts)});
}

void IBKRClient::positionMulti(int reqId, const std::string& account,
                                const std::string& modelCode,
                                const Contract& contract,
                                Decimal pos, double avgCost) {
    ::core::Position p;
    p.symbol     = contract.symbol;
    p.assetClass = contract.secType;
    p.exchange   = contract.exchange;
    p.currency   = contract.currency;
    p.conId      = contract.conId;
    p.quantity   = DecimalFunctions::decimalToDouble(pos);
    p.avgCost    = avgCost;
    Push(MsgPositionMulti{reqId, account, modelCode, p, false});
}

void IBKRClient::positionMultiEnd(int reqId) {
    Push(MsgPositionMulti{reqId, {}, {}, {}, true});
}

void IBKRClient::accountUpdateMulti(int reqId, const std::string& account,
                                     const std::string& modelCode,
                                     const std::string& key,
                                     const std::string& value,
                                     const std::string& currency) {
    Push(MsgAccountUpdateMulti{reqId, account, modelCode, key, value, currency, false});
}

void IBKRClient::accountUpdateMultiEnd(int reqId) {
    Push(MsgAccountUpdateMulti{reqId, {}, {}, {}, {}, {}, true});
}

// ── Orders ─────────────────────────────────────────────────────────────────

void IBKRClient::orderStatus(OrderId orderId, const std::string& status,
                              Decimal filled, Decimal /*remaining*/,
                              double avgFillPrice, long long permId,
                              int /*parentId*/, double /*lastFillPrice*/,
                              int /*clientId*/, const std::string& whyHeld,
                              double /*mktCapPrice*/) {
    // Log the RAW IB status + whyHeld — IB parks an order in Pending/PreSubmitted
    // and the reason lives in whyHeld (e.g. "locate", credit/margin check), which
    // we otherwise discard. Essential for diagnosing "sits Pending, no error".
    const int localId = LocalOrderId(orderId, permId);
    char line[200];
    std::snprintf(line, sizeof(line), "[orderStatus %d] status=%s%s%s filled=%.0f",
                  localId, status.c_str(),
                  whyHeld.empty() ? "" : " whyHeld=", whyHeld.c_str(),
                  DecimalFunctions::decimalToDouble(filled));
    if (std::string& last = m_lastOrderStatusLog[localId]; last != line) {
        last = line;
        std::fprintf(stderr, "%s\n", line);
    }
    Push(MsgOrderStatus{
        localId,
        ParseStatus(status),
        DecimalFunctions::decimalToDouble(filled),
        // IB sends "unset" (DBL_MAX) for an order cancelled before any fill.
        avgFillPrice == UNSET_DOUBLE ? 0.0 : avgFillPrice
    });
}

void IBKRClient::execDetails(int reqId, const Contract& contract,
                              const Execution& execution) {
    ::core::Fill fill;
    fill.orderId   = static_cast<int>(execution.orderId);
    fill.execId    = execution.execId;
    fill.account   = execution.acctNumber;
    fill.symbol    = contract.symbol;
    if (contract.secType == "FUT") {   // "/ES 202612", like positions and orders
        const std::string app = FuturesContractSymbol(contract.symbol, contract.localSymbol,
                                                      contract.tradingClass,
                                                      contract.lastTradeDateOrContractMonth);
        if (!app.empty()) fill.symbol = app;
    }
    fill.side      = (execution.side == "BOT") ? ::core::OrderSide::Buy
                                                : ::core::OrderSide::Sell;
    fill.quantity  = DecimalFunctions::decimalToDouble(execution.shares);
    fill.price     = execution.price;
    fill.timestamp = std::time(nullptr);
    if (contract.secType == "OPT") {
        fill.secType = "OPT";
        fill.strike  = contract.strike;
        fill.right   = contract.right;
        fill.expiry  = contract.lastTradeDateOrContractMonth;
    }
    const int filterId = m_filterReqId.load();
    bool fromQuery = (filterId >= 0 && reqId == filterId);
    // IB sends live executions with reqId -1; a reqExecutions reply carries
    // the request's id.
    fill.historical = (reqId >= 0);
    // Cache; commissionAndFeesReport will complete and push it
    std::lock_guard<std::mutex> lk(m_fillsMutex);
    m_pendingFills[fill.execId] = {fill, fromQuery};
}

void IBKRClient::commissionAndFeesReport(const CommissionAndFeesReport& report) {
    std::unique_lock<std::mutex> lk(m_fillsMutex);
    auto it = m_pendingFills.find(report.execId);
    if (it == m_pendingFills.end()) return;  // stale / already handled
    auto [fill, fromQuery] = it->second;
    m_pendingFills.erase(it);
    lk.unlock();

    fill.commission  = report.commissionAndFees;
    fill.realizedPnL = report.realizedPNL;
    Push(MsgFill{fill, fromQuery});
}

// ── Scanner ────────────────────────────────────────────────────────────────

void IBKRClient::scannerData(int reqId, int /*rank*/,
                              const ContractDetails& cd,
                              const std::string& /*distance*/,
                              const std::string& /*benchmark*/,
                              const std::string& /*projection*/,
                              const std::string& /*legsStr*/) {
    ::core::ScanResult r;
    r.symbol   = cd.contract.symbol;
    r.company  = cd.longName;
    r.sector   = cd.industry;
    r.exchange = cd.contract.primaryExchange.empty()
                     ? cd.contract.exchange
                     : cd.contract.primaryExchange;
    // Capture the full contract so main.cpp can re-subscribe market data /
    // history with the correct secType + exchange (Indexes / Futures included).
    r.spec.conId           = cd.contract.conId;
    r.spec.symbol          = cd.contract.symbol;
    r.spec.secType         = cd.contract.secType;
    r.spec.exchange        = cd.contract.exchange;
    r.spec.primaryExchange = cd.contract.primaryExchange;
    r.spec.currency        = cd.contract.currency;
    r.spec.lastTradeDateOrContractMonth = cd.contract.lastTradeDateOrContractMonth;
    r.spec.multiplier      = cd.contract.multiplier;
    Push(MsgScanItem{reqId, r});
}

void IBKRClient::scannerDataEnd(int reqId) {
    Push(MsgScanEnd{reqId});
}

// ── News ───────────────────────────────────────────────────────────────────

void IBKRClient::tickNews(int /*tickerId*/, long long timeStampMs,
                           const std::string& providerCode,
                           const std::string& articleId,
                           const std::string& headline,
                           const std::string& /*extraData*/) {
    // 10.4x API delivers the news timestamp in milliseconds; MsgNews stores
    // epoch seconds (time_t), so convert down.
    Push(MsgNews{static_cast<time_t>(timeStampMs / 1000), providerCode, articleId, headline});
}

// ── Open orders ─────────────────────────────────────────────────────────────

static ::core::OrderSide ParseSide(const std::string& action) {
    return (action == "BUY") ? ::core::OrderSide::Buy : ::core::OrderSide::Sell;
}

static ::core::OrderType ParseOrderType(const std::string& t) {
    if (t == "LMT")           return ::core::OrderType::Limit;
    if (t == "STP")           return ::core::OrderType::Stop;
    if (t == "STP LMT")       return ::core::OrderType::StopLimit;
    if (t == "TRAIL")         return ::core::OrderType::Trail;
    if (t == "TRAIL LIMIT")   return ::core::OrderType::TrailLimit;
    if (t == "MOC")           return ::core::OrderType::MOC;
    if (t == "LOC")           return ::core::OrderType::LOC;
    if (t == "MTL")           return ::core::OrderType::MTL;
    if (t == "MIT")           return ::core::OrderType::MIT;
    if (t == "LIT")           return ::core::OrderType::LIT;
    if (t == "MIDPRICE")      return ::core::OrderType::Midprice;
    if (t == "REL")           return ::core::OrderType::Relative;
    return ::core::OrderType::Market;
}

static ::core::TimeInForce ParseTIF(const std::string& t) {
    if (t == "GTC")       return ::core::TimeInForce::GTC;
    if (t == "IOC")       return ::core::TimeInForce::IOC;
    if (t == "FOK")       return ::core::TimeInForce::FOK;
    if (t == "OVERNIGHT") return ::core::TimeInForce::Overnight;
    if (t == "OPG")       return ::core::TimeInForce::OPG;
    return ::core::TimeInForce::Day;
}

void IBKRClient::openOrder(OrderId orderId, const Contract& c,
                            const ::Order& o, const ::OrderState& s) {
    // A what-if answer: report the margin impact; nothing was placed.
    if (o.whatIf) {
        ::core::WhatIfResult w;
        w.orderId     = static_cast<int>(orderId);
        w.initChange  = ParseMarginAmount(s.initMarginChange);
        w.maintChange = ParseMarginAmount(s.maintMarginChange);
        w.initAfter   = ParseMarginAmount(s.initMarginAfter);
        w.maintAfter  = ParseMarginAmount(s.maintMarginAfter);
        w.equityWithLoanAfter = ParseMarginAmount(s.equityWithLoanAfter);
        w.commission    = ParseMarginAmount(s.commissionAndFees);
        w.minCommission = ParseMarginAmount(s.minCommissionAndFees);
        w.maxCommission = ParseMarginAmount(s.maxCommissionAndFees);
        w.currency = s.marginCurrency.empty() ? s.commissionAndFeesCurrency : s.marginCurrency;
        w.warning  = s.warningText;
        std::fprintf(stderr, "[whatIf %d] reply initChange=%s maintChange=%s comm=%g warn=%s\n",
                     static_cast<int>(orderId), s.initMarginChange.c_str(),
                     s.maintMarginChange.c_str(), w.commission, s.warningText.c_str());
        Push(MsgWhatIf{w});
        return;
    }
    ::core::Order order;
    order.orderId     = LocalOrderId(orderId, o.permId);
    order.external    = order.orderId <= 0;
    order.symbol      = c.symbol;
    order.side        = ParseSide(o.action);
    order.type        = ParseOrderType(o.orderType);
    order.tif         = ParseTIF(o.tif);
    order.quantity    = DecimalFunctions::decimalToDouble(o.totalQuantity);
    order.limitPrice  = (o.lmtPrice  != UNSET_DOUBLE) ? o.lmtPrice  : 0.0;
    
    // In core::Order, we use stopPrice for STP/STPLMT trigger,
    // and auxPrice for others (MIT/LIT/TRAIL/REL).
    double aux = (o.auxPrice != UNSET_DOUBLE) ? o.auxPrice : 0.0;
    order.stopPrice   = aux;
    order.auxPrice    = aux;

    order.trailingPercent = (o.trailingPercent != UNSET_DOUBLE) ? o.trailingPercent : 0.0;
    order.trailStopPrice  = (o.trailStopPrice  != UNSET_DOUBLE) ? o.trailStopPrice  : 0.0;
    order.lmtPriceOffset  = (o.lmtPriceOffset  != UNSET_DOUBLE) ? o.lmtPriceOffset  : 0.0;
    order.outsideRth      = o.outsideRth;
    order.includeEarly    = o.includeEarly;

    // Preserve OCA / parent / routing fields so g_liveOrders stays accurate
    // for in-place modifications. Without these, modifying a bracket STP/TP
    // resends ocaGroup="" and IB rejects with 10327 ("OCA group type
    // revision is not allowed") because dropping group membership counts as
    // a revision.
    order.ocaGroup = o.ocaGroup;
    order.ocaType  = o.ocaType;
    order.parentId = static_cast<int>(o.parentId);
    order.account  = o.account;
    order.exchange = c.exchange;
    order.transmit = o.transmit;

    // A future is named the way the app names it ("/ES 202612", not IB's
    // "ES" - which is a stock ticker), and keeps its conId and exchange so a
    // modify rebuilds exactly this contract.
    if (c.secType == "FUT") {
        const std::string app = FuturesContractSymbol(c.symbol, c.localSymbol,
                                                      c.tradingClass,
                                                      c.lastTradeDateOrContractMonth);
        if (!app.empty()) order.symbol = app;
    }

    // Contract spec so the blotter can label options / combos instead of showing
    // the bare underlying as if it were a stock. Empty secType keeps stock rows
    // unchanged (OptionDisplayLabel returns the plain symbol).
    if (c.secType == "OPT" || c.secType == "BAG" || c.secType == "FUT") {
        order.spec.symbol  = c.symbol;
        order.spec.secType = c.secType;
        if (c.strike != UNSET_DOUBLE) order.spec.strike = c.strike;
        order.spec.right  = c.right;
        order.spec.lastTradeDateOrContractMonth = c.lastTradeDateOrContractMonth;
        order.spec.multiplier = c.multiplier;
        if (c.secType == "FUT") {
            order.spec.conId        = c.conId;
            order.spec.exchange     = c.exchange;
            order.spec.tradingClass = c.tradingClass;
        }
        // IB's own combo description ("received in open order ... for all
        // combos"); the blotter shows it verbatim for BAG rows.
        order.spec.comboLegsDescrip = c.comboLegsDescrip;
        // Copy the actual leg list back, not just the description. Without this,
        // IB's open-order ack overwrites g_liveOrders with a BAG that has no legs,
        // so an in-place modify re-sends a legless BAG and IB rejects it with 321
        // ("Security type 'BAG' requires combo leg details").
        if (c.secType == "BAG" && c.comboLegs) {
            for (const auto& leg : *c.comboLegs) {
                if (!leg) continue;
                ::core::ComboLegSpec cl;
                cl.conId    = leg->conId;
                cl.ratio    = leg->ratio;
                cl.action   = leg->action;
                cl.exchange = leg->exchange;
                order.spec.comboLegs.push_back(std::move(cl));
            }
        }
        // Preserve the non-guaranteed routing flag (echoed by IB) so an in-place
        // modify of a stock+option combo re-sends it rather than reverting to a
        // guaranteed combo IB would reject.
        if (o.smartComboRoutingParams)
            for (const auto& tv : *o.smartComboRoutingParams)
                if (tv && tv->tag == "NonGuaranteed" && tv->value == "1")
                    order.spec.nonGuaranteed = true;
    }

    order.commission  = (s.commissionAndFees != UNSET_DOUBLE) ? s.commissionAndFees : 0.0;
    order.status      = ParseStatus(s.status);
    order.submittedAt = std::time(nullptr);
    order.updatedAt   = std::time(nullptr);
    char line[160];
    std::snprintf(line, sizeof(line), "[openOrder %d%s] secType=%s status=%s legs=%zu",
                  order.orderId, order.external ? " external" : "", c.secType.c_str(),
                  s.status.c_str(), order.spec.comboLegs.size());
    if (std::string& last = m_lastOpenOrderLog[order.orderId]; last != line) {
        last = line;
        std::fprintf(stderr, "%s\n", line);
    }
    Push(MsgOpenOrder{order});
}

void IBKRClient::openOrderEnd() {
    Push(MsgOpenOrderEnd{});
}

// ── Contract details ────────────────────────────────────────────────────────

void IBKRClient::contractDetails(int reqId, const ContractDetails& cd) {
    MsgContractConId m{reqId, cd.contract.conId,
                       cd.longName,
                       cd.contract.secType,
                       cd.contract.primaryExchange,
                       cd.contract.currency};
    m.strike       = cd.contract.strike;
    m.expiry       = cd.contract.lastTradeDateOrContractMonth;
    m.right        = cd.contract.right;
    m.multiplier   = cd.contract.multiplier;
    m.tradingClass = cd.contract.tradingClass;
    m.contractMonth = cd.contractMonth;
    m.localSymbol   = cd.contract.localSymbol;
    m.exchange      = cd.contract.exchange;
    m.minTick       = cd.minTick;
    m.marketRuleIds = cd.marketRuleIds;
    m.validExchanges = cd.validExchanges;
    // An index has no primaryExchange; its listing exchange (CBOE for SPX) is
    // what market-data requests need, so report that instead.
    if (m.secType == "IND" && m.primaryExch.empty()) m.primaryExch = cd.contract.exchange;
    Push(std::move(m));
}

void IBKRClient::contractDetailsEnd(int reqId) {
    Push(MsgContractDetailsEnd{reqId});
}

// ── Historical news ─────────────────────────────────────────────────────────

// IB historical news time format: "2024-01-15 09:30:00.0" or "20240115-09:30:00"
static std::time_t ParseNewsTime(const std::string& s) {
    if (s.empty()) return std::time(nullptr);
    // Try "YYYY-MM-DD HH:MM:SS" style
    std::tm tm{};
    if (std::sscanf(s.c_str(), "%4d-%2d-%2d %2d:%2d:%2d",
                    &tm.tm_year, &tm.tm_mon, &tm.tm_mday,
                    &tm.tm_hour, &tm.tm_min, &tm.tm_sec) >= 3) {
        tm.tm_year -= 1900;
        tm.tm_mon  -= 1;
        // timegm not portable; use mktime + UTC offset trick
        tm.tm_isdst = 0;
        std::time_t local = std::mktime(&tm);
        // mktime interprets as local time; correct to UTC via gmtime round-trip
        std::tm* utcCheck = std::gmtime(&local);
        if (utcCheck) {
            utcCheck->tm_isdst = 0;
            std::time_t utcT = std::mktime(utcCheck);
            return local - (utcT - local);
        }
        return local;
    }
    // Fall back to plain digits (unix timestamp)
    bool digits = true;
    for (char c : s) if (!isdigit((unsigned char)c)) { digits = false; break; }
    if (digits && !s.empty()) return (std::time_t)std::stoll(s);
    return std::time(nullptr);
}

void IBKRClient::historicalNews(int requestId, const std::string& time,
                                 const std::string& providerCode,
                                 const std::string& articleId,
                                 const std::string& headline) {
    Push(MsgHistoricalNews{requestId, ParseNewsTime(time),
                           providerCode, articleId, headline});
}

void IBKRClient::historicalNewsEnd(int requestId, bool /*hasMore*/) {
    Push(MsgHistoricalNewsEnd{requestId});
}

void IBKRClient::historicalTicks(int reqId, const std::vector<::HistoricalTick>& ticks,
                                 bool done) {
    std::vector<core::HistoricalTick> out;
    out.reserve(ticks.size());
    for (const auto& t : ticks) {
        core::HistoricalTick ct;
        ct.type  = core::TickType::Midpoint;
        ct.time  = static_cast<std::time_t>(t.time);
        ct.price = t.price;
        ct.size  = DecimalFunctions::decimalToDouble(t.size);
        out.push_back(ct);
    }
    Push(MsgHistoricalTick{reqId, std::move(out), done});
}

void IBKRClient::historicalTicksBidAsk(int reqId,
                                       const std::vector<::HistoricalTickBidAsk>& ticks,
                                       bool done) {
    std::vector<core::HistoricalTick> out;
    out.reserve(ticks.size());
    for (const auto& t : ticks) {
        core::HistoricalTick ct;
        ct.type     = core::TickType::BidAsk;
        ct.time     = static_cast<std::time_t>(t.time);
        ct.bidPrice = t.priceBid;
        ct.askPrice = t.priceAsk;
        ct.bidSize  = DecimalFunctions::decimalToDouble(t.sizeBid);
        ct.askSize  = DecimalFunctions::decimalToDouble(t.sizeAsk);
        out.push_back(ct);
    }
    Push(MsgHistoricalTick{reqId, std::move(out), done});
}

void IBKRClient::historicalTicksLast(int reqId,
                                     const std::vector<::HistoricalTickLast>& ticks,
                                     bool done) {
    std::vector<core::HistoricalTick> out;
    out.reserve(ticks.size());
    for (const auto& t : ticks) {
        core::HistoricalTick ct;
        ct.type           = core::TickType::Trades;
        ct.time           = static_cast<std::time_t>(t.time);
        ct.price          = t.price;
        ct.size           = DecimalFunctions::decimalToDouble(t.size);
        ct.exchange       = t.exchange;
        ct.specialConds   = t.specialConditions;
        out.push_back(ct);
    }
    Push(MsgHistoricalTick{reqId, std::move(out), done});
}

void IBKRClient::newsArticle(int requestId, int /*articleType*/,
                              const std::string& articleText) {
    Push(MsgNewsArticle{requestId, articleText});
}

void IBKRClient::newsProviders(const std::vector<NewsProvider>& providers) {
    std::vector<std::pair<std::string, std::string>> out;
    out.reserve(providers.size());
    for (const auto& p : providers)
        out.emplace_back(p.providerCode, p.providerName);
    Push(MsgNewsProviders{std::move(out)});
}

// ── Account summary ──────────────────────────────────────────────────────────

void IBKRClient::accountSummary(int /*reqId*/, const std::string& account,
                                 const std::string& tag, const std::string& value,
                                 const std::string& currency) {
    Push(MsgAcctSummary{tag, value, currency, account});
}

void IBKRClient::accountSummaryEnd(int /*reqId*/) {
    // Nothing to do; all data was already pushed item-by-item.
}

// ── Real-time P&L ────────────────────────────────────────────────────────────

void IBKRClient::pnl(int reqId, double dailyPnL, double unrealizedPnL, double realizedPnL) {
    Push(MsgPnL{reqId, dailyPnL, unrealizedPnL, realizedPnL});
}

void IBKRClient::pnlSingle(int reqId, Decimal /*pos*/, double dailyPnL,
                            double unrealizedPnL, double realizedPnL, double value) {
    Push(MsgPnLSingle{reqId, dailyPnL, unrealizedPnL, realizedPnL, value});
}

// ── Tick-by-tick ──────────────────────────────────────────────────────────────

void IBKRClient::tickByTickAllLast(int reqId, int /*tickType*/, long long time,
                                    double price, Decimal size,
                                    const TickAttribLast& /*attrib*/,
                                    const std::string& exchange,
                                    const std::string& specialConditions) {
    MsgTickByTick msg;
    msg.reqId        = reqId;
    msg.price        = price;
    msg.size         = DecimalFunctions::decimalToDouble(size);
    msg.time         = time;
    msg.exchange     = exchange;
    msg.specialConds = specialConditions;

    auto it = m_lastTickPrice.find(reqId);
    if (it == m_lastTickPrice.end() || it->second == 0.0) {
        msg.isNeutral = false;
        msg.isUptick  = true;
    } else {
        msg.isNeutral = (price == it->second);
        msg.isUptick  = (price >= it->second);
    }
    m_lastTickPrice[reqId] = price;
    Push(std::move(msg));
}

void IBKRClient::ReqSmartComponents(int reqId, const std::string& bboExchange) {
    PostSend([=, this]() {
        m_client->reqSmartComponents(reqId, bboExchange);
    });
}

void IBKRClient::ReqNewsBulletins(bool allMsgs) {
    PostSend([=, this]() { m_client->reqNewsBulletins(allMsgs); });
}

void IBKRClient::CancelNewsBulletins() {
    PostSend([this]() { m_client->cancelNewsBulletins(); });
}

void IBKRClient::QueryDisplayGroups(int reqId) {
    PostSend([=, this]() { m_client->queryDisplayGroups(reqId); });
}
void IBKRClient::SubscribeToGroupEvents(int reqId, int groupId) {
    PostSend([=, this]() { m_client->subscribeToGroupEvents(reqId, groupId); });
}
void IBKRClient::UpdateDisplayGroup(int reqId, const std::string& contractInfo) {
    PostSend([ci = contractInfo, reqId, this]() {
        m_client->updateDisplayGroup(reqId, ci);
    });
}
void IBKRClient::UnsubscribeFromGroupEvents(int reqId) {
    PostSend([=, this]() { m_client->unsubscribeFromGroupEvents(reqId); });
}

void IBKRClient::displayGroupList(int reqId, const std::string& groups) {
    Push(MsgDisplayGroupList{reqId, groups});
}
void IBKRClient::displayGroupUpdated(int reqId, const std::string& contractInfo) {
    Push(MsgDisplayGroupUpdated{reqId, contractInfo});
}

void IBKRClient::tickReqParams(int tickerId, double minTick,
                                const std::string& bboExchange,
                                int /*snapshotPermissions*/) {
    // IB can leave minTick out; the decoder then passes its "unset" marker
    // (DBL_MAX), and a price rounded to that tick comes out as 0.
    if (minTick == UNSET_DOUBLE || !std::isfinite(minTick) || minTick < 0.0) minTick = 0.0;
    // Deliver even with an empty bboExchange when minTick is present — the
    // order-modify price ladder wants the contract's real tick.
    if (!bboExchange.empty() || minTick > 0.0)
        Push(MsgTickReqParams{tickerId, bboExchange, minTick});
}

void IBKRClient::smartComponents(int reqId, const SmartComponentsMap& theMap) {
    MsgSmartComponents msg;
    msg.reqId = reqId;
    msg.routes.reserve(theMap.size());
    for (const auto& [bit, tup] : theMap)
        msg.routes.push_back({bit, std::get<0>(tup), std::get<1>(tup)});
    Push(std::move(msg));
}

void IBKRClient::updateNewsBulletin(int msgId, int msgType, const std::string& newsMessage,
                                    const std::string& originExch) {
    Push(MsgNewsBulletin{msgId, msgType, newsMessage, originExch});
}

void IBKRClient::wshMetaData(int /*reqId*/, const std::string& /*dataJson*/) {
    // Meta describes available event types; not needed for chart markers.
}

void IBKRClient::wshEventData(int reqId, const std::string& dataJson) {
    Push(MsgWshEvent{reqId, dataJson});
}

void IBKRClient::securityDefinitionOptionalParameter(
        int reqId, const std::string& exchange, int underlyingConId,
        const std::string& tradingClass, const std::string& multiplier,
        const std::set<std::string>& expirations, const std::set<double>& strikes) {
    MsgSecDefOptParams msg;
    msg.reqId            = reqId;
    msg.exchange         = exchange;
    msg.underlyingConId  = underlyingConId;
    msg.tradingClass     = tradingClass;
    msg.multiplier       = multiplier;
    // std::set already iterates in ascending order, so the vectors come out
    // sorted without an explicit sort.
    msg.expirations.assign(expirations.begin(), expirations.end());
    msg.strikes.assign(strikes.begin(), strikes.end());
    Push(std::move(msg));
}

void IBKRClient::securityDefinitionOptionalParameterEnd(int reqId) {
    Push(MsgSecDefOptParamsEnd{reqId});
}

void IBKRClient::tickOptionComputation(int reqId, ::TickType tickType, int tickAttrib,
                                       double impliedVol, double delta, double optPrice,
                                       double pvDividend, double gamma, double vega,
                                       double theta, double undPrice) {
    // IB reports "no value" as DBL_MAX; hand 0 to the UI instead so callers do
    // not have to special-case it on every field.
    auto norm = [](double v) { return v == DBL_MAX ? 0.0 : v; };
    MsgTickOptionComputation msg;
    msg.reqId      = reqId;
    msg.tickType   = static_cast<int>(tickType);
    msg.tickAttrib = tickAttrib;
    msg.impliedVol = norm(impliedVol);
    msg.delta      = norm(delta);
    msg.optPrice   = norm(optPrice);
    msg.pvDividend = norm(pvDividend);
    msg.gamma      = norm(gamma);
    msg.vega       = norm(vega);
    msg.theta      = norm(theta);
    msg.undPrice   = norm(undPrice);
    Push(std::move(msg));
}

void IBKRClient::tickGeneric(int reqId, ::TickType tickType, double value) {
    Push(MsgTickGeneric{reqId, static_cast<int>(tickType), value});
}

void IBKRClient::symbolSamples(int reqId,
                                const std::vector<ContractDescription>& contractDescriptions) {
    MsgSymbolSamples msg;
    msg.reqId = reqId;
    msg.results.reserve(contractDescriptions.size());
    for (const auto& cd : contractDescriptions) {
        ContractDesc d;
        d.symbol      = cd.contract.symbol;
        d.secType     = cd.contract.secType;
        d.primaryExch = cd.contract.primaryExchange;
        d.currency    = cd.contract.currency;
        msg.results.push_back(std::move(d));
    }
    Push(std::move(msg));
}

} // namespace core::services
