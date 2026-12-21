"""Bounded AOT diagnostic profiles shared by the builder and runner."""

# The ABI decrements a 64-bit tick counter. Start it at its maximum value
# for normal runs so it measures guest work without imposing a third limit.
TICK_COUNTER_START = (1 << 64) - 1
DAILY = {"calls": 7_000_000, "timeout": 40.0}
MILESTONE = {"calls": 12_000_000, "timeout": 75.0}
TIERS = {"daily": DAILY, "milestone": MILESTONE}
