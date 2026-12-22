// The Christmas greeting's pop-up: only on 25 December, back until it is opened, then not again that year.
#undef NDEBUG
#include <cassert>
#include <cstdio>

#include "../src/greeting_rules.h"

using namespace greeting_rules;

int main() {
    // Every day of the year but one: nothing.
    int days = 0;
    for (int m = 1; m <= 12; ++m)
        for (int d = 1; d <= 31; ++d) days += Due(2026, m, d, 0, 1000, 0);
    assert(days == 1);
    assert(Due(2026, 12, 25, 0, 1000, 0));
    assert(!Due(2026, 11, 25, 0, 1000, 0) && !Due(2026, 1, 25, 0, 1000, 0));  // not just any 25th
    assert(!Due(2026, 12, 24, 0, 1000, 0) && !Due(2026, 12, 26, 0, 1000, 0));

    // Left alone or closed: back later the same day, not before, and not on the 26th.
    const std::uint64_t t = 5000000;
    assert(!Due(2026, 12, 25, 0, t + kIgnoredMs - 1, t + kIgnoredMs) && Due(2026, 12, 25, 0, t + kIgnoredMs, t + kIgnoredMs));
    assert(!Due(2026, 12, 25, 0, t + kIgnoredMs, t + kClosedMs) && Due(2026, 12, 25, 0, t + kClosedMs, t + kClosedMs));
    assert(!Due(2026, 12, 26, 0, t + kClosedMs, t + kClosedMs));

    // Opened: not again this year, and again the next.
    assert(!Due(2026, 12, 25, 2026, t, 0));
    assert(Due(2027, 12, 25, 2026, t, 0));
    std::puts("greeting_rules_test: ok");
}
