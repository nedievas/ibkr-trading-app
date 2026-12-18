#include "ui/UiScale.h"
#include "core/services/NumberFormat.h"
#include "core/services/state-io.h"
#include "core/services/OptionStrategy.h"
#include "core/services/IBKRUtils.h"
#include "core/models/MarketData.h"        // BarSession (after-hours guard)
#include "core/models/WindowGroup.h"
#include "PortfolioWindow.h"

#include "imgui.h"
#include "implot.h"

#define _USE_MATH_DEFINES
#include <algorithm>
#include <cstdlib>
#include <cmath>
#include <numeric>
#include <unordered_set>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#include <cctype>
#include <cstring>
#include <ctime>
#include <numeric>
#include <sstream>
#include <iomanip>

namespace ui {

// ============================================================================
// Currency symbol helper — maps IB base-currency code to display prefix
// ============================================================================
static const char* CurrSym(const std::string& bc) {
    if (bc == "USD") return "$";
    if (bc == "EUR") return "\xe2\x82\xac";  // €
    if (bc == "GBP") return "\xc2\xa3";      // £
    if (bc == "JPY") return "\xc2\xa5";      // ¥
    if (bc == "CAD") return "C$";
    if (bc == "AUD") return "A$";
    if (bc == "HKD") return "HK$";
    if (bc == "SGD") return "S$";
    if (bc.empty())  return "$";
    // For any other currency (CHF, MXN, …) use the 3-letter code as prefix
    static thread_local char buf[8];
    std::snprintf(buf, sizeof(buf), "%.3s ", bc.c_str());
    return buf;
}

// ============================================================================
// Constructor
// ============================================================================

PortfolioWindow::PortfolioWindow()
{
    RecalcAccountTotals();
    SortPositions();
}

// ============================================================================
// State persistence
// ============================================================================

// conId-set persistence (PORT_UNGROUP / PORT_LINK) lives in OptionStrategy.h as
// core::services::ParseConIdSets / FormatConIdSets so it can be unit-tested.

void PortfolioWindow::SerializeSettings(core::services::StateBlock& b) const {
    using namespace core::services;
    SetInt(b, "PORT_SORT_COL", (int)m_sortCol);
    SetBool(b, "PORT_SORT_ASC", m_sortAscending);
    // Column visibility / order / widths are persisted by ImGui in imgui.ini
    // (the ##positions table id), so they are no longer stored here.
    if (m_tradeFilterBuf[0]) SetString(b, "PORT_FILTER_SYMBOL", m_tradeFilterBuf);
    SetInt(b, "PORT_GROUP", m_groupId);
    SetBool(b, "PORT_GROUP_STRATEGIES", m_groupStrategies);
    // Ungrouped sets (user-pinned flat) and authoritative combo links (recorded
    // at submit) both persist as conId-sets. Dead legs are pruned only once the
    // positions snapshot is complete — the settings flush runs on the first frame
    // after connect, before IB has delivered positions, and pruning against that
    // empty list used to wipe every set from disk on restart.
    std::string ung = FormatConIdSets(m_ungroupedSets, m_positions, m_positionsLoaded);
    if (!ung.empty()) SetString(b, "PORT_UNGROUP", ung);
    // A link is also kept while its combo order is still working (it's recorded
    // at submit, before the fill), and only pruned once open orders are loaded.
    std::string mrg = FormatConIdSets(m_manualMerges, m_positions, m_positionsLoaded);
    if (!mrg.empty()) SetString(b, "PORT_MERGE", mrg);
    std::string lnk = FormatConIdSets(m_comboLinks, m_positions,
                                      m_positionsLoaded && m_ordersLoaded,
                                      m_workingComboLegs);
    if (!lnk.empty()) SetString(b, "PORT_LINK", lnk);
}

void PortfolioWindow::ApplySettings(const core::services::StateBlock& b) {
    using namespace core::services;
    m_sortCol        = (core::PositionColumn)GetInt(b, "PORT_SORT_COL", (int)m_sortCol, 0, 12);
    m_sortAscending  = GetBool(b, "PORT_SORT_ASC", m_sortAscending);
    // Column visibility / order / widths now live in imgui.ini (see Serialize).
    std::string fs = GetString(b, "PORT_FILTER_SYMBOL", "");
    if (!fs.empty()) { std::strncpy(m_tradeFilterBuf, fs.c_str(), sizeof(m_tradeFilterBuf)-1); }
    m_groupId = GetInt(b, "PORT_GROUP", m_groupId, 1, core::kNumGroups);
    m_groupStrategies = GetBool(b, "PORT_GROUP_STRATEGIES", m_groupStrategies);
    m_ungroupedSets = ParseConIdSets(GetString(b, "PORT_UNGROUP", ""));
    m_comboLinks    = ParseConIdSets(GetString(b, "PORT_LINK", ""));
    m_manualMerges  = ParseConIdSets(GetString(b, "PORT_MERGE", ""));
    SortPositions();
}

void PortfolioWindow::RecordComboLink(const std::vector<long>& conIds) {
    std::vector<long> s = conIds;
    std::sort(s.begin(), s.end());
    s.erase(std::unique(s.begin(), s.end()), s.end());
    if (s.size() < 2) return;
    for (const auto& e : m_comboLinks) if (e == s) return;   // already recorded
    m_comboLinks.push_back(std::move(s));
}

// ============================================================================
// IB Gateway stubs
// ============================================================================

void PortfolioWindow::OnAccountValue(const std::string& key, const std::string& val,
                                     const std::string& currency,
                                     const std::string& /*accountName*/)
{
    double d = std::atof(val.c_str());
    if      (key == "NetLiquidation")      m_account.netLiquidation  = d;
    else if (key == "TotalCashValue")      m_account.totalCashValue  = d;
    else if (key == "BuyingPower")         m_account.buyingPower     = d;
    else if (key == "UnrealizedPnL")       m_account.unrealizedPnL   = d;
    else if (key == "RealizedPnL")         m_account.realizedPnL     = d;
    else if (key == "InitMarginReq")       m_account.initMarginReq   = d;
    else if (key == "MaintMarginReq")      m_account.maintMarginReq  = d;
    else if (key == "ExcessLiquidity")     m_account.excessLiquidity = d;
    // Day P&L — IB sends either the combined key OR the two component keys.
    // "DailyPnL" is the authoritative total; components only accumulate when
    // it is absent (the first one seen resets, the second adds).
    else if (key == "DailyPnL")          m_account.dayPnL  = d;
    else if (key == "UnrealizedDayPnL")  m_account.dayPnL += d;
    else if (key == "RealizedDayPnL")    m_account.dayPnL += d;
    // IB sends key="Currency" twice per account: once with val="<code>" currency="BASE"
    // and once with val="BASE" currency="<code>" — only accept proper 3-letter ISO codes
    // as the value so "BASE" is never stored as the base currency.
    else if (key == "Currency" && val.size() == 3)
        m_account.baseCurrency = val;
    // Fallback: infer from the currency field of any 3-letter non-BASE denomination.
    // SetBaseCurrency() (called from reqAccountSummary) takes priority; this is only
    // used if that call hasn't returned yet.
    if (m_account.baseCurrency.empty() && currency.size() == 3 && currency != "BASE")
        m_account.baseCurrency = currency;
    m_account.updatedAt = std::time(nullptr);
}

void PortfolioWindow::OnPositionUpdate(const core::Position& pos)
{
    // Long name (if already resolved) — IB position feeds carry none, so re-apply
    // the cached value after any p = pos overwrite below.
    auto nameIt = m_companyNames.find(pos.symbol);
    const std::string* cachedName = (nameIt != m_companyNames.end()) ? &nameIt->second : nullptr;

    // Match on the contract, NOT the bare underlying symbol: an option spread has
    // several legs sharing one symbol (e.g. SPY long put + short put), so keying
    // by symbol alone collapses them into one row — the last leg overwrites the
    // rest. conId is unique per contract and populated by both position() and
    // updatePortfolio(); fall back to full option identity if it is ever absent.
    auto sameContract = [](const core::Position& a, const core::Position& b) {
        if (a.conId > 0 && b.conId > 0) return a.conId == b.conId;
        return a.symbol == b.symbol && a.assetClass == b.assetClass &&
               a.strike == b.strike && a.right == b.right && a.expiry == b.expiry;
    };

    for (auto& p : m_positions) {
        if (sameContract(p, pos)) {
            // Retain option identity across feeds: neither position() nor
            // updatePortfolio() is guaranteed to carry strike/right/expiry/
            // localSymbol, and a blank from one feed must not erase a good value
            // from the other, or the row falls back to the bare underlying.
            const double      keepStrike = p.strike;
            const std::string keepRight  = p.right;
            const std::string keepExpiry = p.expiry;
            const std::string keepMult   = p.multiplier;
            const std::string keepLocal  = p.localSymbol;
            if (!pos.priced) {
                // Position snapshot from reqPositions: IB provides qty + avgCost only.
                // Preserve the live market-derived fields that arrived via updatePortfolio
                // so they aren't overwritten with zeros.
                p.quantity  = pos.quantity;
                p.avgCost   = pos.avgCost;
                p.costBasis = p.quantity * p.avgCost;
            } else {
                // Full position update from updatePortfolio: replace everything.
                p = pos;
            }
            if (p.assetClass == "OPT") {
                if (p.strike <= 0.0 && keepStrike > 0.0) p.strike = keepStrike;
                if (p.right.empty())       p.right       = keepRight;
                if (p.expiry.empty())      p.expiry      = keepExpiry;
                if (p.multiplier.empty())  p.multiplier  = keepMult;
                if (p.localSymbol.empty()) p.localSymbol = keepLocal;
            }
            if (cachedName && p.description.empty()) p.description = *cachedName;
            RecalcAccountTotals();
            SortPositions();
            return;
        }
    }
    m_positions.push_back(pos);
    if (cachedName && m_positions.back().description.empty())
        m_positions.back().description = *cachedName;
    RecalcAccountTotals();
    SortPositions();
}

void PortfolioWindow::SetCompanyName(const std::string& symbol, const std::string& name)
{
    if (symbol.empty() || name.empty()) return;
    m_companyNames[symbol] = name;
    for (auto& p : m_positions)
        if (p.symbol == symbol) p.description = name;
}

// IB sends DBL_MAX (~1.7977e308) as the "value not available / not computed
// yet" sentinel on P&L callbacks. Any magnitude this large is never a real
// dollar figure, so treat it (and NaN/Inf) as 0 rather than rendering garbage
// like "+$179769313486...".
static double SanitizePnL(double v)
{
    if (!std::isfinite(v) || std::abs(v) > 1e15) return 0.0;
    return v;
}

void PortfolioWindow::OnPnL(double daily, double unrealized, double realized)
{
    daily      = SanitizePnL(daily);
    unrealized = SanitizePnL(unrealized);
    realized   = SanitizePnL(realized);
    m_account.dayPnL       = daily;
    m_account.unrealizedPnL = unrealized;
    m_account.realizedPnL   = realized;
    double priorNetLiq = m_account.netLiquidation - daily;
    m_account.dayPnLPct = (priorNetLiq > 1e-9) ? (daily / priorNetLiq) * 100.0 : 0.0;
    // Account-wide P&L arrives every few seconds while subscribed — a good
    // intraday cadence for the NAV curve (throttled to ~1/min inside).
    SampleEquity();
}

// Options quote a per-share price but IB reports avgCost per contract (premium ×
// multiplier), so a market value must carry the same multiplier. Stocks: 1.
static double PositionMultiplier(const core::Position& p)
{
    // Futures (/ES 50 a point) and futures options alike.
    if ((p.assetClass == "OPT" || p.assetClass == "FUT" || p.assetClass == "FOP") &&
        !p.multiplier.empty()) {
        const double m = std::atof(p.multiplier.c_str());
        if (m > 0.0) return m;
    }
    return 1.0;
}

void PortfolioWindow::OnPnLSingle(long conId, double daily, double value)
{
    daily = SanitizePnL(daily);
    for (auto& p : m_positions) {
        if (p.conId != conId) continue;
        p.dailyPnL = daily;
        // IB re-sends a position's price only every few minutes
        // (updatePortfolio); this feed carries its market value about once a
        // second, so price, value and unrealized P&L follow it.
        // A future's / futures option's value is points x multiplier.
        const bool   priced = p.assetClass == "STK" || p.assetClass == "OPT" ||
                              p.assetClass == "FUT" || p.assetClass == "FOP";
        const double sized  = p.quantity * PositionMultiplier(p);
        if (priced && std::isfinite(value) && std::abs(value) < 1e15 &&
            std::abs(sized) > 1e-9 && value / sized > 0.0) {
            p.marketPrice   = value / sized;
            p.priced        = true;
            p.marketValue   = value;
            p.costBasis     = p.quantity * p.avgCost;
            p.unrealizedPnL = p.marketValue - p.costBasis;
            p.unrealizedPct = std::abs(p.costBasis) > 1e-9
                              ? (p.unrealizedPnL / std::abs(p.costBasis)) * 100.0
                              : 0.0;
            p.portfolioWeight = m_account.netLiquidation > 1e-9
                                ? std::abs(p.marketValue) / m_account.netLiquidation
                                : 0.0;
        }
        return;
    }
}

void PortfolioWindow::OnTradeExecuted(const core::TradeRecord& trade)
{
    m_trades.insert(m_trades.begin(), trade);
    RecalcPerformanceMetrics();
}

void PortfolioWindow::OnAccountEnd()
{
    // positionEnd: the positions snapshot is complete, so a conId that's absent
    // now really is closed — safe to prune link / ungroup sets on save.
    m_positionsLoaded = true;
    RecalcAccountTotals();
    SortPositions();

    // dayPnLPct = dayPnL as % of prior day's net liq (≈ netLiq - dayPnL)
    double priorNetLiq = m_account.netLiquidation - m_account.dayPnL;
    m_account.dayPnLPct = (priorNetLiq > 1e-9)
                          ? (m_account.dayPnL / priorNetLiq) * 100.0
                          : 0.0;

    // Snapshot equity for the build-forward NAV curve.
    SampleEquity();
}

void PortfolioWindow::ResetAccountData()
{
    m_account     = core::AccountValues{};
    m_positions.clear();
    m_selectedPos = -1;
    m_mergeSel.clear();
    // Positions are empty until the new account's feed arrives; don't prune the
    // link / ungroup sets against that (it would drop the previous account's).
    m_positionsLoaded = false;
    // Note: trade history / equity curve / perf metrics are fill-derived
    // session logs, left intact here — the mid-session switch does not
    // re-fetch executions, so clearing them would leave them empty.
}

// ============================================================================
// Equity (NAV) curve — build-forward, persisted
// ============================================================================

namespace {
// True when two epoch times fall on the same local calendar day.
bool SameLocalDay(std::time_t a, std::time_t b) {
    std::tm ta{}, tb{};
#if defined(_WIN32)
    localtime_s(&ta, &a); localtime_s(&tb, &b);
#else
    localtime_r(&a, &ta); localtime_r(&b, &tb);
#endif
    return ta.tm_year == tb.tm_year && ta.tm_yday == tb.tm_yday;
}
}  // namespace

void PortfolioWindow::SampleEquity()
{
    if (m_account.netLiquidation <= 0.0) return;   // value not known yet
    const std::time_t now = std::time(nullptr);

    core::EquityPoint ep;
    ep.date      = now;
    ep.equity    = m_account.netLiquidation;
    ep.cash      = m_account.totalCashValue;
    ep.positions = m_account.netLiquidation - m_account.totalCashValue;

    // Throttle intraday density to ~1 point/minute. Within the same local day
    // and under the interval since the last point's anchor time, refresh that
    // point's VALUE in place but keep its timestamp — otherwise, advancing the
    // anchor on every sample would slide the gap forward forever and the series
    // would never grow past one point. Once the interval elapses a fresh point
    // appends; a new local day always starts one (freezing the prior close).
    constexpr int kSampleIntervalSec = 60;
    if (!m_equityCurve.empty()) {
        core::EquityPoint& last = m_equityCurve.back();
        if (SameLocalDay(last.date, now) && (now - last.date) < kSampleIntervalSec) {
            const bool changed = std::fabs(last.equity - ep.equity) > 1e-6;
            last.equity    = ep.equity;
            last.cash      = ep.cash;
            last.positions = ep.positions;
            if (changed) m_equityDirty = true;   // avoid rewriting an identical file
            return;
        }
    }
    m_equityCurve.push_back(ep);
    if (m_equityCurve.size() > 20000)
        m_equityCurve.erase(m_equityCurve.begin());
    m_equityDirty = true;
}

std::string PortfolioWindow::EquityCurveFilePath() const
{
    if (m_equityAccount.empty()) return "";
    // Sanitize the account code for a filename (IB codes are alnum, but be safe).
    std::string safe;
    safe.reserve(m_equityAccount.size());
    for (char c : m_equityAccount)
        safe += (std::isalnum((unsigned char)c) ? c : '_');
    return core::services::ConfigFilePath("equity-curve-" + safe + ".csv");
}

void PortfolioWindow::LoadEquityCurve(const std::string& account)
{
    // Account changed on a live (reused) window: persist the old series to its
    // own file first, then start fresh for the new account. When the window was
    // just recreated, m_equityAccount is empty and this is a plain load.
    if (!m_equityAccount.empty() && account != m_equityAccount) {
        SaveEquityCurve();
        m_equityCurve.clear();
    }
    m_equityAccount = account;
    m_equityDirty   = false;

    const std::string path = EquityCurveFilePath();
    if (path.empty()) return;
    bool exists = false;
    const std::string body = core::services::ReadTextFile(path, &exists);
    if (!exists || body.empty()) return;

    std::vector<core::EquityPoint> loaded;
    std::istringstream ss(body);
    std::string line;
    while (std::getline(ss, line)) {
        if (line.empty() || line[0] == '#') continue;
        // epoch,equity,cash,positions
        core::EquityPoint p;
        char* end = nullptr;
        p.date = (std::time_t)std::strtoll(line.c_str(), &end, 10);
        if (!end || *end != ',') continue;
        p.equity = std::strtod(end + 1, &end);          if (!end || *end != ',') continue;
        p.cash   = std::strtod(end + 1, &end);          if (!end || *end != ',') continue;
        p.positions = std::strtod(end + 1, &end);
        if (p.date > 0 && p.equity > 0.0) loaded.push_back(p);
    }
    if (!loaded.empty()) m_equityCurve = std::move(loaded);
    m_equityDirty = false;
}

void PortfolioWindow::SaveEquityCurve()
{
    const std::string path = EquityCurveFilePath();
    if (path.empty()) return;   // no account known yet — nothing to key the file on

    // Consolidate before writing: for local days before today keep only the last
    // point of each day (end-of-day NAV, IB-style), leaving today's intraday
    // points intact. m_equityCurve is chronological, so a pre-today point is the
    // day's close iff the next point is a different day.
    const std::time_t now = std::time(nullptr);
    std::vector<core::EquityPoint> out;
    out.reserve(m_equityCurve.size());
    for (size_t i = 0; i < m_equityCurve.size(); ++i) {
        const core::EquityPoint& p = m_equityCurve[i];
        if (SameLocalDay(p.date, now)) { out.push_back(p); continue; }
        const bool lastOfDay = (i + 1 >= m_equityCurve.size()) ||
                               !SameLocalDay(m_equityCurve[i + 1].date, p.date);
        if (lastOfDay) out.push_back(p);
    }
    // Bound the file: keep the most recent points (daily closes + today).
    constexpr size_t kMaxStored = 3000;
    if (out.size() > kMaxStored) out.erase(out.begin(), out.end() - kMaxStored);
    m_equityCurve = out;   // keep the in-memory series consolidated too

    std::string body = "# epoch,equity,cash,positions\n";
    char buf[128];
    for (const core::EquityPoint& p : m_equityCurve) {
        std::snprintf(buf, sizeof(buf), "%lld,%.2f,%.2f,%.2f\n",
                      (long long)p.date, p.equity, p.cash, p.positions);
        body += buf;
    }
    core::services::AtomicWriteText(path, body);
    m_equityDirty = false;
}

// ============================================================================
// Render
// ============================================================================

bool PortfolioWindow::Render()
{
    if (!m_open) return false;

    ImGui::SetNextWindowSize(ImVec2(1200, 700), ImGuiCond_FirstUseEver);
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoScrollbar |
                             ImGuiWindowFlags_NoScrollWithMouse |
                             ImGuiWindowFlags_NoFocusOnAppearing;

    if (!ImGui::Begin("Portfolio && Account###Portfolio", &m_open, flags)) {
        ImGui::End();
        return m_open;
    }

    DrawSummaryCards();
    ImGui::Separator();
    DrawMainArea();
    ImGui::Separator();
    DrawBottomTabs();

    ImGui::End();
    return m_open;
}

// ============================================================================
// DrawSummaryCards
// ============================================================================

void PortfolioWindow::DrawSummaryCards()
{
    float availW  = ImGui::GetContentRegionAvail().x;
    // Height fits exactly the three text lines (label + 1.18x value + subvalue),
    // the two inter-line spacings, and the child window's top/bottom padding —
    // snug, so there's no empty band above/below the text. (Was over-padded which
    // left a visible gap at the top of each card.)
    float lineH   = ImGui::GetTextLineHeight();
    float cardH   = ImGui::GetStyle().WindowPadding.y * 2.0f
                  + lineH * (1.0f + 1.18f + 1.0f)
                  + ImGui::GetStyle().ItemSpacing.y * 2.0f
                  + em(2);
    float gap     = em(8);
    int   nCards  = 6;
    float cardW   = (availW - gap * (nCards - 1)) / nCards;

    // Precompute display strings
    const char* cs = CurrSym(m_account.baseCurrency);

    char netLiqVal[32], netLiqSub[32];
    std::snprintf(netLiqVal, sizeof(netLiqVal), "%s%s",
                  cs, FmtDollar(m_account.netLiquidation).c_str());
    netLiqSub[0] = '\0';   // subtitle would duplicate the label — omit it

    char cashVal[32], cashSub[32];
    std::snprintf(cashVal, sizeof(cashVal), "%s%s",
                  cs, FmtDollar(m_account.totalCashValue).c_str());
    std::snprintf(cashSub, sizeof(cashSub), "Cash Available");

    char dayPnlVal[32], dayPnlSub[32];
    std::snprintf(dayPnlVal, sizeof(dayPnlVal), "%s%s%s",
                  m_account.dayPnL >= 0 ? "+" : "-",
                  cs, FmtDollar(std::abs(m_account.dayPnL)).c_str());
    std::snprintf(dayPnlSub, sizeof(dayPnlSub), "%.2f%% today",
                  m_account.dayPnLPct);

    char uPnlVal[32], uPnlSub[32];
    std::snprintf(uPnlVal, sizeof(uPnlVal), "%s%s%s",
                  m_account.unrealizedPnL >= 0 ? "+" : "-",
                  cs, FmtDollar(std::abs(m_account.unrealizedPnL)).c_str());
    uPnlSub[0] = '\0';   // subtitle would duplicate the label — omit it

    char rPnlVal[32], rPnlSub[32];
    std::snprintf(rPnlVal, sizeof(rPnlVal), "%s%s%s",
                  m_account.realizedPnL >= 0 ? "+" : "-",
                  cs, FmtDollar(std::abs(m_account.realizedPnL)).c_str());
    rPnlSub[0] = '\0';   // subtitle would duplicate the label — omit it

    char bpVal[32], bpSub[32];
    std::snprintf(bpVal, sizeof(bpVal), "%s%s",
                  cs, FmtDollar(m_account.buyingPower).c_str());
    std::snprintf(bpSub, sizeof(bpSub), "Leverage: %.2fx", m_account.leverage);

    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(gap, 4));

    auto neutral = ImGui::GetStyleColorVec4(ImGuiCol_Text);
    struct Card { const char* label; const char* value; const char* sub; ImVec4 color; };
    Card cards[] = {
        {"Net Liquidation", netLiqVal, netLiqSub, neutral},
        {"Cash",            cashVal,   cashSub,   neutral},
        {"Day P&L",         dayPnlVal, dayPnlSub, PnLColor(m_account.dayPnL)},
        {"Unrealized P&L",  uPnlVal,   uPnlSub,   PnLColor(m_account.unrealizedPnL)},
        {"Realized P&L",    rPnlVal,   rPnlSub,   PnLColor(m_account.realizedPnL)},
        {"Buying Power",    bpVal,     bpSub,     neutral},
    };

    // Responsive: fit as many cards per row as a content-driven minimum width
    // allows, wrapping to more rows on a narrow window so the value / label
    // text isn't clipped (6-across was too tight for currency values + labels
    // like "Net Liquidation").
    float minCardW = em(118);
    int   perRow   = (int)((availW + gap) / (minCardW + gap));   // truncation = floor (positive)
    if (perRow < 1)      perRow = 1;
    if (perRow > nCards) perRow = nCards;
    float wrapCardW = (availW - gap * (perRow - 1)) / perRow;

    for (int i = 0; i < nCards; ++i) {
        if (i % perRow != 0) ImGui::SameLine();
        DrawSummaryCard(cards[i].label, cards[i].value, cards[i].sub, cards[i].color,
                        wrapCardW, cardH);
    }

    ImGui::PopStyleVar();
}

void PortfolioWindow::DrawSummaryCard(const char* label, const char* value,
                                      const char* subvalue, ImVec4 valueColor,
                                      float width, float height)
{
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.10f, 0.10f, 0.13f, 1.f));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 6.f);
    ImGui::BeginChild(label, ImVec2(width, height), true,
                      ImGuiWindowFlags_NoScrollbar);

    // Vertically centre the three text lines (label + big value + subvalue)
    // within the child's *content* region. Centre against GetContentRegionAvail
    // (already excludes the child's WindowPadding) — not the full height, which
    // double-counted the top padding and left a gap above the label.
    const bool hasSub = (subvalue && subvalue[0] != '\0');
    float lineH    = ImGui::GetTextLineHeight();
    float nLines   = hasSub ? (1.0f + 1.18f + 1.0f) : (1.0f + 1.18f);
    float nGaps    = hasSub ? 2.0f : 1.0f;
    float contentH = lineH * nLines + ImGui::GetStyle().ItemSpacing.y * nGaps;
    float avail    = ImGui::GetContentRegionAvail().y;
    float topPad   = std::max(0.0f, (avail - contentH) * 0.5f);
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + topPad);
    (void)height;
    ImGui::TextDisabled("%s", label);

    ImGui::PushStyleColor(ImGuiCol_Text, valueColor);
    ImGui::SetWindowFontScale(1.18f);
    ImGui::Text("%s", value);
    ImGui::SetWindowFontScale(1.0f);
    ImGui::PopStyleColor();

    if (hasSub) ImGui::TextDisabled("%s", subvalue);

    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
}

// ============================================================================
// DrawMainArea  (positions left, charts right)
// ============================================================================

void PortfolioWindow::DrawMainArea()
{
    // Reserve room for the bottom tab strip (Trade History / Performance /
    // Risk & Margin). Enough for the single Risk & Margin metric list (header +
    // 8 rows + tab bar) without leaving a large empty gap below it.
    float totalH  = ImGui::GetContentRegionAvail().y - em(205);
    if (totalH < 120.f) totalH = 120.f;

    float fullW   = ImGui::GetContentRegionAvail().x;
    const float splitterW = 6.f;
    float leftW   = fullW * m_mainSplitRatio;
    float rightW  = fullW - leftW - splitterW;
    if (rightW < 80.f) { rightW = 80.f; leftW = fullW - rightW - splitterW; }

    // Left: positions table
    ImGui::BeginChild("##posLeft", ImVec2(leftW, totalH), false,
                       ImGuiWindowFlags_NoScrollbar);
    DrawPositionsTable();
    ImGui::EndChild();

    // Draggable vertical splitter (same style as the chart sub-plot splitters).
    ImGui::SameLine(0, 0);
    ImVec2 spPos = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##posSplitter", ImVec2(splitterW, totalH),
                           ImGuiButtonFlags_MouseButtonLeft);
    bool spActive = ImGui::IsItemActive();
    if (ImGui::IsItemHovered() || spActive)
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    if (spActive && fullW > 1.f) {
        m_mainSplitRatio += ImGui::GetIO().MouseDelta.x / fullW;
        m_mainSplitRatio = std::clamp(m_mainSplitRatio, 0.30f, 0.80f);
    }
    ImU32 spCol = (spActive || ImGui::IsItemHovered())
                    ? IM_COL32(150, 150, 160, 255) : IM_COL32(70, 70, 80, 255);
    ImGui::GetWindowDrawList()->AddRectFilled(
        ImVec2(spPos.x + splitterW * 0.5f - 1.f, spPos.y),
        ImVec2(spPos.x + splitterW * 0.5f + 1.f, spPos.y + totalH), spCol);

    ImGui::SameLine(0, 0);

    // Right: charts
    ImGui::BeginChild("##chartsRight", ImVec2(rightW, totalH), false,
                       ImGuiWindowFlags_NoScrollbar);
    DrawSideCharts();
    ImGui::EndChild();
}

// ============================================================================
// DrawPositionsTable
// ============================================================================

void PortfolioWindow::DrawPositionsTable()
{
    // Toolbar above table
    core::DrawGroupPicker(m_groupId, "##port_grp");
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Symbol-sync group: clicking a position sends its\n"
                          "symbol to the chart / order book / replay in this group.");
    ImGui::SameLine();
    ImGui::TextUnformatted("Positions");
    ImGui::SameLine();
    // Column show/hide + reorder is handled by ImGui's own column menu
    // (right-click a header or the table body); no manual chooser needed.
    ImGui::Checkbox("Group", &m_groupStrategies);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Group option legs into strategy rows (vertical, calendar,\n"
                          "condor, ...). Off = flat one-row-per-leg list.\n"
                          "Ctrl+click legs or strategy rows to select them, then\n"
                          "right-click -> Group as strategy, or Analyze them together.");
    ImGui::SameLine();
    ImGui::TextDisabled("(%d)", static_cast<int>(m_positions.size()));
    if (!m_mergeSel.empty()) {
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(0.35f, 0.85f, 0.85f, 1.0f),
                           "%d leg%s selected - right-click to group or analyze",
                           (int)m_mergeSel.size(), m_mergeSel.size() == 1 ? "" : "s");
        ImGui::SameLine();
        if (ImGui::SmallButton("Clear##mergesel")) m_mergeSel.clear();
    }

    float tableH = ImGui::GetContentRegionAvail().y;

    // All 13 columns are always set up so ImGui's own column menu (right-click a
    // header or the table body) can show/hide and reorder any of them, persisted
    // per table id in imgui.ini. Default-off columns carry DefaultHide; Symbol is
    // NoHide (it is the row selectable / strategy expander).
    ImGuiTableFlags tflags =
        ImGuiTableFlags_ScrollY      |
        ImGuiTableFlags_RowBg        |
        ImGuiTableFlags_BordersOuter |
        ImGuiTableFlags_BordersV     |
        ImGuiTableFlags_Resizable    |
        ImGuiTableFlags_Reorderable  |
        ImGuiTableFlags_Hideable     |
        ImGuiTableFlags_ContextMenuInBody |
        ImGuiTableFlags_Sortable     |
        ImGuiTableFlags_SizingFixedFit;

    if (!ImGui::BeginTable("##positions", 13, tflags, ImVec2(0, tableH)))
        return;

    // Headers — fixed setup order matching core::PositionColumn (0..12).
    constexpr ImGuiTableColumnFlags kHide = ImGuiTableColumnFlags_DefaultHide;
    ImGui::TableSetupColumn("Symbol",     ImGuiTableColumnFlags_DefaultSort |
                            ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_NoHide, em(72));
    ImGui::TableSetupColumn("Description", ImGuiTableColumnFlags_WidthStretch | kHide);
    ImGui::TableSetupColumn("Qty",        ImGuiTableColumnFlags_WidthFixed, em(60));
    ImGui::TableSetupColumn("Avg Cost",   ImGuiTableColumnFlags_WidthFixed, em(72));
    ImGui::TableSetupColumn("Price",      ImGuiTableColumnFlags_WidthFixed, em(72));
    ImGui::TableSetupColumn("Mkt Value",  ImGuiTableColumnFlags_WidthFixed, em(88));
    ImGui::TableSetupColumn("Cost Basis", ImGuiTableColumnFlags_WidthFixed | kHide, em(88));
    ImGui::TableSetupColumn("Unreal P&L", ImGuiTableColumnFlags_WidthFixed, em(88));
    ImGui::TableSetupColumn("Unreal %",   ImGuiTableColumnFlags_WidthFixed, em(68));
    ImGui::TableSetupColumn("Real P&L",   ImGuiTableColumnFlags_WidthFixed, em(88));
    ImGui::TableSetupColumn("Day P&L",    ImGuiTableColumnFlags_WidthFixed, em(88));
    ImGui::TableSetupColumn("Day Chg%",   ImGuiTableColumnFlags_WidthFixed, em(68));
    ImGui::TableSetupColumn("Weight",     ImGuiTableColumnFlags_WidthFixed, em(58));

    ImGui::TableHeadersRow();

    // Sorting
    if (ImGuiTableSortSpecs* specs = ImGui::TableGetSortSpecs()) {
        if (specs->SpecsDirty && specs->SpecsCount > 0) {
            // Columns are set up in core::PositionColumn order, so ColumnIndex
            // (stable under reorder) is the enum value directly.
            const int ci = specs->Specs[0].ColumnIndex;
            if (ci >= 0 && ci <= (int)core::PositionColumn::Weight)
                m_sortCol = (core::PositionColumn)ci;
            m_sortAscending = (specs->Specs[0].SortDirection == ImGuiSortDirection_Ascending);
            SortPositions();
            specs->SpecsDirty = false;
        }
    }

    // Rows — flat, or grouped into option strategies when m_groupStrategies.
    if (!m_groupStrategies) {
        m_lastGroups.clear();   // no strategy names in the flat list
        for (int i = 0; i < static_cast<int>(m_positions.size()); ++i)
            DrawPositionRow(i);
    } else {
        std::unordered_set<long> ungrouped;
        for (const auto& s : m_ungroupedSets) for (long c : s) ungrouped.insert(c);
        // Authoritative in-app combo links group with certainty (source Actual).
        // Manual merges first: the user's explicit grouping claims its legs
        // before any combo link does.
        std::vector<core::services::ComboLink> links;
        links.reserve(m_manualMerges.size() + m_comboLinks.size());
        for (const auto& s : m_manualMerges)
            links.push_back({ s, core::services::GroupSource::Manual });
        for (const auto& s : m_comboLinks)
            links.push_back({ s, core::services::GroupSource::Actual });
        auto groups = core::services::ClassifyStrategies(m_positions, ungrouped, links);
        // Strategy rows follow the column sort by their totals, interleaved
        // with the single positions (legs inside a group keep the leg sort).
        core::services::SortStrategyGroups(groups, m_positions, m_sortCol, m_sortAscending);
        m_lastGroups.clear();
        for (const auto& g : groups) {
            if (g.legIdx.size() < 2) continue;
            DrawnGroup dg{ core::services::StrategyKindLabel(g.kind), {} };
            for (int li : g.legIdx) dg.conIds.push_back((long)m_positions[li].conId);
            m_lastGroups.push_back(std::move(dg));
        }
        for (const auto& g : groups) {
            // Singles (a lone option or any stock/future/cash) render flat.
            if (g.legIdx.size() == 1) { DrawPositionRow(g.legIdx[0]); continue; }

            // Multi-leg strategy: a parent row with an expander; legs nest under
            // it (the TreeNode's indent shifts each leg's symbol label).
            ImGui::TableNextRow();
            // Every leg Ctrl+click-selected: show the row as selected.
            bool allSel = true;
            for (int li : g.legIdx) {
                const long c = (long)m_positions[li].conId;
                if (c == 0 || !m_mergeSel.count(c)) { allSel = false; break; }
            }
            if (allSel) {
                ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0,
                    ImGui::ColorConvertFloat4ToU32(ImVec4(0.10f,0.42f,0.42f,0.60f)));
            } else if (g.unrealizedPnL != 0.0) {
                float a = std::min(0.18f, (float)(std::abs(g.unrealizedPnL) / 2000.0) * 0.18f);
                ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0,
                    ImGui::ColorConvertFloat4ToU32(g.unrealizedPnL > 0
                        ? ImVec4(0.0f, 0.28f, 0.0f, a) : ImVec4(0.28f, 0.0f, 0.0f, a)));
            }
            ImGui::TableSetColumnIndex(0);
            // Inferred groups (guessed from net positions) get a leading "~" so the
            // user knows the pairing is not authoritative.
            const bool inferred = g.source == core::services::GroupSource::Inferred;
            // The ### identity comes from the legs' conIds, NOT the label: two
            // groups can share a label (e.g. two same-expiry Iron Condors), and a
            // shared ID would merge their open state and — worse — make the
            // right-click Ungroup / Protect menu act on the wrong group's legs.
            const std::string nodeId = std::string(inferred ? "~ " : "") + g.label
                + "###strat_" + core::services::StrategyGroupKey(g, m_positions);
            // A Ctrl+click selects the legs; it shouldn't also expand or
            // collapse the row, so its open state is put back afterwards.
            const ImGuiID nodeImId = ImGui::GetID(nodeId.c_str());
            const bool wasOpen = ImGui::GetStateStorage()->GetInt(nodeImId, 0) != 0;
            const bool open = ImGui::TreeNodeEx(nodeId.c_str(),
                ImGuiTreeNodeFlags_SpanAllColumns | ImGuiTreeNodeFlags_AllowOverlap);
            const bool ctrl = ImGui::GetIO().KeyCtrl;
            if (ctrl && ImGui::IsItemToggledOpen())
                ImGui::GetStateStorage()->SetInt(nodeImId, wasOpen ? 1 : 0);
            if (ctrl && ImGui::IsItemClicked()) {
                // Ctrl+click: add every leg to the selection, or drop them all
                // when they're already selected.
                for (int li : g.legIdx) {
                    const long c = (long)m_positions[li].conId;
                    if (c == 0) continue;
                    if (allSel) m_mergeSel.erase(c);
                    else        m_mergeSel.insert(c);
                }
            }
            if (g.source == core::services::GroupSource::Manual && ImGui::IsItemHovered())
                ImGui::SetTooltip("Grouped by you. Right-click -> Ungroup legs to undo.");
            if (inferred && ImGui::IsItemHovered())
                ImGui::SetTooltip("Inferred from net positions — this pairing is a guess.\n"
                                  "Right-click -> Ungroup if these are separate positions.");
            if (!ctrl && ImGui::IsItemClicked()) {
                m_mergeSel.clear();
                if (OnBroadcastSymbol && !g.underlying.empty()) OnBroadcastSymbol(g.underlying);
            }
            // Right-click -> Ungroup (pin flat) / Protect (attach TP+SL closers).
            if (ImGui::BeginPopupContextItem()) {
                if (ImGui::MenuItem("Ungroup legs")) {
                    std::vector<long> set;
                    for (int li : g.legIdx)
                        if (m_positions[li].conId) set.push_back((long)m_positions[li].conId);
                    // A group the user merged is simply un-merged (its legs go
                    // back to automatic grouping); anything else is pinned flat.
                    const int mi = core::services::FindManualMerge(m_manualMerges, set);
                    if (mi >= 0)            m_manualMerges.erase(m_manualMerges.begin() + mi);
                    else if (!set.empty())  m_ungroupedSets.push_back(std::move(set));
                }
                DrawMergeMenuItems();
                DrawProtectMenuItem(g.legIdx);
                DrawCloseMenuItem(g.legIdx);
                bool hasOpt = false;
                for (int li : g.legIdx) if (m_positions[li].assetClass == "OPT") hasOpt = true;
                if (ImGui::MenuItem("Analyze", nullptr, false, hasOpt && OnAnalyze)) {
                    std::vector<long> ids;
                    for (int li : g.legIdx)
                        if (m_positions[li].conId) ids.push_back((long)m_positions[li].conId);
                    if (!ids.empty()) OnAnalyze(ids, g.label, g.underlying);
                }
                if (hasOpt && ImGui::IsItemHovered())
                    ImGui::SetTooltip("Open the payoff graph for this strategy, measured from its entry cost.");
                DrawRollMenuItem(g.legIdx);
                ImGui::EndPopup();
            }

            // Aggregate columns at fixed setup indices (match core::PositionColumn);
            // hidden columns are skipped by the TableSetColumnIndex guard.
            if (ImGui::TableSetColumnIndex(1))   // Description → strategy kind
                ImGui::TextDisabled("%s", core::services::StrategyKindLabel(g.kind));
            if (ImGui::TableSetColumnIndex(2)) { // Qty = combo count
                if (g.comboQty > 0) ImGui::TextDisabled("%dx", g.comboQty);
                else                ImGui::TextDisabled("--");
            }
            // Net per-combo prices: costBasis / marketValue are signed dollars
            // summed across the legs, so dividing by (multiplier x comboQty)
            // recovers the signed net premium per combo (debit +, credit -) —
            // the same convention as the order ticket's net. Needs an integer
            // comboQty and a leg multiplier; otherwise fall back to "--".
            double comboMult = 0.0;
            for (int li : g.legIdx) {
                const core::Position& lp = m_positions[li];
                if (lp.assetClass == "OPT") {
                    comboMult = lp.multiplier.empty() ? 100.0 : std::atof(lp.multiplier.c_str());
                    break;
                }
            }
            const double comboDenom = comboMult * g.comboQty;
            const bool   haveNet     = g.comboQty > 0 && comboDenom > 0.0;
            if (ImGui::TableSetColumnIndex(3)) {                            // Avg Cost (net)
                if (haveNet) ImGui::Text("%+.2f", g.costBasis / comboDenom);
                else         ImGui::TextDisabled("--");
            }
            if (ImGui::TableSetColumnIndex(4)) {                            // Price (net mark)
                if (haveNet) ImGui::Text("%+.2f", g.marketValue / comboDenom);
                else         ImGui::TextDisabled("--");
            }
            if (ImGui::TableSetColumnIndex(5))                              // Mkt Value
                ImGui::Text("%s%s", CurrSym(m_account.baseCurrency), FmtDollar(g.marketValue).c_str());
            if (ImGui::TableSetColumnIndex(6))                             // Cost Basis
                ImGui::Text("%s%s", CurrSym(m_account.baseCurrency), FmtDollar(g.costBasis).c_str());
            if (ImGui::TableSetColumnIndex(7))                             // Unreal P&L
                ImGui::TextColored(PnLColor(g.unrealizedPnL), "%s%s%s",
                                   g.unrealizedPnL >= 0 ? "+" : "-",
                                   CurrSym(m_account.baseCurrency),
                                   FmtDollar(std::abs(g.unrealizedPnL)).c_str());
            if (ImGui::TableSetColumnIndex(8)) {                           // Unreal %
                const double gpct = std::abs(g.costBasis) > 1e-9
                                  ? g.unrealizedPnL / std::abs(g.costBasis) * 100.0 : 0.0;
                ImGui::TextColored(PnLColor(gpct), "%+.2f%%", gpct);
            }
            if (ImGui::TableSetColumnIndex(9)) ImGui::TextDisabled("--");   // Real P&L
            if (ImGui::TableSetColumnIndex(10)) {                          // Day P&L
                if (g.dailyPnL != 0.0)
                    ImGui::TextColored(PnLColor(g.dailyPnL), "%s%s%s", g.dailyPnL >= 0 ? "+" : "-",
                                       CurrSym(m_account.baseCurrency), FmtDollar(std::abs(g.dailyPnL)).c_str());
                else ImGui::TextDisabled("--");
            }
            if (ImGui::TableSetColumnIndex(11)) ImGui::TextDisabled("--");  // Day Chg%
            if (ImGui::TableSetColumnIndex(12))                            // Weight
                ImGui::Text("%.1f%%", g.portfolioWeight * 100.0);

            if (open) {
                for (int li : g.legIdx) DrawPositionRow(li);
                ImGui::TreePop();
            }
        }
    }

    ImGui::EndTable();

    // ── Protect-position popup (Case B) ───────────────────────────────────────
    // Standalone OCA closers for the held legs — the shared TP/SL widget, with
    // the position's net avg cost as the entry-net reference.
    if (m_protectEntry.spec.secType.empty()) m_protectOpen = false;   // nothing staged
    if (m_protectOpen || ImGui::IsPopupOpen("Protect Position##port_protect")) {
        const core::Order& e = m_protectEntry;
        char summary[128];
        if (e.spec.secType == "BAG")
            std::snprintf(summary, sizeof(summary), "%s combo (%d legs)  Net %+.2f  Qty %.0f",
                          e.symbol.c_str(), (int)e.spec.comboLegs.size(),
                          e.limitPrice, e.quantity);
        else if (e.spec.secType == "STK")
            std::snprintf(summary, sizeof(summary), "%s  %s %.0f sh  cost %.2f",
                          e.symbol.c_str(),
                          e.side == core::OrderSide::Buy ? "long" : "short",
                          e.quantity, e.limitPrice);
        else
            std::snprintf(summary, sizeof(summary), "%s %s %.0f %s  cost %.2f  Qty %.0f",
                          e.symbol.c_str(), e.spec.lastTradeDateOrContractMonth.c_str(),
                          e.spec.strike, e.spec.right.c_str(), e.limitPrice, e.quantity);
        const bool extHours = core::BarSession(std::time(nullptr)) != core::Session::Regular;
        if (ui::DrawBracketAttachPopup("Protect Position##port_protect", m_protectOpen,
                                       "Protect held position", summary, e,
                                       m_protectBracket, extHours, m_protectChildren,
                                       /*costBasisEntry=*/true)) {
            if (OnProtectPosition && !m_protectChildren.empty())
                OnProtectPosition(m_protectChildren);
            m_protectChildren.clear();
            m_protectEntry = core::Order{};
        }
    }
}

std::string PortfolioWindow::MergeBlocker() const {
    if (m_mergeSel.size() < 2) return "Ctrl+click at least two legs to group them.";
    std::string sym;
    bool hasOpt = false;
    for (long c : m_mergeSel) {
        auto it = std::find_if(m_positions.begin(), m_positions.end(),
                               [c](const core::Position& p) { return (long)p.conId == c; });
        if (it == m_positions.end() || it->quantity == 0.0)
            return "A selected leg is no longer held.";
        if (it->assetClass != "OPT" && it->assetClass != "STK")
            return "Only option and stock legs can be grouped.";
        if (it->assetClass == "OPT") hasOpt = true;
        if (sym.empty()) sym = it->symbol;
        else if (it->symbol != sym) return "Selected legs must share one underlying.";
    }
    if (!hasOpt) return "Select at least one option leg.";
    return {};
}

std::string PortfolioWindow::AnalyzeSelectionBlocker() const {
    if (m_mergeSel.empty()) return "Ctrl+click legs or strategy rows to select them.";
    std::string sym;
    bool hasOpt = false;
    for (long c : m_mergeSel) {
        auto it = std::find_if(m_positions.begin(), m_positions.end(),
                               [c](const core::Position& p) { return (long)p.conId == c; });
        if (it == m_positions.end() || it->quantity == 0.0)
            return "A selected leg is no longer held.";
        if (it->assetClass != "OPT" && it->assetClass != "STK")
            return "Only option and stock legs can be analyzed.";
        if (it->assetClass == "OPT") hasOpt = true;
        if (sym.empty()) sym = it->symbol;
        else if (it->symbol != sym)
            return "Selected legs must share one underlying (the graph's price axis).";
    }
    if (!hasOpt) return "Select at least one option leg.";
    return {};
}

std::string PortfolioWindow::SelectionLabel() const {
    std::string sym, parts;
    std::unordered_set<long> covered;
    for (const auto& g : m_lastGroups) {
        bool all = true;
        for (long c : g.conIds)
            if (!m_mergeSel.count(c)) { all = false; break; }
        if (!all) continue;
        covered.insert(g.conIds.begin(), g.conIds.end());
        if (!parts.empty()) parts += " + ";
        parts += g.kind;
    }
    int loose = 0;
    for (long c : m_mergeSel) {
        if (!covered.count(c)) ++loose;
        if (sym.empty())
            for (const auto& p : m_positions)
                if ((long)p.conId == c) { sym = p.symbol; break; }
    }
    if (loose > 0) {
        if (!parts.empty()) parts += " + ";
        parts += std::to_string(loose) + (loose == 1 ? " leg" : " legs");
    }
    char buf[192];
    std::snprintf(buf, sizeof(buf), "%s: %s (%d legs)", sym.c_str(), parts.c_str(),
                  (int)m_mergeSel.size());
    return buf;
}

void PortfolioWindow::AnalyzeSelected() {
    if (!AnalyzeSelectionBlocker().empty() || !OnAnalyze) return;
    std::vector<long> ids(m_mergeSel.begin(), m_mergeSel.end());
    std::sort(ids.begin(), ids.end());
    std::string sym;
    for (const auto& p : m_positions)
        if ((long)p.conId == ids.front()) { sym = p.symbol; break; }
    OnAnalyze(ids, SelectionLabel(), sym);
}

void PortfolioWindow::MergeSelected() {
    if (!MergeBlocker().empty()) return;
    std::vector<long> set(m_mergeSel.begin(), m_mergeSel.end());
    if (core::services::ApplyManualMerge(m_manualMerges, m_ungroupedSets, set))
        m_groupStrategies = true;   // show the result
    m_mergeSel.clear();
}

void PortfolioWindow::DrawRollMenuItem(const std::vector<int>& legIdx) {
    std::string why;
    if (legIdx.size() > 3) why = "Roll supports up to 3 legs (a roll doubles them; 6 legs per combo).";
    for (int li : legIdx)
        if (m_positions[li].assetClass != "OPT") { why = "Roll is for option legs only."; break; }
    if (ImGui::MenuItem("Roll…", nullptr, false, why.empty() && (bool)OnRoll)) {
        std::vector<core::Position> legs;
        for (int li : legIdx) legs.push_back(m_positions[li]);
        OnRoll(legs);
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("%s", why.empty()
            ? "Stage a combo in the Options Chain that closes these legs and reopens\n"
              "them on the next expiry. Adjust strikes / expiry there, then send."
            : why.c_str());
}

void PortfolioWindow::DrawCloseMenuItem(const std::vector<int>& legIdx) {
    std::vector<core::Position> legs;
    for (int li : legIdx) legs.push_back(m_positions[li]);
    const auto plan = core::services::BuildClosePlan(legs);
    if (ImGui::MenuItem("Close…", nullptr, false, plan.ok && (bool)OnClose))
        OnClose(legs);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("%s", plan.ok
            ? "Stage the opposite trade in the Options Chain (buy back shorts,\n"
              "sell out longs) at the net mid. Check the price there, then send."
            : plan.error.c_str());
}

void PortfolioWindow::DrawProtectMenuItem(const std::vector<int>& legIdx) {
    core::Order pe;
    const bool can = BuildProtectEntry(legIdx, pe);
    if (ImGui::MenuItem("Protect (TP / SL)…", nullptr, false, can)) {
        m_protectEntry   = pe;
        m_protectOpen    = true;
        m_protectBracket = ui::BracketChildState{};
        m_protectBracket.tpOn = true;
        if (pe.spec.secType == "STK") {
            // Shares: a stop is the point; percents of the share price.
            m_protectBracket.slOn  = true;
            m_protectBracket.tpPct = 0.10;
            m_protectBracket.slPct = 0.05;
        }
    }
    if (!can && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("Protect is available for a stock position and for all-option strategies.");
}

void PortfolioWindow::DrawMergeMenuItems() {
    if (m_mergeSel.empty()) return;
    ImGui::Separator();
    const std::string why = MergeBlocker();
    char item[64];
    std::snprintf(item, sizeof(item), "Group %d selected legs as strategy",
                  (int)m_mergeSel.size());
    if (ImGui::MenuItem(item, nullptr, false, why.empty())) MergeSelected();
    if (!why.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("%s", why.c_str());
    const std::string whyNot = AnalyzeSelectionBlocker();
    std::snprintf(item, sizeof(item), "Analyze %d selected legs", (int)m_mergeSel.size());
    if (ImGui::MenuItem(item, nullptr, false, whyNot.empty() && (bool)OnAnalyze))
        AnalyzeSelected();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("%s", whyNot.empty()
            ? "Open the payoff graph for the selected legs together,\n"
              "measured from their entry cost. The grouping doesn't change."
            : whyNot.c_str());
    if (ImGui::MenuItem("Clear selection")) m_mergeSel.clear();
}

bool PortfolioWindow::BuildAnalysisInput(const std::vector<long>& conIds, double spot,
                                         const std::string& label,
                                         StrategyAnalysisWindow::Input& out) const {
    out = StrategyAnalysisWindow::Input{};
    std::vector<core::Position> held;
    for (long c : conIds) {
        auto it = std::find_if(m_positions.begin(), m_positions.end(),
                               [c](const core::Position& p) { return (long)p.conId == c; });
        if (it == m_positions.end() || it->quantity == 0.0) return false;
        held.push_back(*it);
    }
    if (held.empty()) return false;

    const std::time_t now = std::time(nullptr);
    std::tm lt{};
#ifdef _WIN32
    localtime_s(&lt, &now);
#else
    localtime_r(&now, &lt);
#endif
    const auto a = core::services::BuildPositionAnalysis(
        held, spot, lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday);
    if (!a.valid) return false;

    out.legs        = a.legs;
    out.strikes     = a.strikes;
    out.netPrice    = a.netPrice;
    out.multiplier  = a.multiplier;
    out.qty         = a.qty;
    out.multiExpiry = a.multiExpiry;
    out.spot        = spot;
    out.symbol      = held.front().symbol;
    out.metrics     = core::services::ComputeStrategyMetrics(a.legs, a.netPrice,
                                                             a.multiplier, spot);
    // "<N legs> · entry 2.09 cr per combo", plus a note until the spot arrives.
    const double perCombo = a.qty > 0 ? a.netPrice / a.qty : a.netPrice;
    char sum[128];
    std::snprintf(sum, sizeof(sum), "%d leg%s · entry %.2f %s%s%s",
                  (int)a.legs.size(), a.legs.size() == 1 ? "" : "s",
                  std::fabs(perCombo), perCombo >= 0.0 ? "db" : "cr",
                  a.qty > 1 ? " per combo" : "",
                  spot > 0.0 ? "" : " · waiting for underlying price");
    out.summary     = sum;
    out.pinnedLabel = label;
    out.valid       = true;
    return true;
}

bool PortfolioWindow::BuildProtectEntry(const std::vector<int>& legIdx,
                                        core::Order& out) const {
    if (legIdx.empty()) return false;
    // A single stock position: closers are plain share orders at its average
    // cost (IB reports a stock's avgCost per share).
    if (legIdx.size() == 1 && legIdx[0] >= 0 && legIdx[0] < (int)m_positions.size()
        && m_positions[legIdx[0]].assetClass == "STK") {
        const core::Position& p = m_positions[legIdx[0]];
        if (p.quantity == 0.0 || p.avgCost <= 0.0) return false;
        out = core::Order{};
        out.type       = core::OrderType::Limit;
        out.exchange   = "SMART";
        out.symbol     = p.symbol;
        out.side       = p.quantity > 0.0 ? core::OrderSide::Buy : core::OrderSide::Sell;
        out.quantity   = std::fabs(p.quantity);
        out.limitPrice = p.avgCost;
        out.spec.symbol   = p.symbol;
        out.spec.secType  = "STK";   // main.cpp sends it through the stock path
        out.spec.currency = p.currency.empty() ? "USD" : p.currency;
        out.spec.multiplier = "1";
        return true;
    }
    // Otherwise all-option strategies only: every leg must be an OPT with a
    // conId + qty.
    for (int li : legIdx) {
        if (li < 0 || li >= (int)m_positions.size()) return false;
        const core::Position& p = m_positions[li];
        if (p.assetClass != "OPT" || p.conId == 0 || p.quantity == 0.0) return false;
    }
    out = core::Order{};
    out.type     = core::OrderType::Limit;
    out.exchange = "SMART";

    if (legIdx.size() == 1) {
        const core::Position& p = m_positions[legIdx[0]];
        const double mult = p.multiplier.empty() ? 100.0 : std::atof(p.multiplier.c_str());
        out.symbol     = p.symbol;
        out.side       = p.quantity >= 0.0 ? core::OrderSide::Buy : core::OrderSide::Sell;
        out.quantity   = std::fabs(p.quantity);
        // IB reports an option's avgCost per contract (premium x multiplier);
        // the ticket net convention is the per-contract premium. (Verified live
        // in OB-9.)
        out.limitPrice = mult > 0.0 ? std::fabs(p.avgCost) / mult : std::fabs(p.avgCost);
        out.spec.symbol   = p.symbol;
        out.spec.secType  = "OPT";
        out.spec.exchange = "SMART";
        out.spec.currency = p.currency.empty() ? "USD" : p.currency;
        out.spec.multiplier = p.multiplier.empty() ? "100" : p.multiplier;
        out.spec.lastTradeDateOrContractMonth = p.expiry;
        out.spec.strike   = p.strike;
        out.spec.right    = p.right;
        return true;
    }

    // Combo: comboQty = gcd of |leg qty|; per-leg ratio relative to it.
    long g = 0;
    for (int li : legIdx) {
        const long q = (long)std::llround(std::fabs(m_positions[li].quantity));
        g = (g == 0) ? q : std::gcd(g, q);
    }
    if (g <= 0) g = 1;
    out.symbol   = m_positions[legIdx[0]].symbol;
    out.side     = core::OrderSide::Buy;   // combos: BUY-the-combo with signed legs
    out.quantity = (double)g;
    out.spec.symbol   = out.symbol;
    out.spec.secType  = "BAG";
    out.spec.exchange = "SMART";
    out.spec.currency = "USD";
    double netSigned = 0.0;
    for (int li : legIdx) {
        const core::Position& p = m_positions[li];
        const double mult = p.multiplier.empty() ? 100.0 : std::atof(p.multiplier.c_str());
        int ratio = (int)std::llround(std::fabs(p.quantity) / (double)g);
        if (ratio < 1) ratio = 1;
        const bool legLong = p.quantity >= 0.0;
        out.spec.comboLegs.push_back({ p.conId, ratio, legLong ? "BUY" : "SELL", "SMART" });
        const double prem = mult > 0.0 ? std::fabs(p.avgCost) / mult : std::fabs(p.avgCost);
        netSigned += (legLong ? 1.0 : -1.0) * ratio * prem;
        if (out.spec.multiplier.empty())
            out.spec.multiplier = p.multiplier.empty() ? "100" : p.multiplier;
    }
    if (out.spec.multiplier.empty()) out.spec.multiplier = "100";
    out.limitPrice = netSigned;   // signed net premium (debit+ / credit-)
    return true;
}

// Renders one position as a full table row (col 0 selectable + value columns).
void PortfolioWindow::DrawPositionRow(int i)
{
    {
        const core::Position& p = m_positions[i];

        ImGui::TableNextRow();

        // Row color based on unrealized P&L
        const bool mergeSel = p.conId != 0 && m_mergeSel.count((long)p.conId);
        if (mergeSel) {
            ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0,
                ImGui::ColorConvertFloat4ToU32(ImVec4(0.10f,0.42f,0.42f,0.60f)));
        } else if (i == m_selectedPos) {
            ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0,
                ImGui::ColorConvertFloat4ToU32(ImVec4(0.20f,0.30f,0.50f,0.55f)));
        } else if (p.unrealizedPnL > 0) {
            float a = std::min(0.18f, (float)(p.unrealizedPnL / 2000.0) * 0.18f);
            ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0,
                ImGui::ColorConvertFloat4ToU32(ImVec4(0.0f, 0.28f, 0.0f, a)));
        } else if (p.unrealizedPnL < 0) {
            float a = std::min(0.18f, (float)(-p.unrealizedPnL / 2000.0) * 0.18f);
            ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0,
                ImGui::ColorConvertFloat4ToU32(ImVec4(0.28f, 0.0f, 0.0f, a)));
        }

        // Symbol (selectable)
        ImGui::TableSetColumnIndex(0);
        ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0.20f,0.30f,0.50f,0.55f));
        bool sel = (i == m_selectedPos);
        // Options show "TSLA Oct16'26 310 Put"; the ###i keeps a stable id so the
        // label text can change without the selectable losing its identity.
        // When a feed omitted the discrete strike/right/expiry (IB doesn't
        // populate them on every position callback), fall back to parsing the
        // OSI local symbol so a single leg never shows the bare underlying.
        std::string lbl =
            core::OptionDisplayLabel(p.symbol, p.expiry, p.strike, p.right);
        if (lbl == p.symbol && p.assetClass == "OPT" && !p.localSymbol.empty()) {
            std::string osi = core::OptionLabelFromLocalSymbol(p.localSymbol);
            if (!osi.empty()) lbl = osi;
        }
        // A future is shown, and sent to the group, the way the app names it
        // ("/ES 202612"): IB's "ES" is a stock ticker.
        const std::string futSym = p.assetClass == "FUT"
            ? core::services::FuturesContractSymbol(p.symbol, p.localSymbol,
                                                    p.tradingClass, p.expiry)
            : std::string();
        if (!futSym.empty()) lbl = futSym;
        char selId[80];
        std::snprintf(selId, sizeof(selId), "%s###possel%d", lbl.c_str(), i);
        if (ImGui::Selectable(selId, sel,
                ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap,
                ImVec2(0,0))) {
            if (ImGui::GetIO().KeyCtrl && p.conId != 0) {
                // Ctrl+click: toggle the leg in the manual-merge selection.
                if (!m_mergeSel.erase((long)p.conId)) m_mergeSel.insert((long)p.conId);
            } else {
                m_mergeSel.clear();
                m_selectedPos = i;
                // Broadcast the underlying to the group so the chart / DOM / replay
                // windows load it (they trade the stock, not the option leg).
                if (OnBroadcastSymbol && !p.symbol.empty())
                    OnBroadcastSymbol(futSym.empty() ? p.symbol : futSym);
            }
        }
        ImGui::PopStyleColor();

        // Row context menu: Protect (option legs) + Re-group (pinned-flat legs).
        if (p.conId != 0) {
            int setIdx = -1;
            for (int si = 0; si < (int)m_ungroupedSets.size(); ++si)
                if (std::find(m_ungroupedSets[si].begin(), m_ungroupedSets[si].end(),
                              (long)p.conId) != m_ungroupedSets[si].end()) { setIdx = si; break; }
            const bool isOpt = (p.assetClass == "OPT");
            const bool isStk = (p.assetClass == "STK");
            if ((setIdx >= 0 || isOpt || isStk || !m_mergeSel.empty())
                && ImGui::BeginPopupContextItem()) {
                if (isOpt || isStk) DrawProtectMenuItem({ i });
                if (isOpt) DrawCloseMenuItem({ i });
                if (isOpt && ImGui::MenuItem("Analyze", nullptr, false, (bool)OnAnalyze))
                    OnAnalyze({ (long)p.conId },
                              core::OptionDisplayLabel(p.symbol, p.expiry, p.strike, p.right),
                              p.symbol);
                if (isOpt) DrawRollMenuItem({ i });
                if (setIdx >= 0 && ImGui::MenuItem("Re-group"))
                    m_ungroupedSets.erase(m_ungroupedSets.begin() + setIdx);
                DrawMergeMenuItems();
                ImGui::EndPopup();
            }
        }

        // Value columns at fixed setup indices (match core::PositionColumn);
        // hidden columns are skipped by the TableSetColumnIndex guard.
        if (ImGui::TableSetColumnIndex(1))                                // Description
            ImGui::TextUnformatted(p.description.c_str());

        if (ImGui::TableSetColumnIndex(2)) {                              // Qty
            ImVec4 qtyC = p.quantity >= 0 ? ImVec4(0.3f,0.9f,0.3f,1.f)
                                          : ImVec4(0.9f,0.3f,0.3f,1.f);
            ImGui::TextColored(qtyC, "%.0f", p.quantity);
        }

        if (ImGui::TableSetColumnIndex(3))                                // Avg Cost
            { const double ac = core::services::AvgCostPerUnit(p); ImGui::Text("%.*f", core::services::PriceDecimals(ac), ac); }

        if (ImGui::TableSetColumnIndex(4)) {                              // Price
            // An option's mark is IB's model price (0.2342); options trade in
            // whole cents at most, so show it to the cent. Stocks under $1 keep
            // their sub-penny digits.
            const bool option = p.assetClass == "OPT" || p.assetClass == "FOP";
            ImGui::Text("%.*f", option ? 2 : core::services::PriceDecimals(p.marketPrice),
                        p.marketPrice);
        }

        if (ImGui::TableSetColumnIndex(5))                                // Market Value
            ImGui::Text("%s%s", CurrSym(m_account.baseCurrency), FmtDollar(p.marketValue).c_str());

        if (ImGui::TableSetColumnIndex(6))                                // Cost Basis
            ImGui::Text("%s%s", CurrSym(m_account.baseCurrency), FmtDollar(p.costBasis).c_str());

        if (ImGui::TableSetColumnIndex(7))                                // Unrealized P&L
            ImGui::TextColored(PnLColor(p.unrealizedPnL), "%s%s%s",
                               p.unrealizedPnL >= 0 ? "+" : "-",
                               CurrSym(m_account.baseCurrency),
                               FmtDollar(std::abs(p.unrealizedPnL)).c_str());

        if (ImGui::TableSetColumnIndex(8))                                // Unrealized %
            ImGui::TextColored(PnLColor(p.unrealizedPct), "%+.2f%%", p.unrealizedPct);

        if (ImGui::TableSetColumnIndex(9))                                // Realized P&L
            ImGui::TextColored(PnLColor(p.realizedPnL), "%s%s%s",
                               p.realizedPnL >= 0 ? "+" : "-",
                               CurrSym(m_account.baseCurrency),
                               FmtDollar(std::abs(p.realizedPnL)).c_str());

        if (ImGui::TableSetColumnIndex(10)) {                             // Daily P&L
            if (p.dailyPnL != 0.0)
                ImGui::TextColored(PnLColor(p.dailyPnL), "%s%s%s",
                                   p.dailyPnL >= 0 ? "+" : "-",
                                   CurrSym(m_account.baseCurrency),
                                   FmtDollar(std::abs(p.dailyPnL)).c_str());
            else
                ImGui::TextDisabled("--");
        }

        if (ImGui::TableSetColumnIndex(11))                               // Day Change %
            ImGui::TextColored(PnLColor(p.dayChangePct), "%+.2f%%", p.dayChangePct);

        if (ImGui::TableSetColumnIndex(12))                               // Weight
            ImGui::Text("%.1f%%", p.portfolioWeight * 100.0);
    }
}

// ============================================================================
// DrawSideCharts
// ============================================================================

void PortfolioWindow::DrawSideCharts()
{
    float totalH = ImGui::GetContentRegionAvail().y;
    float curveH = totalH * 0.55f;
    float donutH = totalH - curveH - 4.f;
    if (donutH < 60.f) donutH = 60.f;

    ImGui::BeginChild("##equityCurve", ImVec2(0, curveH), false,
                       ImGuiWindowFlags_NoScrollbar);
    DrawEquityCurve();
    ImGui::EndChild();

    ImGui::BeginChild("##alloc", ImVec2(0, donutH), false,
                       ImGuiWindowFlags_NoScrollbar);
    DrawAllocationDonut();
    ImGui::EndChild();
}

// ============================================================================
// DrawEquityCurve
// ============================================================================

void PortfolioWindow::DrawEquityCurve()
{
    if (m_equityCurve.empty()) {
        float h = ImGui::GetContentRegionAvail().y;
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + h * 0.4f);
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() +
            (ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize("Equity history builds as account updates arrive").x) * 0.5f);
        ImGui::TextDisabled("Equity history builds as account updates arrive");
        return;
    }

    int n = static_cast<int>(m_equityCurve.size());

    // Build arrays for ImPlot
    std::vector<double> xs(n), equity(n), cash(n), pos(n);
    double yMin = m_equityCurve[0].equity;
    double yMax = m_equityCurve[0].equity;
    for (int i = 0; i < n; ++i) {
        xs[i]     = static_cast<double>(m_equityCurve[i].date);
        equity[i] = m_equityCurve[i].equity;
        cash[i]   = m_equityCurve[i].cash;
        pos[i]    = m_equityCurve[i].positions;
        if (equity[i] < yMin) yMin = equity[i];
        if (equity[i] > yMax) yMax = equity[i];
    }

    // Pad Y axis so a flat line is still visible.
    // Use 10% of the range when there is variance; fall back to 0.1% of the
    // absolute value (minimum $1) when all samples are identical.
    {
        double range = yMax - yMin;
        double pad   = (range > 1e-6) ? range * 0.10 : yMax * 0.001;
        if (pad < 1.0) pad = 1.0;
        yMin -= pad;
        yMax += pad;
    }

    ImPlot::PushStyleVar(ImPlotStyleVar_PlotPadding, ImVec2(6, 6));
    ImPlotFlags     pf  = ImPlotFlags_NoMenus;
    ImPlotAxisFlags xaf = ImPlotAxisFlags_AutoFit;

    float h = ImGui::GetContentRegionAvail().y;
    if (ImPlot::BeginPlot("Equity Curve##ec", ImVec2(-1, h), pf)) {
        ImPlot::SetupAxes("Time", nullptr, xaf, ImPlotAxisFlags_None);
        ImPlot::SetupAxisScale(ImAxis_X1, ImPlotScale_Time);
        ImPlot::SetupAxisFormat(ImAxis_Y1, "$%.0f");
        // Apply the padded range so the curve is visible even when flat
        ImPlot::SetupAxisLimits(ImAxis_Y1, yMin, yMax, ImPlotCond_Always);

        if (n == 1) {
            // Single data point — PlotLine draws nothing with n=1.
            // Show a horizontal reference line at the current equity value
            // so the user sees something meaningful straight after connect.
            double yVal = equity[0];
            ImPlot::SetupAxisLimits(ImAxis_X1,
                xs[0] - 60.0, xs[0] + 60.0, ImPlotCond_Always);

            ImPlot::PushStyleColor(ImPlotCol_Line, ImVec4(0.4f, 0.8f, 1.0f, 0.7f));
            ImPlot::PlotInfLines("##ref", &yVal, 1, ImPlotInfLinesFlags_Horizontal);
            ImPlot::PopStyleColor();

            // Annotate with the equity value
            char lbl[64];
            std::snprintf(lbl, sizeof(lbl), " $%.0f", yVal);
            ImPlot::Annotation(xs[0], yVal, ImVec4(0,0,0,0), ImVec2(4,-8), true, "%s", lbl);

            ImPlot::PushStyleColor(ImPlotCol_Line, ImVec4(0.7f, 0.7f, 0.7f, 0.5f));
            ImPlot::TagY(yVal, ImVec4(0.15f, 0.35f, 0.6f, 1.f), "$%.0f", yVal);
            ImPlot::PopStyleColor();
        } else {
            // NAV line with a faint area fill down to the (padded) axis floor,
            // IB-style. The earlier stacked Positions(0..pos)/Cash(pos..equity)
            // bands were invisible here — the Y-axis auto-fits tightly around the
            // equity value, so anything anchored near $0 fell off-screen while its
            // legend entry still showed. The cash-vs-positions split lives in the
            // allocation donut below; the curve is pure account value over time.
            ImPlot::PushStyleColor(ImPlotCol_Fill, ImVec4(0.4f, 0.8f, 1.0f, 0.12f));
            ImPlot::PlotShaded("##ecfill", xs.data(), equity.data(), n, yMin);
            ImPlot::PopStyleColor();

            ImPlot::PushStyleColor(ImPlotCol_Line, ImVec4(0.4f, 0.8f, 1.0f, 1.0f));
            ImPlot::PushStyleVar(ImPlotStyleVar_LineWeight, 2.0f);
            ImPlot::PlotLine("Total Equity", xs.data(), equity.data(), n);
            ImPlot::PopStyleVar();
            ImPlot::PopStyleColor();
        }

        ImPlot::EndPlot();
    }
    ImPlot::PopStyleVar();
}

// ============================================================================
// DrawAllocationDonut  (ImDrawList-based)
// ============================================================================

void PortfolioWindow::DrawAllocationDonut()
{
    const bool hasCash = m_account.totalCashValue > 1e-9;
    if (!hasCash && m_positions.empty()) return;

    // Small left inset so the heading and pie don't hug the panel edge.
    const float inset = em(10);
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + inset);
    ImGui::TextDisabled("Portfolio Allocation");

    ImVec2 avail    = ImGui::GetContentRegionAvail();
    float  diameter = std::min(avail.x * 0.45f, avail.y - 4.f);
    if (diameter < 20.f) return;
    float  radius = diameter * 0.5f;
    float  innerR = radius * 0.52f;

    ImVec2     canvasPos = ImGui::GetCursorScreenPos();
    ImVec2     center    = {canvasPos.x + radius + inset, canvasPos.y + radius};
    ImDrawList* dl       = ImGui::GetWindowDrawList();

    // ── Colour palette ────────────────────────────────────────────────────────
    // Cash always gets gold; equities cycle through the rest.
    static const ImVec4 kCashColor  = {0.92f, 0.78f, 0.20f, 1.f};
    static const ImVec4 kPalette[]  = {
        {0.26f, 0.63f, 0.96f, 1.f},   // blue
        {0.18f, 0.80f, 0.44f, 1.f},   // green
        {0.91f, 0.30f, 0.24f, 1.f},   // red
        {0.61f, 0.35f, 0.71f, 1.f},   // purple
        {0.17f, 0.76f, 0.76f, 1.f},   // teal
        {0.95f, 0.61f, 0.07f, 1.f},   // orange
        {0.90f, 0.49f, 0.13f, 1.f},   // amber
        {0.45f, 0.47f, 0.51f, 1.f},   // grey
    };
    int nPal = static_cast<int>(std::size(kPalette));

    // ── Build slice list ──────────────────────────────────────────────────────
    struct Slice {
        std::string            label;
        double                 value;   // absolute dollar amount
        ImVec4                 color;
        const core::Position*  pos;     // nullptr for cash slice
    };
    std::vector<Slice> slices;

    // Cash first — label is the base currency code (USD / EUR / …)
    if (hasCash) {
        std::string lbl = m_account.baseCurrency.empty() ? "Cash"
                                                         : m_account.baseCurrency;
        slices.push_back({lbl, m_account.totalCashValue, kCashColor, nullptr});
    }

    // One slice per position, cycling the palette
    for (int i = 0; i < (int)m_positions.size(); ++i) {
        const auto& p = m_positions[i];
        if (std::abs(p.marketValue) < 1e-9) continue;
        slices.push_back({p.symbol, std::abs(p.marketValue),
                          kPalette[i % nPal], &p});
    }

    if (slices.empty()) return;

    double total = 0.0;
    for (auto& s : slices) total += s.value;
    if (total < 1e-9) return;

    // ── Draw segments ─────────────────────────────────────────────────────────
    float  startAngle  = -M_PI * 0.5f;   // 12 o'clock
    int    hoveredIdx  = -1;
    ImVec2 mousePos    = ImGui::GetMousePos();
    float  mx          = mousePos.x - center.x;
    float  my          = mousePos.y - center.y;
    float  mouseDist   = std::sqrt(mx * mx + my * my);
    float  mouseAngle  = std::atan2(my, mx);

    for (int i = 0; i < (int)slices.size(); ++i) {
        float sweep    = (float)(slices[i].value / total * 2.0 * M_PI);
        float endAngle = startAngle + sweep;

        // Hover
        if (mouseDist >= innerR && mouseDist <= radius + 4) {
            float a = mouseAngle, s = startAngle, e = endAngle;
            if (a < s) a += 2.f * M_PI;
            if (e < s) e += 2.f * M_PI;
            if (a >= s && a <= e) hoveredIdx = i;
        }

        float  rOuter = (i == hoveredIdx) ? radius + 5.f : radius;
        ImU32  col    = ImGui::ColorConvertFloat4ToU32(slices[i].color);
        int    kSegs  = std::max(4, (int)(sweep * 20.f));
        float  dA     = sweep / kSegs;

        for (int seg = 0; seg < kSegs; ++seg) {
            float a0 = startAngle + seg * dA, a1 = a0 + dA;
            ImVec2 p1{center.x + std::cos(a0) * innerR,  center.y + std::sin(a0) * innerR};
            ImVec2 p2{center.x + std::cos(a1) * innerR,  center.y + std::sin(a1) * innerR};
            ImVec2 p3{center.x + std::cos(a1) * rOuter,  center.y + std::sin(a1) * rOuter};
            ImVec2 p4{center.x + std::cos(a0) * rOuter,  center.y + std::sin(a0) * rOuter};
            dl->AddQuadFilled(p1, p2, p3, p4, col);
        }

        // Gap line between segments
        dl->AddLine({center.x + std::cos(startAngle) * innerR,
                     center.y + std::sin(startAngle) * innerR},
                    {center.x + std::cos(startAngle) * radius,
                     center.y + std::sin(startAngle) * radius},
                    IM_COL32(10, 10, 12, 255), 1.5f);

        startAngle = endAngle;
    }

    // ── Hover tooltip ─────────────────────────────────────────────────────────
    if (hoveredIdx >= 0) {
        const Slice& hs  = slices[hoveredIdx];
        double       pct = hs.value / total * 100.0;
        const char*  cs  = CurrSym(m_account.baseCurrency);
        ImGui::BeginTooltip();
        ImGui::Text("%s  %.1f%%", hs.label.c_str(), pct);
        ImGui::Text("Value: %s%s", cs, FmtDollar(hs.value).c_str());
        if (hs.pos) {
            ImGui::TextColored(PnLColor(hs.pos->unrealizedPnL),
                "Unreal P&L: %s%s%s",
                hs.pos->unrealizedPnL >= 0 ? "+" : "-",
                cs, FmtDollar(std::abs(hs.pos->unrealizedPnL)).c_str());
        }
        ImGui::EndTooltip();
    }

    // ── Legend ────────────────────────────────────────────────────────────────
    // Clear the pie's right edge (center.x + radius = canvasPos.x + diameter +
    // inset) with a comfortable gap so the legend doesn't touch the chart.
    float legendX = center.x + radius + em(18);
    float legendY = canvasPos.y;
    float lineH   = ImGui::GetTextLineHeightWithSpacing();

    for (int i = 0; i < (int)slices.size(); ++i) {
        ImU32 c = ImGui::ColorConvertFloat4ToU32(slices[i].color);
        dl->AddRectFilled({legendX,      legendY + 3},
                          {legendX + 10, legendY + 13}, c, 2.f);

        char legBuf[48];
        std::snprintf(legBuf, sizeof(legBuf), "%s  %.1f%%",
                      slices[i].label.c_str(), slices[i].value / total * 100.0);
        dl->AddText({legendX + 14, legendY},
                    i == hoveredIdx ? IM_COL32(255, 255, 180, 255)
                                    : IM_COL32(200, 200, 200, 255),
                    legBuf);
        legendY += lineH;
    }

    // Advance cursor past the donut
    ImGui::Dummy(ImVec2(avail.x, diameter + 4));
}

// ============================================================================
// DrawBottomTabs
// ============================================================================

void PortfolioWindow::DrawBottomTabs()
{
    float h = ImGui::GetContentRegionAvail().y;
    if (h < 20.f) return;

    if (ImGui::BeginTabBar("##portTabs")) {
        if (ImGui::BeginTabItem("Trade History")) {
            DrawTradeHistory();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Performance")) {
            DrawPerformanceTab();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Risk & Margin")) {
            DrawRiskTab();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
}

// ============================================================================
// DrawTradeHistory
// ============================================================================

void PortfolioWindow::DrawTradeHistory()
{
    // Filter bar
    ImGui::SetNextItemWidth(em(140));
    ImGui::InputTextWithHint("##tradeFilter", "Filter symbol / account…",
                              m_tradeFilterBuf, sizeof(m_tradeFilterBuf));
    ImGui::SameLine();
    ImGui::TextDisabled("(%d trades)", static_cast<int>(m_trades.size()));

    float tableH = ImGui::GetContentRegionAvail().y;
    ImGuiTableFlags tf = ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg |
                         ImGuiTableFlags_BordersOuter | ImGuiTableFlags_BordersV |
                         ImGuiTableFlags_Resizable | ImGuiTableFlags_SizingFixedFit;
    // "##tradeHist2": the Account column shifted the column indexes, so the
    // widths saved for the old table would land on the wrong columns.
    if (!ImGui::BeginTable("##tradeHist2", 8, tf, ImVec2(0, tableH))) return;

    ImGui::TableSetupColumn("Date/Time", ImGuiTableColumnFlags_WidthFixed, em(140));
    ImGui::TableSetupColumn("Account",   ImGuiTableColumnFlags_WidthFixed, em(110));
    ImGui::TableSetupColumn("Symbol",    ImGuiTableColumnFlags_WidthFixed, em(150));
    ImGui::TableSetupColumn("Side",      ImGuiTableColumnFlags_WidthFixed,  50.f);
    ImGui::TableSetupColumn("Qty",       ImGuiTableColumnFlags_WidthFixed,  60.f);
    ImGui::TableSetupColumn("Price",     ImGuiTableColumnFlags_WidthFixed,  72.f);
    ImGui::TableSetupColumn("Comm.",     ImGuiTableColumnFlags_WidthFixed,  60.f);
    ImGui::TableSetupColumn("Real. P&L", ImGuiTableColumnFlags_WidthFixed,  88.f);
    ImGui::TableHeadersRow();

    for (auto& t : m_trades) {
        const std::string acct = AccountLabel ? AccountLabel(t.account) : t.account;
        // The filter matches the symbol or the account (its code or name).
        if (m_tradeFilterBuf[0] != '\0') {
            std::string q = m_tradeFilterBuf, sym = t.symbol, ac = acct;
            auto ci = [](unsigned char c){ return static_cast<char>(std::toupper(c)); };
            std::transform(q.begin(), q.end(), q.begin(), ci);
            std::transform(sym.begin(), sym.end(), sym.begin(), ci);
            std::transform(ac.begin(), ac.end(), ac.begin(), ci);
            if (sym.find(q) == std::string::npos && ac.find(q) == std::string::npos) continue;
        }

        ImGui::TableNextRow();
        bool isBuy = (t.side == "BUY");

        ImGui::TableSetColumnIndex(0);
        ImGui::TextUnformatted(FmtDateTime(t.executedAt).c_str());

        ImGui::TableSetColumnIndex(1);
        ImGui::TextUnformatted(acct.c_str());

        ImGui::TableSetColumnIndex(2);
        ImGui::TextUnformatted(
            core::OptionDisplayLabel(t.symbol, t.expiry, t.strike, t.right).c_str());

        ImGui::TableSetColumnIndex(3);
        ImGui::TextColored(isBuy ? ImVec4(0.3f,0.9f,0.3f,1.f)
                                 : ImVec4(0.9f,0.3f,0.3f,1.f),
                           "%s", t.side.c_str());

        ImGui::TableSetColumnIndex(4);
        ImGui::Text("%.0f", t.quantity);

        ImGui::TableSetColumnIndex(5);
        ImGui::Text("%.*f", core::services::PriceDecimals(t.price), t.price);

        ImGui::TableSetColumnIndex(6);
        ImGui::Text("%.2f", t.commission);

        ImGui::TableSetColumnIndex(7);
        if (t.realizedPnL != 0.0)
            ImGui::TextColored(PnLColor(t.realizedPnL), "%s$%.2f",
                               t.realizedPnL >= 0 ? "+" : "-",
                               std::abs(t.realizedPnL));
        else
            ImGui::TextDisabled("—");
    }

    ImGui::EndTable();
}

// ============================================================================
// DrawPerformanceTab
// ============================================================================

void PortfolioWindow::DrawPerformanceTab()
{
    const core::PerformanceMetrics& m = m_perf;
    const ImVec4 txt  = ImGui::GetStyleColorVec4(ImGuiCol_Text);
    const ImVec4 good(0.3f, 0.9f, 0.3f, 1.f), bad(0.9f, 0.3f, 0.3f, 1.f),
                 warn(0.9f, 0.6f, 0.1f, 1.f);

    // Three label|value pairs side by side, each column sized to its content,
    // so labels and values line up and never overlap at any font size.
    struct Cell { const char* label; std::string val; ImVec4 col; };
    char b[48];
    auto fmt = [&](const char* f, double v) { std::snprintf(b, sizeof(b), f, v); return std::string(b); };
    std::snprintf(b, sizeof(b), "%.3f / %.3f%%", m.beta, m.alpha);
    const std::string betaAlpha = b;
    const Cell cols[3][4] = {
        { { "Day Return",   fmt("%+.2f%%", m.dayReturn),   PnLColor(m.dayReturn) },
          { "MTD Return",   fmt("%+.2f%%", m.mtdReturn),   PnLColor(m.mtdReturn) },
          { "YTD Return",   fmt("%+.2f%%", m.ytdReturn),   PnLColor(m.ytdReturn) },
          { "Total Return", fmt("%+.2f%%", m.totalReturn), PnLColor(m.totalReturn) } },
        { { "Sharpe Ratio",    fmt("%.3f", m.sharpeRatio), m.sharpeRatio >= 1.0 ? good : warn },
          { "Max Drawdown",    fmt("%.2f%%", m.maxDrawdown), bad },
          { "Ann. Volatility", fmt("%.2f%%", m.volatility),  txt },
          { "Beta / Alpha",    betaAlpha,                    txt } },
        { { "Win Rate",      fmt("%.1f%%", m.winRate),   m.winRate >= 50.0 ? good : bad },
          { "Avg Win",       fmt("$%.2f", m.avgWin),     good },
          { "Avg Loss",      fmt("$%.2f", m.avgLoss),    bad },
          { "Profit Factor", fmt("%.2f", m.profitFactor), m.profitFactor >= 1.5 ? good : warn } },
    };
    const char* titles[3] = { "Returns", "Risk Metrics", "Trade Statistics" };

    if (!ImGui::BeginTable("##perf", 6, ImGuiTableFlags_SizingFixedFit |
                                        ImGuiTableFlags_BordersInnerV |
                                        ImGuiTableFlags_PadOuterX))
        return;
    for (int g = 0; g < 3; ++g) {
        ImGui::TableSetupColumn(titles[g], ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed);
    }
    ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
    for (int g = 0; g < 3; ++g) {
        ImGui::TableSetColumnIndex(g * 2);
        ImGui::TextUnformatted(titles[g]);
    }
    for (int r = 0; r < 4; ++r) {
        ImGui::TableNextRow();
        for (int g = 0; g < 3; ++g) {
            ImGui::TableSetColumnIndex(g * 2);
            ImGui::TextDisabled("%s", cols[g][r].label);
            ImGui::TableSetColumnIndex(g * 2 + 1);
            ImGui::TextColored(cols[g][r].col, "%s", cols[g][r].val.c_str());
        }
    }
    ImGui::EndTable();
}

// ============================================================================
// DrawRiskTab
// ============================================================================

void PortfolioWindow::DrawRiskTab()
{
    const core::AccountValues& a = m_account;
    const char* cs2 = CurrSym(m_account.baseCurrency);

    // Collect the metric rows, then lay them out across TWO Metric|Value column
    // pairs side by side. There's plenty of horizontal room to the right, so a
    // 2-wide grid fits every metric without a vertical scrollbar (the old single
    // 2-column table needed ScrollY and clipped the last rows).
    struct Metric { std::string label; std::string val; ImVec4 col; };
    std::vector<Metric> metrics;
    char buf[64];
    auto add = [&](const char* label, const std::string& v, ImVec4 c = {}) {
        metrics.push_back({label, v, c});
    };

    std::snprintf(buf, sizeof(buf), "%s%s", cs2, FmtDollar(a.netLiquidation).c_str());
    add("Net Liquidation", buf);
    std::snprintf(buf, sizeof(buf), "%s%s", cs2, FmtDollar(a.totalCashValue).c_str());
    add("Total Cash Value", buf);
    std::snprintf(buf, sizeof(buf), "%s%s", cs2, FmtDollar(a.grossPosValue).c_str());
    add("Gross Position Value", buf);

    std::snprintf(buf, sizeof(buf), "%.2fx", a.leverage);
    ImVec4 levC = a.leverage > 2.0 ? ImVec4(0.9f,0.3f,0.3f,1.f)
                : a.leverage > 1.0 ? ImVec4(0.9f,0.7f,0.1f,1.f)
                :                    ImVec4(0.3f,0.9f,0.3f,1.f);
    add("Leverage", buf, levC);

    std::snprintf(buf, sizeof(buf), "%s%s", cs2, FmtDollar(a.initMarginReq).c_str());
    add("Initial Margin Req.", buf);
    std::snprintf(buf, sizeof(buf), "%s%s", cs2, FmtDollar(a.maintMarginReq).c_str());
    add("Maintenance Margin Req.", buf);

    std::snprintf(buf, sizeof(buf), "%s%s", cs2, FmtDollar(a.excessLiquidity).c_str());
    ImVec4 exLiqC = a.excessLiquidity < a.maintMarginReq * 0.1
                    ? ImVec4(0.9f,0.3f,0.3f,1.f)
                    : ImVec4(0.3f,0.9f,0.3f,1.f);
    add("Excess Liquidity", buf, exLiqC);

    std::snprintf(buf, sizeof(buf), "%s%s", cs2, FmtDollar(a.buyingPower).c_str());
    add("Buying Power", buf);

    ImGuiTableFlags tf = ImGuiTableFlags_BordersOuter | ImGuiTableFlags_BordersInnerH |
                         ImGuiTableFlags_SizingFixedFit;
    // Single Metric|Value list. The footer band now has ample vertical room, so
    // all rows fit without a scrollbar — no need to split into side-by-side
    // pairs. Height 0 = size to content.
    float riskAvail = ImGui::GetContentRegionAvail().x;
    float riskW     = std::min(riskAvail, em(380));
    if (!ImGui::BeginTable("##risk", 2, tf, ImVec2(riskW, 0.0f))) return;
    ImGui::TableSetupColumn("Metric", ImGuiTableColumnFlags_WidthFixed, em(180));
    ImGui::TableSetupColumn("Value",  ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableHeadersRow();

    for (const auto& m : metrics) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextDisabled("%s", m.label.c_str());
        ImGui::TableNextColumn();
        if (m.col.w > 0) ImGui::TextColored(m.col, "%s", m.val.c_str());
        else             ImGui::TextUnformatted(m.val.c_str());
    }

    ImGui::EndTable();
}

// ============================================================================
// RecalcAccountTotals
// ============================================================================

void PortfolioWindow::RecalcAccountTotals()
{
    double grossPos  = 0.0;
    double unreal    = 0.0;
    double real      = 0.0;
    bool   allPriced = !m_positions.empty();

    for (auto& p : m_positions) {
        if (p.priced && p.marketPrice >= 0.0) {
            // Live market price available: derive all fields. Options quote a
            // per-share price but IB reports avgCost per contract (premium ×
            // multiplier), so marketValue must carry the same multiplier or the
            // P&L is off by ~100× (e.g. a short put showed +$613 / +99% instead
            // of ~+$44). Stocks have multiplier 1, so this is a no-op for them.
            const double mult = PositionMultiplier(p);
            p.marketValue   = p.quantity * p.marketPrice * mult;
            p.costBasis     = p.quantity * p.avgCost;
            p.unrealizedPnL = p.marketValue - p.costBasis;
            p.unrealizedPct = std::abs(p.costBasis) > 1e-9
                              ? (p.unrealizedPnL / std::abs(p.costBasis)) * 100.0
                              : 0.0;
        } else {
            // No market price yet (position from reqPositions, updatePortfolio hasn't
            // arrived).  Keep whatever unrealizedPnL IB already gave us and ensure
            // costBasis is at least set so the table shows something sensible.
            allPriced = false;
            if (std::abs(p.costBasis) < 1e-9)
                p.costBasis = p.quantity * p.avgCost;
        }
        grossPos += std::abs(p.marketValue);
        unreal   += p.unrealizedPnL;
        real     += p.realizedPnL;
    }

    // Only overwrite the IB-provided account-level P&L totals once every position
    // has a live market price.  Before that point the sum would include zeros (or
    // -costBasis values) for unpriced positions and produce a wrong account card.
    if (allPriced) {
        m_account.unrealizedPnL = unreal;
        m_account.realizedPnL   = real;
    }
    m_account.grossPosValue = grossPos;
    m_account.leverage      = m_account.netLiquidation > 1e-9
                              ? grossPos / m_account.netLiquidation
                              : 0.0;

    // Portfolio weights
    for (auto& p : m_positions)
        p.portfolioWeight = m_account.netLiquidation > 1e-9
                            ? std::abs(p.marketValue) / m_account.netLiquidation
                            : 0.0;
}

// ============================================================================
// SortPositions
// ============================================================================

void PortfolioWindow::SortPositions()
{
    bool asc = m_sortAscending;
    core::PositionColumn col = m_sortCol;

    std::stable_sort(m_positions.begin(), m_positions.end(),
        [col, asc](const core::Position& a, const core::Position& b) {
            double va = 0, vb = 0;
            std::string sa, sb;
            bool useStr = false;
            switch (col) {
                case core::PositionColumn::Symbol:       sa = a.symbol;        sb = b.symbol;        useStr = true; break;
                case core::PositionColumn::Description:  sa = a.description;   sb = b.description;   useStr = true; break;
                case core::PositionColumn::Quantity:     va = a.quantity;      vb = b.quantity;      break;
                case core::PositionColumn::AvgCost:
                    va = core::services::AvgCostPerUnit(a);
                    vb = core::services::AvgCostPerUnit(b);
                    break;
                case core::PositionColumn::Price:        va = a.marketPrice;   vb = b.marketPrice;   break;
                case core::PositionColumn::MarketValue:  va = std::abs(a.marketValue);  vb = std::abs(b.marketValue);  break;
                case core::PositionColumn::CostBasis:    va = std::abs(a.costBasis);    vb = std::abs(b.costBasis);    break;
                case core::PositionColumn::UnrealizedPnL:va = a.unrealizedPnL; vb = b.unrealizedPnL; break;
                case core::PositionColumn::UnrealizedPct:va = a.unrealizedPct; vb = b.unrealizedPct; break;
                case core::PositionColumn::RealizedPnL:  va = a.realizedPnL;   vb = b.realizedPnL;   break;
                case core::PositionColumn::DayChange:    va = a.dailyPnL;      vb = b.dailyPnL;      break;   // the Day P&L column
                case core::PositionColumn::DayChangePct: va = a.dayChangePct;  vb = b.dayChangePct;  break;
                case core::PositionColumn::Weight:       va = a.portfolioWeight; vb = b.portfolioWeight; break;
            }
            if (useStr) return asc ? (sa < sb) : (sa > sb);
            return asc ? (va < vb) : (va > vb);
        });
}

// ============================================================================
// RecalcPerformanceMetrics  — computed from real trade records
// ============================================================================

void PortfolioWindow::RecalcPerformanceMetrics()
{
    m_perf = core::PerformanceMetrics{};
    m_perf.dayReturn = m_account.dayPnLPct;

    if (m_trades.empty()) return;

    // Win rate, avg win, avg loss, profit factor from closed trades (SELL side)
    double grossWin = 0.0, grossLoss = 0.0;
    int wins = 0, losses = 0;
    for (const auto& t : m_trades) {
        if (t.side != "SELL") continue;
        if (t.realizedPnL > 0) { grossWin  += t.realizedPnL; ++wins;   }
        else if (t.realizedPnL < 0) { grossLoss += std::abs(t.realizedPnL); ++losses; }
    }
    int total = wins + losses;
    if (total > 0) {
        m_perf.winRate      = 100.0 * wins / total;
        m_perf.avgWin       = wins   > 0 ? grossWin  / wins   : 0.0;
        m_perf.avgLoss      = losses > 0 ? grossLoss / losses : 0.0;
        m_perf.profitFactor = grossLoss > 1e-9 ? grossWin / grossLoss : 0.0;
    }

    // Total realized P&L
    double totalReal = 0.0;
    for (const auto& t : m_trades) totalReal += t.realizedPnL;
    m_perf.totalReturn = m_account.netLiquidation > 1e-9
        ? (m_account.unrealizedPnL + totalReal) / (m_account.netLiquidation - m_account.unrealizedPnL - totalReal) * 100.0
        : 0.0;

    // Equity-curve-based metrics (max drawdown, volatility) when we have data
    if (m_equityCurve.size() >= 2) {
        double peak = m_equityCurve[0].equity;
        double maxDD = 0.0;
        std::vector<double> dailyRets;
        dailyRets.reserve(m_equityCurve.size());
        for (size_t i = 1; i < m_equityCurve.size(); ++i) {
            double prev = m_equityCurve[i-1].equity;
            double cur  = m_equityCurve[i].equity;
            if (cur > peak) peak = cur;
            double dd = peak > 1e-9 ? (peak - cur) / peak * 100.0 : 0.0;
            if (dd > maxDD) maxDD = dd;
            if (prev > 1e-9) dailyRets.push_back((cur - prev) / prev);
        }
        m_perf.maxDrawdown = -maxDD;

        if (!dailyRets.empty()) {
            double mean = std::accumulate(dailyRets.begin(), dailyRets.end(), 0.0) / dailyRets.size();
            double var  = 0.0;
            for (double r : dailyRets) var += (r - mean) * (r - mean);
            var /= dailyRets.size();
            m_perf.volatility = std::sqrt(var) * std::sqrt(252.0) * 100.0;
            // Annualized Sharpe (risk-free ≈ 5%)
            double annRet = mean * 252.0;
            double annStd = std::sqrt(var) * std::sqrt(252.0);
            m_perf.sharpeRatio = annStd > 1e-9 ? (annRet - 0.05) / annStd : 0.0;
        }
    }
}

// ============================================================================
// Formatting helpers
// ============================================================================

std::string PortfolioWindow::FmtDollar(double v, bool sign)
{
    char buf[64];
    if (sign)
        std::snprintf(buf, sizeof(buf), "%+.2f", v);
    else {
        // Insert thousands separator manually
        char tmp[32];
        std::snprintf(tmp, sizeof(tmp), "%.2f", v);
        // Simple: just use snprintf with grouping via stringstream
        std::ostringstream oss;
        oss.imbue(std::locale("C"));
        oss << std::fixed << std::setprecision(2) << v;
        return oss.str();
    }
    return buf;
}

std::string PortfolioWindow::FmtPct(double v, bool sign)
{
    char buf[32];
    std::snprintf(buf, sizeof(buf), sign ? "%+.2f%%" : "%.2f%%", v);
    return buf;
}

std::string PortfolioWindow::FmtShares(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.0f", v);
    return buf;
}

std::string PortfolioWindow::FmtDate(std::time_t t)
{
    if (!t) return "--";
    std::tm* tm = std::localtime(&t);
    if (!tm) return "--";
    char buf[16];
    std::strftime(buf, sizeof(buf), "%Y-%m-%d", tm);
    return buf;
}

std::string PortfolioWindow::FmtDateTime(std::time_t t)
{
    if (!t) return "--";
    std::tm* tm = std::localtime(&t);
    if (!tm) return "--";
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M", tm);
    return buf;
}

ImVec4 PortfolioWindow::PnLColor(double v)
{
    if (v > 0) return ImVec4(0.3f, 0.9f, 0.3f, 1.f);
    if (v < 0) return ImVec4(0.9f, 0.3f, 0.3f, 1.f);
    return ImGui::GetStyleColorVec4(ImGuiCol_Text);
}

}  // namespace ui
