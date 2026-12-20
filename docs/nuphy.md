# NuPhy WH80 (USB cable, 2.4 GHz dongle and Bluetooth)

Hardware tested with `19F5:A011`, firmware release `0116`, interface 1,
usage `0001:0000`, unnumbered 64-byte input/output payloads (65 bytes in Windows HID caps).

Protocol source: [NuPhyIO](https://drive.nuphy.io/), bundle `main.b3fb29e0.js`,
SDK `getBatteryState(0)`, `getDataPackage`, and `createCommand`.
Only `GetFunc` (`05`), offset `0020`, length `01` is requested. No initialization,
configuration, lighting or firmware commands are needed.

Request payload, zero-padded to 64 bytes:

```text
55 05 00 21 01 20 00 00
```

Actual reply payload:

```text
AA 05 00 05 01 20 00 00 E4 00 ...
```

Byte 3 is the low byte of the sum of bytes 4..63. Battery is byte 8:
`value & 7F` is percentage, `value & 80` is the SDK charging flag.
The native C++ driver returned **100%, charging** on the attached keyboard.
Charging transitions and low/full boundaries have not been hardware tested;
the official firmware notes describe WH80 readings in 10% increments.
The 2.4 GHz dongle is covered in its own section below.

## Bluetooth

On Bluetooth the same keyboard uses HID ID `19F5:324A` (release `0129`) and
advertises a user-visible name such as `NuPhy WH80 - 1`. It exposes two keyboard
collections and a mouse collection. The generic HID heuristic prioritizes mice,
so add this exact Bluetooth ID to the existing keyboard overrides.

Battery reporting continues to use the Windows Bluetooth battery property.
After unplugging USB, Windows reported **95%** on the attached keyboard. An
uncached read of standard GATT Battery Level (`180F` / `2A19`) also returned
**95%** directly from the keyboard. This
is a separate device/transport reading from the wired 100% observation; do not
replace it with an assumed full value or rescale it. The reason for the differing
firmware readings is not established.

The driver checks the exact product/interface/report sizes, response header,
offset, length, checksum and percentage range. It uses a 400 ms response deadline
and ignores unrelated replies within that same deadline.

Regression test:

```text
g++ -std=c++17 tests/nuphy_driver_test.cpp src/drivers/nuphy.cpp -o build/nuphy_driver_test.exe
build/nuphy_driver_test.exe
```

## 2.4 GHz dongle (`19F5:8F01`)

Hardware tested on one WH80 through its dongle (`NuPhy WH80 Dongle`, USB interface with usage
`0001:0000`, unnumbered 64-byte reports, 65 bytes in Windows HID caps). The same `55`/`AA` framing as the
cable is used, but the protocol was captured from the NuPhyIO web page with WebHID, not taken from its SDK.
The page reads a block of the keyboard's configuration when it connects:

```text
request  55 05 00 76 36 40 00 00 ...        GetFunc (05), length 0x36, offset 0x40
reply    AA 05 00 <sum> 36 40 00 00 ...     byte 3 = low byte of the sum of bytes 4..63
```

Reply **byte 40** is the battery percentage, 0 to 100. Evidence: the value matched the web page's battery
icon (about 95 %), did not change when the backlight brightness was changed, and fell as the keyboard was
used. Only this one read is sent. Unsolicited input reports starting `A0 10 00 28` (key telemetry) arrive on the
same collection and are skipped by the reply check.

Limits:

- While the USB cable is plugged in, the byte reads 100 whatever the real level is. No charging flag has been
  identified, so the driver reports none. Read the level with the cable unplugged.
- The NuPhyIO `getBatteryState` query (`55 05 00 21 01 20`, used on the cable) was **not** tried on the dongle.
- A sleeping keyboard may not answer; BatteryHub then keeps the last value dimmed.
- Polling can keep or wake a sleeping keyboard. This has been seen with a once-a-minute poll but is not
  confirmed as the cause, so use the idle-pause option if the keyboard wakes by itself.
