#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <ctime>
#include <cstring>
#include <string>

#include "core/services/IBKRUtils.h"

using core::services::ParseStatus;
using core::services::ParseIBTime;

// Helper: build a UTC time_t (same helper as in test_market_data.cpp).
static std::time_t utc(int year, int mon, int day,
                       int hour = 0, int min = 0, int sec = 0)
{
    struct tm t = {};
    t.tm_year  = year - 1900;
    t.tm_mon   = mon  - 1;
    t.tm_mday  = day;
    t.tm_hour  = hour;
    t.tm_min   = min;
    t.tm_sec   = sec;
    return core::services::Timegm(&t);
}

// ── ParseStatus ───────────────────────────────────────────────────────────────

TEST_CASE("ParseStatus - Filled", "[parsestatus]") {
    REQUIRE(ParseStatus("Filled") == core::OrderStatus::Filled);
}

TEST_CASE("ParseStatus - Cancelled variants", "[parsestatus]") {
    REQUIRE(ParseStatus("Cancelled")    == core::OrderStatus::Cancelled);
    REQUIRE(ParseStatus("ApiCancelled") == core::OrderStatus::Cancelled);
    REQUIRE(ParseStatus("Inactive")     == core::OrderStatus::Cancelled);
}

TEST_CASE("ParseStatus - Working variants", "[parsestatus]") {
    REQUIRE(ParseStatus("Submitted")    == core::OrderStatus::Working);
    REQUIRE(ParseStatus("PreSubmitted") == core::OrderStatus::Working);
    REQUIRE(ParseStatus("ApiPending")   == core::OrderStatus::Working);
}

TEST_CASE("ParseStatus - PartialFill", "[parsestatus]") {
    REQUIRE(ParseStatus("PartiallyFilled") == core::OrderStatus::PartialFill);
}

TEST_CASE("ParseStatus - Pending variants", "[parsestatus]") {
    REQUIRE(ParseStatus("Pending")       == core::OrderStatus::Pending);
    REQUIRE(ParseStatus("PendingSubmit") == core::OrderStatus::Pending);
}

TEST_CASE("ParseStatus - PendingCancel maps to PendingCancel", "[parsestatus]") {
    REQUIRE(ParseStatus("PendingCancel") == core::OrderStatus::PendingCancel);
}

TEST_CASE("ParseStatus - empty string maps to Pending", "[parsestatus]") {
    REQUIRE(ParseStatus("") == core::OrderStatus::Pending);
}

TEST_CASE("ParseStatus - unknown string maps to Rejected", "[parsestatus]") {
    REQUIRE(ParseStatus("SomeUnknownStatus") == core::OrderStatus::Rejected);
    REQUIRE(ParseStatus("filled")            == core::OrderStatus::Rejected); // case-sensitive
    REQUIRE(ParseStatus("CANCELLED")         == core::OrderStatus::Rejected); // case-sensitive
}

// ── ParseIBTime ───────────────────────────────────────────────────────────────

TEST_CASE("ParseIBTime - empty string returns 0", "[parseibtime]") {
    REQUIRE(ParseIBTime("") == 0);
}

TEST_CASE("ParseIBTime - 8-digit date string parsed as noon UTC", "[parseibtime]") {
    // IB returns "YYYYMMDD" for daily/weekly/monthly bars. We map it to noon UTC
    // so that any reasonable timezone still maps back to the correct date.
    std::time_t result = ParseIBTime("20240115");
    REQUIRE(result != 0);

    // Verify the UTC calendar date (not affected by local timezone).
    struct tm* gm = std::gmtime(&result);
    REQUIRE(gm != nullptr);
    REQUIRE(gm->tm_year + 1900 == 2024);
    REQUIRE(gm->tm_mon  + 1    == 1);
    REQUIRE(gm->tm_mday        == 15);
    REQUIRE(gm->tm_hour        == 12);  // noon UTC
}

TEST_CASE("ParseIBTime - Unix timestamp string (intraday formatDate=2)", "[parseibtime]") {
    // IB sends the Unix timestamp as a decimal string for intraday bars.
    std::time_t known = utc(2024, 7, 15, 14, 30, 0);  // 2024-07-15 14:30:00 UTC
    std::string ts    = std::to_string(static_cast<long long>(known));

    std::time_t result = ParseIBTime(ts);
    REQUIRE(result == known);
}

TEST_CASE("ParseIBTime - Unix timestamp string round-trips for various dates", "[parseibtime]") {
    const std::time_t samples[] = {
        utc(2020, 1,  1,  0,  0,  0),
        utc(2023, 6, 15, 13, 30,  0),
        utc(2024, 12, 31, 23, 59, 59),
    };
    for (auto t : samples) {
        std::string s = std::to_string(static_cast<long long>(t));
        REQUIRE(ParseIBTime(s) == t);
    }
}

TEST_CASE("ParseIBTime - different dates produce different timestamps", "[parseibtime]") {
    std::time_t d1 = ParseIBTime("20240101");
    std::time_t d2 = ParseIBTime("20240102");
    REQUIRE(d2 > d1);
    REQUIRE(d2 - d1 == 86400);  // exactly one calendar day apart (both at noon UTC)
}

TEST_CASE("ParseIBTime - 8-digit date: year/month/day boundaries are correct", "[parseibtime]") {
    // Spot-check a few specific dates by verifying the UTC year/month/day.
    const struct { const char* str; int y, m, d; } cases[] = {
        {"20240101", 2024, 1,  1},
        {"20241231", 2024, 12, 31},
        {"20230704", 2023, 7,  4},
    };
    for (auto& c : cases) {
        std::time_t t = ParseIBTime(c.str);
        struct tm* gm = std::gmtime(&t);
        REQUIRE(gm != nullptr);
        REQUIRE(gm->tm_year + 1900 == c.y);
        REQUIRE(gm->tm_mon  + 1    == c.m);
        REQUIRE(gm->tm_mday        == c.d);
    }
}

// ── Futures symbol helpers ───────────────────────────────────────────────────

#include <string>
#include <cctype>

using core::services::IsFuturesBaseSymbol;
using core::services::IsFuturesSymbol;
using core::services::ParseFuturesSymbol;
using core::services::FuturesFrontMonth;

TEST_CASE("IsFuturesBaseSymbol: known symbols", "[futures]") {
    REQUIRE(IsFuturesBaseSymbol("ES"));
    REQUIRE(IsFuturesBaseSymbol("NQ"));
    REQUIRE(IsFuturesBaseSymbol("YM"));
    REQUIRE(IsFuturesBaseSymbol("RTY"));
    REQUIRE(IsFuturesBaseSymbol("GC"));
    REQUIRE(IsFuturesBaseSymbol("CL"));
    REQUIRE(IsFuturesBaseSymbol("NG"));
    REQUIRE(IsFuturesBaseSymbol("ZN"));
    REQUIRE(IsFuturesBaseSymbol("ZB"));
    REQUIRE(IsFuturesBaseSymbol("6E"));
    REQUIRE(IsFuturesBaseSymbol("6J"));
    REQUIRE(IsFuturesBaseSymbol("ZC"));
    REQUIRE(IsFuturesBaseSymbol("ZS"));
    REQUIRE(IsFuturesBaseSymbol("HE"));
    REQUIRE(IsFuturesBaseSymbol("LE"));
}

TEST_CASE("IsFuturesBaseSymbol: unknown symbols", "[futures]") {
    REQUIRE_FALSE(IsFuturesBaseSymbol("AAPL"));
    REQUIRE_FALSE(IsFuturesBaseSymbol("MSFT"));
    REQUIRE_FALSE(IsFuturesBaseSymbol("SPY"));
    REQUIRE_FALSE(IsFuturesBaseSymbol(""));
    REQUIRE_FALSE(IsFuturesBaseSymbol("XYZ"));
}

TEST_CASE("IsFuturesSymbol: /-prefix", "[futures]") {
    REQUIRE(IsFuturesSymbol("/ES"));
    REQUIRE(IsFuturesSymbol("/NQ"));
    REQUIRE(IsFuturesSymbol("/GC"));
}

TEST_CASE("IsFuturesSymbol: /-prefix requires at least 2 chars", "[futures]") {
    REQUIRE_FALSE(IsFuturesSymbol("/"));
}

TEST_CASE("IsFuturesSymbol: a bare root is a stock ticker", "[futures]") {
    // SIL is the Global X Silver Miners ETF, ES Eversource Energy.
    REQUIRE_FALSE(IsFuturesSymbol("ES"));
    REQUIRE_FALSE(IsFuturesSymbol("SIL"));
    REQUIRE_FALSE(IsFuturesSymbol("CL"));
}

TEST_CASE("IsFuturesSymbol: base symbol with contract month (space)", "[futures]") {
    REQUIRE(IsFuturesSymbol("NQ 202612"));
    REQUIRE(IsFuturesSymbol("ES 202606"));
    REQUIRE(IsFuturesSymbol("CL 202701"));
}

TEST_CASE("IsFuturesSymbol: base symbol with contract month (colon)", "[futures]") {
    REQUIRE(IsFuturesSymbol("NQ:202612"));
    REQUIRE(IsFuturesSymbol("ES:202606"));
}

TEST_CASE("IsFuturesSymbol: /-prefixed with contract month", "[futures]") {
    REQUIRE(IsFuturesSymbol("/NQ 202612"));
    REQUIRE(IsFuturesSymbol("/ES:202606"));
}

TEST_CASE("IsFuturesSymbol: unknown base with contract month is not futures", "[futures]") {
    REQUIRE_FALSE(IsFuturesSymbol("AAPL 202612"));
    REQUIRE_FALSE(IsFuturesSymbol("XYZ:202606"));
}

TEST_CASE("ParseFuturesSymbol: plain symbol", "[futures]") {
    std::string base, month;
    ParseFuturesSymbol("ES", base, month);
    REQUIRE(base == "ES");
    REQUIRE(month.empty());
}

TEST_CASE("ParseFuturesSymbol: /-prefixed", "[futures]") {
    std::string base, month;
    ParseFuturesSymbol("/NQ", base, month);
    REQUIRE(base == "NQ");
    REQUIRE(month.empty());
}

TEST_CASE("ParseFuturesSymbol: with space-separated contract month", "[futures]") {
    std::string base, month;
    ParseFuturesSymbol("NQ 202612", base, month);
    REQUIRE(base == "NQ");
    REQUIRE(month == "202612");
}

TEST_CASE("ParseFuturesSymbol: with colon-separated contract month", "[futures]") {
    std::string base, month;
    ParseFuturesSymbol("ES:202606", base, month);
    REQUIRE(base == "ES");
    REQUIRE(month == "202606");
}

TEST_CASE("ParseFuturesSymbol: /-prefixed with space-separated contract month", "[futures]") {
    std::string base, month;
    ParseFuturesSymbol("/NQ 202612", base, month);
    REQUIRE(base == "NQ");
    REQUIRE(month == "202612");
}

TEST_CASE("ParseFuturesSymbol: /-prefixed with colon-separated contract month", "[futures]") {
    std::string base, month;
    ParseFuturesSymbol("/ES:202606", base, month);
    REQUIRE(base == "ES");
    REQUIRE(month == "202606");
}

TEST_CASE("ParseFuturesSymbol: non-futures symbol passes through", "[futures]") {
    std::string base, month;
    ParseFuturesSymbol("AAPL", base, month);
    REQUIRE(base == "AAPL");
    REQUIRE(month.empty());
}

TEST_CASE("ParseFuturesSymbol: non-digit suffix treated as part of base", "[futures]") {
    std::string base, month;
    ParseFuturesSymbol("ES JUN26", base, month);  // not YYYYMM
    REQUIRE(base == "ES JUN26");
    REQUIRE(month.empty());
}

TEST_CASE("ParseFuturesSymbol: short suffix not treated as contract month", "[futures]") {
    std::string base, month;
    ParseFuturesSymbol("ES 20261", base, month);  // 5 digits, not 6
    REQUIRE(base == "ES 20261");
    REQUIRE(month.empty());
}

TEST_CASE("FuturesExchange: each product on its own exchange", "[futures]") {
    using core::services::FuturesExchange;
    REQUIRE(FuturesExchange("ES")  == "CME");
    REQUIRE(FuturesExchange("MNQ") == "CME");
    REQUIRE(FuturesExchange("YM")  == "CBOT");
    REQUIRE(FuturesExchange("ZN")  == "CBOT");
    REQUIRE(FuturesExchange("ZC")  == "CBOT");
    REQUIRE(FuturesExchange("GC")  == "COMEX");
    REQUIRE(FuturesExchange("SIL") == "COMEX");
    REQUIRE(FuturesExchange("CL")  == "NYMEX");
    REQUIRE(FuturesExchange("PL")  == "NYMEX");
    REQUIRE(FuturesExchange("6E")  == "CME");
    // A root the table doesn't know keeps the old default.
    REQUIRE(FuturesExchange("XYZ") == "CME");
    REQUIRE(IsFuturesBaseSymbol("SIL"));
    REQUIRE(IsFuturesBaseSymbol("MES"));
}

TEST_CASE("FuturesIbNameFor: micro silver is SI class SIL at IB", "[futures]") {
    auto sil = core::services::FuturesIbNameFor("SIL");
    CHECK(sil.symbol == "SI");
    CHECK(sil.tradingClass == "SIL");
    auto es = core::services::FuturesIbNameFor("ES");
    CHECK(es.symbol == "ES");
    CHECK(es.tradingClass.empty());
    auto si = core::services::FuturesIbNameFor("SI");
    CHECK(si.symbol == "SI");
    CHECK(si.tradingClass.empty());
}

namespace {
core::services::FuturesMonth FM(const char* month, const char* last, const char* local,
                                const char* cls = "CL") {
    return core::services::FuturesMonth{month, last, local, cls, 0};
}
}

TEST_CASE("ListedFuturesMonths: expired dropped, sorted, one per month", "[futures]") {
    using core::services::ListedFuturesMonths;
    // Today 2026-11-27.
    std::vector<core::services::FuturesMonth> in = {
        FM("202702", "20270120", "CLG7"),
        FM("202612", "20261119", "CLZ6"),   // last trade gone
        FM("202701", "20261218", "CLF7"),
        FM("202701", "20261218", "CLF7"),   // repeat (another exchange)
        FM("",       "20270220", "CLH7"),   // no month
    };
    auto out = ListedFuturesMonths(in, "CL", 2026, 11, 27);
    REQUIRE(out.size() == 2);
    CHECK(out[0].localSymbol == "CLF7");
    CHECK(out[1].localSymbol == "CLG7");
    // Last trade today still counts.
    auto today = ListedFuturesMonths({FM("202612", "20261127", "CLZ6")}, "CL", 2026, 11, 27);
    CHECK(today.size() == 1);
}

TEST_CASE("ListedFuturesMonths: keeps the asked-for trading class", "[futures]") {
    using core::services::ListedFuturesMonths;
    std::vector<core::services::FuturesMonth> in = {
        FM("202703", "20270326", "SIH7",  "SI"),
        FM("202703", "20270326", "SILH7", "SIL"),
        FM("202705", "20270527", "SIK7",  "SI"),
    };
    auto sil = ListedFuturesMonths(in, "SIL", 2026, 11, 27);
    REQUIRE(sil.size() == 1);
    CHECK(sil[0].localSymbol == "SILH7");
    auto si = ListedFuturesMonths(in, "SI", 2026, 11, 27);
    REQUIRE(si.size() == 2);
    CHECK(si[0].localSymbol == "SIH7");
    // No contract of that class: keep everything.
    CHECK(ListedFuturesMonths(in, "XX", 2026, 11, 27).size() == 2);
}

TEST_CASE("PickActiveMonth: most volume among the first months", "[futures]") {
    using core::services::PickActiveMonth;
    using core::services::FuturesProbeMonths;
    std::vector<core::services::FuturesMonth> months = {
        FM("202612", "20261129", "SILZ6", "SIL"),   // 2 days left: not probed
        FM("202701", "20270127", "SILF7", "SIL"),
        FM("202703", "20270326", "SILH7", "SIL"),
        FM("202705", "20270527", "SILK7", "SIL"),
        FM("202707", "20270728", "SILN7", "SIL"),   // beyond the first three
    };
    auto probe = FuturesProbeMonths(months, 2026, 11, 27);
    REQUIRE(probe == std::vector<int>{1, 2, 3});
    // The volume moved to March.
    CHECK(PickActiveMonth(months, {900, 50, 4000, 10, 9999}, 2026, 11, 27) == 2);
    // Tie: the earlier month.
    CHECK(PickActiveMonth(months, {-1, 300, 300, 0, -1}, 2026, 11, 27) == 1);
    // No volume yet: the first probed month.
    CHECK(PickActiveMonth(months, {-1, -1, 0, -1, -1}, 2026, 11, 27) == 1);
    CHECK(PickActiveMonth(months, {}, 2026, 11, 27) == 1);
    // Everything expires within days: the first month.
    CHECK(PickActiveMonth({months[0]}, {}, 2026, 11, 27) == 0);
    CHECK(PickActiveMonth({}, {}, 2026, 11, 27) == -1);
}

TEST_CASE("FuturesDaysLeft: last trade date, else the contract month", "[futures]") {
    using core::services::FuturesDaysLeft;
    CHECK(FuturesDaysLeft(FM("202612", "20261218", ""), 2026, 11, 27) == 21);
    CHECK(FuturesDaysLeft(FM("202701", "20270101", ""), 2026, 12, 31) == 1);   // across a year end
    CHECK(FuturesDaysLeft(FM("202702", "", ""), 2027, 2, 1) == 27);           // 28th stands in
    CHECK(FuturesDaysLeft(FM("", "", ""), 2027, 2, 1) < -1000);
}

TEST_CASE("ParseFuturesLocalSymbol: root, month code and year", "[futures]") {
    using core::services::ParseFuturesLocalSymbol;
    std::string root, m;
    // Read in November 2026.
    REQUIRE(ParseFuturesLocalSymbol("SILH7", 2026, 11, root, m));
    REQUIRE(root == "SIL");  REQUIRE(m == "202703");
    REQUIRE(ParseFuturesLocalSymbol("ESZ6", 2026, 11, root, m));
    REQUIRE(root == "ES");   REQUIRE(m == "202612");
    REQUIRE(ParseFuturesLocalSymbol("/sil h7", 2026, 11, root, m));
    REQUIRE(root == "SIL");  REQUIRE(m == "202703");
    REQUIRE(ParseFuturesLocalSymbol("6EZ26", 2026, 11, root, m));
    REQUIRE(root == "6E");   REQUIRE(m == "202612");
    REQUIRE(ParseFuturesLocalSymbol("M2KH7", 2026, 11, root, m));
    REQUIRE(root == "M2K");  REQUIRE(m == "202703");
    // A one-digit year already gone this decade means the next decade.
    REQUIRE(ParseFuturesLocalSymbol("ESH6", 2026, 11, root, m));
    REQUIRE(m == "203603");
    REQUIRE(ParseFuturesLocalSymbol("CLX6", 2026, 11, root, m));
    REQUIRE(m == "202611");                       // this month still counts
    // Not a local symbol.
    REQUIRE_FALSE(ParseFuturesLocalSymbol("AAPL", 2026, 11, root, m));
    REQUIRE_FALSE(ParseFuturesLocalSymbol("ES", 2026, 11, root, m));
    REQUIRE_FALSE(ParseFuturesLocalSymbol("XYZH7", 2026, 11, root, m));   // unknown root
    REQUIRE_FALSE(ParseFuturesLocalSymbol("ESA7", 2026, 11, root, m));    // A isn't a month
    REQUIRE_FALSE(ParseFuturesLocalSymbol("ESH", 2026, 11, root, m));     // no year
    REQUIRE_FALSE(ParseFuturesLocalSymbol("ESH123", 2026, 11, root, m));  // 3-digit year
}

TEST_CASE("ParseFuturesSymbol / IsFuturesSymbol: local symbols and the slash", "[futures]") {
    using core::services::FormatFuturesSymbol;
    std::string base, m;
    ParseFuturesSymbol("/SIL", base, m);
    REQUIRE(base == "SIL"); REQUIRE(m.empty());
    ParseFuturesSymbol("/SIL 202703", base, m);
    REQUIRE(base == "SIL"); REQUIRE(m == "202703");
    ParseFuturesSymbol("SILZ9", base, m);
    REQUIRE(base == "SIL"); REQUIRE(m.size() == 6);
    // "SIL" alone is the stock; the slash or a month makes it the future.
    REQUIRE(IsFuturesSymbol("/SIL"));
    REQUIRE(IsFuturesSymbol("SILH7"));
    REQUIRE_FALSE(IsFuturesSymbol("AAPL"));
    REQUIRE(FormatFuturesSymbol("SIL", "") == "/SIL");
    REQUIRE(FormatFuturesSymbol("SIL", "202703") == "/SIL 202703");
}

TEST_CASE("FuturesFrontMonth: returns 6-char YYYYMM all-digit string", "[futures]") {
    std::string fm = FuturesFrontMonth();
    REQUIRE(fm.size() == 6);
    REQUIRE(fm[0] == '2');   // year starts with 2 (this century)
    REQUIRE(fm[4] >= '0'); REQUIRE(fm[4] <= '1');  // month first digit 0 or 1
    REQUIRE(fm[5] >= '0'); REQUIRE(fm[5] <= '9');   // month second digit
    for (char c : fm) REQUIRE(std::isdigit(static_cast<unsigned char>(c)));
}

TEST_CASE("FuturesFrontMonth: month is between 01 and 12", "[futures]") {
    std::string fm = FuturesFrontMonth();
    int month = std::stoi(fm.substr(4, 2));
    REQUIRE(month >= 1);
    REQUIRE(month <= 12);
}

TEST_CASE("QuarterlyContractMonth: front and next unexpired quarter", "[futures]") {
    using core::services::QuarterlyContractMonth;
    // November: June and September are gone, December is the front.
    REQUIRE(QuarterlyContractMonth(2026, 11, 24, 0) == "202612");
    REQUIRE(QuarterlyContractMonth(2026, 11, 24, 1) == "202703");
    // A contract month counts until its 21st, expired from the 22nd.
    REQUIRE(QuarterlyContractMonth(2026, 6, 21, 0) == "202606");
    REQUIRE(QuarterlyContractMonth(2026, 6, 22, 0) == "202609");
    // Late December rolls into the next year.
    REQUIRE(QuarterlyContractMonth(2026, 12, 22, 0) == "202703");
    REQUIRE(QuarterlyContractMonth(2026, 12, 22, 1) == "202706");
    // January / February point at March.
    REQUIRE(QuarterlyContractMonth(2027, 1, 5, 0) == "202703");
    REQUIRE(QuarterlyContractMonth(2027, 2, 28, 2) == "202709");
    // A negative step is treated as the front month.
    REQUIRE(QuarterlyContractMonth(2026, 4, 1, -1) == "202606");
}

// ── ParseMarginAmount ─────────────────────────────────────────────────────────

TEST_CASE("ParseMarginAmount reads IB margin strings and drops unset values", "[ibkr_utils][whatif]") {
    using core::services::ParseMarginAmount;
    CHECK(ParseMarginAmount(std::string("1250.75")) == 1250.75);
    CHECK(ParseMarginAmount(std::string("-310.5")) == -310.5);
    CHECK(std::isnan(ParseMarginAmount(std::string(""))));
    CHECK(std::isnan(ParseMarginAmount(std::string("1.7976931348623157E308"))));
    CHECK(std::isnan(ParseMarginAmount(std::string("abc"))));
    CHECK(ParseMarginAmount(1.25) == 1.25);
    CHECK(std::isnan(ParseMarginAmount(1.7976931348623157e308)));
}

TEST_CASE("Known index symbols map to their listing exchange", "[ibkr_utils][index]") {
    using core::services::IsKnownIndexSymbol;
    using core::services::KnownIndexExchanges;
    CHECK(IsKnownIndexSymbol("SPX"));
    CHECK(IsKnownIndexSymbol("VIX"));
    CHECK(KnownIndexExchanges().at("SPX") == "CBOE");
    CHECK(KnownIndexExchanges().at("NDX") == "NASDAQ");
    CHECK_FALSE(IsKnownIndexSymbol("AAPL"));
    CHECK_FALSE(IsKnownIndexSymbol("spx"));   // case-sensitive, like IB symbols
    CHECK_FALSE(IsKnownIndexSymbol(""));
}

TEST_CASE("NewsBulletinTitle names IB's bulletin types", "[ibkr_utils][bulletin]") {
    using core::services::NewsBulletinTitle;
    CHECK(std::string(NewsBulletinTitle(1)) == "IB bulletin");
    CHECK(std::string(NewsBulletinTitle(2)) == "Exchange unavailable");
    CHECK(std::string(NewsBulletinTitle(3)) == "Exchange available");
    CHECK(std::string(NewsBulletinTitle(99)) == "IB bulletin");
}

TEST_CASE("NextConnectStep waits for IB's account list", "[ibkr_utils][connect]") {
    using core::services::ConnectStep;
    using core::services::NextConnectStep;
    // TWS: ready before the list, with no account known yet.
    CHECK(NextConnectStep(false, 0) == ConnectStep::WaitForAccounts);
    CHECK(NextConnectStep(false, 5) == ConnectStep::PickAccount);
    CHECK(NextConnectStep(true, 1) == ConnectStep::Finish);
    // A reconnect keeps the chosen account, list or no list.
    CHECK(NextConnectStep(true, 0) == ConnectStep::Finish);
    CHECK(NextConnectStep(true, 5) == ConnectStep::Finish);
}

TEST_CASE("ConnectivityActionFor maps IB connectivity codes", "[ibkr_utils][connectivity]") {
    using core::services::ConnectivityAction;
    using core::services::ConnectivityActionFor;
    CHECK(ConnectivityActionFor(1100) == ConnectivityAction::UpstreamLost);
    CHECK(ConnectivityActionFor(1102) == ConnectivityAction::UpstreamRestored);
    CHECK(ConnectivityActionFor(1101) == ConnectivityAction::Resubscribe);
    CHECK(ConnectivityActionFor(1300) == ConnectivityAction::Reconnect);
    CHECK(ConnectivityActionFor(200)  == ConnectivityAction::None);
    CHECK(ConnectivityActionFor(1103) == ConnectivityAction::None);
}

TEST_CASE("NextRotatingId skips ids still in use and wraps", "[ibkr_utils][reqid]") {
    using core::services::NextRotatingId;
    int next = 100;
    auto none = [](int) { return false; };
    CHECK(NextRotatingId(next, 100, 102, none) == 100);
    CHECK(NextRotatingId(next, 100, 102, none) == 101);
    CHECK(NextRotatingId(next, 100, 102, none) == 102);
    CHECK(NextRotatingId(next, 100, 102, none) == 100);   // wrapped

    // 101 is held by a live stream: it is passed over, also across the wrap.
    auto held = [](int id) { return id == 101; };
    next = 100;
    CHECK(NextRotatingId(next, 100, 102, held) == 100);
    CHECK(NextRotatingId(next, 100, 102, held) == 102);
    CHECK(NextRotatingId(next, 100, 102, held) == 100);

    // Everything in use: still returns an id from the pool and moves on.
    auto all = [](int) { return true; };
    next = 101;
    CHECK(NextRotatingId(next, 100, 102, all) == 101);
    CHECK(next == 102);

    // A cursor outside the pool starts from the first id.
    next = 7;
    CHECK(NextRotatingId(next, 100, 102, none) == 100);
}

TEST_CASE("FuturesContractSymbol: IB's future under the app's name", "[futures]") {
    using core::services::FuturesContractSymbol;
    // From the local symbol (November 2026).
    CHECK(FuturesContractSymbol("ES", "ESZ6", "ES", "20261218", 2026, 11) == "/ES 202612");
    // Micro silver: IB's symbol is SI, the local symbol says SIL.
    CHECK(FuturesContractSymbol("SI", "SILH7", "SIL", "20270326", 2026, 11) == "/SIL 202703");
    // No local symbol: the trading class when it is a known root, else IB's
    // symbol, with the month from the last trade date.
    CHECK(FuturesContractSymbol("SI", "", "SIL", "20270326", 2026, 11) == "/SIL 202703");
    CHECK(FuturesContractSymbol("CL", "", "", "20261218", 2026, 11) == "/CL 202612");
    CHECK(FuturesContractSymbol("CL", "", "", "", 2026, 11).empty());
}
