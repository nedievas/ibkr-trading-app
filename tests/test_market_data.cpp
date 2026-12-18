#include <catch2/catch_test_macros.hpp>
#include <ctime>
#include <cstring>

#include "core/models/MarketData.h"
#include "core/services/IBKRUtils.h"

// Helper: build a UTC time_t from calendar components without local-timezone
// influence (avoids mktime() DST guessing).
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

// ── TimeframeLabel ────────────────────────────────────────────────────────────

TEST_CASE("TimeframeLabel returns correct display strings", "[timeframe][label]") {
    using namespace core;
    REQUIRE(std::string(TimeframeLabel(Timeframe::M1))  == "1m");
    REQUIRE(std::string(TimeframeLabel(Timeframe::M5))  == "5m");
    REQUIRE(std::string(TimeframeLabel(Timeframe::M15)) == "15m");
    REQUIRE(std::string(TimeframeLabel(Timeframe::M30)) == "30m");
    REQUIRE(std::string(TimeframeLabel(Timeframe::H1))  == "1h");
    REQUIRE(std::string(TimeframeLabel(Timeframe::H4))  == "4h");
    REQUIRE(std::string(TimeframeLabel(Timeframe::D1))  == "1D");
    REQUIRE(std::string(TimeframeLabel(Timeframe::W1))  == "1W");
    REQUIRE(std::string(TimeframeLabel(Timeframe::MN))  == "1M");
}

// ── TimeframeSeconds ──────────────────────────────────────────────────────────

TEST_CASE("TimeframeSeconds returns correct bar durations in seconds", "[timeframe][seconds]") {
    using namespace core;
    REQUIRE(TimeframeSeconds(Timeframe::M1)  ==       60);
    REQUIRE(TimeframeSeconds(Timeframe::M5)  ==      300);
    REQUIRE(TimeframeSeconds(Timeframe::M15) ==      900);
    REQUIRE(TimeframeSeconds(Timeframe::M30) ==     1800);
    REQUIRE(TimeframeSeconds(Timeframe::H1)  ==     3600);
    REQUIRE(TimeframeSeconds(Timeframe::H4)  ==    14400);
    REQUIRE(TimeframeSeconds(Timeframe::D1)  ==    86400);
    REQUIRE(TimeframeSeconds(Timeframe::W1)  ==   604800);
    REQUIRE(TimeframeSeconds(Timeframe::MN)  ==  2592000);
}

TEST_CASE("TimeframeSeconds: each value is a positive multiple of the previous", "[timeframe][seconds]") {
    using namespace core;
    // M5 is exactly 5× M1, M15 is 3× M5, etc. - sanity-check the relationships.
    REQUIRE(TimeframeSeconds(Timeframe::M5)  == TimeframeSeconds(Timeframe::M1)  * 5);
    REQUIRE(TimeframeSeconds(Timeframe::M15) == TimeframeSeconds(Timeframe::M1)  * 15);
    REQUIRE(TimeframeSeconds(Timeframe::M30) == TimeframeSeconds(Timeframe::M1)  * 30);
    REQUIRE(TimeframeSeconds(Timeframe::H1)  == TimeframeSeconds(Timeframe::M1)  * 60);
    REQUIRE(TimeframeSeconds(Timeframe::H4)  == TimeframeSeconds(Timeframe::H1)  * 4);
    REQUIRE(TimeframeSeconds(Timeframe::D1)  == TimeframeSeconds(Timeframe::H1)  * 24);
    REQUIRE(TimeframeSeconds(Timeframe::W1)  == TimeframeSeconds(Timeframe::D1)  * 7);
}

// ── TimeframeIBBarSize ────────────────────────────────────────────────────────

TEST_CASE("TimeframeIBBarSize returns correct IB API strings", "[timeframe][ibbarsize]") {
    using namespace core;
    REQUIRE(std::string(TimeframeIBBarSize(Timeframe::M1))  == "1 min");
    REQUIRE(std::string(TimeframeIBBarSize(Timeframe::M5))  == "5 mins");
    REQUIRE(std::string(TimeframeIBBarSize(Timeframe::M15)) == "15 mins");
    REQUIRE(std::string(TimeframeIBBarSize(Timeframe::M30)) == "30 mins");
    REQUIRE(std::string(TimeframeIBBarSize(Timeframe::H1))  == "1 hour");
    REQUIRE(std::string(TimeframeIBBarSize(Timeframe::H4))  == "4 hours");
    REQUIRE(std::string(TimeframeIBBarSize(Timeframe::D1))  == "1 day");
    REQUIRE(std::string(TimeframeIBBarSize(Timeframe::W1))  == "1 week");
    REQUIRE(std::string(TimeframeIBBarSize(Timeframe::MN))  == "1 month");
}

// ── TimeframeIBDuration ───────────────────────────────────────────────────────

TEST_CASE("TimeframeIBDuration returns correct IB API duration strings", "[timeframe][ibduration]") {
    using namespace core;
    REQUIRE(std::string(TimeframeIBDuration(Timeframe::M1))  == "1 D");
    REQUIRE(std::string(TimeframeIBDuration(Timeframe::M5))  == "5 D");
    REQUIRE(std::string(TimeframeIBDuration(Timeframe::M15)) == "10 D");
    REQUIRE(std::string(TimeframeIBDuration(Timeframe::M30)) == "20 D");
    REQUIRE(std::string(TimeframeIBDuration(Timeframe::H1))  == "30 D");
    REQUIRE(std::string(TimeframeIBDuration(Timeframe::H4))  == "60 D");
    REQUIRE(std::string(TimeframeIBDuration(Timeframe::D1))  == "6 M");
    REQUIRE(std::string(TimeframeIBDuration(Timeframe::W1))  == "2 Y");
    REQUIRE(std::string(TimeframeIBDuration(Timeframe::MN))  == "5 Y");
}

// ── BarSeries helpers ─────────────────────────────────────────────────────────

TEST_CASE("BarSeries reports empty/size correctly", "[barseries]") {
    core::BarSeries s;
    REQUIRE(s.empty());
    REQUIRE(s.size() == 0);
    s.bars.push_back({});
    REQUIRE_FALSE(s.empty());
    REQUIRE(s.size() == 1);
}

TEST_CASE("BarSeries default timeframe is D1", "[barseries]") {
    core::BarSeries s;
    REQUIRE(s.timeframe == core::Timeframe::D1);
}

// ── IsUSDST ───────────────────────────────────────────────────────────────────
// Reference year: 2024
//   DST starts: Sunday March 10, 2024 (2nd Sunday of March)
//   DST ends:   Sunday November 3, 2024 (1st Sunday of November)

TEST_CASE("IsUSDST - January (no DST)", "[dst]") {
    REQUIRE_FALSE(core::IsUSDST(utc(2024, 1, 15, 12)));
}

TEST_CASE("IsUSDST - July (DST active)", "[dst]") {
    REQUIRE(core::IsUSDST(utc(2024, 7, 4, 12)));
}

TEST_CASE("IsUSDST - March: day before DST start is not DST", "[dst]") {
    // March 6 is 4 days before DST starts on March 10.
    REQUIRE_FALSE(core::IsUSDST(utc(2024, 3, 6, 12)));
}

TEST_CASE("IsUSDST - March: day after DST start is DST", "[dst]") {
    // March 11 is the day after DST starts.
    REQUIRE(core::IsUSDST(utc(2024, 3, 11, 12)));
}

TEST_CASE("IsUSDST - November: day before DST end is still DST", "[dst]") {
    // Nov 2 (Saturday) - DST ends on Nov 3 (Sunday).
    REQUIRE(core::IsUSDST(utc(2024, 11, 2, 12)));
}

TEST_CASE("IsUSDST - November: day after DST end is not DST", "[dst]") {
    // Nov 4 (Monday) - DST ended yesterday.
    REQUIRE_FALSE(core::IsUSDST(utc(2024, 11, 4, 12)));
}

TEST_CASE("IsUSDST - December (no DST)", "[dst]") {
    REQUIRE_FALSE(core::IsUSDST(utc(2024, 12, 25, 12)));
}

// ── BarSession ────────────────────────────────────────────────────────────────
// Summer (July - EDT, UTC-4): market open 13:30–20:00 UTC
// Winter (January - EST, UTC-5): market open 14:30–21:00 UTC

TEST_CASE("BarSession - Regular session in summer (EDT)", "[session]") {
    // 14:00 UTC = 10:00 AM EDT - squarely in regular session
    REQUIRE(core::BarSession(utc(2024, 7, 15, 14, 0)) == core::Session::Regular);
    // 19:59 UTC = 3:59 PM EDT - one minute before close
    REQUIRE(core::BarSession(utc(2024, 7, 15, 19, 59)) == core::Session::Regular);
}

TEST_CASE("BarSession - Regular session in winter (EST)", "[session]") {
    // 15:00 UTC = 10:00 AM EST
    REQUIRE(core::BarSession(utc(2024, 1, 15, 15, 0)) == core::Session::Regular);
}

TEST_CASE("BarSession - Pre-market in summer (EDT)", "[session]") {
    // 08:30 UTC = 4:30 AM EDT - pre-market starts at 4:00 AM ET (08:00 UTC)
    REQUIRE(core::BarSession(utc(2024, 7, 15, 8, 30)) == core::Session::PreMarket);
    // 13:00 UTC = 9:00 AM EDT - 30 min before open
    REQUIRE(core::BarSession(utc(2024, 7, 15, 13, 0)) == core::Session::PreMarket);
}

TEST_CASE("BarSession - After-hours in summer (EDT)", "[session]") {
    // 21:00 UTC = 5:00 PM EDT - one hour after close
    REQUIRE(core::BarSession(utc(2024, 7, 15, 21, 0)) == core::Session::AfterHours);
    // 23:30 UTC = 7:30 PM EDT - still in after-hours (ends at midnight ET = 04:00 UTC)
    REQUIRE(core::BarSession(utc(2024, 7, 15, 23, 30)) == core::Session::AfterHours);
}

TEST_CASE("BarSession - Overnight in summer (EDT)", "[session]") {
    // 02:00 UTC = 10:00 PM EDT previous day - overnight
    REQUIRE(core::BarSession(utc(2024, 7, 16, 2, 0)) == core::Session::Overnight);
    // 07:59 UTC = 3:59 AM EDT - still overnight (pre-market starts at 08:00 UTC)
    REQUIRE(core::BarSession(utc(2024, 7, 15, 7, 59)) == core::Session::Overnight);
}

TEST_CASE("BarSession - Pre-market boundary (exactly 04:00 AM ET = 08:00 UTC in summer)", "[session]") {
    // 08:00 UTC = 4:00 AM EDT - first second of pre-market (hhmm == 400)
    REQUIRE(core::BarSession(utc(2024, 7, 15, 8, 0)) == core::Session::PreMarket);
}

TEST_CASE("BarSession - Open boundary (exactly 09:30 AM ET in summer)", "[session]") {
    // 13:30 UTC = 9:30 AM EDT - market open (hhmm == 930)
    REQUIRE(core::BarSession(utc(2024, 7, 15, 13, 30)) == core::Session::Regular);
    // 13:29 UTC = 9:29 AM EDT - still pre-market
    REQUIRE(core::BarSession(utc(2024, 7, 15, 13, 29)) == core::Session::PreMarket);
}

TEST_CASE("BarSession - Close boundary (exactly 04:00 PM ET in summer)", "[session]") {
    // 20:00 UTC = 4:00 PM EDT - after-hours begins (hhmm == 1600)
    REQUIRE(core::BarSession(utc(2024, 7, 15, 20, 0)) == core::Session::AfterHours);
    // 19:59 UTC = 3:59 PM EDT - still regular
    REQUIRE(core::BarSession(utc(2024, 7, 15, 19, 59)) == core::Session::Regular);
}

// ── StockBarSession / TradeDayNumber (US stocks 23x5 from 6 Dec 2026) ────────
// December is EST (UTC-5), July EDT (UTC-4).

TEST_CASE("StockBarSession - 23x5 hours on a weekday (EST)", "[session][23x5]") {
    // Tue 8 Dec 2026
    REQUIRE(core::StockBarSession(utc(2026, 12, 8, 14, 30)) == core::Session::Regular);    // 09:30
    REQUIRE(core::StockBarSession(utc(2026, 12, 8, 21, 0))  == core::Session::AfterHours); // 16:00
    REQUIRE(core::StockBarSession(utc(2026, 12, 9, 0, 59))  == core::Session::AfterHours); // 19:59
    REQUIRE(core::StockBarSession(utc(2026, 12, 9, 1, 0))   == core::Session::Overnight);  // 20:00 EARLY
    REQUIRE(core::StockBarSession(utc(2026, 12, 9, 1, 59))  == core::Session::Overnight);  // 20:59 EARLY
    REQUIRE(core::StockBarSession(utc(2026, 12, 9, 2, 0))   == core::Session::PreMarket);  // 21:00
    REQUIRE(core::StockBarSession(utc(2026, 12, 9, 8, 0))   == core::Session::PreMarket);  // 03:00
    REQUIRE(core::StockBarSession(utc(2026, 12, 9, 14, 29)) == core::Session::PreMarket);  // 09:29
}

TEST_CASE("StockBarSession - weekend 24/7 session and summer hours", "[session][23x5]") {
    // Fri 11 Dec 2026: 19:59 ET after-hours, 20:00 ET weekend
    REQUIRE(core::StockBarSession(utc(2026, 12, 12, 0, 59)) == core::Session::AfterHours);
    REQUIRE(core::StockBarSession(utc(2026, 12, 12, 1, 0))  == core::Session::Weekend);
    // Sat 12 Dec 2026 noon ET
    REQUIRE(core::StockBarSession(utc(2026, 12, 12, 17, 0)) == core::Session::Weekend);
    // Sun 13 Dec 2026 18:30 and 20:59 ET: still weekend
    REQUIRE(core::StockBarSession(utc(2026, 12, 13, 23, 30)) == core::Session::Weekend);
    REQUIRE(core::StockBarSession(utc(2026, 12, 14, 1, 59)) == core::Session::Weekend);
    // Thu 10 Dec 2026 20:30 ET: weeknight EARLY, not weekend
    REQUIRE(core::StockBarSession(utc(2026, 12, 11, 1, 30)) == core::Session::Overnight);
    // Sun 21:30 ET: pre-market for Monday
    REQUIRE(core::StockBarSession(utc(2026, 12, 14, 2, 30)) == core::Session::PreMarket);
    // Tue 13 Jul 2027 (EDT): 20:30 EARLY, 21:00 pre-market
    REQUIRE(core::StockBarSession(utc(2027, 7, 14, 0, 30)) == core::Session::Overnight);
    REQUIRE(core::StockBarSession(utc(2027, 7, 14, 1, 0))  == core::Session::PreMarket);
}

TEST_CASE("StockBarSession - before the 23x5 start is BarSession", "[session][23x5]") {
    const std::time_t olds[] = { utc(2024, 7, 16, 2, 0), utc(2026, 12, 4, 3, 0),
                                 utc(2026, 12, 6, 22, 59) };
    for (std::time_t t : olds)
        REQUIRE(core::StockBarSession(t) == core::BarSession(t));
    REQUIRE(core::StockBarSession(utc(2026, 12, 4, 3, 0)) == core::Session::Overnight);
}

TEST_CASE("TradeDayNumber - stock date turns at 20:00 ET, futures at 18:00 ET", "[session][23x5]") {
    // 19:59 and 20:00 ET on Tue 8 Dec 2026 fall on different trade dates.
    REQUIRE(core::TradeDayNumber(utc(2026, 12, 9, 1, 0), 20) ==
            core::TradeDayNumber(utc(2026, 12, 9, 0, 59), 20) + 1);
    // 20:00 ET Tue and 10:00 ET Wed are both Wed 9 Dec (day 20796).
    REQUIRE(core::TradeDayNumber(utc(2026, 12, 9, 1, 0), 20)  == 20796);
    REQUIRE(core::TradeDayNumber(utc(2026, 12, 9, 15, 0), 20) == 20796);
    // Futures: 17:59 / 18:00 ET.
    REQUIRE(core::TradeDayNumber(utc(2026, 12, 8, 23, 0), 18) ==
            core::TradeDayNumber(utc(2026, 12, 8, 22, 59), 18) + 1);
    // Summer (EDT): 19:59 / 20:00 ET.
    REQUIRE(core::TradeDayNumber(utc(2027, 7, 14, 0, 0), 20) ==
            core::TradeDayNumber(utc(2027, 7, 13, 23, 59), 20) + 1);
}

TEST_CASE("TradeDayNumber - weekend trades count toward Monday", "[session][23x5]") {
    // Mon 14 Dec 2026 is day 20801.
    const long monday = core::TradeDayNumber(utc(2026, 12, 14, 15, 0), 20);   // Mon 10:00 ET
    REQUIRE(monday == 20801);
    REQUIRE(core::TradeDayNumber(utc(2026, 12, 12, 1, 0), 20)   == monday);   // Fri 20:00 ET
    REQUIRE(core::TradeDayNumber(utc(2026, 12, 12, 17, 0), 20)  == monday);   // Sat noon
    REQUIRE(core::TradeDayNumber(utc(2026, 12, 13, 23, 30), 20) == monday);   // Sun 18:30
    REQUIRE(core::TradeDayNumber(utc(2026, 12, 14, 2, 30), 20)  == monday);   // Sun 21:30
    // Fri 19:59 ET is still Friday's date.
    REQUIRE(core::TradeDayNumber(utc(2026, 12, 12, 0, 59), 20) == monday - 3);
    // Futures: Sunday 18:00 ET open is Monday, Friday 16:00 ET is Friday.
    REQUIRE(core::TradeDayNumber(utc(2026, 12, 13, 23, 0), 18) == monday);
    REQUIRE(core::TradeDayNumber(utc(2026, 12, 11, 21, 0), 18) == monday - 3);
}
