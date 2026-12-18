#pragma once

#include <vector>
#include <string>
#include <cstdint>
#include <ctime>

namespace core {

// One OHLCV bar (any timeframe)
struct Bar {
    double timestamp;  // UNIX timestamp (seconds) — used as x-axis value
    double open;
    double high;
    double low;
    double close;
    double volume;
};

enum class Timeframe : int {
    M1  = 0,
    M5  = 1,
    M15 = 2,
    M30 = 3,
    H1  = 4,
    H4  = 5,
    D1  = 6,
    W1  = 7,
    MN  = 8,
};

inline const char* TimeframeLabel(Timeframe tf) {
    switch (tf) {
        case Timeframe::M1:  return "1m";
        case Timeframe::M5:  return "5m";
        case Timeframe::M15: return "15m";
        case Timeframe::M30: return "30m";
        case Timeframe::H1:  return "1h";
        case Timeframe::H4:  return "4h";
        case Timeframe::D1:  return "1D";
        case Timeframe::W1:  return "1W";
        case Timeframe::MN:  return "1M";
        default:             return "?";
    }
}

// Seconds per bar for each timeframe
inline int64_t TimeframeSeconds(Timeframe tf) {
    switch (tf) {
        case Timeframe::M1:  return 60;
        case Timeframe::M5:  return 300;
        case Timeframe::M15: return 900;
        case Timeframe::M30: return 1800;
        case Timeframe::H1:  return 3600;
        case Timeframe::H4:  return 14400;
        case Timeframe::D1:  return 86400;
        case Timeframe::W1:  return 604800;
        case Timeframe::MN:  return 2592000;
        default:             return 86400;
    }
}

// IB API bar size string for each timeframe
inline const char* TimeframeIBBarSize(Timeframe tf) {
    switch (tf) {
        case Timeframe::M1:  return "1 min";
        case Timeframe::M5:  return "5 mins";
        case Timeframe::M15: return "15 mins";
        case Timeframe::M30: return "30 mins";
        case Timeframe::H1:  return "1 hour";
        case Timeframe::H4:  return "4 hours";
        case Timeframe::D1:  return "1 day";
        case Timeframe::W1:  return "1 week";
        case Timeframe::MN:  return "1 month";
        default:             return "1 day";
    }
}

// IB API duration string (how far back to fetch)
inline const char* TimeframeIBDuration(Timeframe tf) {
    switch (tf) {
        case Timeframe::M1:  return "1 D";
        case Timeframe::M5:  return "5 D";
        case Timeframe::M15: return "10 D";
        case Timeframe::M30: return "20 D";
        case Timeframe::H1:  return "30 D";
        case Timeframe::H4:  return "60 D";
        case Timeframe::D1:  return "6 M";
        case Timeframe::W1:  return "2 Y";
        case Timeframe::MN:  return "5 Y";
        default:             return "6 M";
    }
}

// ---- Trading session classification -----------------------------------------
// Classifies a UTC timestamp into US market session using DST-aware ET offset.
// EDT (UTC-4): 2nd Sunday of March → 1st Sunday of November
// EST (UTC-5): otherwise
// Weekend: US stocks only, IB's 24/7 session Fri 20:00 ET - Sun 21:00 ET.
enum class Session { Regular, PreMarket, AfterHours, Overnight, Weekend };

inline bool IsUSDST(std::time_t ts) {
    // US DST: 2nd Sunday of March (02:00) → 1st Sunday of November (02:00)
    std::tm* u = std::gmtime(&ts);
    if (!u) return false;
    int month = u->tm_mon + 1;
    if (month < 3 || month > 11) return false;
    if (month > 3 && month < 11) return true;
    int day  = u->tm_mday;
    int wday = u->tm_wday;  // 0 = Sunday
    // Derive weekday of the 1st of the current month
    int wday1 = ((wday - (day - 1)) % 7 + 7) % 7;
    if (month == 3) {
        // DST starts on 2nd Sunday (on or after March 8) at 02:00
        int dstDay = 8 + ((7 - wday1) % 7);
        return (day > dstDay) || (day == dstDay && u->tm_hour >= 2);
    } else {  // month == 11
        // DST ends on 1st Sunday at 02:00
        int dstDay = 1 + ((7 - wday1) % 7);
        return (day < dstDay) || (day == dstDay && u->tm_hour < 2);
    }
}

inline Session BarSession(std::time_t ts) {
    // DST-aware: EDT = UTC-4 (Mar 2nd Sun → Nov 1st Sun), EST = UTC-5 otherwise
    int offsetSec = IsUSDST(ts) ? 4 * 3600 : 5 * 3600;
    std::time_t et = ts - offsetSec;
    std::tm* tm = std::gmtime(&et);
    if (!tm) return Session::Regular;
    int hhmm = tm->tm_hour * 100 + tm->tm_min;
    if      (hhmm <  400) return Session::Overnight;
    else if (hhmm <  930) return Session::PreMarket;
    else if (hhmm < 1600) return Session::Regular;
    else if (hhmm < 2000) return Session::AfterHours;
    else                  return Session::Overnight;
}

// IB moved US stocks to 23x5 trading on Sunday 6 December 2026, 18:00 ET
// (23:00 UTC). From then on a stock trades in the EARLY window 20:00-21:00 ET
// (overnight ATS only; Sundays from 18:00) and in pre-market from 21:00 ET
// right through to the 09:30 open; exchanges pause 20:00-21:00.
inline constexpr std::time_t kUs23x5Start = 1796598000;

// Session of a stock bar. Before kUs23x5Start it is BarSession. After it,
// Session::Overnight means the weeknight EARLY window (20:00-21:00 ET) and
// 21:00-09:30 ET is PreMarket. IB's weekend trading (24/7 session, December
// 2026) runs from Friday 20:00 ET until Sunday 21:00 ET, when the 23x5
// extended session opens: Session::Weekend. Futures keep BarSession.
inline Session StockBarSession(std::time_t ts) {
    if (ts < kUs23x5Start) return BarSession(ts);
    int offsetSec = IsUSDST(ts) ? 4 * 3600 : 5 * 3600;
    std::time_t et = ts - offsetSec;
    std::tm* tm = std::gmtime(&et);
    if (!tm) return Session::Regular;
    int hhmm = tm->tm_hour * 100 + tm->tm_min;
    const int wday = tm->tm_wday;  // 0 = Sunday
    if (wday == 6 || (wday == 5 && hhmm >= 2000) || (wday == 0 && hhmm < 2100))
        return Session::Weekend;
    if (hhmm >= 930 && hhmm < 1600) return Session::Regular;
    if (hhmm >= 1600 && hhmm < 2000) return Session::AfterHours;
    if (hhmm >= 2000 && hhmm < 2100) return Session::Overnight;
    return Session::PreMarket;
}

// Trade-date number (days since 1970-01-01) of a timestamp whose trade date
// starts at startHourEt:00 ET the evening before: 20 for US stocks since 23x5
// (a trade after 20:00 ET counts toward the next date), 18 for CME futures.
// A date that falls on a Saturday or Sunday counts as Monday: IB books weekend
// stock trades (Fri 20:00 ET onward) to Monday's trade date. Futures never
// land there (CME's Sunday 18:00 open is already Monday's date).
// Used to restart VWAP / CVD and to split days for the daily pivots.
inline long TradeDayNumber(std::time_t ts, int startHourEt) {
    int offsetSec = IsUSDST(ts) ? 4 * 3600 : 5 * 3600;
    long long shifted = static_cast<long long>(ts) - offsetSec
                      + static_cast<long long>(24 - startHourEt) * 3600;
    long long day = shifted / 86400;
    if (shifted < 0 && shifted % 86400 != 0) --day;
    const long long wday = ((day + 4) % 7 + 7) % 7;  // 1970-01-01 was a Thursday; 0 = Sunday
    if (wday == 6) day += 2;
    else if (wday == 0) day += 1;
    return static_cast<long>(day);
}

struct BarSeries {
    std::string   symbol;
    Timeframe     timeframe  = Timeframe::D1;
    std::vector<Bar> bars;

    bool empty() const { return bars.empty(); }
    int  size()  const { return (int)bars.size(); }
};

}  // namespace core
