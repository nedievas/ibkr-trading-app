#include <catch2/catch_test_macros.hpp>
#include <string>

#include "core/models/OrderData.h"
#include "core/services/OrderEdit.h"
#include "core/models/ScannerData.h"
#include "core/models/PortfolioData.h"
#include "core/models/MarketData.h"
#include "core/models/NewsData.h"
#include "ui/AppIcon.h"

// ── OrderData string helpers ──────────────────────────────────────────────────

TEST_CASE("OrderSideStr returns correct strings", "[order]") {
    REQUIRE(std::string(core::OrderSideStr(core::OrderSide::Buy))  == "BUY");
    REQUIRE(std::string(core::OrderSideStr(core::OrderSide::Sell)) == "SELL");
}

TEST_CASE("OrderTypeStr returns correct IB order type strings", "[order]") {
    REQUIRE(std::string(core::OrderTypeStr(core::OrderType::Market))     == "MKT");
    REQUIRE(std::string(core::OrderTypeStr(core::OrderType::Limit))      == "LMT");
    REQUIRE(std::string(core::OrderTypeStr(core::OrderType::Stop))       == "STP");
    REQUIRE(std::string(core::OrderTypeStr(core::OrderType::StopLimit))  == "STP LMT");
    REQUIRE(std::string(core::OrderTypeStr(core::OrderType::Trail))      == "TRAIL");
    REQUIRE(std::string(core::OrderTypeStr(core::OrderType::TrailLimit)) == "TRAIL LIMIT");
    REQUIRE(std::string(core::OrderTypeStr(core::OrderType::MOC))        == "MOC");
    REQUIRE(std::string(core::OrderTypeStr(core::OrderType::LOC))        == "LOC");
    REQUIRE(std::string(core::OrderTypeStr(core::OrderType::MTL))        == "MTL");
    REQUIRE(std::string(core::OrderTypeStr(core::OrderType::MIT))        == "MIT");
    REQUIRE(std::string(core::OrderTypeStr(core::OrderType::LIT))        == "LIT");
    REQUIRE(std::string(core::OrderTypeStr(core::OrderType::Midprice))   == "MIDPRICE");
    REQUIRE(std::string(core::OrderTypeStr(core::OrderType::Relative))   == "REL");
}

TEST_CASE("TIFStr returns correct time-in-force strings", "[order]") {
    REQUIRE(std::string(core::TIFStr(core::TimeInForce::Day)) == "DAY");
    REQUIRE(std::string(core::TIFStr(core::TimeInForce::GTC)) == "GTC");
    REQUIRE(std::string(core::TIFStr(core::TimeInForce::IOC))       == "IOC");
    REQUIRE(std::string(core::TIFStr(core::TimeInForce::FOK))       == "FOK");
    REQUIRE(std::string(core::TIFStr(core::TimeInForce::Overnight)) == "OVERNIGHT");
    REQUIRE(std::string(core::TIFStr(core::TimeInForce::OPG))       == "OPG");
}

TEST_CASE("Selectable TIFs leave out OVERNIGHT (retired 6 Dec 2026)", "[order]") {
    for (int i = 0; i < core::kNumSelectableTIFs; ++i)
        REQUIRE(core::kSelectableTIFs[i] != core::TimeInForce::Overnight);
    REQUIRE(core::SelectableTIFIndex(core::TimeInForce::Day) == 0);
    REQUIRE(core::kSelectableTIFs[core::SelectableTIFIndex(core::TimeInForce::OPG)]
            == core::TimeInForce::OPG);
    // An order read back with OVERNIGHT shows as DAY.
    REQUIRE(core::SelectableTIFIndex(core::TimeInForce::Overnight) == 0);
}

TEST_CASE("OrderStatusStr returns correct status strings", "[order]") {
    REQUIRE(std::string(core::OrderStatusStr(core::OrderStatus::Pending))     == "PENDING");
    REQUIRE(std::string(core::OrderStatusStr(core::OrderStatus::Working))     == "WORKING");
    REQUIRE(std::string(core::OrderStatusStr(core::OrderStatus::PartialFill)) == "PARTIAL");
    REQUIRE(std::string(core::OrderStatusStr(core::OrderStatus::Filled))      == "FILLED");
    REQUIRE(std::string(core::OrderStatusStr(core::OrderStatus::Cancelled))     == "CANCELLED");
    REQUIRE(std::string(core::OrderStatusStr(core::OrderStatus::Rejected))      == "REJECTED");
    REQUIRE(std::string(core::OrderStatusStr(core::OrderStatus::PendingCancel)) == "CANCELLING");
}

// ── Order struct defaults ─────────────────────────────────────────────────────

TEST_CASE("Order struct has sane defaults", "[order][defaults]") {
    core::Order o;
    REQUIRE(o.orderId      == 0);
    REQUIRE(o.quantity     == 0.0);
    REQUIRE(o.limitPrice      == 0.0);
    REQUIRE(o.stopPrice       == 0.0);
    REQUIRE(o.auxPrice        == 0.0);
    REQUIRE(o.trailingPercent == 0.0);
    REQUIRE(o.trailStopPrice  == 0.0);
    REQUIRE(o.lmtPriceOffset  == 0.0);
    REQUIRE_FALSE(o.outsideRth);
    REQUIRE_FALSE(o.includeEarly);
    REQUIRE(o.filledQty       == 0.0);
    REQUIRE(o.avgFillPrice == 0.0);
    REQUIRE(o.commission   == 0.0);
    REQUIRE(o.status       == core::OrderStatus::Pending);
    REQUIRE(o.side         == core::OrderSide::Buy);
    REQUIRE(o.type         == core::OrderType::Market);
    REQUIRE(o.tif          == core::TimeInForce::Day);
    REQUIRE(o.submittedAt  == 0);
    REQUIRE(o.updatedAt    == 0);
    REQUIRE(o.symbol.empty());
    REQUIRE(o.rejectReason.empty());
    REQUIRE_FALSE(o.external);
    REQUIRE(o.exchange.empty());
    // An empty spec.secType is what routes PlaceOrder down the legacy
    // MakeStockContract path — the guarantee that adding `spec` did not
    // change any pre-existing order's behaviour.
    REQUIRE(o.spec.secType.empty());
    REQUIRE(o.spec.strike == 0.0);
    REQUIRE(o.spec.right.empty());
    REQUIRE(o.spec.tradingClass.empty());
}

// ── ContractSpec defaults (options fields added in Phase 18 Task A) ───────────

TEST_CASE("ContractSpec has sane defaults", "[contractspec][defaults]") {
    core::ContractSpec s;
    REQUIRE(s.conId  == 0);
    REQUIRE(s.strike == 0.0);
    REQUIRE(s.symbol.empty());
    REQUIRE(s.secType.empty());
    REQUIRE(s.exchange.empty());
    REQUIRE(s.primaryExchange.empty());
    REQUIRE(s.currency == "USD");
    REQUIRE(s.lastTradeDateOrContractMonth.empty());
    REQUIRE(s.multiplier.empty());
    REQUIRE(s.right.empty());
    REQUIRE(s.tradingClass.empty());
}

// ── Fill struct defaults ──────────────────────────────────────────────────────

TEST_CASE("Fill struct has sane defaults", "[fill][defaults]") {
    core::Fill f;
    REQUIRE(f.orderId     == 0);
    REQUIRE(f.quantity    == 0.0);
    REQUIRE(f.price       == 0.0);
    REQUIRE(f.commission  == 0.0);
    REQUIRE(f.realizedPnL == 0.0);
    REQUIRE(f.timestamp   == 0);
    REQUIRE(f.side        == core::OrderSide::Buy);
    REQUIRE(f.symbol.empty());
    REQUIRE(f.execId.empty());
    REQUIRE(f.historical  == false);
}

// ── DepthLevel struct defaults ────────────────────────────────────────────────

TEST_CASE("DepthLevel struct has sane defaults", "[depth][defaults]") {
    core::DepthLevel d;
    REQUIRE(d.price     == 0.0);
    REQUIRE(d.size      == 0.0);
    REQUIRE(d.numOrders == 1);
    REQUIRE(d.flashAge  == 0.0f);
}

// ── ScannerData string helpers ────────────────────────────────────────────────

TEST_CASE("ScanPresetLabel returns non-empty strings for all presets", "[scanner]") {
    using namespace core;
    const ScanPreset presets[] = {
        ScanPreset::TopGainers, ScanPreset::TopLosers, ScanPreset::VolumeLeaders,
        ScanPreset::NewHighs,   ScanPreset::NewLows,   ScanPreset::RSIOverbought,
        ScanPreset::RSIOversold, ScanPreset::NearEarnings, ScanPreset::MostActive,
        ScanPreset::Custom
    };
    for (auto p : presets) {
        std::string label = ScanPresetLabel(p);
        REQUIRE_FALSE(label.empty());
        REQUIRE(label != "?");
    }
}

TEST_CASE("AssetClassLabel returns correct strings", "[scanner]") {
    REQUIRE(std::string(core::AssetClassLabel(core::AssetClass::Stocks))  == "Stocks");
    REQUIRE(std::string(core::AssetClassLabel(core::AssetClass::Indexes)) == "Indexes");
    REQUIRE(std::string(core::AssetClassLabel(core::AssetClass::ETFs))    == "ETFs");
    REQUIRE(std::string(core::AssetClassLabel(core::AssetClass::Futures)) == "Futures");
}

// ── ScanResult struct defaults ────────────────────────────────────────────────

TEST_CASE("ScanResult struct has sane defaults", "[scanner][defaults]") {
    core::ScanResult r;
    REQUIRE(r.price      == 0.0);
    REQUIRE(r.changePct  == 0.0);
    REQUIRE(r.volume     == 0.0);
    REQUIRE(r.rsi        == 50.0);  // neutral RSI by default
    REQUIRE(r.updatedAt  == 0);
    REQUIRE_FALSE(r.isIndex);
    REQUIRE(r.symbol.empty());
    REQUIRE(r.sparkline.empty());
}

// ── ScanFilter defaults ───────────────────────────────────────────────────────

TEST_CASE("ScanFilter defaults cover the full valid range", "[scanner][defaults]") {
    core::ScanFilter f;
    REQUIRE(f.minPrice     == 0.0);
    REQUIRE(f.maxPrice     >  1e8);   // some very large number
    REQUIRE(f.minChangePct == -100.0);
    REQUIRE(f.maxChangePct ==  100.0);
    REQUIRE(f.minRsi       ==   0.0);
    REQUIRE(f.maxRsi       == 100.0);
    REQUIRE(f.sector.empty());
    REQUIRE(f.exchange.empty());
}

// ── PortfolioData struct defaults ─────────────────────────────────────────────

TEST_CASE("Position struct has sane defaults", "[portfolio][defaults]") {
    core::Position p;
    REQUIRE(p.account.empty());
    REQUIRE(p.quantity       == 0.0);
    REQUIRE(p.avgCost        == 0.0);
    REQUIRE(p.marketPrice    == 0.0);
    REQUIRE_FALSE(p.priced);
    REQUIRE(p.marketValue    == 0.0);
    REQUIRE(p.unrealizedPnL  == 0.0);
    REQUIRE(p.realizedPnL    == 0.0);
    REQUIRE(p.portfolioWeight == 0.0);
    REQUIRE(p.updatedAt      == 0);
    REQUIRE(p.symbol.empty());
}

TEST_CASE("AccountValues struct has sane defaults", "[portfolio][defaults]") {
    core::AccountValues a;
    REQUIRE(a.netLiquidation  == 0.0);
    REQUIRE(a.totalCashValue  == 0.0);
    REQUIRE(a.buyingPower     == 0.0);
    REQUIRE(a.unrealizedPnL   == 0.0);
    REQUIRE(a.leverage        == 0.0);
    REQUIRE(a.updatedAt       == 0);
    REQUIRE(a.accountId.empty());
    REQUIRE(a.baseCurrency.empty());
}

// ── MarketData Bar struct ─────────────────────────────────────────────────────

TEST_CASE("Bar struct fields are zero-initialised by default", "[bar][defaults]") {
    core::Bar b{};
    REQUIRE(b.timestamp == 0.0);
    REQUIRE(b.open      == 0.0);
    REQUIRE(b.high      == 0.0);
    REQUIRE(b.low       == 0.0);
    REQUIRE(b.close     == 0.0);
    REQUIRE(b.volume    == 0.0);
}

// ── PendingBracketStop defaults ──────────────────────────────────────────────

TEST_CASE("PendingBracketStop struct has sane defaults", "[bracket][defaults]") {
    core::PendingBracketStop p;
    REQUIRE(p.symbol.empty());
    REQUIRE(p.stopSide   == core::OrderSide::Buy);
    REQUIRE(p.qty        == 0.0);
    REQUIRE(p.stopPrice  == 0.0);
    REQUIRE(p.tpPrice    == 0.0);
    REQUIRE(p.outsideRth == false);
    REQUIRE(p.useStopLmt == false);
    REQUIRE(p.filledQty   == 0.0);
    REQUIRE(p.stopOrderId == 0);
    REQUIRE(p.tpOrderId   == 0);
}

TEST_CASE("OptionDisplayLabel formats an option and passes stocks through",
          "[option-label]") {
    REQUIRE(core::OptionDisplayLabel("TSLA", "20261016", 320.0, "P")
            == "TSLA Oct16'26 320 Put");
    REQUIRE(core::OptionDisplayLabel("SPX", "20260918", 5500.5, "C")
            == "SPX Sep18'26 5500.5 Call");
    // Non-option (missing fields) → bare symbol.
    REQUIRE(core::OptionDisplayLabel("AAPL", "", 0.0, "") == "AAPL");
}

TEST_CASE("OptionLabelFromLocalSymbol parses an OSI local symbol",
          "[option-label]") {
    // IB pads the root to 6 chars with spaces.
    REQUIRE(core::OptionLabelFromLocalSymbol("TSLA  261016P00320000")
            == "TSLA Oct16'26 320 Put");
    // Fractional strike (5500.500 = 05500500 thousandths).
    REQUIRE(core::OptionLabelFromLocalSymbol("SPX   260918C05500500")
            == "SPX Sep18'26 5500.5 Call");
    // Not an OSI symbol → empty (caller keeps the bare symbol).
    REQUIRE(core::OptionLabelFromLocalSymbol("TSLA").empty());
    REQUIRE(core::OptionLabelFromLocalSymbol("").empty());
    // Wrong right letter → empty.
    REQUIRE(core::OptionLabelFromLocalSymbol("TSLA  261016X00320000").empty());
}

// ── OrderEdit — inline blotter-modify field mapping ───────────────────────────

TEST_CASE("Order history rows expire after a week", "[order-edit][history]") {
    using core::services::OrderHistoryExpired;
    const std::time_t now = 1791000000;
    const std::time_t day = 86400;
    CHECK_FALSE(OrderHistoryExpired(now, now));
    CHECK_FALSE(OrderHistoryExpired(now - 6 * day, now));
    CHECK_FALSE(OrderHistoryExpired(now - 7 * day, now));       // exactly a week: kept
    CHECK(OrderHistoryExpired(now - 7 * day - 1, now));
    CHECK(OrderHistoryExpired(now - 30 * day, now));
    CHECK(OrderHistoryExpired(0, now));                          // no timestamp: can't be aged
    CHECK_FALSE(OrderHistoryExpired(now + 3600, now));           // clock skew: kept
    CHECK(OrderHistoryExpired(now - 2 * day, now, /*keepDays=*/1));
}

TEST_CASE("OrderEditReady needs a size and every price the order has", "[order-edit]") {
    using namespace core::services;
    const OrderEditSpec lmt = OrderEditFields(core::OrderType::Limit);
    CHECK(OrderEditReady(lmt, "15", "1.55", ""));
    CHECK_FALSE(OrderEditReady(lmt, "", "1.55", ""));
    CHECK_FALSE(OrderEditReady(lmt, "0", "1.55", ""));
    CHECK_FALSE(OrderEditReady(lmt, "15", "", ""));

    const OrderEditSpec stpLmt = OrderEditFields(core::OrderType::StopLimit);
    CHECK(OrderEditReady(stpLmt, "15", "1.55", "1.50"));
    CHECK_FALSE(OrderEditReady(stpLmt, "15", "1.55", ""));

    const OrderEditSpec mkt = OrderEditFields(core::OrderType::Market);
    CHECK(OrderEditReady(mkt, "15", "", ""));
}

TEST_CASE("OrderEditFields maps price columns per order type", "[order-edit]") {
    using namespace core::services;
    using T = core::OrderType;

    // Qty + TIF are always editable.
    for (T t : {T::Market, T::Limit, T::Stop, T::StopLimit, T::MIT, T::LIT,
                T::Relative, T::Midprice, T::Trail, T::MOC}) {
        auto s = OrderEditFields(t);
        REQUIRE(s.qty);
        REQUIRE(s.tif);
    }

    // Limit / LOC → primary edits the limit price, no secondary.
    REQUIRE(OrderEditFields(T::Limit).primary   == OrderPriceField::Limit);
    REQUIRE(OrderEditFields(T::Limit).secondary == OrderPriceField::None);
    REQUIRE(OrderEditFields(T::LOC).primary     == OrderPriceField::Limit);

    // Stop → primary is the stop price.
    REQUIRE(OrderEditFields(T::Stop).primary    == OrderPriceField::Stop);

    // StopLimit → stop (primary) + limit (secondary).
    REQUIRE(OrderEditFields(T::StopLimit).primary   == OrderPriceField::Stop);
    REQUIRE(OrderEditFields(T::StopLimit).secondary == OrderPriceField::Limit);

    // MIT trigger (aux); LIT trigger (aux) + limit (secondary).
    REQUIRE(OrderEditFields(T::MIT).primary     == OrderPriceField::Aux);
    REQUIRE(OrderEditFields(T::LIT).primary     == OrderPriceField::Aux);
    REQUIRE(OrderEditFields(T::LIT).secondary   == OrderPriceField::Limit);

    // Relative offset (aux); Midprice cap in the secondary column.
    REQUIRE(OrderEditFields(T::Relative).primary  == OrderPriceField::Aux);
    REQUIRE(OrderEditFields(T::Midprice).secondary == OrderPriceField::Limit);

    // Market / MOC / MTL / Trail / TrailLimit — no inline price edit.
    for (T t : {T::Market, T::MOC, T::MTL, T::Trail, T::TrailLimit}) {
        auto s = OrderEditFields(t);
        REQUIRE(s.primary   == OrderPriceField::None);
        REQUIRE(s.secondary == OrderPriceField::None);
    }
}

TEST_CASE("Get/SetOrderPriceField round-trips the right field", "[order-edit]") {
    using namespace core::services;
    core::Order o;
    SetOrderPriceField(o, OrderPriceField::Limit, 123.45);
    SetOrderPriceField(o, OrderPriceField::Stop,  99.10);
    SetOrderPriceField(o, OrderPriceField::Aux,   1.25);
    REQUIRE(GetOrderPriceField(o, OrderPriceField::Limit) == 123.45);
    REQUIRE(GetOrderPriceField(o, OrderPriceField::Stop)  == 99.10);
    REQUIRE(GetOrderPriceField(o, OrderPriceField::Aux)   == 1.25);
    REQUIRE(o.limitPrice == 123.45);
    REQUIRE(o.stopPrice  == 99.10);
    REQUIRE(o.auxPrice   == 1.25);
    // None is a no-op read/write.
    SetOrderPriceField(o, OrderPriceField::None, 5.0);
    REQUIRE(GetOrderPriceField(o, OrderPriceField::None) == 0.0);
}

TEST_CASE("DrawAppIconRGBA: size, transparent corners, opaque candles", "[appicon]") {
    const int n = 64;
    const auto px = ui::DrawAppIconRGBA(n);
    REQUIRE(px.size() == static_cast<size_t>(n) * n * 4);
    auto at = [&](int x, int y) { return &px[(static_cast<size_t>(y) * n + x) * 4]; };
    REQUIRE(at(0, 0)[3] == 0);              // outside the rounded square
    REQUIRE(at(n - 1, n - 1)[3] == 0);
    REQUIRE(at(n / 2, n - 4)[3] == 255);    // background near the bottom edge
    // Middle candle body (x 512, y 360-600 in 1024 units) is red.
    const uint8_t* red = at(n / 2, n * 480 / 1024);
    REQUIRE(red[3] == 255);
    REQUIRE(red[0] > 200);
    REQUIRE(red[1] < 100);
    REQUIRE(ui::DrawAppIconRGBA(0).empty());
}

TEST_CASE("NextBracketFillStep sizes exits to the quantity filled",
          "[order-edit][bracket-fill]") {
    using core::services::NextBracketFillStep;
    SECTION("full fill in one go") {
        auto s = NextBracketFillStep(0, 100, 100, false);
        CHECK(s.exitQty == 100); CHECK(s.placeNew); CHECK(s.done);
    }
    SECTION("30 then 70 of 100") {
        auto a = NextBracketFillStep(0, 30, 100, false);
        CHECK(a.exitQty == 30); CHECK(a.placeNew); CHECK_FALSE(a.done);
        auto b = NextBracketFillStep(30, 70, 100, true);
        CHECK(b.exitQty == 100); CHECK_FALSE(b.placeNew); CHECK(b.done);
    }
    SECTION("overfill clamps to the entry quantity") {
        auto s = NextBracketFillStep(80, 50, 100, true);
        CHECK(s.exitQty == 100); CHECK(s.done);
    }
    SECTION("zero or negative fill does nothing") {
        for (double q : { 0.0, -5.0 }) {
            auto s = NextBracketFillStep(30, q, 100, true);
            CHECK(s.exitQty == 0); CHECK_FALSE(s.placeNew); CHECK_FALSE(s.done);
        }
    }
}

TEST_CASE("OrderProtectsPosition matches symbol, side, type, status and account",
          "[order-edit][guard]") {
    using core::services::OrderProtectsPosition;
    core::Order o;
    o.symbol = "AAPL"; o.side = core::OrderSide::Sell; o.type = core::OrderType::Stop;
    o.status = core::OrderStatus::Working; o.quantity = 100; o.account = "U1";
    const auto sell = core::OrderSide::Sell;
    CHECK(OrderProtectsPosition(o, "AAPL", sell, "U1"));
    CHECK_FALSE(OrderProtectsPosition(o, "MSFT", sell, "U1"));
    CHECK_FALSE(OrderProtectsPosition(o, "AAPL", core::OrderSide::Buy, "U1"));
    auto t = o; t.type = core::OrderType::Limit;
    CHECK_FALSE(OrderProtectsPosition(t, "AAPL", sell, "U1"));
    t = o; t.status = core::OrderStatus::Filled;
    CHECK_FALSE(OrderProtectsPosition(t, "AAPL", sell, "U1"));
    t = o; t.quantity = 0;
    CHECK_FALSE(OrderProtectsPosition(t, "AAPL", sell, "U1"));
    t = o; t.account = "U2";
    CHECK_FALSE(OrderProtectsPosition(t, "AAPL", sell, "U1"));
    t = o; t.account.clear();
    CHECK(OrderProtectsPosition(t, "AAPL", sell, "U1"));
}

#include "core/services/NumberFormat.h"

TEST_CASE("PriceDecimals: 2 for cents, more only when the price needs it", "[format]") {
    using core::services::PriceDecimals;
    CHECK(PriceDecimals(187.42) == 2);
    CHECK(PriceDecimals(0.34)   == 2);
    CHECK(PriceDecimals(5.0)    == 2);
    CHECK(PriceDecimals(0.725)  == 3);
    CHECK(PriceDecimals(0.3412) == 4);
    CHECK(PriceDecimals(0.0001) == 4);   // a sub-dollar stock's tick
    CHECK(PriceDecimals(0.05)   == 2);
    CHECK(PriceDecimals(-0.2834) == 4);
    CHECK(PriceDecimals(0.12345) == 4);  // capped at 4
    CHECK(PriceDecimals(136.355)  == 2); // sub-penny print at $1 and above
    CHECK(PriceDecimals(129.9524) == 2);
    CHECK(PriceDecimals(1.0001)   == 2);
    CHECK(PriceDecimals(-2.345)   == 2);
}
