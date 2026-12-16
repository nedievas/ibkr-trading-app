#pragma once
// "Include Early" checkbox shared by the Order Book and the chart trade panel.
// IB's EARLY session (20:00-21:00 ET, US stocks, from 6 Dec 2026) is an order
// flag (includeEarly), not a time in force, and only a Gateway reporting
// server version 228+ takes it.

#include "core/services/IBKRUtils.h"
#include "imgui.h"

#include <string>

// Defined in main.cpp: true while connected to a Gateway that takes
// includeEarly.
bool IbSupportsEarly();

namespace ui {

// EARLY exists only for US stocks: not futures, not indexes.
inline bool EarlyEligible(const std::string& symbol) {
    return !symbol.empty() && !core::services::IsFuturesSymbol(symbol) &&
           !core::services::IsKnownIndexSymbol(symbol);
}

// Draws the checkbox (nothing for a future or index). `locked` disables it,
// e.g. for an on-close order; `notDay` disables it for any TIF but DAY (IB
// refuses GTC + includeEarly, error 10052). Returns the value to send: false
// whenever the flag can't be used, so a saved "on" never reaches IB with it.
inline bool DrawIncludeEarlyCheckbox(bool& value, const std::string& symbol,
                                     bool locked, bool notDay, const char* label) {
    if (!EarlyEligible(symbol)) return false;
    const bool supported = IbSupportsEarly();
    const bool disabled = locked || notDay || !supported;
    bool shown = value && !disabled;
    if (disabled) ImGui::BeginDisabled();
    if (ImGui::Checkbox(label, &shown)) value = shown;
    if (disabled) ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        if (!supported)
            ImGui::SetTooltip("IB's EARLY session (20:00-21:00 ET) needs IB Gateway / TWS\n"
                              "10.53 or newer (server version 228). The log shows the\n"
                              "version of the one you are connected to.");
        else if (locked)
            ImGui::SetTooltip("On-Close orders always execute at the regular session close.");
        else if (notDay)
            ImGui::SetTooltip("Include Early works only with TIF DAY:\n"
                              "IB refuses it on a GTC / IOC / FOK / OPG order.");
        else
            ImGui::SetTooltip("Also let the order fill in IB's EARLY session\n"
                              "(20:00-21:00 ET; Sundays from 18:00).\n"
                              "Sent to IB as includeEarly. Use a limit price.");
    }
    return value && !disabled;
}

}  // namespace ui
