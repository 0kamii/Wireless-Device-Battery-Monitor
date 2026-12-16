#pragma once
// Plausibility rules for battery levels read through the generic paths (the HID battery usage and
// Windows' Bluetooth battery property), where the device itself is not known to any driver.

namespace battery_sanity {

// A device that answers at all is not at a true 0%: at an empty battery a mouse, keyboard or headset
// stops working long before it could report it. A 0 there comes from a battery field the device
// declares but never fills in (issue #9: a Promate SamoTri mouse always showed 0%). It is shown as
// "no reading" instead of a false empty battery. A device charging at 0% is plausible and kept.
inline int GenericLevel(int percent, bool charging) {
    if (percent < 0 || percent > 100) return -1;
    if (percent == 0 && !charging) return -1;
    return percent;
}

// Scales a raw HID battery value into 0..100. Apple input devices (Magic Trackpad / Mouse /
// Keyboard) declare a 0..255 logical range while reporting a plain 0..100 percentage, on both
// their USB vendor id (0x05AC) and their Bluetooth SIG company id (0x004C); Linux handles them
// with HID_BATTERY_QUIRK_PERCENT.
inline int ScaleHidBattery(unsigned short vid, unsigned long val, long logicalMin, long logicalMax) {
    if ((vid == 0x05AC || vid == 0x004C) && val <= 100) return static_cast<int>(val);
    if (logicalMax > logicalMin) {
        long long scaled = (static_cast<long long>(val) - logicalMin) * 100 / (logicalMax - logicalMin);
        return scaled < 0 ? 0 : (scaled > 100 ? 100 : static_cast<int>(scaled));
    }
    if (val <= 100) return static_cast<int>(val);
    return -1;
}

}  // namespace battery_sanity
