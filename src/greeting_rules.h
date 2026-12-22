#pragma once
// When the Christmas greeting's pop-up shows (greeting.cpp): on 25 December by the user's own clock and time zone, once
// it is opened not again that year. Left alone or closed, it comes back later the same day. No Windows API: tested by
// tests/greeting_rules_test.cpp.
#include <cstdint>

namespace greeting_rules {

#ifdef KRISPY_SHOTS  // seconds, so a test sees it come back
constexpr std::uint64_t kStartMs = 2000, kStayMs = 4000, kIgnoredMs = 5000, kClosedMs = 8000;
#else
constexpr std::uint64_t kStartMs = 10 * 1000;           // after the app starts, so it is not lost in the sign-in rush
constexpr std::uint64_t kStayMs = 60 * 1000;            // on screen before it goes away by itself
constexpr std::uint64_t kIgnoredMs = 30 * 60 * 1000;    // left alone: back after this
constexpr std::uint64_t kClosedMs = 3 * 60 * 60 * 1000; // closed with its x: back after this
#endif

// `month`, `day`: the user's local date, never UTC.
constexpr bool IsDay(int month, int day) { return month == 12 && day == 25; }

// `openedYear`: the year it was last opened, 0 for never. `nextAt`: not before this (same clock as `now`, in ms).
constexpr bool Due(int year, int month, int day, int openedYear, std::uint64_t now, std::uint64_t nextAt) {
    return IsDay(month, day) && openedYear != year && now >= nextAt;
}

}  // namespace greeting_rules
