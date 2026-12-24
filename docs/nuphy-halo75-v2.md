# NuPhy Halo75 V2 over 2.4 GHz

The stock keyboard firmware never sends the battery level through the 2.4 GHz receiver. With the small QMK change in [`nuphy_halo75_v2_battery.patch`](nuphy_halo75_v2_battery.patch) the keyboard sends it, and the original receiver (`19F5:3247`) forwards it without any change. With the stock firmware nothing is shown.

Tested on one Halo75 V2 ANSI with its original receiver, on Windows 11.

## Protocol

The firmware change is a port of the battery report from [padronjosef/nuphy-air60-v2-firmware](https://github.com/padronjosef/nuphy-air60-v2-firmware) (GPL-2.0-or-later). The level is a Consumer Control usage on input report ID `03`, above the receiver's declared maximum of `02A0`, so Windows does not treat it as a media key.

| Usage | Meaning |
| --- | --- |
| `0300 + percent` | On battery |
| `0400 + percent` | Charger connected. The keyboard firmware sets the level to a fixed 100% in this state (`rf.c`) |
| `0000` | Release, sent after each value |

Captured from the keyboard: `03 43 03` (67%, on battery) and `03 64 04` (charger connected).

The keyboard sends the value about 3 seconds after the 2.4 GHz link connects, when the charger is plugged in or removed, when the level changes (at most once a minute), when the battery key is pressed, and every 5 minutes while awake. It sends nothing while asleep.

The driver shares the Halo96 V2 reader ([nuphy-halo96-v2.md](nuphy-halo96-v2.md)): interface 1, usage `000C:0001`, opened read-only. It matches the exact USB product name `NuPhy Halo75 V2 Dongle`, because other models use the same IDs. A value is kept for 30 minutes.

After the app starts, or when the keyboard sleeps for longer than that, the app shows the last level as **Last known** until the next report. The level comes from the battery history, so a keyboard that was never read is not listed. While charging, the app shows the charging state and the last level read on battery, because the reported 100% is not a measurement. A single `--list` usually finishes before the first report.

## Building the firmware

Based on [nuphy-src/qmk_firmware](https://github.com/nuphy-src/qmk_firmware), branch `nuphy-keyboards`, commit `f1856912`. Needs a working [QMK setup](https://docs.qmk.fm/newbs_getting_started).

```sh
git clone -b nuphy-keyboards https://github.com/nuphy-src/qmk_firmware.git
cd qmk_firmware
git checkout f1856912
git submodule update --init --recursive
git apply /path/to/nuphy_halo75_v2_battery.patch
make nuphy/halo75_v2/ansi:via
```

## Flashing

For the **Halo75 V2 ANSI only**. NuPhy's public source is not identical to the firmware the keyboard ships with: the factory image is about 6 KB larger. Back up the factory firmware first.

1. Unplug the cable and turn wireless off. Hold the small button under the Caps Lock keycap while plugging the cable in. The keyboard enters the STM32 bootloader (`0483:DF11`). `dfu-util` needs the WinUSB driver for it.
2. Read the whole flash twice and compare the two files:

   ```sh
   dfu-util -d 0483:df11 -a 0 -s 0x08000000:131072 -U factory1.bin
   dfu-util -d 0483:df11 -a 0 -s 0x08000000:131072 -U factory2.bin
   ```

3. Write the new firmware, then unplug and replug the cable:

   ```sh
   dfu-util -d 0483:df11 -a 0 -s 0x08000000 -D nuphy_halo75_v2_ansi_via.bin
   ```

The first start resets the VIA keymap and macros to their defaults. Writing `factory1.bin` with the same command is meant to restore the factory firmware and settings; this restore has not been tested.
