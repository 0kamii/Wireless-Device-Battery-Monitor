// GameSir Cyclone Pro (T4cp) on its 2.4 GHz dongle (3537:1015) and GameSir G8+ over Bluetooth.
// Both pads keep advertising over Bluetooth LE ("GameSir-Cyclone Pro" / "GameSir-G8+") and answer
// GameSir's phone-app "base info" request there:
//   service 0x8650, characteristic 0x865F: enable notifications, write 01 01
//   the pad notifies a 19-byte packet whose last byte is the battery (gamesir_ble_protocol.h)
// 01 01 is a read-only "get base info" request (no setting is changed); notifications are switched
// back off afterwards. Service 0xFF10 on the same pad is the firmware-update channel: never touched.
// Protocol reference: github.com/bpbp-boop/GameSirBattery (worked out from GameSir's Android app,
// BluetoothLeService); tested on a real Cyclone Pro on its dongle and a real GameSir G8+ (BLE
// capture: A0 5A 59 3E 0A F9 00 01 00 05 0C 02 E8 07 05 16 00 01 3B -> 59%).
//
// Paired pads (Cyclone Pro, or a paired G8+) are opened through Windows' Win32 GATT interface.
// An unpaired GameSir G8+ (connected over Classic Bluetooth in Switch / DS4 / Android mode) is
// discovered via the shared BLE advertisement watcher (ble_adverts.cpp, like armorx.cpp) and
// queried over WinRT GATT without requiring a second Bluetooth pairing.
#include "drivers.h"
#include "ble_adverts.h"

#include <asyncinfo.h>
#include <cfgmgr32.h>
#include <setupapi.h>
#include <initguid.h>
#include <devpkey.h>
#include <bthledef.h>
#include <bluetoothleapis.h>
#include <eventtoken.h>
#include <inspectable.h>
#include <roapi.h>
#include <winstring.h>

#include <atomic>
#include <cstdio>
#include <cwchar>
#include <mutex>
#include <string>
#include <vector>

#include "gamesir_ble_protocol.h"

// Minimal WinRT GATT ABI declarations for unpaired GameSir G8+ reads (not in an anonymous
// namespace so GCC does not devirtualize calls to external WinRT interfaces; see marshall.cpp).
namespace gamesir_ble_abi {
const GUID IID_Unknown = { 0x00000000, 0x0000, 0x0000, { 0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };
const GUID IID_Agile = { 0x94ea2b94, 0xe9cc, 0x49e0, { 0xc0, 0xff, 0xee, 0x64, 0xca, 0x8f, 0x5b, 0x90 } };
const GUID IID_BufferByteAccess = { 0x905a0fef, 0xbc53, 0x11df, { 0x8c, 0x49, 0x00, 0x1e, 0x4f, 0xc6, 0x86, 0xda } };
const GUID IID_Closable = { 0x30d5a829, 0x7fa4, 0x4026, { 0x83, 0xbb, 0xd7, 0x5b, 0xae, 0x4e, 0xa9, 0x9e } };

struct IBufferAbi : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Capacity(UINT32* v) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Length(UINT32* v) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_Length(UINT32 v) = 0;
};
struct IBufferByteAccessAbi : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Buffer(BYTE** v) = 0;
};
struct IClosableAbi : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE Close() = 0;
};
template <class T> struct Async : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE put_Completed(IUnknown*) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Completed(IUnknown**) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetResults(T*) = 0;
};
struct IStatics : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE FromIdAsync(HSTRING, Async<IInspectable*>**) = 0;
    virtual HRESULT STDMETHODCALLTYPE FromBluetoothAddressAsync(UINT64, Async<IInspectable*>**) = 0;
};
struct IStatics2 : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE Pairing(BOOL, HSTRING*) = 0;
    virtual HRESULT STDMETHODCALLTYPE Connection(INT32, HSTRING*) = 0;
    virtual HRESULT STDMETHODCALLTYPE Name(HSTRING, HSTRING*) = 0;
    virtual HRESULT STDMETHODCALLTYPE Address(UINT64, HSTRING*) = 0;
    virtual HRESULT STDMETHODCALLTYPE AddressType(UINT64, INT32, HSTRING*) = 0;
    virtual HRESULT STDMETHODCALLTYPE Appearance(IInspectable*, HSTRING*) = 0;
    virtual HRESULT STDMETHODCALLTYPE FromAddressType(UINT64, INT32, Async<IInspectable*>**) = 0;
};
struct IDevice3 : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE AccessInfo(IInspectable**) = 0;
    virtual HRESULT STDMETHODCALLTYPE RequestAccess(Async<INT32>**) = 0;
    virtual HRESULT STDMETHODCALLTYPE Services(Async<IInspectable*>**) = 0;
    virtual HRESULT STDMETHODCALLTYPE ServicesCached(INT32, Async<IInspectable*>**) = 0;
    virtual HRESULT STDMETHODCALLTYPE ServicesUuid(GUID, Async<IInspectable*>**) = 0;
    virtual HRESULT STDMETHODCALLTYPE ServicesUuidCached(GUID, INT32, Async<IInspectable*>**) = 0;
};
struct IView : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE GetAt(UINT32, IInspectable**) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Size(UINT32*) = 0;
};
struct IResult : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Status(INT32*) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Error(IInspectable**) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Items(IView**) = 0;
};
struct IService3 : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE AccessInfo(IInspectable**) = 0;
    virtual HRESULT STDMETHODCALLTYPE Session(IInspectable**) = 0;
    virtual HRESULT STDMETHODCALLTYPE Sharing(INT32*) = 0;
    virtual HRESULT STDMETHODCALLTYPE RequestAccess(Async<INT32>**) = 0;
    virtual HRESULT STDMETHODCALLTYPE Open(INT32, Async<INT32>**) = 0;
    virtual HRESULT STDMETHODCALLTYPE Characteristics(Async<IInspectable*>**) = 0;
    virtual HRESULT STDMETHODCALLTYPE CharacteristicsCached(INT32, Async<IInspectable*>**) = 0;
    virtual HRESULT STDMETHODCALLTYPE CharacteristicsUuid(GUID, Async<IInspectable*>**) = 0;
    virtual HRESULT STDMETHODCALLTYPE CharacteristicsUuidCached(GUID, INT32, Async<IInspectable*>**) = 0;
};
struct IChar : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE Descriptors(GUID, IInspectable**) = 0;
    virtual HRESULT STDMETHODCALLTYPE Properties(INT32*) = 0;
    virtual HRESULT STDMETHODCALLTYPE Protection(INT32*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetProtection(INT32) = 0;
    virtual HRESULT STDMETHODCALLTYPE Description(HSTRING*) = 0;
    virtual HRESULT STDMETHODCALLTYPE Uuid(GUID*) = 0;
    virtual HRESULT STDMETHODCALLTYPE Handle(UINT16*) = 0;
    virtual HRESULT STDMETHODCALLTYPE Formats(IInspectable**) = 0;
    virtual HRESULT STDMETHODCALLTYPE Read(Async<IInspectable*>**) = 0;
    virtual HRESULT STDMETHODCALLTYPE ReadCached(INT32, Async<IInspectable*>**) = 0;
    virtual HRESULT STDMETHODCALLTYPE Write(IBufferAbi*, Async<INT32>**) = 0;
    virtual HRESULT STDMETHODCALLTYPE WriteOption(IBufferAbi*, INT32, Async<INT32>**) = 0;
    virtual HRESULT STDMETHODCALLTYPE ReadCccd(Async<IInspectable*>**) = 0;
    virtual HRESULT STDMETHODCALLTYPE WriteCccd(INT32, Async<INT32>**) = 0;
    virtual HRESULT STDMETHODCALLTYPE AddChanged(IUnknown*, EventRegistrationToken*) = 0;
    virtual HRESULT STDMETHODCALLTYPE RemoveChanged(EventRegistrationToken) = 0;
};
struct IChanged : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE Value(IBufferAbi**) = 0;
};
struct IBufferFactory : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE Create(UINT32, IBufferAbi**) = 0;
};
}  // namespace gamesir_ble_abi

namespace {

const GUID kInfoService = { 0x00008650, 0x0000, 0x1000, { 0x80, 0x00, 0x00, 0x80, 0x5F, 0x9B, 0x34, 0xFB } };
const USHORT kInfoChar = 0x865F;
const USHORT kVid = 0x3537;
const USHORT kDonglePid = 0x1015;

const ULONGLONG kQueryEveryMs = 120 * 1000;  // successful reads
const ULONGLONG kRetryMs = 60 * 1000;        // after a failed read (pad off, asleep or out of range)
const ULONGLONG kStaleMs = 6 * 60 * 1000;    // stop reporting a reading this old (grace then shows "asleep")

struct Pad {
    std::wstring path;     // GATT service 0x8650 interface
    std::wstring address;  // 12 hex digits, from the instance id
    bool isG8Plus = false;
};

struct State {
    std::mutex m;
    bool running = false;
    ULONGLONG lastAttempt = 0;
    ULONGLONG lastOk = 0;
    GameSirBle::Reading reading;
    std::wstring address;
    std::wstring path;
};
State g_state;

std::wstring StrProp(HDEVINFO di, SP_DEVINFO_DATA* dd, const DEVPROPKEY& key) {
    wchar_t buf[256];
    DEVPROPTYPE t;
    if (SetupDiGetDevicePropertyW(di, dd, &key, &t, (PBYTE)buf, sizeof(buf), nullptr, 0) && t == DEVPROP_TYPE_STRING) return buf;
    return L"";
}

// Name of the BTHLE\DEV_<address> node the service belongs to.
std::wstring ParentName(DEVINST child) {
    DEVINST parent;
    wchar_t id[MAX_DEVICE_ID_LEN];
    if (CM_Get_Parent(&parent, child, 0) != CR_SUCCESS || CM_Get_Device_IDW(parent, id, MAX_DEVICE_ID_LEN, 0) != CR_SUCCESS) return L"";
    HDEVINFO di = SetupDiCreateDeviceInfoList(nullptr, nullptr);
    if (di == INVALID_HANDLE_VALUE) return L"";
    SP_DEVINFO_DATA dd{ sizeof(dd) };
    std::wstring name;
    if (SetupDiOpenDeviceInfoW(di, id, nullptr, 0, &dd)) {
        name = StrProp(di, &dd, DEVPKEY_Device_FriendlyName);
        if (name.empty()) name = StrProp(di, &dd, DEVPKEY_Device_DeviceDesc);
    }
    SetupDiDestroyDeviceInfoList(di);
    return name;
}

// Paired Cyclone pads exposing the base-info service.
std::vector<Pad> FindPads() {
    std::vector<Pad> pads;
    HDEVINFO di = SetupDiGetClassDevsW(&kInfoService, nullptr, nullptr, DIGCF_DEVICEINTERFACE | DIGCF_PRESENT);
    if (di == INVALID_HANDLE_VALUE) return pads;
    SP_DEVICE_INTERFACE_DATA ifd{ sizeof(ifd) };
    for (DWORD i = 0; SetupDiEnumDeviceInterfaces(di, nullptr, &kInfoService, i, &ifd); i++) {
        DWORD need = 0;
        SetupDiGetDeviceInterfaceDetailW(di, &ifd, nullptr, 0, &need, nullptr);
        if (!need) continue;
        std::vector<BYTE> buf(need);
        auto* detail = (SP_DEVICE_INTERFACE_DETAIL_DATA_W*)buf.data();
        detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
        SP_DEVINFO_DATA dd{ sizeof(dd) };
        if (!SetupDiGetDeviceInterfaceDetailW(di, &ifd, detail, need, nullptr, &dd)) continue;
        std::wstring name = ParentName(dd.DevInst);
        bool isCyclone = _wcsnicmp(name.c_str(), L"GameSir-Cyclone", 15) == 0;
        bool isG8Plus = _wcsnicmp(name.c_str(), L"GameSir-G8+", 11) == 0;
        if (!isCyclone && !isG8Plus) continue;
        Pad p;
        p.path = detail->DevicePath;
        p.isG8Plus = isG8Plus;
        // BTHLEDEVICE\{service}_Dev_VID&...&PID&..._<address>\...: the address follows the last '_'.
        wchar_t inst[512];
        if (SetupDiGetDeviceInstanceIdW(di, &dd, inst, 512, nullptr)) {
            std::wstring s = inst;
            size_t slash = s.find(L'\\', s.find(L'\\') + 1);
            std::wstring mid = s.substr(0, slash);
            size_t us = mid.rfind(L'_');
            if (us != std::wstring::npos && mid.size() - us - 1 == 12) p.address = mid.substr(us + 1);
        }
        pads.push_back(p);
    }
    SetupDiDestroyDeviceInfoList(di);
    return pads;
}

bool IsChar(const BTH_LE_GATT_CHARACTERISTIC& c, USHORT shortUuid) {
    if (c.CharacteristicUuid.IsShortUuid) return c.CharacteristicUuid.Value.ShortUuid == shortUuid;
    const GUID& g = c.CharacteristicUuid.Value.LongUuid;
    GUID want = kInfoService;
    want.Data1 = shortUuid;
    return IsEqualGUID(g, want);
}

struct Wait {
    HANDLE done;
    GameSirBle::Reading reading;
};

void CALLBACK OnValue(BTH_LE_GATT_EVENT_TYPE type, PVOID param, PVOID ctx) {
    if (type != CharacteristicValueChangedEvent || !param || !ctx) return;
    auto* ev = (BLUETOOTH_GATT_VALUE_CHANGED_EVENT*)param;
    auto* w = (Wait*)ctx;
    if (!ev->CharacteristicValue) return;
    GameSirBle::Reading r;
    if (GameSirBle::Parse(ev->CharacteristicValue->Data, ev->CharacteristicValue->DataSize, r)) {
        w->reading = r;
        SetEvent(w->done);
    }
}

// One base-info round trip. Blocking: run off the poll thread.
bool Query(const std::wstring& path, GameSirBle::Reading& out) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    bool ok = false;
    BTH_LE_GATT_SERVICE service{};
    USHORT n = 0;
    std::vector<BTH_LE_GATT_CHARACTERISTIC> chars;
    BTH_LE_GATT_CHARACTERISTIC* info = nullptr;
    PBTH_LE_GATT_DESCRIPTOR cccd = nullptr;
    std::vector<BTH_LE_GATT_DESCRIPTOR> descs;
    BLUETOOTH_GATT_EVENT_HANDLE evt = nullptr;
    Wait w{ CreateEventW(nullptr, TRUE, FALSE, nullptr), {} };

    if (BluetoothGATTGetServices(h, 1, &service, &n, BLUETOOTH_GATT_FLAG_NONE) != S_OK || n == 0) goto done;
    BluetoothGATTGetCharacteristics(h, &service, 0, nullptr, &n, BLUETOOTH_GATT_FLAG_NONE);
    if (!n) goto done;
    chars.resize(n);
    if (BluetoothGATTGetCharacteristics(h, &service, n, chars.data(), &n, BLUETOOTH_GATT_FLAG_NONE) != S_OK) goto done;
    for (auto& c : chars)
        if (IsChar(c, kInfoChar)) info = &c;
    if (!info || !info->IsNotifiable) goto done;

    n = 0;
    BluetoothGATTGetDescriptors(h, info, 0, nullptr, &n, BLUETOOTH_GATT_FLAG_NONE);
    if (!n) goto done;
    descs.resize(n);
    if (BluetoothGATTGetDescriptors(h, info, n, descs.data(), &n, BLUETOOTH_GATT_FLAG_NONE) != S_OK) goto done;
    for (auto& d : descs)
        if (d.DescriptorType == ClientCharacteristicConfiguration) cccd = &d;
    if (!cccd || !w.done) goto done;

    {
        BLUETOOTH_GATT_VALUE_CHANGED_EVENT_REGISTRATION reg{};
        reg.NumCharacteristics = 1;
        reg.Characteristics[0] = *info;
        if (BluetoothGATTRegisterEvent(h, CharacteristicValueChangedEvent, &reg, OnValue, &w, &evt, BLUETOOTH_GATT_FLAG_NONE) != S_OK) goto done;

        BTH_LE_GATT_DESCRIPTOR_VALUE on{};
        on.DescriptorType = ClientCharacteristicConfiguration;
        on.ClientCharacteristicConfiguration.IsSubscribeToNotification = TRUE;
        if (BluetoothGATTSetDescriptorValue(h, cccd, &on, BLUETOOTH_GATT_FLAG_NONE) != S_OK) goto done;

        BYTE buf[sizeof(BTH_LE_GATT_CHARACTERISTIC_VALUE) + 2] = {};
        auto* v = (PBTH_LE_GATT_CHARACTERISTIC_VALUE)buf;
        v->DataSize = 2;
        v->Data[0] = 0x01;
        v->Data[1] = 0x01;
        ULONG flags = info->IsWritableWithoutResponse ? BLUETOOTH_GATT_FLAG_WRITE_WITHOUT_RESPONSE : BLUETOOTH_GATT_FLAG_NONE;
        if (BluetoothGATTSetCharacteristicValue(h, info, v, 0, flags) == S_OK && WaitForSingleObject(w.done, 3000) == WAIT_OBJECT_0) {
            out = w.reading;
            ok = true;
        }

        BTH_LE_GATT_DESCRIPTOR_VALUE off{};
        off.DescriptorType = ClientCharacteristicConfiguration;
        BluetoothGATTSetDescriptorValue(h, cccd, &off, BLUETOOTH_GATT_FLAG_NONE);
    }

done:
    if (evt) BluetoothGATTUnregisterEvent(evt, BLUETOOTH_GATT_FLAG_NONE);
    if (w.done) CloseHandle(w.done);
    CloseHandle(h);
    return ok;
}

DWORD WINAPI QueryThread(LPVOID) {
    std::wstring path;
    {
        std::lock_guard<std::mutex> lock(g_state.m);
        path = g_state.path;
    }
    GameSirBle::Reading r;
    // The first GATT calls after the link comes up often fail; one retry covers it.
    bool ok = Query(path, r) || (Sleep(1500), Query(path, r));
    std::lock_guard<std::mutex> lock(g_state.m);
    if (ok) {
        // Charging reports no level: keep the last known percentage next to the bolt.
        if (r.charging && g_state.lastOk) r.percent = g_state.reading.percent;
        g_state.reading = r;
        g_state.lastOk = GetTickCount64();
    }
    g_state.running = false;
    return 0;
}

// ---- Unpaired GameSir G8+ over WinRT BLE GATT (no second Bluetooth pairing required) ----

struct UnpairedG8State {
    std::mutex m;
    bool running = false;
    ULONGLONG lastAttempt = 0;
    ULONGLONG lastOk = 0;
    UINT64 address = 0;
    GameSirBle::Reading reading;
};
UnpairedG8State g_g8State;
std::atomic<UINT64> g_g8AdvAddr{ 0 };
std::atomic<ULONGLONG> g_g8AdvTick{ 0 };

const DEVPROPKEY kBtConnected = { { 0x83DA6326, 0x97A6, 0x4088, { 0x94, 0x53, 0xA1, 0x92, 0x3F, 0x57, 0x3B, 0x29 } }, 15 };

template <class T> struct RtPtr {
    T* p = nullptr;
    RtPtr() = default;
    RtPtr(const RtPtr&) = delete;
    RtPtr& operator=(const RtPtr&) = delete;
    ~RtPtr() { if (p) p->Release(); }
    T* operator->() const { return p; }
    T** out() { return &p; }
    explicit operator bool() const { return p != nullptr; }
};

GUID MakeGuid(const wchar_t* s) { GUID g{}; IIDFromString(s, &g); return g; }

template <class T> bool RtAs(IUnknown* from, const GUID& id, RtPtr<T>& out) {
    return from && SUCCEEDED(from->QueryInterface(id, reinterpret_cast<void**>(out.out()))) && out;
}

template <class T> bool RtFactory(const wchar_t* cls, const GUID& iid, RtPtr<T>& out) {
    HSTRING name = nullptr;
    if (FAILED(WindowsCreateString(cls, static_cast<UINT32>(wcslen(cls)), &name))) return false;
    HRESULT hr = RoGetActivationFactory(name, iid, reinterpret_cast<void**>(out.out()));
    WindowsDeleteString(name);
    return SUCCEEDED(hr) && out;
}

template <class T> bool RtAwait(gamesir_ble_abi::Async<T>* op, T* result, ULONGLONG deadline) {
    if (!op) return false;
    RtPtr<IAsyncInfo> info;
    if (!RtAs(op, MakeGuid(L"{00000036-0000-0000-C000-000000000046}"), info)) return false;
    AsyncStatus status = Started;
    while (GetTickCount64() < deadline) {
        if (FAILED(info->get_Status(&status))) return false;
        if (status == Completed) return SUCCEEDED(op->GetResults(result));
        if (status != Started) return false;
        Sleep(20);
    }
    info->Cancel();
    return false;
}

void RtClose(IUnknown* obj) {
    RtPtr<gamesir_ble_abi::IClosableAbi> c;
    if (RtAs(obj, gamesir_ble_abi::IID_Closable, c)) c->Close();
}

struct G8NotifyHandler : IUnknown {
    std::atomic<ULONG> refs{ 1 };
    HANDLE done = nullptr;
    std::mutex lock;
    GameSirBle::Reading reading;
    bool got = false;
    GUID iid;

    explicit G8NotifyHandler(HANDLE ev) : done(ev), iid(MakeGuid(L"{C1F420F6-6292-5760-A2C9-9DDF98683CFC}")) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID q, void** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (q == gamesir_ble_abi::IID_Unknown || q == gamesir_ble_abi::IID_Agile || q == iid) {
            *out = this;
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }
    ULONG STDMETHODCALLTYPE Release() override { ULONG r = --refs; if (!r) delete this; return r; }
    virtual HRESULT STDMETHODCALLTYPE Invoke(IInspectable*, IInspectable* args) {
        using namespace gamesir_ble_abi;
        try {
            RtPtr<IChanged> a;
            RtPtr<IBufferAbi> buf;
            RtPtr<IBufferByteAccessAbi> bytes;
            BYTE* p = nullptr;
            UINT32 len = 0;
            if (RtAs(args, MakeGuid(L"{D21BDB54-06E3-4ED8-A263-ACFAC8BA7313}"), a) &&
                SUCCEEDED(a->Value(buf.out())) && buf && SUCCEEDED(buf->get_Length(&len)) &&
                RtAs(buf.p, IID_BufferByteAccess, bytes) && SUCCEEDED(bytes->Buffer(&p)) && p) {
                GameSirBle::Reading r;
                if (GameSirBle::Parse(p, len, r)) {
                    {
                        std::lock_guard<std::mutex> guard(lock);
                        reading = r;
                        got = true;
                    }
                    if (done) SetEvent(done);
                }
            }
        } catch (...) {}
        return S_OK;
    }
    virtual ~G8NotifyHandler() = default;
};

bool RtFirst(gamesir_ble_abi::Async<IInspectable*>* op, const GUID& iid, RtPtr<IInspectable>& item, ULONGLONG deadline) {
    using namespace gamesir_ble_abi;
    RtPtr<IInspectable> result;
    RtPtr<IResult> r;
    RtPtr<IView> view;
    INT32 status = -1;
    UINT32 size = 0;
    return RtAwait(op, result.out(), deadline) && RtAs(result.p, iid, r) &&
           SUCCEEDED(r->get_Status(&status)) && status == 0 &&
           SUCCEEDED(r->get_Items(view.out())) && view && SUCCEEDED(view->get_Size(&size)) && size >= 1 &&
           SUCCEEDED(view->GetAt(0, item.out())) && item;
}

bool QueryUnpairedG8(UINT64 addr, GameSirBle::Reading& out) {
    using namespace gamesir_ble_abi;
    const ULONGLONG deadline = GetTickCount64() + 15000;
    RtPtr<Async<IInspectable*>> devOp;
    RtPtr<IInspectable> devObj;
    RtPtr<IDevice3> dev;
    // GameSir G8+ advertises a public (0) BLE address; fall back to default lookup if needed.
    RtPtr<IStatics2> statics2;
    if (RtFactory(L"Windows.Devices.Bluetooth.BluetoothLEDevice",
                  MakeGuid(L"{5F12C06B-3BAC-43E8-AD16-563271BD41C2}"), statics2) &&
        SUCCEEDED(statics2->FromAddressType(addr, 0, devOp.out()))) {
        RtAwait(devOp.p, devObj.out(), deadline);
    }
    if (!devObj) {
        RtPtr<IStatics> statics;
        RtPtr<Async<IInspectable*>> devOp2;
        if (!RtFactory(L"Windows.Devices.Bluetooth.BluetoothLEDevice",
                       MakeGuid(L"{C8CF1A19-F0B6-4BF0-8689-41303DE2D9F4}"), statics) ||
            FAILED(statics->FromBluetoothAddressAsync(addr, devOp2.out())) ||
            !RtAwait(devOp2.p, devObj.out(), deadline))
            return false;
    }
    if (!RtAs(devObj.p, MakeGuid(L"{AEE9E493-44AC-40DC-AF33-B2C13C01CA46}"), dev)) return false;
    struct DevGuard { IUnknown* p; ~DevGuard() { RtClose(p); } } devGuard{ devObj.p };

    // Populate Windows' GATT service table for an unpaired BLE device before the UUID lookup
    // (direct Uncached UUID lookup returns 0 services on the G8+).
    {
        RtPtr<Async<IInspectable*>> allOp;
        RtPtr<IInspectable> allRes;
        if (SUCCEEDED(dev->Services(allOp.out()))) RtAwait(allOp.p, allRes.out(), deadline);
    }

    RtPtr<Async<IInspectable*>> svcOp;
    RtPtr<IInspectable> svcObj;
    RtPtr<IService3> svc;
    if (FAILED(dev->ServicesUuidCached(kInfoService, 0, svcOp.out())) ||
        !RtFirst(svcOp.p, MakeGuid(L"{171DD3EE-016D-419D-838A-576CF475A3D8}"), svcObj, deadline) ||
        !RtAs(svcObj.p, MakeGuid(L"{B293A950-0C53-437C-A9B3-5C3210C6E569}"), svc))
        return false;
    struct SvcGuard { IUnknown* p; ~SvcGuard() { RtClose(p); } } svcGuard{ svcObj.p };

    GUID charUuid = kInfoService;
    charUuid.Data1 = kInfoChar;
    RtPtr<Async<IInspectable*>> chOp;
    RtPtr<IInspectable> chObj;
    RtPtr<IChar> ch;
    if (FAILED(svc->CharacteristicsUuidCached(charUuid, 0, chOp.out())) ||
        !RtFirst(chOp.p, MakeGuid(L"{1194945C-B257-4F3E-9DB7-F68BC9A9AEF2}"), chObj, deadline) ||
        !RtAs(chObj.p, MakeGuid(L"{59CB50C1-5934-4F68-A198-EB864FA44E6B}"), ch))
        return false;

    INT32 props = 0;
    if (FAILED(ch->Properties(&props)) || !(props & 16) || !(props & 12)) return false;

    RtPtr<IBufferFactory> bf;
    RtPtr<IBufferAbi> buf;
    RtPtr<IBufferByteAccessAbi> bytes;
    BYTE* p = nullptr;
    if (!RtFactory(L"Windows.Storage.Streams.Buffer",
                   MakeGuid(L"{71AF914D-C10F-484B-BC50-14BC623B3A27}"), bf) ||
        FAILED(bf->Create(2, buf.out())) || !buf || FAILED(buf->put_Length(2)) ||
        !RtAs(buf.p, IID_BufferByteAccess, bytes) || FAILED(bytes->Buffer(&p)) || !p)
        return false;
    p[0] = 0x01;
    p[1] = 0x01;

    HANDLE ev = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!ev) return false;
    RtPtr<G8NotifyHandler> handler;
    handler.p = new G8NotifyHandler(ev);
    EventRegistrationToken token{};
    bool ok = false;
    if (SUCCEEDED(ch->AddChanged(handler.p, &token))) {
        RtPtr<Async<INT32>> cccdOn;
        INT32 res = -1;
        if (SUCCEEDED(ch->WriteCccd(1, cccdOn.out())) && RtAwait(cccdOn.p, &res, deadline) && res == 0) {
            RtPtr<Async<INT32>> wr;
            res = -1;
            // Prefer WriteWithoutResponse (1) when supported, matching the Win32 GATT path above.
            INT32 opt = (props & 4) ? 1 : 0;
            if (SUCCEEDED(ch->WriteOption(buf.p, opt, wr.out())) && RtAwait(wr.p, &res, deadline) && res == 0) {
                if (WaitForSingleObject(ev, 3000) == WAIT_OBJECT_0) {
                    std::lock_guard<std::mutex> guard(handler->lock);
                    if (handler->got) {
                        out = handler->reading;
                        ok = true;
                    }
                }
            }
            RtPtr<Async<INT32>> cccdOff;
            INT32 offRes = -1;
            if (SUCCEEDED(ch->WriteCccd(0, cccdOff.out()))) RtAwait(cccdOff.p, &offRes, GetTickCount64() + 1500);
        }
        ch->RemoveChanged(token);
    }
    CloseHandle(ev);
    return ok;
}

DWORD WINAPI UnpairedG8Thread(LPVOID) {
    HRESULT init = RoInitialize(RO_INIT_MULTITHREADED);
    UINT64 addr = g_g8AdvAddr.load();
    GameSirBle::Reading r;
    bool ok = addr != 0 && (QueryUnpairedG8(addr, r) || (Sleep(1500), QueryUnpairedG8(addr, r)));
    if (SUCCEEDED(init)) RoUninitialize();
    std::lock_guard<std::mutex> lock(g_g8State.m);
    if (ok) {
        if (r.charging && g_g8State.lastOk) r.percent = g_g8State.reading.percent;
        g_g8State.reading = r;
        g_g8State.address = addr;
        g_g8State.lastOk = GetTickCount64();
    }
    g_g8State.running = false;
    return 0;
}

// True while a Switch Pro (057E:2009), DualShock 4 (054C:05C4), or GameSir OUI (A0:5A) Bluetooth
// device is present/connected, so PCs without such a controller never run an active BLE scan.
bool HasG8PlusHost(const PollContext& ctx) {
    for (const auto& c : ctx.colls) {
        if ((c.vid == 0x057E && c.pid == 0x2009) || (c.vid == 0x054C && c.pid == 0x05C4)) return true;
    }
    HDEVINFO di = SetupDiGetClassDevsW(nullptr, L"BTHENUM", nullptr, DIGCF_ALLCLASSES | DIGCF_PRESENT);
    if (di == INVALID_HANDLE_VALUE) return false;
    bool found = false;
    SP_DEVINFO_DATA dd{ sizeof(dd) };
    for (DWORD i = 0; SetupDiEnumDeviceInfo(di, i, &dd); ++i) {
        wchar_t inst[512]{};
        if (!SetupDiGetDeviceInstanceIdW(di, &dd, inst, 512, nullptr)) continue;
        if (_wcsnicmp(inst, L"BTHENUM\\DEV_A05A", 16) != 0) continue;
        DEVPROPTYPE t = 0;
        DEVPROP_BOOLEAN conn = DEVPROP_FALSE;
        if (SetupDiGetDevicePropertyW(di, &dd, &kBtConnected, &t, (PBYTE)&conn, sizeof(conn), nullptr, 0) &&
            t == DEVPROP_TYPE_BOOLEAN && conn != DEVPROP_FALSE) {
            found = true;
            break;
        }
    }
    SetupDiDestroyDeviceInfoList(di);
    return found;
}

std::wstring Hex12(UINT64 addr) {
    wchar_t buf[16];
    swprintf(buf, 16, L"%012llX", static_cast<unsigned long long>(addr & 0xFFFFFFFFFFFFULL));
    return buf;
}

void PollUnpairedG8(PollContext& ctx) {
    const ULONGLONG now = GetTickCount64();
    const bool hostPresent = HasG8PlusHost(ctx);
    if (hostPresent) {
        BleWantActiveScan();
        EnsureBleWatcher();
    }
    UINT64 addr = g_g8AdvAddr.load();
    ULONGLONG heardAt = g_g8AdvTick.load();
    if (!addr || !heardAt) return;
    // Stop polling once the controller stops advertising (turned off / out of range).
    const bool advertFresh = now - heardAt < kStaleMs;
    if (hostPresent && advertFresh) {
        std::lock_guard<std::mutex> lock(g_g8State.m);
        ULONGLONG wait = g_g8State.lastOk && g_g8State.lastOk >= g_g8State.lastAttempt ? kQueryEveryMs : kRetryMs;
        if (!g_g8State.running && (!g_g8State.lastAttempt || now - g_g8State.lastAttempt >= wait)) {
            g_g8State.lastAttempt = now;
            if (HANDLE t = CreateThread(nullptr, 0, UnpairedG8Thread, nullptr, 0, nullptr)) {
                g_g8State.running = true;
                CloseHandle(t);
            }
        }
    }
    std::lock_guard<std::mutex> lock(g_g8State.m);
    if (!g_g8State.lastOk || now - g_g8State.lastOk >= kStaleMs) return;

    DeviceStatus s;
    s.key = L"gamesir-ble:" + Hex12(g_g8State.address);
    s.name = L"GameSir G8+";
    s.kind = DeviceKind::Gamepad;
    s.via = L"Bluetooth LE";
    s.percent = g_g8State.reading.percent;
    s.charging = g_g8State.reading.charging;
    s.graceSec = 600;
    s.vid = kVid;
    ctx.Add(s, kVid, 0);
}

}  // namespace

void GameSirG8OnAdvert(UINT64 addr) {
    if (!addr) return;
    g_g8AdvAddr = addr;
    g_g8AdvTick = GetTickCount64();
}

void PollGameSirBle(PollContext& ctx) {
    std::vector<Pad> pads = FindPads();
    bool hasPairedG8 = false;
    if (!pads.empty()) {
        const Pad& pad = pads.front();
        hasPairedG8 = pad.isG8Plus;

        bool dongle = false;
        if (!pad.isG8Plus) {
            for (const auto& c : ctx.colls) dongle |= c.vid == kVid && c.pid == kDonglePid;
        }

        HANDLE first = nullptr;  // the very first read is waited for (app start, --list)
        {
            ULONGLONG now = GetTickCount64();
            std::lock_guard<std::mutex> lock(g_state.m);
            if (g_state.address != pad.address) {  // another pad paired: forget the old reading
                g_state.address = pad.address;
                g_state.lastOk = 0;
                g_state.lastAttempt = 0;
            }
            g_state.path = pad.path;
            ULONGLONG wait = g_state.lastOk && g_state.lastOk >= g_state.lastAttempt ? kQueryEveryMs : kRetryMs;
            if (!g_state.running && (!g_state.lastAttempt || now - g_state.lastAttempt >= wait)) {
                bool isFirst = !g_state.lastAttempt;
                g_state.lastAttempt = now;
                if (HANDLE t = CreateThread(nullptr, 0, QueryThread, nullptr, 0, nullptr)) {
                    g_state.running = true;
                    if (isFirst) first = t;
                    else CloseHandle(t);
                }
            }
        }
        if (first) {
            // One absolute 4 s deadline, once per run, so the first refresh (and --list) can show the
            // level: an awake pad answers in about 2-3 s. Later polls never wait; a read that is still
            // running (pad asleep) finishes on its thread and shows on the next refresh.
            WaitForSingleObject(first, 4000);
            CloseHandle(first);
        }

        // The dongle's XInput battery is meaningless ("Full"), so keep it out of the fallbacks.
        if (dongle) ctx.Claim(kVid, kDonglePid);
        std::lock_guard<std::mutex> lock(g_state.m);
        if (g_state.lastOk && GetTickCount64() - g_state.lastOk < kStaleMs) {
            DeviceStatus s;
            s.key = L"gamesir-ble:" + pad.address;
            s.name = pad.isG8Plus ? L"GameSir G8+" : L"GameSir Cyclone Pro";
            s.kind = DeviceKind::Gamepad;
            s.via = dongle ? L"2.4 GHz receiver (battery over Bluetooth LE)" : L"Bluetooth LE";
            s.percent = g_state.reading.percent;
            s.charging = g_state.reading.charging;
            s.graceSec = 600;
            s.vid = kVid;
            ctx.Add(s, kVid, dongle ? kDonglePid : 0);
        }
    }

    if (!hasPairedG8) PollUnpairedG8(ctx);
}
