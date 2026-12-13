// bt_session::Gate: how often a Bluetooth headphone driver may open an RFCOMM session.
#include "../src/drivers/bt_session_gate.h"

#include <cstdio>

namespace {
int failures = 0;
void Check(bool ok, const char* expression, int line) {
    if (!ok) { std::printf("FAIL line %d: %s\n", line, expression); ++failures; }
}
#define CHECK(x) Check((x), #x, __LINE__)
}  // namespace

int main() {
    using namespace bt_session;
    Gate<int> g;
    const std::uint64_t a = 0x88C9E8390284, b = 0x001122334455;
    std::uint64_t t = 1000000;

    // A device seen for the first time is asked at once; then not again for kMinGapMs, with the reading reused.
    CHECK(g.MayOpen(a, t) && !g.Last(a));
    g.Succeeded(a, t, 70);
    for (std::uint64_t step : { 250ULL, 2500ULL, 3000ULL, 15000ULL, static_cast<unsigned long long>(kMinGapMs - 1) }) {
        CHECK(!g.MayOpen(a, t + step));
        CHECK(g.Last(a) && *g.Last(a) == 70);
    }
    CHECK(g.MayOpen(a, t + kMinGapMs));
    CHECK(g.MayOpen(b, t));  // each device has its own schedule

    // A device that does not answer is left alone for 5, 10, 20, 30, 30 min and has no reading to reuse.
    t += kMinGapMs;
    for (std::uint64_t minutes : { 5ULL, 10ULL, 20ULL, 30ULL, 30ULL }) {
        CHECK(g.MayOpen(a, t));
        g.Failed(a, t);
        CHECK(!g.Last(a));
        CHECK(!g.MayOpen(a, t + minutes * 60000 - 1) && g.MayOpen(a, t + minutes * 60000));
        t += minutes * 60000;
    }
    g.Succeeded(a, t, 64);  // an answer resets the backoff
    CHECK(*g.Last(a) == 64 && !g.MayOpen(a, t + kMinGapMs - 1) && g.MayOpen(a, t + kMinGapMs));

    // A device that disconnected is forgotten, so it is asked again as soon as it reconnects.
    g.Succeeded(b, t, 50);
    g.Keep({ b });
    CHECK(g.MayOpen(a, t) && !g.Last(a));
    CHECK(!g.MayOpen(b, t) && *g.Last(b) == 50);

    if (failures) return 1;
    std::puts("Bluetooth session gate tests passed");
    return 0;
}
