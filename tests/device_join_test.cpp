// Joining two connections of one device: only the same kind of device, and wrong saved joins are undone.
#undef NDEBUG
#include <cassert>
#include <cstdio>

#include "../src/device_prefs.h"

int main() {
    using namespace device_prefs;
    using K = DeviceKind;
    assert(!CanJoin(K::Mouse, K::Headset) && !CanJoin(K::Headset, K::Mouse));
    assert(!CanJoin(K::Mouse, K::Keyboard) && !CanJoin(K::Gamepad, K::Headset) && !CanJoin(K::Phone, K::Speaker));
    assert(CanJoin(K::Mouse, K::Mouse) && CanJoin(K::Headset, K::Headset));
    assert(CanJoin(K::Other, K::Mouse) && CanJoin(K::Headset, K::Other) && CanJoin(K::Speaker, K::Headset));

    Get(L"hyperx:0C9D").joinTo = L"glorious:2022";
    Get(L"bt:mouse").joinTo = L"glorious:2022";
    // The mouse is not there, so its kind is not known: nothing changes yet.
    assert(!SeparateMismatched({ { L"hyperx:0C9D", K::Headset } }));
    assert(Find(L"hyperx:0C9D")->joinTo == L"glorious:2022");
    const std::map<std::wstring, K> all = { { L"glorious:2022", K::Mouse }, { L"hyperx:0C9D", K::Headset }, { L"bt:mouse", K::Mouse } };
    assert(SeparateMismatched(all));
    assert(Find(L"hyperx:0C9D")->joinTo.empty());
    assert(Find(L"bt:mouse")->joinTo == L"glorious:2022");  // two connections of one mouse stay joined
    assert(!SeparateMismatched(all));
    std::puts("device_join_test: ok");
}
