#pragma once

// ============================================================================
// BracketChildForm — the Close-At-Profit (TP) + Stop-Loss (SL) boxes shared by
// the Options Chain order ticket and (later) the "Attach TP/SL" / "Protect"
// popups. Pure ImGui + the OptionChain bracket helpers; no window/IB coupling,
// so every call site renders and computes identically. See options-brackets.md.
//
// The caller owns a BracketChildState (persisted where it lives) and, each
// frame, builds a BracketContext from the entry it is protecting, calls
// BracketRecompute(state, ctx), then DrawBracketChildForm(state, ctx). It reads
// the resolved prices back off the state to build the closing child orders.
//
// If used more than once in a frame, wrap each call in ImGui::PushID / PopID.
// ============================================================================

#include "imgui.h"
#include "ui/UiScale.h"
#include "core/models/OrderData.h"       // core::Order (children built here)
#include "core/services/NumberFormat.h"
#include "core/services/OptionChain.h"   // BracketClosePrice / BracketPctFromPrice / BracketEstPnL

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace ui {

// Persisted per call site. The enables + $/% modes + percents + stop type +
// TIFs are the "sticky" preference; the resolved prices re-derive from the entry.
struct BracketChildState {
    bool   tpOn         = false;
    bool   slOn         = false;
    bool   tpPctMode    = true;    // true = %, false = $
    bool   slPctMode    = true;
    double tpPct        = 0.50;    // fraction of the entry premium
    double slPct        = 0.50;
    double tpPrice      = 0.0;     // resolved close-net magnitude (display / $ mode)
    double slTrigger    = 0.0;     // resolved stop trigger magnitude
    double slLimit      = 0.0;     // resolved stop-limit magnitude (Stop Limit)
    bool   slLimitManual= false;   // user overrode the auto (= trigger) limit
    int    slStopType   = 1;       // 0 = Stop, 1 = Stop Limit
    int    tpTif        = 1;       // 0 = Day, 1 = GTC
    int    slTif        = 1;
    bool   outsideRth   = false;   // Attach / Protect popup: exits may fill outside RTH
};

// Rebuilt every frame from the entry being protected.
struct BracketContext {
    double entryNetMag    = 0.0;   // |entry net premium|
    bool   creditStrategy = false; // entry was a net credit (short the position)
    double multiplier     = 100.0;
    int    qty            = 1;
    double tick           = 0.01;  // step of the price inputs (the entry's own grid)
    bool   priced         = false; // entryNetMag usable (> 0)
    // The entry net is a position's average cost (commissions included), not
    // an order price, so it says nothing about the contract's price grid.
    bool   costBasisEntry = false;
    // Shares, not an option: priced in cents (1/100 cent under $1), multiplier
    // 1, and smaller % presets.
    bool   stock          = false;
};

// The grid a close price at `mag` is snapped to (IB error 110 otherwise).
inline double BracketTickAt(const BracketContext& c, double mag) {
    if (c.stock) return mag < 1.0 ? 0.0001 : 0.01;
    return core::services::BracketCloseTick(c.entryNetMag, mag, c.costBasisEntry);
}

// Derive the child prices from the context. In % mode the price follows the
// percent; in $ mode the percent follows the typed price. The SL limit tracks
// the trigger until the user overrides it.
inline void BracketRecompute(BracketChildState& s, const BracketContext& c) {
    using core::services::BracketClosePrice;
    using core::services::BracketPctFromPrice;
    auto closeAt = [&](double pct, bool isTP) {
        const double raw = BracketClosePrice(c.entryNetMag, pct, isTP, c.creditStrategy, 0.0);
        const double tick = BracketTickAt(c, raw);
        return tick > 0.0 ? std::round(raw / tick) * tick : raw;
    };
    if (s.tpPctMode) s.tpPrice = closeAt(s.tpPct, /*isTP=*/true);
    else             s.tpPct   = BracketPctFromPrice(c.entryNetMag, s.tpPrice);
    if (s.slPctMode) s.slTrigger = closeAt(s.slPct, /*isTP=*/false);
    else             s.slPct     = BracketPctFromPrice(c.entryNetMag, s.slTrigger);
    if (!s.slLimitManual) s.slLimit = s.slTrigger;
}

// ── Small shared controls ────────────────────────────────────────────────────
inline void BracketDollarPctToggle(bool& pctMode, const char* id) {
    const ImVec4 on(0.30f, 0.55f, 0.95f, 1.0f);
    ImGui::PushID(id);
    if (!pctMode) ImGui::PushStyleColor(ImGuiCol_Button, on);
    if (ImGui::SmallButton("$")) pctMode = false;
    if (!pctMode) ImGui::PopStyleColor();
    ImGui::SameLine(0.0f, em(2));
    if (pctMode) ImGui::PushStyleColor(ImGuiCol_Button, on);
    if (ImGui::SmallButton("%")) pctMode = true;
    if (pctMode) ImGui::PopStyleColor();
    ImGui::PopID();
}

// 10 / 25 / 50 / 75 % quick-set row (2 / 5 / 10 / 20 % for shares). Selecting
// a preset switches to % mode.
inline void BracketPctPresets(double& pct, bool& pctMode, const char* id,
                              bool stock = false) {
    ImGui::PushID(id);
    static const int kOpt[]   = {10, 25, 50, 75};
    static const int kStock[] = {2, 5, 10, 20};
    const int* kP = stock ? kStock : kOpt;
    for (int i = 0; i < 4; ++i) {
        if (i) ImGui::SameLine(0.0f, em(3));
        char b[8];
        std::snprintf(b, sizeof(b), "%d%%", kP[i]);
        const bool active = pctMode && (int)(pct * 100.0 + 0.5) == kP[i];
        if (active) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.30f, 0.55f, 0.95f, 1.0f));
        if (ImGui::SmallButton(b)) { pct = kP[i] / 100.0; pctMode = true; }
        if (active) ImGui::PopStyleColor();
    }
    ImGui::PopID();
}

// ── The two boxes ────────────────────────────────────────────────────────────
inline void DrawBracketChildForm(BracketChildState& s, const BracketContext& c) {
    const ImVec4 kGreen(0.35f, 0.80f, 0.45f, 1.0f);
    const ImVec4 kRed  (0.90f, 0.40f, 0.40f, 1.0f);
    const ImVec4 kDim  (0.65f, 0.66f, 0.70f, 1.0f);
    const char* kTif[] = {"Day", "GTC"};

    // Est. P/L for a close at `closeMag`, sign-aware: a protective stop above
    // cost on a long winner (or a TP overridden past cost) shows a gain, not a
    // fixed "loss". Label + colour follow the sign.
    auto estLine = [&](double closeMag, double pct) {
        const double pnl = core::services::BracketClosePnL(
            c.entryNetMag, closeMag, c.creditStrategy, c.qty, c.multiplier);
        const bool gain = pnl >= 0.0;
        ImGui::TextColored(kDim, gain ? "Est. Profit" : "Est. Loss");
        ImGui::SameLine(0.0f, em(4));
        if (c.priced) ImGui::TextColored(gain ? kGreen : kRed, "%s%.2f (%.2f%%)",
                                         gain ? "+" : "-", std::fabs(pnl), pct * 100.0);
        else          ImGui::TextColored(kDim, "—");
    };

    // Enough decimals for the tick (a sub-dollar stock steps $0.0001) and for
    // the value itself, so every -/+ step shows.
    char fmtBuf[8];
    auto PriceFmt = [&](double v) -> const char* {
        const int d = std::max(core::services::PriceDecimals(c.tick),
                               core::services::PriceDecimals(v));
        std::snprintf(fmtBuf, sizeof(fmtBuf), "%%.%df", d);
        return fmtBuf;
    };

    auto pctReadout = [&](double pct) {
        if (!c.priced) { ImGui::TextColored(kDim, "— from entry"); return; }
        ImGui::TextColored(kDim, "%.2f%% from entry", pct * 100.0);
    };

    // ── Close At Profit (TP) ─────────────────────────────────────────────────
    ImGui::Checkbox("##bcf_tp_on", &s.tpOn);
    ImGui::SameLine(0.0f, em(6));
    ImGui::TextColored(kGreen, "Close At Profit");
    if (s.tpOn) {
        ImGui::Indent(em(10));
        {
            ImGui::TextColored(kDim, "Limit");
            ImGui::SameLine(0.0f, em(6));
            ImGui::SetNextItemWidth(em(90));
            if (ImGui::InputDouble("##bcf_tp_px", &s.tpPrice, c.tick, c.tick * 10.0, PriceFmt(s.tpPrice))) {
                if (s.tpPrice < 0.0) s.tpPrice = 0.0;
                s.tpPctMode = false;                                  // typing = $ mode
                s.tpPct = core::services::BracketPctFromPrice(c.entryNetMag, s.tpPrice);
            }
            ImGui::SameLine(0.0f, em(6));
            BracketDollarPctToggle(s.tpPctMode, "bcf_tpmode");
        }
        BracketPctPresets(s.tpPct, s.tpPctMode, "bcf_tp_ps", c.stock);
        pctReadout(s.tpPct);
        {
            ImGui::TextColored(kDim, "TIF");
            ImGui::SameLine(0.0f, em(6));
            ImGui::SetNextItemWidth(em(64));
            ImGui::Combo("##bcf_tp_tif", &s.tpTif, kTif, 2);
            ImGui::SameLine(0.0f, em(14));
            estLine(s.tpPrice, s.tpPct);
        }
        ImGui::Unindent(em(10));
    }

    // ── Stop Loss (SL) ───────────────────────────────────────────────────────
    ImGui::Checkbox("##bcf_sl_on", &s.slOn);
    ImGui::SameLine(0.0f, em(6));
    ImGui::TextColored(kRed, "Stop Loss");
    if (s.slOn) {
        ImGui::Indent(em(10));
        {
            ImGui::TextColored(kDim, "Type");
            ImGui::SameLine(0.0f, em(6));
            ImGui::SetNextItemWidth(em(104));
            const char* kStop[] = {"Stop", "Stop Limit"};
            ImGui::Combo("##bcf_sl_type", &s.slStopType, kStop, 2);
        }
        {
            ImGui::TextColored(kDim, "Trigger");
            ImGui::SameLine(0.0f, em(6));
            ImGui::SetNextItemWidth(em(90));
            if (ImGui::InputDouble("##bcf_sl_trig", &s.slTrigger, c.tick, c.tick * 10.0, PriceFmt(s.slTrigger))) {
                if (s.slTrigger < 0.0) s.slTrigger = 0.0;
                s.slPctMode = false;
                s.slPct = core::services::BracketPctFromPrice(c.entryNetMag, s.slTrigger);
            }
            ImGui::SameLine(0.0f, em(6));
            BracketDollarPctToggle(s.slPctMode, "bcf_slmode");
        }
        if (s.slStopType == 1) {
            ImGui::TextColored(kDim, "Limit  ");
            ImGui::SameLine(0.0f, em(6));
            ImGui::SetNextItemWidth(em(90));
            if (ImGui::InputDouble("##bcf_sl_lmt", &s.slLimit, c.tick, c.tick * 10.0, PriceFmt(s.slLimit))) {
                if (s.slLimit < 0.0) s.slLimit = 0.0;
                s.slLimitManual = true;
            }
            ImGui::SameLine(0.0f, em(6));
            if (ImGui::SmallButton("= trig")) { s.slLimit = s.slTrigger; s.slLimitManual = false; }
        }
        BracketPctPresets(s.slPct, s.slPctMode, "bcf_sl_ps", c.stock);
        pctReadout(s.slPct);
        {
            ImGui::TextColored(kDim, "TIF");
            ImGui::SameLine(0.0f, em(6));
            ImGui::SetNextItemWidth(em(64));
            ImGui::Combo("##bcf_sl_tif", &s.slTif, kTif, 2);
            ImGui::SameLine(0.0f, em(14));
            estLine(s.slTrigger, s.slPct);
        }
        ImGui::Unindent(em(10));
    }
}

// ── Build the closing children from an entry + bracket state ──────────────────
// `entry` is the order being protected (a fresh chain ticket, a live working
// order, or a synthetic order describing a held position). The child is the
// opposite trade: for a combo, flip every leg's action; for a single leg, flip
// the side. Resolved prices come off `s` (call BracketRecompute first). Signs:
// a single-leg premium is positive; a flipped combo's net is the opposite sign
// of the entry net. `extHours` flags the children outsideRth and upgrades a
// plain Stop to Stop-Limit so a fast move still fills. Children come out fresh
// (no id / parent / oca / fill state) — the caller's main.cpp stamps identity.
// `costBasisEntry`: the entry price is a position's average cost, not an order
// price (see BracketContext).
inline void BuildBracketChildren(const core::Order& entry,
                                 const BracketChildState& s,
                                 bool extHours,
                                 std::vector<core::Order>& out,
                                 bool costBasisEntry = false) {
    out.clear();
    const bool combo = (entry.spec.secType == "BAG");
    auto flip = [&](core::Order c) -> core::Order {
        if (combo) {
            for (auto& L : c.spec.comboLegs)
                L.action = (L.action == "BUY") ? "SELL" : "BUY";
        } else {
            c.side = (c.side == core::OrderSide::Buy) ? core::OrderSide::Sell
                                                      : core::OrderSide::Buy;
        }
        // Fresh child: drop the entry's identity + progress + descrip.
        c.orderId = 0; c.parentId = 0; c.ocaGroup.clear(); c.ocaType = 0;
        c.transmit = true;
        c.status = core::OrderStatus::Pending;
        c.filledQty = 0.0; c.avgFillPrice = 0.0; c.commission = 0.0;
        c.rejectReason.clear(); c.holdReason.clear();
        c.submittedAt = 0; c.updatedAt = 0;
        c.spec.comboLegsDescrip.clear();
        // A child is a Limit / Stop / Stop-Limit: none of the entry's trail,
        // peg or trigger fields apply (a stock entry may be any type).
        c.auxPrice = 0.0; c.trailingPercent = 0.0;
        c.trailStopPrice = 0.0; c.lmtPriceOffset = 0.0;
        return c;
    };
    // Snap every submitted child price to the contract's real grid (IB error 110
    // otherwise — a combo's net tick is coarser than $0.01 for non-penny
    // options). Inferred from the entry net, which IB already accepted; a
    // cost-basis entry uses the grid every class accepts instead.
    BracketContext tc;
    tc.entryNetMag    = std::fabs(entry.limitPrice);
    tc.costBasisEntry = costBasisEntry;
    tc.stock          = (entry.spec.secType == "STK");
    auto closeSigned = [&](double mag) -> double {
        const double signed_ = combo && entry.limitPrice < 0.0 ? mag
                             : combo ? -mag : mag;   // flipped combo net = opp. sign
        const double tick = BracketTickAt(tc, mag);
        return tick > 0.0 ? std::round(signed_ / tick) * tick : signed_;
    };

    if (s.tpOn && s.tpPrice > 0.0) {
        core::Order c = flip(entry);
        c.type       = core::OrderType::Limit;
        c.limitPrice = closeSigned(s.tpPrice);
        c.stopPrice  = 0.0;
        c.tif = s.tpTif == 1 ? core::TimeInForce::GTC : core::TimeInForce::Day;
        // IB refuses GTC with Include Early (error 10052): a GTC child drops it.
        c.includeEarly = c.includeEarly && c.tif == core::TimeInForce::Day;
        c.outsideRth = extHours;
        out.push_back(c);
    }
    if (s.slOn && s.slTrigger > 0.0) {
        core::Order c = flip(entry);
        const bool stopLimit = (s.slStopType == 1) || extHours;
        if (stopLimit) {
            c.type       = core::OrderType::StopLimit;
            c.stopPrice  = closeSigned(s.slTrigger);
            const double lim = (s.slStopType == 1 && s.slLimit > 0.0) ? s.slLimit
                                                                      : s.slTrigger;
            c.limitPrice = closeSigned(lim);
        } else {
            c.type       = core::OrderType::Stop;
            c.stopPrice  = closeSigned(s.slTrigger);
            c.limitPrice = 0.0;
        }
        c.tif = s.slTif == 1 ? core::TimeInForce::GTC : core::TimeInForce::Day;
        // IB refuses GTC with Include Early (error 10052): a GTC child drops it.
        c.includeEarly = c.includeEarly && c.tif == core::TimeInForce::Day;
        c.outsideRth = extHours;
        out.push_back(c);
    }
}

// ── Attach / Protect modal ───────────────────────────────────────────────────
// A compact popup wrapping the TP/SL boxes, used to attach a bracket to a live
// working order (Case A) or protect a held position (Case B). Call every frame
// inside the invoking window; set `open` = true once to trigger it. Returns true
// on the frame the user presses Send, with `out` holding the fresh children
// (the caller fires its OnAttachBracket / OnProtect with the right parentId).
// `extHours` (outside regular hours now) is the starting value of the popup's
// "Fill outside RTH" checkbox; the user can change it either way.
inline bool DrawBracketAttachPopup(const char* popupId, bool& open,
                                   const char* title, const char* summary,
                                   const core::Order& entry,
                                   BracketChildState& st, bool extHours,
                                   std::vector<core::Order>& out,
                                   bool costBasisEntry = false) {
    if (open) { ImGui::OpenPopup(popupId); open = false; st.outsideRth = st.outsideRth || extHours; }
    ImGui::SetNextWindowPos(ImGui::GetWindowViewport()->GetCenter(),
                            ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(em(340), 0), ImGuiCond_Always);
    bool sent = false;
    if (ImGui::BeginPopupModal(popupId, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        const bool combo = (entry.spec.secType == "BAG");
        BracketContext c;
        c.entryNetMag    = std::fabs(entry.limitPrice);
        c.creditStrategy = combo ? (entry.limitPrice < 0.0)
                                 : (entry.side == core::OrderSide::Sell);
        c.stock          = (entry.spec.secType == "STK");
        c.multiplier     = c.stock ? 1.0
                         : entry.spec.multiplier.empty()
                               ? 100.0 : std::atof(entry.spec.multiplier.c_str());
        c.qty            = (int)(entry.quantity > 0 ? entry.quantity : 1);
        c.costBasisEntry = costBasisEntry;
        c.tick           = (costBasisEntry || c.stock)
                               ? BracketTickAt(c, c.entryNetMag)
                               : core::services::InferOptTick(c.entryNetMag);
        c.priced         = c.entryNetMag > 0.0;

        ImGui::TextColored(ImVec4(0.6f, 0.7f, 1.0f, 1.0f), "%s", title);
        ImGui::Separator();
        ImGui::TextUnformatted(summary);
        ImGui::Separator();

        BracketRecompute(st, c);
        DrawBracketChildForm(st, c);

        ImGui::Checkbox("Fill outside RTH##brk_rth", &st.outsideRth);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Let the take-profit and stop-loss work and fill in pre-market\n"
                              "and after-hours too, not only 09:30-16:00 ET.\n"
                              "With it on, a plain Stop is sent as a Stop-Limit (limit = trigger).");

        ImGui::Separator();
        const bool any = st.tpOn || st.slOn;
        const bool priced = c.priced &&
            (!st.tpOn || st.tpPrice   > 0.0) &&
            (!st.slOn || st.slTrigger > 0.0);
        ImGui::BeginDisabled(!(any && priced));
        if (ImGui::Button("Send", ImVec2(em(120), em(24)))) {
            BuildBracketChildren(entry, st, st.outsideRth, out, costBasisEntry);
            sent = true;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(em(120), em(24))) ||
            ImGui::IsKeyPressed(ImGuiKey_Escape))
            ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    return sent;
}

// ── Attach TP / SL to a working order (Orders and Order Book blotters) ───────

// The entry the bracket is measured from. Options and combos as they are;
// shares need a price: the limit, else the stop (Stop), else the trigger
// (MIT / LIT). False when there is none (a Market order) or for other types.
inline bool AttachEntryFor(const core::Order& o, core::Order& out) {
    out = o;
    if (o.spec.secType == "OPT" || o.spec.secType == "BAG")
        return true;
    if (!o.spec.secType.empty() && o.spec.secType != "STK") return false;
    double ref = 0.0;
    if (o.type == core::OrderType::Stop)            ref = o.stopPrice;
    else if (o.limitPrice > 0.0)                     ref = o.limitPrice;
    else if (o.stopPrice > 0.0)                      ref = o.stopPrice;
    else if (o.type == core::OrderType::MIT)         ref = o.auxPrice;
    out.spec.secType    = "STK";
    out.spec.multiplier = "1";
    out.limitPrice      = ref;
    return ref > 0.0;
}

// Fresh popup state: TP on; for shares a stop too, at share-price percents.
inline BracketChildState AttachDefaultsFor(const core::Order& entry) {
    BracketChildState s;
    s.tpOn = true;
    if (entry.spec.secType == "STK") {
        s.slOn  = true;
        s.tpPct = 0.10;
        s.slPct = 0.05;
    }
    return s;
}

// One-line description of the order a bracket is attached to. `comboLabel`
// names a BAG order (the Orders window resolves it; empty = the symbol).
inline std::string AttachSummary(const core::Order& p, const std::string& comboLabel = {}) {
    char buf[160];
    const int d = core::services::PriceDecimals(p.limitPrice);
    if (p.spec.secType == "STK")
        std::snprintf(buf, sizeof(buf), "%s %s %.0f sh %s  @ %.*f",
                      p.symbol.c_str(), core::OrderSideStr(p.side), p.quantity,
                      core::OrderTypeStr(p.type), d, p.limitPrice);
    else if (p.spec.secType == "BAG")
        std::snprintf(buf, sizeof(buf), "%s  Net %+.*f  Qty %.0f",
                      (comboLabel.empty() ? p.symbol : comboLabel).c_str(),
                      d, p.limitPrice, p.quantity);
    else
        std::snprintf(buf, sizeof(buf), "%s %s %.0f %s  @ %.*f  Qty %.0f",
                      p.symbol.c_str(), p.spec.lastTradeDateOrContractMonth.c_str(),
                      p.spec.strike, p.spec.right.c_str(), d, p.limitPrice, p.quantity);
    return buf;
}

}  // namespace ui
