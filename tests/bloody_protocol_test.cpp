// Standalone tests for the Bloody R72 / R73 / R76 / R77 HID protocol parser and device tables.
#include "../src/drivers/bloody_protocol.h"

#include <cassert>
#include <cstdio>
#include <string>
#include <vector>

using namespace Bloody;

int main() {
    // 1. Read-only feature report builders (9 bytes: Report ID 0x00 + 8-byte payload with sum == 0xFF).
    {
        auto fw = FirmwareVersionFeature();
        assert(fw.size() == kCmdFeatLen);
        assert(fw == (std::vector<std::uint8_t>{ 0x00, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x7F }));
        unsigned sum = 0;
        for (size_t i = 1; i < fw.size(); ++i) sum += fw[i];
        assert((sum & 0xFF) == 0xFF);

        auto notify = NotifyReadyFeature();
        assert(notify.size() == kCmdFeatLen);
        assert(notify == (std::vector<std::uint8_t>{ 0x00, 0x80, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80 }));
        sum = 0;
        for (size_t i = 1; i < notify.size(); ++i) sum += notify[i];
        assert((sum & 0xFF) == 0xFF);
    }

    // 2. Shared receiver PID matching (excludes R36 dongles 3001/3003 and wired PIDs).
    {
        assert(IsReceiverPid(0x3031));
        assert(IsReceiverPid(0x3064));
        assert(IsReceiverPid(0x3088));
        assert(IsReceiverPid(0x2088));
        assert(!IsReceiverPid(0x3001));
        assert(!IsReceiverPid(0x3003));
        assert(!IsReceiverPid(0x3065));
        assert(!IsReceiverPid(0x0000));
    }

    // 3. Wired PID & model ID lookup tables (28 R72/R73/R76/R77 models; excludes R36 3002/3004).
    {
        assert(IsWiredPid(0x3065));
        assert(IsWiredPid(0x3066));
        assert(IsWiredPid(0x3139));
        assert(IsWiredPid(0x2149));
        assert(IsWiredPid(0x1149));
        assert(!IsWiredPid(0x3002));
        assert(!IsWiredPid(0x3004));
        assert(!IsWiredPid(0x3031));

        const Model* r72u = FindModelById(0x01);
        assert(r72u && r72u->wiredPid == 0x3065 && std::wstring(r72u->name) == L"Bloody R72 Ultra");
        assert(FindModelByWiredPid(0x3065) == r72u);

        const Model* r72p = FindModelById(0x02);
        assert(r72p && r72p->wiredPid == 0x3066 && std::wstring(r72p->name) == L"Bloody R72 Pro");
        assert(FindModelByWiredPid(0x3066) == r72p);

        const Model* r77u3 = FindModelById(0x38);
        assert(r77u3 && r77u3->wiredPid == 0x3139 && std::wstring(r77u3->name) == L"Bloody R77 Ultra3");
        assert(FindModelByWiredPid(0x3139) == r77u3);

        const Model* r73_61f = FindModelById(0x40);
        assert(r73_61f && r73_61f->wiredPid == 0x2149 && std::wstring(r73_61f->name) == L"Bloody R73-61F Ultra");

        const Model* r72_60e = FindModelById(0x42);
        assert(r72_60e && r72_60e->wiredPid == 0x1149 && std::wstring(r72_60e->name) == L"Bloody R72 Ultra+60E");

        assert(FindModelById(0x00) == nullptr);
        assert(FindModelById(0xFF) == nullptr);
        assert(FindModelByWiredPid(0x3002) == nullptr);
        assert(FindModelByWiredPid(0x3004) == nullptr);
    }

    // 4. ParseFirmwareReply (0x80 reply after hidapi strips leading 0x00 report ID).
    {
        // Live capture from Bloody R72 Ultra on 1956:3031: 80 01 07 00 01 01 00 ...
        FirmwareInfo info;
        assert(ParseFirmwareReply({ 0x80, 0x01, 0x07, 0x00, 0x01, 0x01, 0x00 }, info));
        assert(info.modelId == 0x01);
        assert(info.rfConnected);

        // Disconnected / sleeping mouse behind dongle (byte 5 == 0).
        assert(ParseFirmwareReply({ 0x80, 0x01, 0x07, 0x00, 0x01, 0x00 }, info));
        assert(info.modelId == 0x01);
        assert(!info.rfConnected);

        // Wrong opcode or truncated reply rejected.
        assert(!ParseFirmwareReply({ 0x8B, 0x01, 0x07, 0x00, 0x01, 0x01 }, info));
        assert(!ParseFirmwareReply({ 0x80, 0x01, 0x07, 0x00, 0x01 }, info));
        assert(!ParseFirmwareReply({}, info));
    }

    // 5. ApplyNotifyReport (numbered 0x06 reports on FF01:0001).
    {
        // Live capture from Bloody R72 Ultra: 35%, not charging, dock inactive, end of burst.
        NotifyState s;
        ApplyNotifyReport({ 0x06, 0x56, 0x23, 0x00, 0x00, 0x00, 0x00, 0x00 }, s);
        assert(s.percent == 35 && !s.charging && !s.dockCharging && !s.done);

        // Unrelated notifications in the burst must not disturb state.
        ApplyNotifyReport({ 0x06, 0x87, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 }, s);
        ApplyNotifyReport({ 0x06, 0x81, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 }, s);
        assert(s.percent == 35 && !s.charging && !s.done);

        // Dock status inactive, then end-of-burst marker 0x55 0xBB.
        ApplyNotifyReport({ 0x06, 0x58, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 }, s);
        assert(!s.dockCharging && !s.done);
        ApplyNotifyReport({ 0x06, 0x55, 0xBB, 0x66, 0xCC, 0x77, 0xDD, 0x88 }, s);
        assert(s.done);

        // Leading 0x55 0xBB keepalive arriving BEFORE 0x56 (observed live on 1956:3031) must NOT end burst early.
        NotifyState lead;
        ApplyNotifyReport({ 0x06, 0x55, 0xBB, 0x66, 0xCC, 0x77, 0xDD, 0x88 }, lead);
        assert(!lead.done && lead.percent == -1);
        ApplyNotifyReport({ 0x06, 0x56, 0x3C, 0x00, 0x00, 0x00, 0x00, 0x00 }, lead);
        assert(lead.percent == 60 && !lead.done);
        ApplyNotifyReport({ 0x06, 0x55, 0xBB, 0x66, 0xCC, 0x77, 0xDD, 0x88 }, lead);
        assert(lead.done);
    }

    // 6. Charging, dock charging, unknown sentinel (0xFF), and invalid percentages.
    {
        NotifyState s;
        ApplyNotifyReport({ 0x06, 0x56, 0x64, 0x01, 0x00, 0x00, 0x00, 0x00 }, s);
        assert(s.percent == 100 && s.charging);

        NotifyState dock;
        ApplyNotifyReport({ 0x06, 0x56, 0x50, 0x00, 0x00, 0x00, 0x00, 0x00 }, dock);
        ApplyNotifyReport({ 0x06, 0x58, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00 }, dock);
        assert(dock.percent == 80 && !dock.charging && dock.dockCharging);

        // 0xFF (unknown / asleep) and >100 must NOT clamp to 100.
        NotifyState unk;
        ApplyNotifyReport({ 0x06, 0x56, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00 }, unk);
        assert(unk.percent == -1);
        ApplyNotifyReport({ 0x06, 0x56, 0x65, 0x00, 0x00, 0x00, 0x00, 0x00 }, unk);
        assert(unk.percent == -1);

        // Wrong report ID or short report ignored.
        ApplyNotifyReport({ 0x05, 0x56, 0x32, 0x01, 0x00, 0x00, 0x00, 0x00 }, unk);
        ApplyNotifyReport({ 0x06, 0x56, 0x32 }, unk);
        ApplyNotifyReport({ 0x06, 0x55 }, unk);
        assert(unk.percent == -1 && !unk.done);
    }

    std::puts("Bloody protocol tests passed");
    return 0;
}
