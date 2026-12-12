# US stocks 23x5 hours (IB, 6 December 2026) — plan

**Status:** planned 2026-11-28; items 1-4 done in 1.7.8 (2026-12-12), live checks pending. Must ship before **Sunday 6 December
2026**, when IB moves US stocks to 23x5. Small release on the
`futures-and-options` branch (or its own branch from `main` if the futures work
isn't ready to merge by then).

## What IB changes (from the client notice)

| Session (ET) | Hours |
|---|---|
| RTH | 9:30 am - 4:00 pm |
| Pre-market + RTH | 9:00 pm (day before) - 4:00 pm |
| Full extended (Outside RTH) | 9:00 pm - 8:00 pm (next day), 23 h |
| EARLY (overnight ATS only: IBEOS, Blue Ocean) | 8:00 pm - 9:00 pm; Sundays from 6:00 pm |

- Exchanges pause 8:00 - 9:00 pm ET on weekdays.
- A trade after 8:00 pm ET counts toward the **next trade date**.
- Outside RTH orders execute 9:00 pm - 8:00 pm ET.
- SMART orders placed overnight roll into pre-market and RTH.
- The **OVERNIGHT venue** is discontinued: an order sent directly to it is
  rejected. SMART covers overnight liquidity.
- The **'overnight' time-in-force** is retired; a new **'early'** TIF exists on
  the new platforms. Old platforms keep 23x5 through DAY + Outside RTH.
- The user's IB Gateway needs updating around 1 December (outside the app).

## What the app has to change

1. **Remove the OVERNIGHT TIF.** It is offered in the Chart trade panel
   (`ChartWindow.cpp` kTIFs), the Order Book entry form and its blotter edit
   (`TradingWindow.cpp`), the Orders inline edit (`OrdersWindow.cpp`) and the
   IB mapping (`IBKRClient.cpp` kTIFs / the string-to-enum parse;
   `TimeInForce::Overnight` in `OrderData.h`). Take it out of the lists; a saved
   default or an order read back with it becomes DAY + Outside RTH. Keep
   reading IB's "OVERNIGHT" from an existing order so it still shows.
2. **Hide the OVERNIGHT venue** in the Order Book's exchange list (built from
   IB's smart components; OVERNIGHT appears there today). An order can't be
   sent to it after 6 December.
3. **VWAP / CVD day boundary at 8:00 pm ET.** `ChartWindow::ComputeIndicators`
   starts a session at each UTC date change (7 pm ET in winter, 8 pm in
   summer). Use 8:00 pm ET (DST-aware, like `BarSession`), which is IB's new
   trade-date boundary. Pure helper + test (`[vwap]`).

4. **Stock session hours on the chart.** Seen live after 6 December: a stock
   chart with Ext.Hrs on has bars all through 20:00-04:00 ET, which the chart
   shaded and hid as "Overnight" though IB now counts 21:00 on as pre-market.
   `StockBarSession` (MarketData.h): before 6 Dec 2026 18:00 ET it is
   `BarSession`; after it, 20:00-21:00 ET (Sundays from 18:00) is EARLY
   (`Session::Overnight`) and 21:00-09:30 is PreMarket. The chart's Overnight
   checkbox reads **Early** on a stock and hides only that hour. Futures keep
   `BarSession` and their Overnight checkbox. Daily pivots split days at the
   trade date (`TradeDayNumber`: 20:00 ET stocks, 18:00 ET futures) instead of
   the user's local midnight. Also: GTD removed from the chart TIF list (it was
   sent as GTC with no date).

## Not changed (decided)

- **Outside RTH** and the chart bracket's after-hours guard: still correct,
  IB only widens the window.
- **Replay** keeps `BarSession` (a day load is a calendar day; bars after
  20:00 ET belong to the next trade date, which the replay day model doesn't
  have). The "is it regular hours now" guards keep `BarSession` too: RTH is
  unchanged.
- **'early' TIF:** superseded. In TWS API 10.53.01 EARLY is the order flag
  `includeEarly`, not a TIF; added in 1.7.9 as an **Include Early** checkbox
  (Order Book, chart trade panel), sent only to a Gateway with server
  version 228+.

## Live checks (after 6 December, paper)

1. Chart / Order Book TIF lists have no OVERNIGHT; a DAY + Outside RTH order
   placed at 10 pm ET is accepted and works overnight.
2. Order Book exchange list has no OVERNIGHT.
3. VWAP restarts at 8:00 pm ET on an intraday chart with extended hours shown.
4. A stock chart with Ext.Hrs on: 20:00-21:00 ET shaded grey ("Early"),
   21:00 ET to the open blue (pre-market); unticking Early hides only that hour.
   A futures chart still shades 20:00-04:00 as Overnight.
5. (1.7.9) The log's `[ib] server version N` line: with N >= 228 the Include
   Early checkbox is enabled; a DAY limit with it ticked placed between 8 and
   9 pm ET is accepted and can fill. With N < 228 the checkbox is greyed and
   its tooltip says a newer Gateway is needed.
