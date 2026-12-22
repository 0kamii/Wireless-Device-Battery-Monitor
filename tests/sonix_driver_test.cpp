// Exercise the production SONiX poller without accessing HID hardware.
#include "../src/drivers/drivers.h"
#include <cassert>
#include <cstdio>
#include <deque>
#include <map>

static std::deque<std::vector<BYTE>> replies;
static int opens, writes, infoWrites;
static bool openOk = true, writeOk = true, consumeTimeout = false;
static int waitedMs;
static std::wstring openedPath;
bool HidDev::Open(const HidColl& c) { ++opens; openedPath = c.path; c_ = c; return openOk; }
void HidDev::Close() {}
void HidDev::Flush() {}
bool HidDev::Write(const std::vector<BYTE>& request, int ms) {
    std::vector<BYTE> expected(33, 0);
    expected[1] = 0x20; expected[2] = 1; expected[32] = 0x21;
    if (request != expected) {  // AJAZZ GET_DEVICE_INFO (issue #2854): addr 0, then addr 24 as the last packet
        expected = std::vector<BYTE>(33, 0);
        expected[1] = 0xAA; expected[2] = 0x10; expected[3] = 24;
        if (infoWrites % 2) { expected[4] = 24; expected[7] = 1; }
        assert(request == expected);
        ++infoWrites;
    }
    assert(ms > 0 && ms <= 500);
    if (consumeTimeout) { Sleep(ms); waitedMs += ms; }
    ++writes;
    return writeOk;
}
int HidDev::Read(std::vector<BYTE>& reply, int ms) {
    assert(ms > 0 && ms <= 2000);  // 2000: the Lofree LF2-v1 wait
    if (consumeTimeout) { Sleep(ms); waitedMs += ms; }
    if (replies.empty()) return -1;
    reply = replies.front(); replies.pop_front();
    return reply.empty() ? -1 : static_cast<int>(reply.size());
}
std::wstring HidProduct(const HidColl&) { return L"Keyboard 2.4G"; }
std::wstring Hex4(USHORT value) {
    wchar_t result[5]; swprintf(result, 5, L"%04X", value); return result;
}
static HidColl Collection(USHORT vid = 0x342D, USHORT pid = 0xE479, int iface = 1) {
    HidColl c; c.vid = vid; c.pid = pid; c.iface = iface;
    c.caps.UsagePage = 0xFF60; c.caps.Usage = 0x61;
    c.caps.InputReportByteLength = c.caps.OutputReportByteLength = 33;
    return c;
}
static PollContext Poll(HidColl collection, std::deque<std::vector<BYTE>> input) {
    opens = writes = infoWrites = 0; replies = input;
    PollContext ctx; ctx.colls = {collection}; PollSonix(ctx); return ctx;
}
int main() {
    for (auto id : {std::pair<USHORT, USHORT>{0x05AC, 0x024F},
        {0x0C45, 0xFEFE},
        {0x0C45, 0xFDFD},
        {0x342D, 0xE479},
        {0x342D, 0xE411}, // RSQ_20055_2.4G (issue #3808, interface 1)
        {0x342D, 0xE489}, // EPOMAKER Galaxy100 (#3802): FF60/0061 on interface 2
        {0x342D, 0xE485},
        {0x342D, 0xE4BC},
        {0x342D, 0xE4C2},
        {0x342D, 0xE407},
        {0x388D, 0x0003},
        {0x0DB0, 0x0CA0},
        {0x36B0, 0x30BD},
        {0x342D, 0xE51A},
        {0x342D, 0xE487},
        {0x342D, 0xE537},
        {0x19F5, 0x3245},
        {0x362D, 0xD028},
        {0x362D, 0xD030},
        {0x362D, 0xD101},
        {0x342D, 0xE49F}}) {
        int iface = (id.first == 0x05AC || id.first == 0x0C45) ? 3 :
                    (id.first == 0x342D && id.second == 0xE489) ? 2 : 1;
        auto ctx = Poll(Collection(id.first, id.second, iface), {{0x20, 1, 0, 73}});
        assert(ctx.out.size() == 1 && ctx.out[0].percent == 73);
        assert(ctx.out[0].key == L"sonix:" + Hex4(id.first) + L":" + Hex4(id.second));
        assert(ctx.out[0].name == L"Keyboard" && ctx.out[0].graceSec == 1800);
        assert(ctx.out[0].batteryBand == BatteryBand::Unreported && !ctx.out[0].chargeKnown);
        PollSonix(ctx); assert(opens == 1 && writes == 1);
    }
    // RSQ_20055_2.4G reports SONiX FF60:0061 on MI_01 only.
    for (int iface : {0, 2, 3, 4}) {
        auto ctx = Poll(Collection(0x342D, 0xE411, iface), {{0x20, 1, 0, 73}});
        assert(ctx.out.empty() && opens == 0 && writes == 0);
    }
    auto wrongSize = Collection(0x342D, 0xE411, 1);
    --wrongSize.caps.InputReportByteLength;
    assert(Poll(wrongSize, {{0x20, 1, 0, 73}}).out.empty() && opens == 0);
    wrongSize = Collection(0x342D, 0xE411, 1);
    --wrongSize.caps.OutputReportByteLength;
    assert(Poll(wrongSize, {{0x20, 1, 0, 73}}).out.empty() && opens == 0);
    // Galaxy100 is matched only on its reported SONiX vendor HID interface (MI_02).
    // In particular, do not probe its other QMK/VIA interface numbers.
    for (int iface : {0, 1, 3}) {
        auto ctx = Poll(Collection(0x342D, 0xE489, iface), {{0x20, 1, 0, 73}});
        assert(ctx.out.empty() && opens == 0 && writes == 0);
    }
    wrongSize = Collection(0x342D, 0xE489, 2);
    --wrongSize.caps.OutputReportByteLength;
    assert(Poll(wrongSize, {{0x20, 1, 0, 73}}).out.empty() && opens == 0);
    for (int level : {0, 1, 73, 100, 101, 255}) {
        auto ctx = Poll(Collection(), {{0x20, 1, 0, static_cast<BYTE>(level)}});
        bool connected = level >= 1 && level <= 100;
        assert(ctx.out.size() == 1 && ctx.out[0].connected == connected);
        assert(ctx.out[0].percent == (connected ? level : -1));
    }
    for (int fault = 0; fault < 8; ++fault) {
        auto c = Collection();
        if (fault == 0) c.vid = 0xFFFF;
        if (fault == 1) c.pid = 0xFFFF;
        if (fault == 2) ++c.caps.UsagePage;
        if (fault == 3) ++c.caps.Usage;
        if (fault == 4) --c.caps.InputReportByteLength;
        if (fault == 5) --c.caps.OutputReportByteLength;
        if (fault == 6) c = Collection(0x05AC, 0x024F, 1);
        if (fault == 7) c = Collection(0x36B0, 0x3002, 1); // PMO/VIA shared ID stays excluded.
        assert(Poll(c, {{0x20, 1, 0, 73}}).out.empty() && opens == 0);
    }
    auto noisy = Poll(Collection(), {{0x20}, {0, 1, 0, 73},
        {0x20, 2, 0, 73},
        {0x20, 1, 1, 73},
        {0x20, 1, 0, 73}});
    assert(noisy.out.size() == 1 && writes == 1);
    assert(Poll(Collection(), {{},
        {0x20, 1, 0, 73}}).out.size() == 1 && writes == 2);
    assert(Poll(Collection(), {}).out.empty() && writes == 2);
    openOk = false;
    assert(Poll(Collection(), {}).out.empty() && writes == 0);
    openOk = true; writeOk = false;
    assert(Poll(Collection(), {}).out.empty() && writes == 2);
    // AJAZZ AK820 Max Plus on 0C45:FEFE (issue #2854): 20 01 echoes level 0, GET_DEVICE_INFO has the level.
    auto info = [](BYTE addr, BYTE mode, BYTE level, BYTE charge) {
        std::vector<BYTE> r(32, 0);
        r[0] = 0x55; r[1] = 0x10; r[2] = 24; r[3] = addr;
        if (addr == 0) { r[8 + 16] = mode; r[8 + 17] = level; r[8 + 18] = charge; }
        return r;
    };
    writeOk = true;
    auto ak820 = Collection(0x0C45, 0xFEFE, 3);
    auto capture = info(0, 2, 0x63, 0);  // the reporter's first reply
    const BYTE head[] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x92, 0x45, 0x0C, 0x44, 0x80, 0x49, 0x01};
    std::copy(head, head + sizeof head, capture.begin() + 3);
    auto ctx = Poll(ak820, {{0x20, 1, 0, 0}, capture, info(24, 0, 0, 0)});
    assert(ctx.out.size() == 1 && ctx.out[0].connected && ctx.out[0].percent == 99 && !ctx.out[0].charging);
    assert(writes == 3 && infoWrites == 2);
    ctx = Poll(Collection(0x0C45, 0xFDFD, 3), {{0x20, 1, 0, 0}, info(0, 2, 40, 1), info(24, 0, 0, 0)});
    assert(ctx.out.size() == 1 && ctx.out[0].percent == 40 && ctx.out[0].charging);
    // No reply to 20 01 at all: GET_DEVICE_INFO is still tried.
    ctx = Poll(ak820, {{}, {}, info(0, 2, 55, 0), info(24, 0, 0, 0)});
    assert(ctx.out.size() == 1 && ctx.out[0].percent == 55 && writes == 4);
    // Replies with the wrong address or command are skipped.
    auto wrongAddr = info(0, 2, 70, 0); wrongAddr[3] = 8;
    auto wrongCmd = info(0, 2, 70, 0); wrongCmd[1] = 0x11;
    ctx = Poll(ak820, {{0x20, 1, 0, 0}, wrongAddr, wrongCmd, info(0, 2, 66, 0), info(24, 0, 0, 0)});
    assert(ctx.out.size() == 1 && ctx.out[0].percent == 66);
    // Implausible or missing info keeps the 20 01 result (off), or drops a silent dongle.
    for (auto bad : {info(0, 4, 50, 0), info(0, 2, 0, 0), info(0, 2, 101, 0)}) {
        ctx = Poll(ak820, {{0x20, 1, 0, 0}, bad, info(24, 0, 0, 0)});
        assert(ctx.out.size() == 1 && !ctx.out[0].connected && !ctx.out[0].charging);
    }
    ctx = Poll(ak820, {{0x20, 1, 0, 0}});
    assert(ctx.out.size() == 1 && !ctx.out[0].connected && infoWrites == 1);
    assert(Poll(ak820, {}).out.empty());
    // A level from 20 01 is used as is; other dongles never get the AJAZZ request.
    assert(Poll(ak820, {{0x20, 1, 0, 73}}).out[0].percent == 73 && infoWrites == 0);
    ctx = Poll(Collection(0x05AC, 0x024F, 3), {{0x20, 1, 0, 0}});
    assert(ctx.out.size() == 1 && !ctx.out[0].connected && infoWrites == 0 && writes == 1);
    // Lofree Flow 2 (388D:0002): LF2-v1 replies only, and only with the receiver's interface-0 collection.
    auto flowVia = Collection(0x388D, 0x0002, 2);
    HidColl flowRx; flowRx.vid = 0x388D; flowRx.pid = 0x0002; flowRx.iface = 0; flowRx.path = L"rx";
    flowRx.caps.UsagePage = 0x0001; flowRx.caps.Usage = 0;
    flowRx.caps.InputReportByteLength = flowRx.caps.OutputReportByteLength = 64;
    flowVia.path = L"via";
    auto lf2 = [](BYTE level, BYTE status) {
        std::vector<BYTE> r(32, 0);
        r[0] = 0x20; r[1] = 1; r[3] = level; r[4] = status; r[5] = 'L'; r[6] = 'F'; r[7] = '2'; r[8] = 1;
        unsigned sum = 0;
        for (int i = 0; i < 31; i++) sum += r[i];
        r[31] = (BYTE)sum;
        return r;
    };
    auto pollFlow = [&](std::deque<std::vector<BYTE>> input, bool withReceiver = true) {
        openOk = writeOk = true;
        opens = writes = 0; replies = input;
        PollContext ctx; ctx.colls = {flowVia};
        if (withReceiver) ctx.colls.push_back(flowRx);
        PollSonix(ctx);
        return ctx;
    };
    auto flow = pollFlow({lf2(0, 1)});  // 0% is a real LF2-v1 reading
    assert(flow.out.size() == 1 && flow.out[0].percent == 0 && flow.out[0].name == L"Lofree Flow 2");
    flow = pollFlow({lf2(64, 1)});
    assert(flow.out.size() == 1 && flow.out[0].percent == 64 && flow.out[0].key == L"sonix:388D:0002");
    flow = pollFlow({lf2(0xFF, 0)});  // no reading yet: shown without a level
    assert(flow.out.size() == 1 && flow.out[0].percent == -1);
    auto checksum = [](std::vector<BYTE> r) {
        unsigned sum = 0;
        for (int i = 0; i < 31; ++i) sum += r[i];
        r[31] = (BYTE)sum;
        return r;
    };
    auto power = [&](BYTE level, BYTE code) {
        auto r = lf2(level, 1);
        r[9] = 0x50; r[10] = 1; r[11] = code;
        r[12] = level <= 5 ? 2 : level <= 20 ? 1 : 0;
        return checksum(r);
    };
    for (BYTE level : {0, 5, 6, 20, 21, 100}) {
        for (BYTE code : {0, 0x64, 0x65, 0x66}) {
            flow = pollFlow({power(level, code)});
            assert(flow.out.size() == 1 && flow.out[0].percent == level);
            auto& status = flow.out[0];
            assert(status.batteryBand == (level <= 5 ? BatteryBand::Critical :
                   level <= 20 ? BatteryBand::Low : BatteryBand::Normal));
            assert(status.chargeKnown == (code != 0));
            assert(status.charging == (code == 0x64) && status.full == (code == 0x66));
        }
    }
    // Fresh polls cannot inherit charging/full/band evidence from an earlier response.
    for (auto r : {lf2(100, 1), lf2(0xFF, 0)}) {
        flow = pollFlow({r});
        assert(flow.out.size() == 1 && !flow.out[0].chargeKnown);
        assert(!flow.out[0].charging && !flow.out[0].full);
        assert(flow.out[0].batteryBand == BatteryBand::Unreported);
    }
    // Malformed or unsupported telemetry is ignored without classifying the receiver as stock.
    for (int fault = 0; fault < 12; ++fault) {
        auto r = power(50, 0x64);
        if (fault == 0) r[9] = 0x51;
        if (fault == 1) r[10] = 2;
        if (fault == 2) r[11] = 1;
        if (fault == 3) r[12] = 1;
        if (fault == 4) r[13] = 1;
        if (fault == 5) r[30] = 1;
        if (fault == 6) { r[3] = 0xFF; r[4] = 0; }
        if (fault == 7) r[8] = 2;
        if (fault == 8) r[5] = 'X';
        if (fault == 9) r[4] = 0;
        if (fault == 10) r[3] = 101;
        r = checksum(r);
        if (fault == 11) r.resize(16);
        assert(pollFlow({r}).out.empty() && writes == 2);
        flow = pollFlow({lf2(50, 1)});
        assert(flow.out.size() == 1 && !flow.out[0].chargeKnown && !flow.out[0].charging);
        // Invalid telemetry followed by a valid response in the same read loop is accepted.
        flow = pollFlow({r, power(5, 0x66)});
        assert(flow.out.size() == 1 && flow.out[0].full && flow.out[0].percent == 5 && writes == 1);
    }
    auto badSum = lf2(50, 1); badSum[31] ^= 1;
    assert(pollFlow({badSum}).out.empty());
    assert(pollFlow({lf2(50, 1)}, false).out.empty() && opens == 0);  // cable: not the receiver
    // The full request echo also suppresses probes until the receiver is unplugged.
    std::vector<BYTE> echo(32, 0); echo[0] = 0x20; echo[1] = 1; echo[31] = 0x21;
    assert(pollFlow({echo}).out.empty() && writes == 1);
    assert(pollFlow({power(50, 0x64)}).out.empty() && opens == 0);
    pollFlow({}, false);
    // Stock firmware echoes the request without the LF2 signature: never a level, and not asked again.
    assert(pollFlow({{0x20, 1, 0, 73}}).out.empty() && writes == 1);
    assert(pollFlow({lf2(50, 1)}).out.empty() && opens == 0);
    pollFlow({}, false);  // receiver unplugged: the next one is asked again
    assert(pollFlow({lf2(50, 1)}).out.size() == 1);
    // Bound paths are paired only with their physical receiver, never a cable
    // sharing the product ID. These misses carry outcomes for presence retention.
    flowVia.transportId = L"private-receiver-A";
    flowRx.transportId = flowVia.transportId;
    auto boundPoll = [&](std::deque<std::vector<BYTE>> input) {
        opens = writes = 0; replies = input;
        PollContext ctx; ctx.colls = {flowVia, flowRx}; PollSonix(ctx); return ctx;
    };
    flow = boundPoll({power(5, 0x66)});
    assert(flow.out.size() == 1 && flow.out[0].rawReportPolicy);
    assert(flow.out[0].outcome == BatteryOutcome::Reported && flow.out[0].reportTick > 0);
    assert(!flow.out[0].reportUtc.empty() && flow.out[0].reportSeconds > 0);
    assert(flow.out[0].full && flow.out[0].chargeKnown && flow.out[0].percent == 5);
    const auto boundKey = flow.out[0].key;
    assert(boundKey.find(L"private") == std::wstring::npos);
    assert(flow.out[0].transportId == flowVia.transportId);
    assert(!flow.out[0].cacheIdentity.empty() && flow.out[0].graceSec == 0);
    flow = boundPoll({});
    assert(flow.out.size() == 1 && flow.out[0].key == boundKey && writes == 2);
    assert(flow.out[0].outcome == BatteryOutcome::NoResponse && !flow.out[0].asleep);
    assert(flow.out[0].percent == -1 && !flow.out[0].chargeKnown && !flow.out[0].full);
    assert(flow.out[0].reportTick == 0 && flow.out[0].reportUtc.empty());
    flow = boundPoll({lf2(0xFF, 0)});
    assert(flow.out.size() == 1 && flow.out[0].outcome == BatteryOutcome::Unavailable);
    flow = boundPoll({badSum});
    assert(flow.out.size() == 1 && flow.out[0].outcome == BatteryOutcome::InvalidResponse);
    openOk = false;
    flow = boundPoll({});
    assert(flow.out.size() == 1 && flow.out[0].outcome == BatteryOutcome::QueryFailed && writes == 0);
    openOk = true; writeOk = false;
    flow = boundPoll({});
    assert(flow.out.size() == 1 && flow.out[0].outcome == BatteryOutcome::QueryFailed && writes == 1);
    writeOk = true;
    flowRx.transportId = L"different-receiver";
    assert(boundPoll({lf2(50, 1)}).out.empty() && opens == 0);
    flowRx.transportId = flowVia.transportId;
    auto cable = flowVia; cable.transportId = L"cable"; cable.path = L"cable-via";
    replies = {lf2(50, 1)}; opens = writes = 0;
    PollContext pair; pair.colls = {cable, flowVia, flowRx}; PollSonix(pair);
    assert(pair.out.size() == 1 && openedPath == flowVia.path && opens == 1);
    // Distinct receiver identities yield distinct public ordinal keys.
    auto rx2 = flowRx; rx2.transportId = L"private-receiver-B"; rx2.path = L"rx2";
    auto via2 = flowVia; via2.transportId = rx2.transportId; via2.path = L"via2";
    replies = {lf2(40, 1), lf2(60, 1)};
    PollContext two; two.colls = {flowVia, flowRx, via2, rx2}; PollSonix(two);
    assert(two.out.size() == 2 && two.out[0].key != two.out[1].key);
    assert(two.out[1].key.find(L"private") == std::wstring::npos);
    {   // Moved to a non-removable port: no common container, but the same key as before.
        auto rx3 = flowRx, via3 = flowVia;
        rx3.transportId = L"path:rx3"; rx3.path = L"rx3";
        via3.transportId = L"path:via3"; via3.path = L"via3";
        replies = {lf2(50, 1)};
        PollContext moved; moved.colls = {via3, rx3}; PollSonix(moved);
        assert(moved.out.size() == 1 && moved.out[0].key == boundKey);
    }
    // Stock suppression survives polling and clears on removal of the collection.
    assert(boundPoll({echo}).out.empty() && writes == 1);
    assert(boundPoll({lf2(50, 1)}).out.empty() && opens == 0);
    PollContext removed; PollSonix(removed);
    assert(boundPoll({lf2(50, 1)}).out.size() == 1);
    // Real timeout stubs charge the write and read waits against one budget.
    consumeTimeout = true; waitedMs = 0;
    const auto started = GetTickCount64();
    flow = boundPoll({});
    const auto elapsed = GetTickCount64() - started;
    consumeTimeout = false;
    assert(flow.out.size() == 1 && flow.out[0].outcome == BatteryOutcome::NoResponse);
    assert(writes == 2 && waitedMs <= 4000 && elapsed < 4500);
    puts("SONiX driver tests passed (21 receiver IDs, RSQ and Galaxy100 interface filtering, Lofree Flow 2 LF2-v1, AJAZZ GET_DEVICE_INFO)");
}
