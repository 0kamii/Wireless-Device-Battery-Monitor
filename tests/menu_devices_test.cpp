// Which devices BatteryHub's menu lists itself (src/menu_devices.h).
#include "../src/menu_devices.h"

#include <cstdio>

using menu_devices::Item;
using menu_devices::Pick;

static int failed = 0;
static void Check(bool ok, const char* what) {
    if (!ok) ++failed, std::printf("FAIL: %s\n", what);
}

int main() {
    using V = std::vector<size_t>;
    const Item shown{ false, true }, hidden{ false, false }, low{ true, true };
    Check(Pick({}).empty(), "no devices");
    Check(Pick({ hidden }) == V{ 0 }, "one device, even a hidden one");
    Check(Pick(std::vector<Item>(7, shown)).size() == 7, "seven devices: no submenu for the last one alone");
    Check(Pick(std::vector<Item>(8, shown)) == (V{ 0, 1, 2, 3, 4, 5 }), "eight devices: the first six");
    std::vector<Item> many(18, shown);
    many[15] = low;
    Check(Pick(many) == (V{ 0, 1, 2, 3, 4, 15 }), "a low device gets a place, in the usual order");
    many[1] = many[2] = hidden;
    Check(Pick(many) == (V{ 0, 3, 4, 5, 6, 15 }), "hidden devices give way to shown ones");
    Check(Pick(std::vector<Item>(9, low)).size() == 6, "more low devices than places");
    Check(Pick(std::vector<Item>(9, hidden)).size() == 6, "only hidden devices");
    if (!failed) std::printf("menu_devices: all tests passed\n");
    return failed != 0;
}
