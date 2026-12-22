# Pwnage PUC Pro Symm 3 Wireless Mouse (`3662:2012`)

Hardware-tested on the 2.4 GHz dongle (`USB\VID_3662&PID_2012`). The protocol comes from Pwnage's
official Drivers Hub web app (`https://pwnage.com/pages/drivers-hub`, `hub-3.4.4.min.js`): the Symm 3
entry uses `reportId: 8`, `reportType: REPORT`, `makeCmdWithCrc` and `Command.BatteryLevel = 4`.

## Collection

The dongle exposes several HID collections. The battery protocol is on `FF02:0002` (interface 1,
`&mi_01&col05`), with 17-byte input and output reports.

## Query and reply

All commands are 16 bytes sent in output report `08`; replies arrive in input report `08` on the
interrupt IN pipe (endpoint `0x82`).

Command builder (`makeCmdWithCrc` in the hub):

```
bytes[0]    = command
bytes[1]    = 0
bytes[2..3] = address, big endian (0 for battery)
bytes[4..14]= 0 (or payload for other commands)
bytes[15]   = (85 - (sum(bytes[0..14]) & 0xFF) - 8) & 0xFF
```

Battery query (`0x04`, address 0):

```
08 04 00 00 00 00 00 00 00 00 00 00 00 00 00 00 49
```

Reply layout (after the report ID):

```
s[0]    = command echo (04)
s[1]    = error, 0 = OK
s[2..3] = address echo
s[4]    = payload length (02)
s[5]    = battery percentage (0..100)
s[6]    = charging flag (1 = charging, 0 = not charging)
s[7..14]= other data, ignored by the hub for this reading
s[15]   = checksum, same formula as the command
```

Measured reply in the local USBPcap capture: `08 04 00 00 00 02 28 00 0E CE 00 00 00 00 00 00 43`
payload length 2, `0x28` = 40%, charging flag `0` (not charging). Repeated reads returned 40%.

The vendor hub itself sent the identical battery query (`08 04 00 ... 49`) to this dongle.

## Driver behaviour

`src/drivers/pwnage.cpp` matches `3662:2012` and the 17/17-byte `FF02:0002` collection. It sends only
the battery query (`04`) and waits up to 1 s for the matching reply. A sleeping or switched-off mouse
does not answer; the driver then reports nothing so the app keeps the last reading (`graceSec = 1800`).

The hub also lists a wired Symm 3 PID (`8209` = `0x2011`). It is not matched by the driver because no
wired device was available to confirm its collection and replies.
