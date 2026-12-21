"""Bounded AOT diagnostic profiles shared by the builder and runner."""

DAILY = {"calls": 7_000_000, "ticks": 8_000_000, "timeout": 40.0}
MILESTONE = {"calls": 12_000_000, "ticks": 14_000_000, "timeout": 75.0}
TIERS = {"daily": DAILY, "milestone": MILESTONE}
