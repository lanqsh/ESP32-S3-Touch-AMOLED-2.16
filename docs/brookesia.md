# ESP-Brookesia notes

[简体中文](brookesia_ZH.md) · [Home](../README.md)

`examples/esp-idf/03_esp-brookesia` is a first-party rich UI example that keeps
its embedded upstream `brookesia_core` source unchanged. The local Squareline
demo app has been removed. The example remains in both required ESP-IDF matrix lines.

The optional AI framework is disabled by the existing component configuration.
No compatibility claim beyond the CI matrix is made here, and no upstream tree
documentation is translated or modified.

Gridweaver tries the Wi-Fi networks in `config.local.h` in order, logs the
network name when connecting and after connection, synchronizes Beijing time
using SNTP, and shows the connection and AXP2101 battery status.
The price screen centers text at twice the normal font size, hides `_USDT` and
`_USDC` suffixes. While the screen is active, Gridweaver refreshes data on each
10-second system clock boundary if the previous request has finished. Tap the price screen
for the strategy list. Today TP counts take-profit
trades for the current UTC date; tap a strategy to see its TP and E (ENTRY)
trades with Beijing times, green B (buy), and red S (sell).
Copy the fallback settings from the `#else` block in `components/gridweaver/config.h`
to the Git-ignored `config.local.h` beside it and fill in the credentials. They are embedded in the firmware,
so do not share firmware containing private credentials.
The device starts Gridweaver automatically at its configured initial brightness.
Strategy and trade pages return to the price screen after 5 minutes of inactivity;
the screen turns off after 30 minutes of inactivity on the price screen. The
inactivity timer restarts when returning to the price screen. Content shifts
slightly every minute to reduce AMOLED burn-in risk.
