// Receivers and cables from device requests that speak a protocol another driver already reads. One table
// row per exact USB id: the family names the shared reader (family_readers.h) and the collection it needs.
// A row is only here when the vendor's other products use that protocol, the vendor's own software assigns
// it, an owner captured it, or the family's collection is distinctive enough, and the requested device shows exactly that collection. Every query is the
// read-only one its family driver already sends, and every reader checks the shape of the reply, so a
// device that speaks something else shows nothing.
//
// Confirmed on hardware by an owner:
//   * HATOR Pulsar 3 PRO 379A:3904, Compx (issue #4374).
//   * ENDORFY LIV Plus 3738:00AE, Compx frames 08 03 / 08 04 captured from the vendor's app (issue #4413).
//   * IQUNIX Receiver 320F:5048, EVision query (issue #4854). Its reply does not echo the request id, byte 7
//     is 01, the level is byte 8 and byte 9 is not a charging flag:
//       04 00 00 1A 00 00 00 01 3A 01 = 58%
//
// From an owner's capture, not run on the hardware:
//   * 258A:0138 (EWEADN A5 and others), feature report 09 as the EWEADN app sends it (issue #5110). The app's
//     request and the reply, which repeats it and adds the level (byte 1 = sum of the bytes after it in the request):
//       09 0C 09 01 01 00 01 00    ->    09 0C 09 01 01 00 01 00 64 = 100%
//     The mouse also sent 09 0A 05 64 by itself. Only 100% has been captured, and no charging flag is known.
// Everything else is untested on hardware. ATK / VXE ids follow the protocol ATK HUB names for each product
// (kysona_not_compx.h). Raigor ids show the FFB5:0001 8-byte collection of raigor.cpp's dongles.
//
// EVision receivers are asked every 10 minutes at most, like atk_keyboard.cpp does, so a
// sleeping keyboard is not woken. A product that never answered is asked five times, then every 10 minutes.
#include "drivers.h"
#include "ask.h"
#include "family_readers.h"
#include "headset_chips.h"

#include <algorithm>
#include <map>

namespace {

enum class Family { Compx, Bitmouse, Holtek, DriverCore, Launcher, Icarus, Raigor, Telink, Sinowealth, Evision,
                    Iqunix, EvisionMouse, Semico, Yjx, Blk,
                    SemicoMouse, NearLink, Xiberia, Hecate, Feature09 };

struct Known {
    USHORT vid, pid;
    Family family;
    const wchar_t* name;  // null: the receiver's own product name
    bool cable = false;
};

const Known kKnown[] = {
    // HATOR and HELLYBERRY mice (Quasar 3 PRO / Ultra / Ultima are read by kysona.cpp).
    { 0x379A, 0x3904, Family::Compx, L"HATOR Pulsar 3 PRO" },
    { 0x379A, 0x3907, Family::Compx, L"HATOR Pulsar 3" },
    { 0x379A, 0x3906, Family::Compx, L"HATOR Pulsar 3" },
    { 0x379A, 0x3901, Family::Compx, L"HATOR Pulsar 3 Ultra" },
    { 0x379A, 0x3930, Family::Compx, L"HATOR Pulsar 4" },
    { 0x379A, 0x0CF0, Family::Compx, L"HATOR Quasar 3" },
    { 0x379A, 0x0CEF, Family::Compx, L"HATOR Quasar 3" },
    { 0x379A, 0x3308, Family::Compx, L"HATOR Quasar 3 Ultra" },
    { 0x379A, 0x3331, Family::Compx, L"HATOR Quasar 3S PRO" },
    { 0x379A, 0x3608, Family::Compx, L"HATOR Stellar" },
    { 0x379A, 0xA202, Family::Compx, L"HELLYBERRY HM47" },
    // DAREU
    { 0x260D, 0x1175, Family::Compx, L"DAREU A950 GM" },
    { 0x260D, 0x1261, Family::Compx, L"DAREU AE6 V2" },
    { 0x260D, 0x1257, Family::Compx, L"DAREU AE7" },
    { 0x260D, 0x1118, Family::Compx, L"DAREU A950G" },
    { 0x260D, 0x1112, Family::Compx, L"DAREU A950 Pro" },
    { 0x260D, 0x1334, Family::Compx, L"DAREU A950 WING" },
    { 0x260D, 0x1227, Family::Compx, L"DAREU wireless mouse" },
    { 0x260D, 0x1156, Family::Compx, L"DAREU wireless mouse" },
    { 0x260D, 0x1115, Family::Compx, L"DAREU wireless mouse" },
    { 0x260D, 0x1219, Family::Compx, L"DAREU wireless mouse" },
    { 0x260D, 0x1288, Family::Compx, L"DAREU wireless mouse" },
    { 0x260D, 0x1108, Family::Compx, L"DAREU wireless mouse" },
    // HECATE (Edifier) mice; the 35BB headsets have no 17-byte collection
    { 0x35BB, 0xD011, Family::Compx, L"HECATE G2M PRO" },
    { 0x35BB, 0xD013, Family::Compx, L"HECATE G5M Pro" },
    { 0x35BB, 0xD017, Family::Compx, L"HECATE G5M Ultra" },
    // ENDORFY mice and keyboards (the Celeris 1800 on 3738:00BB is read by endorfy.cpp)
    { 0x3738, 0x00AE, Family::Compx, L"ENDORFY LIV Plus Wireless" },
    { 0x3299, 0x00A6, Family::Compx, L"ENDORFY LIV Plus Wireless" },
    { 0x3738, 0x00B0, Family::Compx, L"ENDORFY LIV Wireless" },
    { 0x3738, 0x00B1, Family::Compx, L"ENDORFY LIV Wireless" },
    { 0x3738, 0x00B2, Family::Compx, L"ENDORFY LIV Wireless" },
    { 0x3738, 0x00BD, Family::Evision, L"ENDORFY Celeris 1800" },
    { 0x3738, 0x00C1, Family::Evision, L"ENDORFY Thock V2 TKL Wireless" },
    { 0x3738, 0x00C3, Family::Evision, L"ENDORFY Thock V2 Compact Wireless" },
    { 0x3738, 0x00C5, Family::Evision, L"ENDORFY Thock V2 75% Wireless" },
    { 0x3738, 0x00C7, Family::Evision, L"ENDORFY Thock V2 Wireless" },
    { 0x25AA, 0x400F, Family::Compx, L"Philips Evnia mouse" },
    // ATK / VXE, protocol per ATK HUB
    { 0x373B, 0x11DC, Family::Bitmouse, L"ATK / VXE NK mouse" },
    { 0x373B, 0x12F5, Family::Bitmouse, L"ATK / VXE wireless mouse" },
    { 0x373B, 0x12CD, Family::Bitmouse, L"ATK / VXE wireless mouse" },
    { 0x373B, 0x11DB, Family::Bitmouse, L"ATK A9 PRO MAX 2.0 NK", true },
    { 0x373B, 0x1264, Family::Bitmouse, L"ATK A9 PRO MAX 2.0 NK", true },
    { 0x373B, 0x1224, Family::Bitmouse, L"ATK A9 PLUS 2.0 NK", true },
    { 0x373B, 0x1263, Family::Bitmouse, L"ATK A9 PLUS 2.0 NK", true },
    { 0x373B, 0x1223, Family::Bitmouse, L"ATK A9 2.0 NK", true },
    { 0x373B, 0x1305, Family::Bitmouse, L"ATK A9 3.0 NK", true },
    { 0x373B, 0x1312, Family::Bitmouse, L"ATK PHANTOM ULTIMATE", true },
    { 0x373B, 0x12DC, Family::Bitmouse, L"VXE R1 SE+", true },
    { 0x373B, 0x10F0, Family::Holtek, L"ATK wireless mouse" },
    { 0x373B, 0x112D, Family::Holtek, L"ATK A9 PRO", true },
    // DriverCore ("XVI") products: Pwnage, ThundeRobot, MCHOSE and Darmoshark
    { 0x3662, 0x2004, Family::DriverCore, L"Pwnage StormBreaker" },
    { 0x3662, 0x2006, Family::DriverCore, L"Pwnage Trinity CF" },
    { 0x2022, 0x2865, Family::DriverCore, L"ThundeRobot ML903" },
    { 0x2022, 0x2869, Family::DriverCore, L"ThundeRobot ML903" },
    { 0x2022, 0x2867, Family::DriverCore, L"ThundeRobot ML903", true },
    { 0x2023, 0xF024, Family::DriverCore, L"MCHOSE AX5" },
    { 0x2023, 0xF006, Family::DriverCore, L"Darmoshark 4K dock mouse" },
    { 0x2023, 0xF038, Family::DriverCore, L"Noir M2 Pro" },
    // Mice on Nordic's shared vendor id with the Darmoshark / WAIZOWL query
    { 0x1915, 0x0728, Family::Launcher, L"WAIZOWL OGM 8K" },
    { 0x1915, 0x07A0, Family::Launcher, L"WAIZOWL OGM V2" },
    { 0x1915, 0x07A3, Family::Launcher, L"WAIZOWL OGM Cloud XS" },
    { 0x1915, 0x0805, Family::Launcher, L"Darmoshark M3 ULTRA" },
    { 0x1915, 0x0801, Family::Launcher, L"Darmoshark wireless mouse" },
    { 0x1915, 0x073A, Family::Launcher, L"Darmoshark M3 PRO MAX" },
    { 0x1915, 0x073E, Family::Launcher, L"Darmoshark M3 Micro Pro" },
    { 0x1915, 0x0809, Family::Launcher, L"Darmoshark M3 Micro V2" },
    { 0x1915, 0x0746, Family::Launcher, L"Orbital Pathfinder" },
    { 0x1915, 0x080C, Family::Launcher, L"Orbital Pathfinder 1A" },
    { 0x1915, 0x0810, Family::Launcher, L"Beast One Pro" },
    { 0x1915, 0x074E, Family::Launcher, L"HM420" },
    { 0x1915, 0x0724, Family::Launcher, L"Lethal Gaming Gear LA-1" },
    { 0x1915, 0x3301, Family::Launcher, L"TRIAINA 8K" },
    { 0x7768, 0x642C, Family::Icarus, L"Inphic IN9 SLE" },
    // More 2.4 GHz dongles of raigor.cpp's vendor ids
    { 0x32C2, 0x0018, Family::Raigor, nullptr },
    { 0x32C2, 0x0012, Family::Raigor, nullptr },
    { 0x32C2, 0x0025, Family::Raigor, nullptr },
    { 0x32C2, 0xFF00, Family::Raigor, nullptr },
    { 0x1EA7, 0x0169, Family::Raigor, nullptr },
    { 0x1EA7, 0x0067, Family::Raigor, nullptr },
    { 0x1EA7, 0x0002, Family::Raigor, nullptr },
    // Telink receivers (darmoshark.cpp, machenike.cpp)
    { 0x248A, 0xFF41, Family::Telink, L"Acer OMR404" },
    { 0x248A, 0xFF43, Family::Telink, L"ARDOR GAMING Fury Plus" },
    { 0x248A, 0xFF4B, Family::Telink, L"RAKK Kaptan" },
    { 0x258A, 0x0138, Family::Feature09, nullptr },  // EWEADN A5; the id is not EWEADN's own, so no model name
    // Sinowealth mice (sinowealth_receiver.cpp)
    { 0x258A, 0x002E, Family::Sinowealth, L"HATOR Pulsar" },
    // EVision keyboards
    { 0x320F, 0x5048, Family::Iqunix, L"IQUNIX keyboard" },
    { 0x320F, 0x511C, Family::Evision, nullptr },  // Redragon K719 PRO
    { 0x320F, 0x22AA, Family::Evision, nullptr },  // Redragon K552 Wireless
    { 0x320F, 0x5152, Family::Evision, L"Akko wireless keyboard" },
    { 0x320F, 0x50BD, Family::Evision, L"FL ESPORTS CMK NX108" },
    { 0x320F, 0x50C1, Family::Evision, nullptr },
    { 0x320F, 0x50A0, Family::Evision, nullptr },
    { 0x320F, 0x50E5, Family::Evision, nullptr },
    { 0x320F, 0x5125, Family::Evision, nullptr },
    { 0x388D, 0x0025, Family::Evision, L"Lofree Hyzen 67" },
    { 0x3783, 0x9001, Family::Evision, L"Varmilo wireless keyboard" },
    { 0x3233, 0x0018, Family::Evision, L"Ducky One X" },
    { 0x3233, 0x001A, Family::Evision, L"Ducky One X" },
    { 0x3233, 0x001C, Family::Evision, L"Ducky One X Mini" },
    { 0x379A, 0x0903, Family::Evision, L"HATOR Icefall Mecha TKL" },
    { 0x17EF, 0x614B, Family::Evision, L"Lenovo Legion K7" },
    { 0x17EF, 0x61A2, Family::Evision, L"Lenovo XiaoXin K5 Pro" },
    { 0x2717, 0x50A9, Family::Evision, L"Xiaomi MK71 Pro" },
    { 0x24AE, 0x407B, Family::Evision, L"Rapoo V500PRO" },
    // Second batch of device requests: the exact collection of the family on other vendors' ids. Untested.
    { 0x276D, 0x1101, Family::Raigor, L"HyeKu keyboard" },
    { 0x276D, 0x3507, Family::Raigor, L"HP Engineer 1" },
    { 0x276D, 0x2068, Family::Raigor, L"Vandrox Rush" },
    { 0x276D, 0x1902, Family::Raigor, L"Rexus QZ10" },
    { 0x276D, 0x3501, Family::Raigor, nullptr },
    { 0x09DA, 0x0025, Family::Raigor, L"A4Tech wireless device" },
    { 0x2B89, 0x0043, Family::Raigor, L"UGREEN wireless mouse" },
    { 0x2B89, 0x6209, Family::Raigor, L"UGREEN MU006" },
    { 0x2B89, 0x0912, Family::Raigor, L"UGREEN wireless mouse" },
    { 0x2B89, 0x6206, Family::Raigor, L"UGREEN wireless mouse" },
    { 0x03F0, 0x6341, Family::Raigor, L"HP 330 combo" },
    { 0x03F0, 0x6241, Family::Raigor, L"HP 150 Wireless Mouse" },
    { 0x03F0, 0x0066, Family::Raigor, L"HP M290" },
    { 0x145F, 0x0326, Family::Raigor, L"Trust GXT 929 HELOX" },
    { 0x145F, 0x0343, Family::Raigor, L"Trust VAIYA Keyboard" },
    { 0x1956, 0x3005, Family::Raigor, nullptr },
    { 0x17EF, 0x6242, Family::Raigor, L"Lenovo KN210" },
    { 0x046A, 0xC124, Family::Raigor, L"CHERRY MW 2300" },
    { 0x056E, 0x10AD, Family::Raigor, L"ELECOM Silent Keyboard" },
    { 0x056E, 0x01C8, Family::Raigor, L"ELECOM Precisionist" },
    { 0x3285, 0x0F04, Family::Raigor, L"Nacon GM-190" },
    { 0x3938, 0x1283, Family::Raigor, nullptr },
    { 0x3044, 0xEAC6, Family::Raigor, L"MIIIW wireless device" },
    { 0x2717, 0x5023, Family::Raigor, L"Xiaomi wireless mouse" },
    { 0x339B, 0x4702, Family::Raigor, L"HONOR wireless mouse" },
    { 0x12D1, 0x10DD, Family::Icarus, L"HUAWEI Mouse GT" },
    { 0x12D1, 0x10DB, Family::Icarus, L"HUAWEI Mouse CD28S" },
    { 0x12D1, 0x10E5, Family::Icarus, L"HUAWEI wireless mouse" },
    { 0x12D1, 0x10E3, Family::Icarus, L"HUAWEI Mouse HH26K" },
    { 0x25AA, 0x2012, Family::Yjx, L"Philips Evnia mouse" },
    { 0x25AA, 0x2010, Family::Yjx, L"Philips Evnia mouse" },
    { 0x04E8, 0x7021, Family::Yjx, L"Armaggeddon GMK-100" },
    { 0xA8A6, 0x3353, Family::Yjx, L"Firewing K81" },
    { 0xA8A8, 0x3355, Family::Yjx, nullptr },
    { 0xA8A4, 0x2266, Family::Yjx, L"AJAZZ wireless mouse" },
    { 0x1209, 0x3A88, Family::Yjx, L"EXX 8K mouse" },
    { 0x1209, 0x5A87, Family::Yjx, L"EWEADN 8K mouse" },
    { 0x320F, 0x706E, Family::EvisionMouse, L"HECATE G3M PRO" },
    { 0x320F, 0x706B, Family::EvisionMouse, L"HECATE G3M PRO" },
    { 0x320F, 0x7065, Family::EvisionMouse, L"HECATE G3M PRO" },
    { 0x320F, 0x7063, Family::EvisionMouse, L"HECATE G4M PRO" },
    { 0x320F, 0x7067, Family::EvisionMouse, L"HECATE G4K" },
    { 0x35BB, 0xD00B, Family::EvisionMouse, L"HECATE G5M Pro" },
    { 0x35BB, 0xD00F, Family::EvisionMouse, L"HECATE RX01" },
    { 0x320F, 0x225B, Family::EvisionMouse, L"Delux wireless mouse" },
    { 0x320F, 0x228A, Family::EvisionMouse, L"Delux M700 PRO+" },
    { 0x320F, 0x2260, Family::EvisionMouse, L"Delux wireless mouse" },
    { 0x320F, 0x2284, Family::EvisionMouse, L"L8 Max" },
    { 0x320F, 0x225F, Family::EvisionMouse, L"L8 Max" },
    { 0x320F, 0x2261, Family::EvisionMouse, nullptr },
    { 0x320F, 0x227C, Family::EvisionMouse, nullptr },
    { 0x320F, 0x222F, Family::EvisionMouse, nullptr },
    { 0x320F, 0x2298, Family::EvisionMouse, L"Kondor SG7" },
    { 0x320F, 0x22B5, Family::EvisionMouse, L"CB Umbra" },
    { 0x320F, 0x22AF, Family::EvisionMouse, L"F18 wireless mouse" },
    { 0x320F, 0x2275, Family::EvisionMouse, L"AJAZZ AJ199 PRO" },
    { 0x17EF, 0x6197, Family::EvisionMouse, L"Lenovo Legion M410" },
    { 0x17EF, 0x6198, Family::EvisionMouse, L"Lenovo Legion M410" },
    { 0x17EF, 0x627F, Family::EvisionMouse, L"Lenovo Legion M220" },
    { 0x3879, 0x1110, Family::EvisionMouse, L"WALLHACK M-001" },
    { 0x258A, 0x009A, Family::Sinowealth, L"Lenovo Legion M500" },
    { 0x1A2C, 0xA047, Family::Semico, nullptr },
    { 0x1A2C, 0x8FF0, Family::Semico, nullptr },
    { 0x35AB, 0x0004, Family::DriverCore, L"Higround wireless mouse" },
    { 0x35AB, 0x0005, Family::DriverCore, L"Higround wireless mouse" },
    { 0x3842, 0x2402, Family::DriverCore, L"EVGA X20" },
    // Third batch of device requests. Untested.
    { 0x17EF, 0x617E, Family::Sinowealth, L"Lenovo Legion M5" },
    { 0x17EF, 0x618B, Family::Sinowealth, L"Lenovo Legion M5 Pro" },
    { 0x17EF, 0x6166, Family::Sinowealth, L"Lenovo Legion M7" },
    { 0x0D8C, 0x0343, Family::Blk, L"MCHOSE V9 PRO" },
    { 0x0D8C, 0x05C7, Family::Blk, L"MCHOSE G9 PRO" },
    { 0x38EE, 0x0024, Family::EvisionMouse, L"Akko wireless mouse" },
    { 0x320F, 0x22BA, Family::EvisionMouse, L"AULA X9 Pro" },
    { 0x320F, 0x22B6, Family::EvisionMouse, L"AULA X9 Ultra" },
    { 0x36A7, 0xA887, Family::EvisionMouse, L"WLMouse wireless mouse" },
    { 0x38EE, 0x000D, Family::EvisionMouse, L"Akko wireless mouse" },
    { 0x3662, 0x0002, Family::EvisionMouse, L"Wireless gaming mouse" },
    // Fourth batch of device requests. Untested.
    // C-Media dongles: C-Media's own Audio Center polls 55 65 01 on every dongle with report 55 (issue #867).
    // Not here because an owner got no reply: 39A5:3D21 Misiom Aries Pro (issue #5133), 10D6:4801 / 4802.
    { 0x0D8C, 0x033B, Family::Blk, L"Lunacy Louder" },
    { 0x0D8C, 0x0331, Family::Blk, L"XIBERIA S21GS PRO" },
    { 0x0D8C, 0x0347, Family::Blk, L"XIBERIA K03S Wireless 7.1" },
    { 0x0D8C, 0x0379, Family::Blk, L"Graphite 2 Pro" },
    { 0x2B0D, 0x0168, Family::Blk, L"Lomz Clear W" },
    { 0x3299, 0x2725, Family::Blk, L"Crave Pro Wireless" },
    { 0x1B1C, 0x2A13, Family::Blk, L"Corsair HS35 v3 Wireless" },
    { 0x10D6, 0x0019, Family::Blk, L"VXE V1" },
    { 0x38A6, 0x0020, Family::Blk, L"AULA A8" },
    { 0x38A6, 0x0002, Family::Blk, L"AULA A7" },
    // XIBERIA / crociris receivers: the three queries documented for this vendor id (headset_chips.cpp, BLK).
    { 0x36F9, 0xF016, Family::Xiberia, L"XIBERIA K03S" },
    { 0x36F9, 0xF001, Family::Xiberia, L"XIBERIA T10 Wireless" },
    { 0x36F9, 0xF002, Family::Xiberia, L"XIBERIA K06S Wireless" },
    { 0x36F9, 0xF008, Family::Xiberia, L"crociris T7" },
    { 0x36F9, 0xF009, Family::Xiberia, L"crociris T7 GT" },
    { 0x36F9, 0xF027, Family::Xiberia, L"XIBERIA K03S V2 PRO" },
    { 0x36F9, 0xC004, Family::Xiberia, L"XIBERIA DM01 MAX" },
    { 0x36F9, 0xC006, Family::Xiberia, L"XIBERIA WG600S" },
    { 0x36F9, 0xC007, Family::Xiberia, L"XIBERIA WG800" },
    { 0x36F9, 0xC009, Family::Xiberia, L"XIBERIA K03S" },
    { 0x36F9, 0xC010, Family::Xiberia, L"XIBERIA K03S" },
    { 0x36F9, 0xD009, Family::Xiberia, L"XIBERIA WG550" },
    // HECATE headsets with the G5 Max's collection (hecate_mojhon.cpp). A009 / A209 are left out: an owner's
    // probes of the G2 got no answer.
    { 0x35BB, 0xA008, Family::Hecate, L"HECATE G5 Wireless" },
    { 0x35BB, 0xA226, Family::Hecate, L"HECATE G3 Max Wireless" },
    { 0x35BB, 0xA22B, Family::Hecate, L"HECATE G3 Max" },
    { 0x35BB, 0xA22D, Family::Hecate, L"HECATE G4 Max" },
    { 0x35BB, 0xA239, Family::Hecate, L"HECATE G2 Max Wireless" },
    { 0x35BB, 0xA213, Family::Hecate, L"HECATE AIR 3" },
    { 0x35BB, 0xA217, Family::Hecate, L"HECATE GX03 Ultra" },
    { 0x35BB, 0xA220, Family::Hecate, L"HECATE G3 Wireless" },
    { 0x35BB, 0xA221, Family::Hecate, L"HECATE GX05 Master" },
    { 0x35BB, 0xA228, Family::Hecate, L"HECATE G5 Max" },
    { 0x35BB, 0xA250, Family::Hecate, L"HECATE SX50" },
    // NearLink mice
    { 0x369B, 0x0014, Family::NearLink, L"L8 Max 8K" },
    { 0x369B, 0x0023, Family::NearLink, L"Thunderobot ML903" },
    { 0x369B, 0x0044, Family::NearLink, L"L8 Max" },
    { 0x369B, 0x0144, Family::NearLink, L"L8 Max" },
    { 0x369B, 0x00B3, Family::NearLink, L"Metapanda P1" },
    { 0x369B, 0x0184, Family::NearLink, L"IQUNIX Q101 MS" },
    { 0x369B, 0x0304, Family::NearLink, L"BlackShark mouse" },
    { 0x363C, 0xED00, Family::NearLink, L"AJAZZ wireless mouse" },
    { 0x363C, 0xFF93, Family::NearLink, L"G04 Air" },
    { 0x363C, 0xFF99, Family::NearLink, L"G03 Pro 8K" },
    { 0x363C, 0xFF9B, Family::NearLink, L"G04 Pro 8K" },
    { 0x363C, 0xFF9D, Family::NearLink, L"G04 Ultra 8K" },
    { 0x363C, 0xFF9F, Family::NearLink, L"G03 Ultra 8K" },
    { 0x24AE, 0x186A, Family::NearLink, L"Rapoo NearLink mouse" },
    { 0x12D1, 0x10D8, Family::NearLink, L"HUAWEI Mouse CD26-R" },
    { 0x3973, 0x0213, Family::NearLink, L"X7s Pro Max" },
    { 0xA8A9, 0x2222, Family::NearLink, L"AJAZZ wireless mouse" },
    { 0x046A, 0x01D3, Family::NearLink, L"CHERRY M50 Wireless" },
    // Single ids with the exact collection of a family above
    { 0x3770, 0x0300, Family::Compx, L"Hitscan 8K mouse" },
    { 0x373B, 0x129E, Family::Bitmouse, L"ATK ZERO+" },
    { 0x046A, 0x0133, Family::Holtek, L"CHERRY MW 5500" },
    { 0x0DB0, 0xE52E, Family::Launcher, L"MSI VERSA WIRELESS MLG" },
    { 0x145F, 0x0320, Family::Sinowealth, L"Trust REDEX V2" },
    { 0x12D1, 0x10D1, Family::EvisionMouse, L"HUAWEI Mouse CD26 SE" },
    { 0x38EE, 0x0028, Family::EvisionMouse, L"Akko 8K wireless mouse" },
    { 0x0DB0, 0xCBE2, Family::SemicoMouse, L"MSI VERSA 300 WIRELESS" },
    { 0x17EF, 0x61E7, Family::SemicoMouse, L"Lenovo MK9 Pro" },
};

constexpr ULONGLONG kSlowIntervalMs = 10 * 60 * 1000;
constexpr int kFirstTries = 5;

bool IsKeyboard(Family f) { return f == Family::Evision || f == Family::Iqunix || f == Family::Semico; }

bool Matches(Family family, const HidColl& c) {
    const USHORT in = c.inLen(), out = c.outLen(), feat = c.featLen();
    auto at = [&c](USHORT page, USHORT usage) { return c.page() == page && c.usage() == usage; };
    switch (family) {
        case Family::Compx: return at(0xFF02, 0x0002) && in == 17 && out == 17;
        case Family::Bitmouse: return at(0xFF05, 0x0001) && in == 64 && out == 64;
        case Family::Holtek: return at(0xFF10, 0x0001) && in == 65 && out == 65 && feat == 9;
        case Family::DriverCore: return at(0xFFFF, 0x0000) && in == 0 && out == 0 && feat == 65;
        case Family::Launcher: return at(0xFF0A, 0x0001) && in == 65 && out == 65;
        case Family::Icarus: return at(0xFFB2, 0x0001) && in == 64 && out == 64;
        case Family::Raigor: return at(0xFFB5, 0x0001) && in == 8 && out == 8;
        case Family::Telink: return at(0x008C, 0x0001) && in == 33 && out == 33 && feat == 1001;
        case Family::Sinowealth: return c.iface == 1 && at(0xFF00, 0x0001) && feat == 8 && in == 0 && out == 0;
        case Family::Feature09: return c.iface == 1 && at(0xFF02, 0x0002) && feat == 520 && in == 8 && out == 0;
        case Family::SemicoMouse:
        case Family::Semico: return c.iface == 0 && at(0xFF02, 0x0002) && in == 65 && out == 65;
        case Family::Xiberia:
        case Family::Blk: return at(0xFF90, 0x0001) && in == 64 && out == 64;
        case Family::NearLink: return at(0xFFA0, 0x0002) && in == 64 && (out == 64 || out == 256);
        case Family::Hecate: return at(0xFF02, 0x0002) && in == 64 && out == 64;
        case Family::Yjx: return at(0xFF01, 0x0010) && in == 65 && out == 65;
        case Family::EvisionMouse:
        case Family::Evision:
        case Family::Iqunix: return at(0xFF1C, 0x0092) && in == 64 && out == 64;
    }
    return false;
}

bool ReadCompx(HidDev& d, DeviceStatus& s) {
    std::vector<BYTE> r;
    bool answered = false;
    if (KysonaQuery(d, 0x03, r)) {
        answered = true;
        s.connected = r[6] != 0;
    }
    if ((!answered || s.connected) && KysonaQuery(d, 0x04, r)) {
        answered = s.connected = true;
        if (r[6] <= 100) s.percent = r[6];
        s.charging = r[7] != 0;
        s.millivolts = (r[8] << 8) | r[9];
    } else if (answered && s.connected) {
        s.asleep = true;  // the receiver says online, the mouse did not answer: keep the last value
    }
    return answered;
}

bool ReadIqunix(HidDev& d, DeviceStatus& s) {
    return AskHid(d, { 0x04, 0x00, 0x00, 0x1A }, 1000, [&s](const std::vector<BYTE>& r) {
        if (r.size() < 10 || r[0] != 0x04 || r[3] != 0x1A || r[5] || r[6] || r[8] > 100) return false;
        s.percent = r[8];
        return true;
    });
}

// Mice on EVision receivers: the request Redragon's software sends for the M999 (redragon_evision.cpp), byte 4 = 02.
bool ReadEvisionMouse(HidDev& d, DeviceStatus& s) {
    static USHORT id = 0;
    id = (USHORT)(id % 0xFFFF + 1);
    const BYTE lo = (BYTE)id, hi = (BYTE)(id >> 8);
    return AskHid(d, { 0x04, lo, hi, 0x1A, 0x02 }, 1000, [&](const std::vector<BYTE>& r) {
        if (r.size() < 10 || r[0] != 0x04 || r[1] != lo || r[2] != hi || r[3] != 0x1A || r[5] || r[6] || r[8] < 1 ||
            r[8] > 100 || r[9] > 2)
            return false;
        s.percent = r[8];
        s.charging = r[9] != 0;
        return true;
    });
}

// HECATE G5 Max status (hecate_mojhon.cpp): report D0 on receivers, E0 on cables. Which of the two an id uses is read
// from its report descriptor, so a collection without them gets no request.
bool ReadHecate(HidDev& d, DeviceStatus& s) {
    struct Link { BYTE report, kind; };
    for (const Link& l : { Link{ 0xD0, 0x0A }, Link{ 0xE0, 0x07 } }) {
        if (!d.HasInputOutputReport(l.report)) continue;
        if (AskHid(d, { l.report, 0x35, 0xBB, 0x01 }, 600, [&](const std::vector<BYTE>& r) {
                if (r.size() < 8 || r[0] != l.report || r[1] != 0x35 || r[2] != 0xBB || r[3] != l.kind || r[4] != 0x00 ||
                    r[5] != 0x01 || r[6] < 1 || r[6] > 100)
                    return false;
                s.percent = r[6];
                s.charging = r[7] != 0;
                return true;
            }))
            return true;
    }
    return false;
}

bool ReadBlk(const HidColl& c, DeviceStatus& s) {
    const BlkReading reading = BlkQuery(c);
    s.percent = reading.percent;
    s.charging = reading.charging;
    s.full = reading.full;
    return reading.answered && !reading.off && reading.percent >= 0;
}

bool ReadFeature09(HidDev& d, DeviceStatus& s) {
    const std::vector<BYTE> request = { 0x09, 0x0C, 0x09, 0x01, 0x01, 0x00, 0x01, 0x00 };
    if (!d.SetFeature(request)) return false;
    for (int attempt = 0; attempt < 3; ++attempt) {
        Sleep(60);  // the app reads 20 to 60 ms after asking
        std::vector<BYTE> r;
        if (!d.GetFeature(0x09, r) || r.size() < 9 || !std::equal(request.begin(), request.end(), r.begin())) continue;
        // 0 is also what the padded request itself would read back as, so it is not taken as a level.
        if (r[8] < 1 || r[8] > 100) continue;
        s.percent = r[8];
        return true;
    }
    return false;
}

// True when the receiver answered the family's query with a valid reply.
bool ReadBattery(Family family, const HidColl& c, DeviceStatus& s) {
    int percent = -1;
    bool charging = false;
    HidDev d;
    switch (family) {
        case Family::Compx: return d.Open(c) && ReadCompx(d, s);
        case Family::Holtek: return d.Open(c) && HoltekQueryBattery(d, s);
        case Family::Evision: return d.Open(c) && EvisionReadBattery(d, s);
        case Family::Iqunix: return d.Open(c) && ReadIqunix(d, s);
        case Family::EvisionMouse: return d.Open(c) && ReadEvisionMouse(d, s);
        case Family::SemicoMouse:
        case Family::Semico: return d.Open(c) && SemicoQuery(d, s);
        case Family::Sinowealth: return d.OpenFeatureOnly(c) && SinowealthQuery(d, s);
        case Family::Feature09: return d.OpenFeatureOnly(c) && ReadFeature09(d, s);
        case Family::Telink: return TelinkStatusRead(c, c.vid, s);
        case Family::Bitmouse:
            if (!d.Open(c)) return false;
            percent = BitmouseQuery(d, 0x07);
            if (percent < 1 || percent > 100) return false;
            charging = BitmouseQuery(d, 0x0F) == 1;
            break;
        case Family::DriverCore:
            if (!d.OpenFeatureOnly(c) || !DriverCoreRead(d, percent, charging)) return false;
            s.connected = percent > 0;  // 0 = a dongle without its mouse
            if (!s.connected) return true;
            break;
        case Family::Launcher:
            if (!DarmosharkNrfQuery(c, percent)) return false;
            break;
        case Family::Blk: return ReadBlk(c, s);  // MCHOSE's first headsets on a C-Media id (mchose_v9pro.cpp)
        case Family::Xiberia: return XiberiaQueryBattery(c, s.percent, s.charging) || ReadBlk(c, s);
        case Family::Hecate: return d.Open(c) && ReadHecate(d, s);
        case Family::NearLink:
            if (!NearLinkQueryBattery(c, percent)) return false;
            break;
        case Family::Yjx:
            if (!MchoseG3Query(c, percent, charging)) return false;
            break;
        case Family::Icarus:
            if (!IcarusQueryBattery(c, percent)) return false;
            break;
        case Family::Raigor:
            // An all-zero status page (nothing heard from the mouse yet) is not a flat battery.
            if (!d.Open(c) || !RaigorQueryBattery(d, percent) || percent < 1) return false;
            break;
    }
    s.percent = percent;
    s.charging = charging;
    return true;
}

std::wstring Name(const Known& k, const HidColl& c) {
    if (k.name) return k.name;
    std::wstring name = HidProduct(c);
    if (name.empty()) name = IsKeyboard(k.family) ? L"Wireless keyboard" : L"Wireless mouse";
    return name;
}

struct Pace {
    ULONGLONG nextAsk = 0;
    int misses = 0;
    bool answered = false;
    DeviceStatus last;
};

}  // namespace

void PollKnownReceivers(PollContext& ctx) {
    static std::map<std::pair<USHORT, USHORT>, Pace> paces;
    for (const Known& k : kKnown) {
        const std::pair<USHORT, USHORT> id{ k.vid, k.pid };
        if (ctx.IsClaimed(k.vid, k.pid)) continue;
        const auto colls = ctx.Find(k.vid, k.pid, [&k](const HidColl& c) { return Matches(k.family, c); });
        if (colls.empty()) {
            paces.erase(id);  // unplugged: a reconnected receiver is asked at once
            continue;
        }
        Pace& pace = paces[id];
        const ULONGLONG now = GetTickCount64();
        if (now < pace.nextAsk) {
            if (pace.answered) ctx.Add(pace.last, k.vid, k.pid);
            continue;
        }

        DeviceStatus s;
        bool answered = false;
        for (const HidColl* c : colls) {
            s = {};
            if (!ReadBattery(k.family, *c, s)) continue;
            s.name = Name(k, *c);
            answered = true;
            break;
        }
        const bool slow = IsKeyboard(k.family);
        if (!answered) {
            ++pace.misses;
            if ((pace.answered && slow) || (!pace.answered && pace.misses >= kFirstTries))
                pace.nextAsk = now + kSlowIntervalMs;
            if (pace.answered && slow) ctx.Add(pace.last, k.vid, k.pid);  // asleep: keep the last level until the next ask
            continue;
        }
        pace.misses = 0;
        pace.answered = true;
        if (!s.connected) {  // the receiver answered for a mouse that is off: the tray keeps the last level
            ctx.Claim(k.vid, k.pid);
            continue;
        }
        s.key = L"known:" + Hex4(k.vid) + L":" + Hex4(k.pid);
        s.kind = IsKeyboard(k.family) ? DeviceKind::Keyboard : DeviceKind::Mouse;
        if (k.family == Family::Blk || k.family == Family::Xiberia || k.family == Family::Hecate) s.kind = DeviceKind::Headset;
        if (k.family == Family::Raigor && KindFromCollections(ctx.colls, k.vid, k.pid) == DeviceKind::Keyboard)
            s.kind = DeviceKind::Keyboard;  // these dongles are sold with keyboards as well
        s.via = k.cable ? L"USB cable" : L"2.4 GHz receiver";
        s.graceSec = 1800;
        if (slow) {
            pace.nextAsk = now + kSlowIntervalMs;
            pace.last = s;
        }
        ctx.Add(s, k.vid, k.pid);
    }
}
