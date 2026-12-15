#pragma once

#include "imgui.h"
#include <functional>
#include <unordered_map>
#include <string>
#include <vector>

#include "core/models/OptionData.h"
#include "core/models/OrderData.h"
#include "core/models/PortfolioData.h"
#include "core/services/OptionChain.h"
#include "core/services/OptionStrategy.h"   // LegEffect
#include <unordered_set>

#include "ui/SymbolSearch.h"
#include "ui/BracketChildForm.h"
#include "ui/windows/StrategyAnalysisWindow.h"

namespace core::services { struct StateBlock; }

namespace ui {

// ============================================================================
// OptionsChainWindow — expirations x strikes for one underlying
//
// Singleton (one per app). Deliberately not multi-instance: every open chain
// costs market-data lines, and the window is a lookup surface rather than
// something you tile.
//
// Layout is the conventional mirrored chain — Calls | Strike | Puts — one row
// per strike of the selected expiration, with the ATM strike highlighted.
//
// reqId layout (see architecture.md):
//   21000        — reqSecDefOptParams (cancel-before-reissue)
//   21001–21099  — option reqContractDetails (leg conId resolution)
//   22000–22999  — option market-data rotating pool
// ============================================================================
class OptionsChainWindow {
public:
    static constexpr int kSecDefReqId     = 21000;  // reqSecDefOptParams
    static constexpr int kUnderlyingCdId  = 21001;  // underlying reqContractDetails
    static constexpr int kUnderlyingMktId = 21002;  // underlying quote (ATM / expected move)
    static constexpr int kStrikeEnumReqId = 21003;  // per-expiry strike enumeration
    // Daily implied-volatility history (1 year) for IV Rank / percentile. The
    // id rotates through 21004-21009 on each request so bars still arriving
    // for the previous symbol land on an id the window no longer accepts.
    static constexpr int kIvHistReqBase   = 21004;
    static constexpr int kIvHistReqCount  = 6;
    // Combo-leg conId resolution: one reqId per staged leg, kLegConIdBase + legIdx.
    static constexpr int kMaxLegs         = 6;      // Phase A cap (iron condor / fly / condor)
    static constexpr int kLegConIdBase    = 21010;  // .. 21015 (kMaxLegs legs)

    OptionsChainWindow();

    bool  Render();
    bool& open() { return m_open; }

    // ── Symbol / group ──────────────────────────────────────────────────────
    // `secTypeHint` ("IND") comes from a recent-symbols pick; otherwise the
    // type is detected from the symbol search / the known-index list.
    void               SetSymbol(const std::string& sym, const std::string& secTypeHint = {});
    const std::string& symbol() const { return m_symbol; }
    const std::string& underlyingSecType() const { return m_underlyingSecType; }
    // A symbol from the window's sync group: adopt it and load its chain, as
    // typing it does — now when the window is open, else when it next opens.
    void               SetGroupSymbol(const std::string& sym);
    void setGroupId(int id) { m_groupId = id; }
    [[nodiscard]] int  groupId() const { return m_groupId; }

    // ── Data in (routed from main.cpp) ──────────────────────────────────────
    // Underlying conId resolved via reqContractDetails — needed before the
    // chain definition can be requested at all.
    void OnUnderlyingConId(int conId);
    // After a reconnect: the option quote subscriptions died with the old client.
    // Drop them without cancelling; the normal sync re-subscribes the visible
    // rows. Returns true when a chain is loaded (the caller re-opens the
    // underlying quote).
    bool ResetQuotesAfterReconnect();
    // Is this market-data reqId still held by one of the chain's quotes? (The
    // rotating pool skips such ids when it wraps.)
    bool optionReqIdInUse(int reqId) const { return m_reqIdToQuote.count(reqId) > 0; }
    // Plain-parameter form on purpose: UI windows must not include
    // IBKRClient.h (see architecture.md "UI never calls IB API directly").
    // main.cpp adapts MsgSecDefOptParams into this call.
    void OnSecDefOptParams(int reqId, const std::string& tradingClass,
                           const std::string& multiplier, int underlyingConId,
                           const std::vector<std::string>& expirations,
                           const std::vector<double>& strikes);
    void OnSecDefOptParamsEnd(int reqId);

    // IB error routing (from main.cpp onError).
    void OnChainError(int code, const std::string& msg);   // reqSecDefOptParams
    // IV history (reqIds kIvHistReqBase..+kIvHistReqCount-1): one bar per day,
    // close = that day's 30-day IV; then the end marker; or an error.
    void OnIvHistoryBar(int reqId, double iv);
    void OnIvHistoryEnd(int reqId);
    void OnIvHistoryError(int reqId, int code, const std::string& msg);
    void OnOptionError(int reqId, int code, const std::string& msg); // a subscription
    // A resolved leg conId from the reqContractDetails round-trip (reqIds
    // kLegConIdBase + legIdx), matched to a cart leg by index + (expiry,
    // strike, right).
    void OnLegConId(int reqId, const std::string& expiry, double strike,
                    const std::string& right, long conId);
    // One tradeable strike for `expiry`, from the enumeration request.
    // `tradingClass` is the contract's class; only strikes in the underlying's
    // standard class are kept, so adjusted / non-standard listings (which have
    // greeks but no market — e.g. a 311 strike) are dropped, as on tastytrade.
    void OnStrikeEnum(const std::string& expiry, double strike,
                      const std::string& tradingClass);
    // The enumeration request finished (contractDetailsEnd, ok=true) or IB
    // refused it (ok=false). The expiry's strikes are adopted only here, whole.
    void OnStrikeEnumEnd(bool ok);

    // Live underlying quote (ATM detection, moneyness shading, header strip).
    // field: 1=bid, 2=ask, 4=last, 9=prev close.
    void OnUnderlyingTick(int field, double value);
    // field: 8=volume (cumulative day).
    void OnUnderlyingSize(int field, double value);

    // Option market data, routed by reqId (pool 22000-22999).
    void OnOptionPrice  (int reqId, int field, double price);
    void OnOptionSize   (int reqId, int field, double size);
    void OnOptionGeneric(int reqId, int tickType, double value);
    void OnOptionGreeks (int reqId, int tickType, double impliedVol, double delta,
                         double gamma, double vega, double theta, double undPrice);
    // IB's tickReqParams for an option quote: the contract's min price increment,
    // used to snap ticket prices onto a grid IB accepts (error 110 otherwise).
    void OnOptionMinTick(int reqId, double minTick);

    // Held option positions for the current underlying (Phase 2 qty pills).
    // main.cpp feeds the conId-keyed position set filtered to this symbol; the
    // window keys them by (expiry, strike, right) so each strike row can show a
    // signed green (long) / red (short) qty pill in its ITM gutter. Passing the
    // full snapshot each call (positions that went flat are simply absent) keeps
    // the window's map authoritative without per-leg flat bookkeeping.
    void SetOptionPositions(const std::vector<core::Position>& opts);

    // Roll held legs (Portfolio right-click -> Roll…): stage a combo that
    // closes them and reopens the same legs one expiry out. Switches to the
    // legs' underlying and loads the chain first when needed; the cart fills
    // once the expiries are known. The user adjusts and sends as usual.
    void StageRoll(const std::vector<core::Position>& held);
    // Close held legs (Portfolio right-click -> Close…): stage the opposite
    // trade in the cart, the same way as a roll. Stock legs (covered call /
    // collar) ride along as the cart's stock leg.
    void StageClose(const std::vector<core::Position>& held);

    // Cancel every live option subscription (disconnect / window close / shutdown).
    void CancelAll();

    // ── Callbacks wired by main.cpp ─────────────────────────────────────────
    // Resolve the underlying's conId and start its quote; reqSecDefOptParams
    // cannot be issued without the conId. `secType` is "STK" (stocks / ETFs) or
    // "IND" (cash-settled index — SPX/NDX/VIX/…), so main.cpp resolves the
    // underlying on the right contract type + exchange.
    std::function<void(const std::string& sym,
                       const std::string& secType)>            OnRequestUnderlying;
    // Ask for the underlying's daily implied-volatility history (1 year) on
    // `reqId` (false = not sent); OnCancelIvHistory drops one in flight.
    std::function<bool(int reqId, const std::string& sym,
                       const std::string& secType)>            OnRequestIvHistory;
    std::function<void(int reqId)>                             OnCancelIvHistory;
    // Enumerate the exact tradeable strikes for one (symbol, expiry) via
    // reqContractDetails, so the display and subscriptions use IB's real strike
    // set for that expiry rather than the union across all expirations.
    std::function<void(int reqId, const std::string& sym,
                       const std::string& expiry)>            OnReqOptionStrikes;
    // Resolve a single option leg's conId (reqContractDetails on a full spec),
    // needed to build a BAG combo for a vertical spread. `tradingClass` is the
    // expiry's class (empty for equities; the weekly class, e.g. SPXW, for an
    // index) so a dual-class date (SPX AM + SPXW PM) resolves the right contract.
    std::function<void(int reqId, const core::OptionContractKey& key,
                       const std::string& tradingClass)>     OnReqOptionLegConId;
    // `secType` is the underlying's ("STK" / "IND"); reqSecDefOptParams needs it.
    std::function<void(int reqId, const std::string& sym,
                       const std::string& secType,
                       int underlyingConId)>                  OnReqSecDefOptParams;
    std::function<void(const std::string& pattern)>           OnReqMatchingSymbols;
    std::function<void(const std::string& sym)>               OnBroadcastSymbol;

    // Subscription plumbing. The window decides *what* should be live; main.cpp
    // owns the reqId pool and the IB calls.
    std::function<int()>                                      OnAllocOptionReqId;
    std::function<void(int reqId, const core::OptionContractKey& key,
                       const std::string& tradingClass,
                       const std::string& multiplier)>        OnSubscribeOption;
    std::function<void(int reqId)>                            OnCancelOption;

    // ── Order submission ────────────────────────────────────────────────────
    // main.cpp stamps the account and calls PlaceOrder; the window never
    // touches IB directly.
    std::function<void(const core::Order&)>                   OnOrderSubmit;
    // Bracket submit: the combo/single entry plus 0..2 protective children
    // (Close-At-Profit / Stop-Loss). The window builds every order except
    // orderId / parentId / ocaGroup / transmit / account; main.cpp allocates
    // the ids, links each child to the entry (parentId + a shared OCA group),
    // and transmits the chain (only the last child carries transmit=true, so IB
    // receives the whole bracket atomically). See options-brackets.md §4.
    std::function<void(const core::Order& entry,
                       const std::vector<core::Order>& children)> OnBracketSubmit;

    // ── What-if margin check (confirm popup) ────────────────────────────────
    // Opening the confirm popup asks IB what the order would do to margin
    // (an order sent with whatIf=true — nothing is placed). main.cpp answers
    // with SetWhatIfResult / SetWhatIfError.
    std::function<void(const core::Order& o)> OnWhatIf;

    void SetWhatIfResult(const core::WhatIfResult& r);
    void SetWhatIfError (const std::string& msg);

    // ── Strategy analysis graph ─────────────────────────────────────────────
    // The ticket's "Analysis" button asks main.cpp to open the analysis window.
    std::function<void()>                                     OnShowAnalysis;
    // Snapshot of the staged cart for the analysis graph. `out.valid` is false
    // when no cart is staged. Mirrors RecomputeTicketMetrics's leg/net build so
    // the graph reproduces the ticket's own numbers.
    void BuildAnalysisInput(StrategyAnalysisWindow::Input& out) const;

    // ── State persistence ───────────────────────────────────────────────────
    void SerializeSettings(core::services::StateBlock& b) const;
    void ApplySettings    (const core::services::StateBlock& b);

private:
    void DrawToolbar();
    void DrawUnderlyingStrip();
    void DrawExpiryTabs();
    void DrawChainTable();
    void DrawEmptyState(const char* msg);
    void RequestChain();
    void DrawOrderTicket();
    float kTicketBandHeight() const;
    void DrawConfirmPopup();

    // Recompute the ticket's payoff metrics from the staged legs + limit price.
    void RecomputeTicketMetrics();

    // Days to expiry for m_meta.expirations[idx]; -1 when unparseable.
    int  DaysToExpiry(int idx) const;

    // Strikes currently visible under the range filter, as [lo, hi] indices.
    core::services::StrikeRange VisibleStrikeRange() const;

    // Reconcile live subscriptions against what the table currently shows.
    void SyncSubscriptions();
    // Recompute IVX + expected move from the ATM contracts' implied vol.
    void RecomputeExpectedMove();

    core::OptionQuote*       FindQuote(const core::OptionContractKey& k);
    const core::OptionQuote* FindQuote(const core::OptionContractKey& k) const;
    core::OptionQuote*       QuoteForReqId(int reqId);

    // Held option positions for the current underlying, keyed "expiry|strike|right"
    // (DeadKey format); signed qty (+long / -short). conId + avgCost retained for
    // the hover tooltip now and the close/roll actions in Phase 3.
    struct HeldLeg { double qty = 0.0; double avgCost = 0.0; long conId = 0; };
    std::unordered_map<std::string, HeldLeg> m_positions;
    const HeldLeg* HeldFor(const std::string& expiry, double strike, char right) const;

    bool        m_open   = true;
    int         m_groupId = 1;

    std::string m_symbol;
    char        m_symbolBuf[33] = {};
    SymbolSearchState m_symSearch;
    // Underlying security type: "STK" (stocks / ETFs) or "IND" (cash-settled
    // index). Set by the toolbar STK/IND selector; drives underlying resolution,
    // reqSecDefOptParams underlyingSecType, and (IO-4) whether stock-leg
    // strategies are offered. Persisted as OPT_UNDERLYING_SECTYPE.
    std::string m_underlyingSecType = "STK";
    bool isIndex() const { return m_underlyingSecType == "IND"; }

    int         m_underlyingConId = 0;
    double      m_underlyingPrice = 0.0;

    core::OptionChainMeta m_meta;

    // Authoritative tradeable strikes per expiry (from reqContractDetails).
    // m_meta.strikes is the union across all expirations; this is the exact set
    // for one expiry, which drives display / subscription / ATM once it lands.
    std::unordered_map<std::string, std::vector<double>> m_expiryStrikes;
    // Per-expiry tradingClass to trade (index only). An index expiry can list
    // more than one class (SPX AM-settled monthly + SPXW PM-settled weekly on
    // the same date); we keep every class's strikes for display but pick one
    // class per expiry — the weekly (class != symbol) — for subscriptions and
    // orders, since the AM-settled monthly is untradeable 0DTE. Empty for
    // equities (IB resolves the standard class from symbol+expiry+strike+right).
    std::unordered_map<std::string, std::string> m_expiryClass;
    std::string ClassForExpiry(const std::string& expiry) const;
    std::vector<double> m_activeStrikes;   // strikes for the selected expiry (or union fallback)
    // One enumeration request at a time (they share kStrikeEnumReqId).
    // m_enumRequested = the expiry in flight (empty = none); its strikes gather
    // in m_enumPending and replace the table's list only when the request ends,
    // so the table never shows a half-arrived list. m_enumStale = the chain was
    // reloaded while it was in flight: its replies are dropped.
    std::string         m_enumRequested;
    std::vector<double> m_enumPending;
    bool                m_enumStale = false;
    void RebuildActiveStrikes();
    void MaybeEnumerateStrikes();
    bool        m_loading      = false;   // chain definition in flight
    bool        m_chainLoaded  = false;
    bool        m_loadOnOpen   = false;   // group symbol adopted while closed
    // A group symbol loads its chain this long after it arrives, so clicking
    // through a watchlist sends one load (history, chain definition, quotes)
    // for the symbol you stop on, not one per click. 0 = nothing pending.
    static constexpr double kGroupLoadDelaySec = 0.4;
    double      m_groupLoadAt  = 0.0;     // ImGui::GetTime() deadline
    std::string m_status;                 // one-line status / error text

    int         m_expiryIdx  = 0;         // index into m_meta.expirations
    bool        m_expirySingleRow = false;// false = wrap tabs; true = 1 row + < >
    float       m_expiryScrollReq = 0.0f; // pending horizontal scroll (arrow clicks)
    int         m_strikeRange = 20;       // +/- N strikes around ATM; -1 = all

    // Underlying context strip (sketch: "SPY 450.12 +2.35 (+0.53%) | IVX 18.4%
    // | Expected Move +/-6.85 (1.52%)"). IVX is the underlying's ATM implied
    // vol; expected move is derived from it and days-to-expiry, so both stay
    // zero until option ticks arrive in Task D2.
    double      m_underlyingChange    = 0.0;
    double      m_underlyingChangePct = 0.0;
    double      m_underlyingBid       = 0.0;
    double      m_underlyingAsk       = 0.0;
    double      m_underlyingVol       = 0.0;   // cumulative day volume
    double      m_underlyingPrevClose = 0.0;   // for change computation
    double      m_ivx                 = 0.0;   // fraction, e.g. 0.184
    double      m_expectedMove        = 0.0;   // absolute dollars, 1 sigma
    bool        m_emWeighted          = false; // true = full weighting, false = 0.85 fallback
    // IV Rank / percentile (from a 1-year daily IV history).
    int                     m_ivHistReqId   = 0;     // 0 = no request in flight
    int                     m_ivHistNextSlot = 0;
    std::vector<double>     m_ivHistory;
    core::services::IvStats m_ivStats;
    std::string             m_ivHistNote;            // why there's no IVR, for the tooltip
    void RequestIvHistory();
    void CancelIvHistory();

    // Column visibility. Bid/Ask/Last are always shown; these are the
    // optional ones, mirroring the Scanner's column-toggle pattern.
    // Live quotes for whatever is currently subscribed, plus the reqId index
    // used to route ticks back. Keyed lookups go through FindQuote so the two
    // never drift.
    std::vector<core::OptionQuote>       m_quotes;
    std::unordered_map<int, std::size_t> m_reqIdToQuote;
    // Contract key -> position in m_quotes (O(1) FindQuote). Quotes are only
    // appended (push_back in SyncSubscriptions) or cleared (CancelAll,
    // ResetQuotesAfterReconnect), never erased from the middle, so a stored
    // index stays valid until the clear that empties both together.
    struct QuoteKeyHash {
        std::size_t operator()(const core::OptionContractKey& k) const {
            std::size_t h = std::hash<std::string>{}(k.symbol);
            h = h * 1000003u ^ std::hash<std::string>{}(k.expiry);
            h = h * 1000003u ^ std::hash<double>{}(k.strike);
            h = h * 1000003u ^ (std::size_t)(unsigned char)k.right;
            return h;
        }
    };
    struct QuoteKeyEq {
        bool operator()(const core::OptionContractKey& a,
                        const core::OptionContractKey& b) const {
            return core::services::KeyEqual(a, b);
        }
    };
    std::unordered_map<core::OptionContractKey, std::size_t, QuoteKeyHash, QuoteKeyEq> m_quoteIndex;
    // Bid/ask/greeks ticks only mark the expected move stale; Render() recomputes
    // it once per frame before it is shown.
    bool m_expectedMoveDirty = false;

    // Scroll debounce: a fast flick must not fire hundreds of subscribe/cancel
    // pairs, so the visible set has to settle before we act on it.
    double m_nextSyncAt   = 0.0;
    int    m_subscribedExpiryIdx = -1;   // expiry the live subs belong to

    // Contracts IB rejected (error 200): the flat strikes x flat expiries set
    // contains combos that do not trade, so a rejected key must not be
    // re-requested on the next debounce. Keyed "expiry|strike|right".
    std::unordered_set<std::string> m_deadContracts;
    static std::string DeadKey(const core::OptionContractKey& k);
    int    m_lastVisLo    = -1;
    int    m_lastVisHi    = -1;

    // Strike-index span actually on screen last render pass (respects scroll),
    // so "Strikes: ALL" streams the rows the user scrolled to rather than only
    // the nearest-ATM slice of a long ladder. -1 = nothing captured yet.
    int    m_renderVisLo  = -1;
    int    m_renderVisHi  = -1;

    // Hard ceiling on concurrent option subscriptions, well under the typical
    // 100-line account limit so charts / DOM / watchlists keep working. Sized
    // to hold a tall viewport (~30 strikes × 2 rights) plus the pinned
    // expected-move core without the cap evicting scrolled-to rows.
    static constexpr int kMaxOptionSubs = 72;

    // ── Order ticket — N-leg cart (Phase A: all legs share one expiry) ───────
    // One click on a chain bid/ask cell adds a leg; clicking the same
    // (strike, right, side) again removes it (toggle). 1 leg = single OPT
    // order; ≥2 legs = a BAG combo. Each leg carries its own BUY/SELL + ratio,
    // so straddles/strangles/flies/condors/iron-condors are all just leg sets.
    struct TicketLeg {
        core::OptionContractKey key;
        bool buy   = true;      // BUY / SELL this leg
        int  ratio = 1;         // per-leg ratio: contracts (option) / shares (stock)
        long conId = 0;         // resolved leg conId (0 = pending); combos only
        bool stock = false;     // true = the underlying equity leg (covered call / collar / …)
    };
    std::vector<TicketLeg>  m_legs;                       // the cart
    std::vector<core::Position> m_pendingRoll;            // held legs waiting for the chain
    bool                    m_pendingIsClose = false;     // m_pendingRoll is a close, not a roll
    void StagePending(const std::vector<core::Position>& held, bool close);
    void ApplyPendingRoll();
    bool                    m_ticketActive = false;       // == !m_legs.empty()
    int                     m_ticketQty    = 1;           // combos placed
    double                  m_ticketLimit  = 0.0;         // per-contract (1 leg) or net (combo)
    bool                    m_limitDefaultPending = false; // default limit waits for every leg's quote
    int                     m_ticketTifIdx = 0;           // 0 = DAY, 1 = GTC
    bool                    m_transmitInstantly = false;  // off: always confirm
    bool                    m_showConfirm  = false;
    core::Order             m_pendingOrder;
    std::vector<core::Order> m_pendingChildren;   // staged TP/SL for the confirm path
    void SubmitPending();                         // send m_pending* and clear the cart
    enum class WhatIfState { None, Pending, Done, Failed };
    WhatIfState         m_whatIfState = WhatIfState::None;
    core::WhatIfResult  m_whatIf;
    std::string         m_whatIfError;
    double              m_whatIfAskedAt = 0.0;
    void DrawWhatIf();
    core::services::StrategyMetrics m_ticketMetrics;

    // ── Bracket (Close-At-Profit / Stop-Loss) ────────────────────────────────
    // The TP/SL checkboxes are the "mode": neither ticked -> a plain order,
    // either/both -> a native attached bracket. The enables + $/% modes +
    // percents + stop type + TIFs persist (OPT_BRK_*) so the user's habit
    // ("TP on at 50% GTC on a vertical") returns across restart; the resolved
    // prices re-derive from each entry's net. See options-brackets.md.
    ui::BracketChildState   m_bracket;
    // Build the enabled TP/SL closing children from `entry` (flip direction,
    // apply the resolved prices/TIFs). Empty when neither child is enabled.
    void BuildBracketChildren(const core::Order& entry,
                              std::vector<core::Order>& out) const;

    bool   isCombo() const { return m_legs.size() >= 2; }
    // What this leg does to the held position in its contract (open / add /
    // close / flip); `held` gets the signed held qty. Stock legs: always Open
    // (the chain only sees option positions).
    core::services::LegEffect LegEffectFor(const TicketLeg& L, double* held = nullptr) const;
    // Coloured "open"/"close"… tag after the leg's action, with a tooltip.
    void   DrawLegEffectTag(const TicketLeg& L) const;
    // Add a leg, or toggle it off if the same (strike,right,side) is staged.
    void   AddOrToggleLeg(const core::OptionContractKey& key, bool buy);
    // Replace the cart with a named strategy template, auto-selecting strikes
    // by offset from ATM along the real ladder (see StrategyCatalog in the .cpp).
    // No-op with a status note when the chain / spot / strikes aren't ready.
    void   ApplyTemplate(int tplId);
    // Add / toggle the underlying equity leg (default 100 shares) — turns the
    // cart into a covered call / married put / collar. Uses the resolved
    // underlying conId, so no reqContractDetails round-trip is needed.
    void   AddOrToggleStockLeg(bool buy);
    void   RemoveLeg(int idx);
    // In-place leg adjustment (so a template's strikes can be nudged without a
    // cancel-and-re-add). Strike steps along the real ladder (m_activeStrikes);
    // side flips BUY/SELL; right flips Call/Put. Each re-resolves the leg conId
    // (combos) and recomputes the net limit + metrics. No-op for a stock leg's
    // strike/right.
    void   AdjustLegStrike(int idx, int dir);   // dir = -1 / +1 ladder step
    void   AdjustLegExpiry(int idx, int dir);   // dir = -1 / +1 across m_meta.expirations
    void   ToggleLegSide (int idx);
    void   ToggleLegRight(int idx);
    // True when two or more option legs carry different expiries (calendar /
    // diagonal). The single-expiry payoff metrics are meaningless then.
    bool   cartMultiExpiry() const;
    // Shared tail of any leg edit: re-resolve conIds, reset the default limit,
    // recompute metrics.
    void   AfterLegEdit();
    // (Re-)issue the per-leg conId reqContractDetails round-trips (combos only).
    void   ResolveLegConIds();
    double LegMid(const TicketLeg& L) const;
    // Signed net debit(+)/credit(-) across all legs at their current mids, ×1.
    double NetMid() const;
    // Default the limit to the mid (single leg) / net mid (combo), snapped to
    // the ticket's tick. A ticket should never default to crossing the spread.
    void   ResetDefaultLimit();
    void   ApplyDefaultLimitIfReady();       // price the default once all legs are quoted
    bool   LegQuoted(const TicketLeg& L) const;
    // A single option order carries only a quantity, so a lone option leg's
    // ratio is pinned to 1 — ratios only mean something inside a combo.
    // Otherwise the stats would scale by the ratio while the order does not.
    void   NormalizeSingleLegRatio();
    // Synthetic combo NBBO, signed: net bid (passive) / net ask (marketable).
    // false when a leg is unquoted (no ask). A 0.00 bid counts as a quote.
    bool   NetBidAsk(double& netBid, double& netAsk) const;
    // Min price increment for the current cart at `price` (single leg: its
    // own; combo: the coarsest option leg's) — see core::services::OptionTickAt.
    double TicketTick(double price) const;
    double SnapToTicket(double price) const;
    // Marketable / fat-finger / credit-sign check of `limit` against the cart's
    // current market, and the wrapped warning for it (draws nothing when Ok).
    core::services::LimitCheckResult CheckLimit(double limit) const;
    void   DrawLimitWarning(double limit) const;
    // The cart is a put + call on opposite sides at different strikes (risk
    // reversal / collar): IB drops it through the API with no reply.

    bool m_showLast   = false;
    bool m_showVolume = true;
    bool m_showOi     = true;
    bool m_showIv     = true;
    bool m_showDelta  = true;
    bool m_showGamma  = false;
    bool m_showTheta  = false;
    bool m_showVega   = false;
};

}  // namespace ui
