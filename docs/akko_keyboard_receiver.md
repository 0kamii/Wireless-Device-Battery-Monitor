# Akko "2.4G Wireless Keyboard" receiver (`25A7:2420`)

## Scope and hardware validation

Measured on a keyboard behind a **`25A7:2420`** receiver, product string `2.4G Wireless Device`, on
Windows 11 (build 26300). The keyboard also pairs over Bluetooth LE as `BT5.0 KB` with the same vendor
and product id; its model is not known. Upstream device request: #4606 (the same interface layout as
below).

The receiver is a generic ODM part that several brands share (Akko, 御斧 / ROYALAXE R87, R100, Y98), and
at least two firmware families answer on this id. Every frame and timing in "FD / FB" comes from the
keyboard above. The `0x83` query comes from s0ng1v/Octans and was **not** seen on it: there the receiver
answered `0x83` with all zeros.

```
> BatteryHub.exe --list
Akko wireless keyboard  [2.4 GHz receiver]  asleep        (keyboard idle at that moment)
```

With a key pressed shortly before, the running app reported the keyboard as
`percent: 58, asleep: false`, and as `percent: 61, asleep: true` again once it was idle.

Without this driver the receiver is listed as an unsupported *mouse*: it exposes a mouse collection, and
that wins over keyboard in `KindFromCollections` (device request #4606 says "Type: mouse").

## Interface layout

| Collection | In / out / feature bytes | Use |
|---|---|---|
| `MI_00` `0001:0006` (keyboard) | 9 / 2 / 65 | **Battery queries.** One unnumbered feature report: report id 0 plus 64 bytes |
| `MI_01` `000C:0001` (consumer control) | 3 / 0 / 0 | |
| `MI_01` `0001:0080` (system control) | 2 / 0 / 0 | |
| `MI_01` `0001:0006` (keyboard, NKRO) | 16 / 0 / 0 | |
| `MI_01` `0001:0002` (mouse) | 5 / 0 / 0 | |
| `MI_01` `FFFF:0001` (vendor) | 4 / 0 / 0 | No feature or output report: not a query channel |

Windows keeps keyboard collections for the system: a handle with read/write access is refused. The
driver opens the collection without access (`HidDev::OpenFeatureOnly`). `HidD_SetFeature` and
`HidD_GetFeature` work on such a handle, and no key report is read.

## Protocol

Every exchange is a SET_FEATURE of report 0 followed by GET_FEATURE of report 0, 20 ms apart, at most
four reads until the report holds something other than all zeros or an echo of the request. Nothing else
is sent.

### FD / FB: Akko's web driver

Source: Akko's web driver (web.akkogear.com, device type `DeviceYZW`, class `ZF`), as read in
battery-hub/battery-hub `src/main/hid/drivers/table.js` (MIT). The web driver sends `FD` once and then
`FB` every 2 seconds. The driver sends `FD` before each `FB`, so that only a receiver that answers as
this protocol does is asked for a battery.

```
SET_FEATURE  00 FD 00 00 ...                    65 bytes
GET_FEATURE  00 AA 55 01 00 ...                 a keyboard is on 2.4 GHz

SET_FEATURE  00 FB 00 00 ...
GET_FEATURE  00 01 3A 00 01 00 ...              awake:         level 58 %
             00 01 3D 01 01 00 ...              idle:          level 61 %, kept
             00 00 3D 01 00 00 ...              asleep / away: level 61 %, kept
```

After the report id byte: `[can read][level, 1..100][0 = awake, 1 = not][01][00]`.

Observed on the keyboard above, with `FB` sent every 2 seconds (payload, without the report id byte):

| Time | Frame | |
|---|---|---|
| 13:50:39 | `00 3D 01 00` | idle for a while: the receiver keeps 61 % and cannot read the keyboard |
| 13:50:47 | `01 3A 00 01` | a key was pressed: awake, 58 % |
| 13:52:55 | `01 3D 00 01` | still awake two minutes later, 61 % |
| 13:52:57 | `01 3D 01 01` | idle again: the level is kept |

About two minutes after the last keypress the keyboard goes idle and byte 2 becomes `1`. The level is
lower while the keyboard transmits (58 %) than at rest (61 %, later 70 %). While the keyboard is idle or
asleep the driver reports the kept level with `asleep` set, so it is shown dimmed, and no history sample
or low-battery alert is taken from it.

These frames carry no charging flag.

### `0x83`: ROYALAXE R87 (`yc300` keyboard)

Source: s0ng1v/Octans (GPL-3.0), `engine/prototable.h`: "single-shot 0x83 BIT7-checked query on the
system-exclusive keyboard collection, no 0xFD gate"; reply layout as ported in
wushuai0802/myfinder-device-battery `engine/providers/akko_yzw.py`. **None of the frames below was read
by this project's driver**: they are the layout those two describe. The keyboard above answers this
query with all zeros.

```
SET_FEATURE  00 83 00 00 00 00 00 00 7C 00 ...   65 bytes; 7C = ~83
GET_FEATURE  00 00 LL CC 01 00 01 00 ...         keyboard linked: LL = level 1..100, CC = charging
             00 00 00 00 00 00 00 00 ...         not linked
```

All zeros do not tell a keyboard that is not linked from one of the other family, so after an all-zero
reply the driver goes on to `FD` / `FB`, and leaves `0x83` out for the rest of the session once `FD` /
`FB` gave a frame. Any other answer ends the poll: nothing more is sent.

Octans' first capture of an R87 (its issue #142) used `FB` instead and read `[01][level][charging][01][00][01]`
while the keyboard was charging and `[00][level][00][00][00][00]` with it switched off. Under this
driver's `FB` rule the charging frame would be shown dimmed (`asleep`) with the right level rather than
as charging; a linked R87 is read through `0x83`, which has the charging flag.

## Not verified

- `0x83` on real hardware, and whether an R87 answers `FD` with `AA 55`.
- A keyboard on this receiver while it charges.
- What byte 2 of an `FB` frame means on a keyboard that answers `0x83`: charging in Octans' capture,
  idle on the keyboard above.
