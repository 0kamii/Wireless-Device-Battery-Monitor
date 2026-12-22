# Battery reading status on Windows

The resident app tracks the last confirmed percentage separately from the result
of the latest query. The taskbar card, tray tooltip, dashboard and
[status snapshot](yasb.md) use the same reading. The charge indicator and low
battery warnings of receiver-bound models require a current reading.

| State | Meaning |
| --- | --- |
| `current` | The latest report contains a valid percentage and is still fresh. |
| `last_known` | A trusted percentage exists but no fresh reading is available. The card includes the reason and age. |
| `unknown` | No eligible reading exists for this connection. The widget shows `?`. |
| `disconnected` | The driver reports an offline link. Existing offline display preferences apply. |

For example, after a confirmed 81% charging report, a silent receiver leaves
81% visible with **Last known**, **No recent response** and the age of the
confirmed report. The lightning bolt disappears. A later confirmed 81% report
refreshes the timestamp even though the number is unchanged.

## Evidence and age

- `no_response` indicates a missed reply. Only an explicit sleep report yields
  `sleep_reported`.
- `unavailable` indicates that a reply contained no usable battery measurement.
- `query_failed` and `invalid_response` distinguish a failed query from an
  invalid battery packet.
- `reading_aged` indicates a reading that aged out without a newer result.
  For the two receiver-bound models the window is the greater of three minutes
  and two poll intervals; for others, ten minutes and three poll intervals.
  *Hide last known / asleep devices* does not hide a reading that only aged.
- `not_yet_read` denotes a pending first reading. `disconnected` denotes an
  explicit offline report. A current measurement has reason `none`.

The age uses elapsed time since receipt. A failed poll, a display update or a
snapshot rewrite cannot renew it. **Dim sleeping devices** changes brightness
only. The existing `DimSleepingDevices` preference is preserved.

## Receiver identity

For the Flow 2 84 with LF2-v1 firmware and a device-identified MX Master 4,
Windows retains readings in memory while the matching transport remains
present. A complete device scan that confirms removal clears the binding.
Other models retain their existing grace periods: the first missed poll
changes nothing, and from the second one on they are shown as asleep. Restarting BatteryHub
requires a fresh report for these two devices.

The Flow 2 receiver and USB cable share a USB product ID. Both receiver
collections must belong to the same physical device. Re-pairing a different
keyboard to the same continuously attached receiver cannot be detected from
the LF2-v1 reply. Logitech bindings use the transport, receiver slot and unit ID
when available. A failed identity lookup cannot silently substitute a coarse
estimate for a confirmed device percentage.

## Regression checks

The Windows command `make test VERSION=0.0.0 CHANNEL=test` includes the
state, HID inventory, Logitech idle, SONiX and status JSON fixtures.
The portable state, inventory and Logitech tests also run under CTest.
The fixtures use synthetic replies and do not require a connected keyboard.

For a hardware check, record a current reading, leave the device untouched
until a query receives no reply, then wake it. Verify the retained percentage,
reason, increasing age and absence of live power indicators. Confirm that a
fresh report restores the current state and that removing the receiver clears
the corresponding entry without affecting other devices.
