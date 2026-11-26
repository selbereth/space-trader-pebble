# Space Trader

A menu-driven trading game for Pebble smartwatches, written in C. Buy low, sell high across 8 star systems and finish
100 days with the highest net worth you can.

![Hub](screenshots/hub.png) ![Travel](screenshots/travel.png) ![Pirates](screenshots/pirates.png)

## Features

- 8 trade goods with drifting prices, home-system price gradients and your own price impact
- A star map showing where each system is and what you can reach
- 5 ships (Skiff, Courier, Hauler, Corvette, Freighter) with different cargo, range, weapons and shields
- Fuel range limits, a loan shark, savings, crew wages and dock fees
- Pirates that scale with your wealth, contraband, random events and market news
- Saves automatically and keeps your best score

## Controls

Menus use UP / DOWN / SELECT / BACK. On the trade screen UP buys, DOWN sells and SELECT cycles x1 / x5 / x10 / MAX. On the map UP / DOWN pick a system, or touch it on a watch with a touchscreen.

## Build

Targets `emery` and `basalt`. With the [Pebble SDK](https://developer.repebble.com):

```sh
pebble build
pebble install --emulator emery
```

`python3 -I tools/sim.py` runs a Python port of the rules with bot players, for balance tuning.

## Status

Tested in the emulator only in part; long-game balance has not been play-tested thoroughly.
