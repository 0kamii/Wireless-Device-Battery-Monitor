# AULA keyboards on the `1A2C:7FFF` 2.4 GHz dongle: no battery over the dongle

Tested device: **AULA S98** (96-key, 2.4 GHz / Bluetooth / USB cable), 2.4 GHz receiver
`1A2C:7FFF`, product string `2.4G Wireless Device`. The same dongle ID is reported for other
AULA keyboards (the F3009 uses it too), so this covers a family rather than one model.

Short version: the dongle's vendor collection is **write-only**. It carries lighting and
handshake frames and answers no query, so there is no battery level to read over 2.4 GHz.
The keyboard does show a level over Bluetooth.

## Hardware

`BatteryHub.exe --dump` on the receiver:

```text
1A2C:7FFF   0  0001:0006     65   2   0   2.4G Wireless Device
1A2C:7FFF   1  0001:0006     64   0   0   2.4G Wireless Device
1A2C:7FFF   1  0001:0080      2   0   0   2.4G Wireless Device
1A2C:7FFF   1  000C:0001      3   0   0   2.4G Wireless Device
1A2C:7FFF   1  FF01:FF01      4   0   0   2.4G Wireless Device
1A2C:7FFF   2  FF01:0001     65  65   0   2.4G Wireless Device
```

The vendor channel is interface 2, usage `FF01:0001`, 65-byte input and output reports
(report id `00` + 64 bytes) and **`FeatureReportByteLength == 0`** on every collection. A
receiver with no feature reports cannot be asked anything the way most vendor protocols here
work; only the output report is left.

## What was tried

1. **Passive listening** on every collection for 90 s, then again together with the other
   probes. The only reports seen anywhere were on the consumer-control collection:

   ```text
   000C:0001 [3] 03 00 00
   ```

   Thirteen of them arrived during the 90 s, so that is the multi-function knob, not a status
   push. The vendor collections `FF01:0001` and `FF01:FF01` pushed nothing at all.

   This also rules out "the keyboard was just asleep": while the vendor channel stayed silent,
   the receiver kept relaying input from the keyboard, so the link was up and the keyboard was
   awake for the whole listen.

2. **The two `0001:0006` keyboard collections** (interface 0 and interface 1) cannot be opened
   for reading while the keyboard is in 2.4 GHz mode; the open fails immediately. `--dump`
   lists them, a read on them returns an error.

3. **Documented read queries of other vendors' protocols** on the 65-byte output report. All of
   these writes were accepted (65 bytes, no error) and **all of them were answered with
   silence**, with a 700 ms read window each and up to six reads:

   | Protocol | Query sent | Answer |
   |---|---|---|
   | Semico `AA 55 CC 33` (semico.cpp, Attack Shark X98) | `00 AA 55 CC 33 0E …` | none |
   | MCHOSE "modern" `4D` (mchose_modern.cpp) | `4D 01 01 00 00 09 00 00 xx …` | none |
   | BLK `55 65` (mchose_v9pro.cpp) | `55 65 00 …` | none |
   | BY `13 4A` (aula.cpp, AULA F75 / F87 Pro / F99) | `13 4A …` (20 bytes, rejected: report length) | none |

   Note that `semico.cpp` already matches vendor `1A2C` but needs interface 0 with
   `FF02:0002`; this receiver has `FF01:0001` on interface 2 instead, and its `FF02` collection
   does not exist. So the Semico driver never sees this device, and its query does not work here
   either.

## Why it is silent: the channel only carries writes

The AULA firmware was reverse-engineered by the [OpenALUA](https://github.com/shengengfun/OpenALUA)
project from the official tool (`ShinetekTools.exe`): `HidD_SetFeature` / `HidD_GetFeature` /
`HidD_SetOutputReport` / `WriteFile` were hooked with frida and the binary was disassembled. Its
[PROTOCOL.md § 9](https://github.com/shengengfun/OpenALUA/blob/main/docs/PROTOCOL.md) documents
this exact dongle (same IDs, same `iface=2 usage_page=0xFF01 usage=0x0001 in=65 out=65 feat=0`)
and the 2.4 GHz envelope:

```text
00 BB AA 99 88 AA <payload>      report id 00, magic BB AA 99 88, command byte at [5]
                                 payload (effect/brightness/speed) at [6]/[7]/[8]
```

Only three envelope constructions exist in the official binary: the lighting command and two
handshake forms. **There is no status or battery query anywhere in the tool.** Its
[§ 10](https://github.com/shengengfun/OpenALUA/blob/main/docs/PROTOCOL.md) records the same
negative result independently: 150 s of passive listening produced zero reports, and 11 directed
queries produced zero answers on this receiver. The official app does not show a battery level in
2.4 GHz mode either, and not because the UI hides it.

The measurements above reproduce four of that document's observations on this unit: the layout,
the silent vendor channel, the `03 00 00` knob event as the only input, and the unreadable
keyboard collections.

Adding a "driver" for this dongle would therefore mean inventing answers the hardware never
sends. The keyboard is left unlisted on purpose.

## What does work: Bluetooth

Over Bluetooth the keyboard enumerates as a **different device** (an AULA F3009 shows
`046D:B34C`) with no `FF01` vendor collection but with the standard GATT services, including
**Battery Service `0x180F`**. Windows caches that level in the device property
`{104EA319-6EE2-4701-BD47-8DDBF425BBE5}, 2`, which the generic Bluetooth fallback in
[`src/drivers/generic.cpp`](../src/drivers/generic.cpp) already reads.

So the keyboard can appear in the taskbar with its level, without any new driver, as soon as it
is paired over Bluetooth and its firmware implements `0x180F`. Two caveats:

- The Bluetooth link is separate from the dongle. Switching the keyboard to Bluetooth removes the
  `1A2C:7FFF` device from the USB tree; the dongle staying plugged in proves nothing about which
  link the keyboard is on.
- Re-pairing changes the Bluetooth address, so the device must be found by its battery property,
  not by a fixed instance id.

Nothing in this repository needs to change for that path: the Bluetooth fallback already covers
it. This note exists so the next `1A2C:7FFF` report has an answer, and so nobody spends a capture
on a channel that cannot reply.

## Reproduction

```bat
BatteryHub.exe --list
BatteryHub.exe --dump
```

Then, while the keyboard is awake in 2.4 GHz mode:

1. Open interface 2's `FF01:0001` collection (65-byte in/out, no feature report) read/write.
2. Write each query from the table above as a 65-byte report and read with a ~700 ms timeout.
   Every write succeeds and nothing comes back.
3. Leave the handle open without writing: nothing is pushed either.

To see the level instead, switch the keyboard to Bluetooth, pair it, and confirm that Windows
itself shows a percentage in Settings > Bluetooth & devices.

## Credits

The negative result on the vendor channel and the envelope format come from
[OpenALUA](https://github.com/shengengfun/OpenALUA) and its sibling project
[MiaHUB](https://github.com/shengengfun/MiaHUB), which reverse-engineered the official AULA tool
for interoperability research. The probing above was done on the AULA S98 named at the top.
