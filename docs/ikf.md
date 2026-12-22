# iKF 2.4 GHz receiver headsets

The iKF PC app (iKF Hub) drives its wireless headsets through the 2.4 GHz receiver's
vendor HID collection. Its public product list
(`https://app.ikeepfun.com/app/pcGameProduct/list`, `hasDongle=1`) gives these
receiver IDs under vendor `38B1`:

| Model | Receiver VID:PID | Tested in BatteryHub |
|---|---|---|
| iKF-V11 Pro | `38B1:3411` | yes |
| iKF-King G | `38B1:3412` | no |
| iKF-影刺 Pro | `38B1:3418` | no |
| iKF-V11 Pro 2.0 | `38B1:3419` | no |
| iKF-V11 Turbo | `38B1:341A` | no |

iKF Hub uses one `HIDManager` (usage page `FF00`, feature report ID `3`) for every
model, sends the same battery command `{0xFA, 0x0C}` to all of them, and parses the
reply with the same `case 0x0C: PowerLevel = data[1]`. Only the V11 Pro (`3411`)
was tested on hardware; the other four are expected to share the protocol.

## Collection and frames

The battery collection is usage page `FF00`, usage `0001`, 64-byte input and output
reports (interface 4 on the V11 Pro; the other vendor collections are not used):

```text
VID:PID    IF  UsagePg:Usage  In  Out Feat  Product
38B1:3411   3  FF02:0002     65  65   0   iKF-V11 Pro
38B1:3411   4  000C:0001      3   0   0   iKF-V11 Pro
38B1:3411   4  FF02:0002     64  64   0   iKF-V11 Pro
38B1:3411   4  FF00:0001     64  64   0   iKF-V11 Pro   <- battery
38B1:3411   4  000B:0005      3   3   0   iKF-V11 Pro
```

The query is a 64-byte output report (report ID `02`) that frames the two-byte
application payload `FA 0C` the same way iKF Hub's `ProtocolHandler.PackCommand`
does:

```text
02 55 80 00 06 00 FF <seq> 02 FA 0C AA 00 00 ... 00
```

`55` is the frame sync, `80` marks the single/last chunk, `06 00` is the
application frame length, `FF` starts the application frame, `<seq>` is the
application sequence byte, `02` is the payload length, `FA 0C` is the battery
query, and `AA` ends the frame.

The receiver answers with input reports (report ID `03`). An intermediate notice
(key `FE`) is followed by the battery answer; captured on the V11 Pro at 90%:

```text
03 55 80 00 05 00 FF 00 01 FE AA 00 ...          (notice)
03 55 80 00 08 00 FF 00 04 0C 5A 00 00 AA 00 ... (battery: 0x5A = 90%)
```

Layout of the battery reply:

| Offset | Value | Meaning |
|---|---|---|
| 0 | `03` | input report ID |
| 1 | `55` | frame sync |
| 2 | `80` | chunk sequence (bit 7 = last chunk) |
| 3 | `00` | reserved |
| 4..5 | `08 00` | application frame length (LE) |
| 6 | `FF` | application frame header |
| 7 | `seq` | application sequence byte |
| 8 | `04` | payload length |
| 9 | `0C` | battery reply key |
| 10 | percent | battery percentage (0..100) |
| 11..12 | `00 00` | not used by iKF Hub; meaning unknown |
| 13 | `AA` | frame terminator |

iKF Hub reads only the percentage; there is no charging flag in the reply, so
BatteryHub does not show a charging state for these headsets. The query is
read-only and sent by BatteryHub itself; iKF Hub does not need to be running.

Not covered: connecting the V11 Pro through its charging cable enumerates it as
`3654:4A55` (USB audio plus consumer-control HID `000C:0001`, no vendor HID
collection), and iKF Hub itself cannot connect in that mode. Bluetooth mode is
also unsupported by iKF Hub.
