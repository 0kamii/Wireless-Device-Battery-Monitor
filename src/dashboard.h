#pragma once
// Optional Native Win32 Device Dashboard for BatteryHub.
// Provides device cards, detailed analytics, battery intelligence,
// charging history, and device battery consumption comparisons.
#include <windows.h>
#include <string>
#include <vector>

#include "devices.h"
#include "history_model.h"

namespace dashboard {

// Shows or restores the dashboard window.
void Show(HWND owner = nullptr);

// Closes the dashboard window if open.
void Close();

// Returns true if the dashboard window is currently open.
bool IsOpen();

// Draws it anew in the chosen style.
void Restyle();

// A historical percentage is display-only. The sample passed to estimators
// has no current percentage, charging state or component levels in that case.
struct Device {
    DeviceStatus sample;
    int displayedPercent;
    std::wstring reason;
    std::wstring age;
    bool dim;
};
// Updates live device data when new poll results arrive.
void UpdateDevices(std::vector<Device> devices, const battery_history::Store& store);

// Selects a specific device by key and switches to the Details tab.
void SelectDevice(const std::wstring& key);

} // namespace dashboard
