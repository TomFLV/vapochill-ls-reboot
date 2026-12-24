# ChillControl USB protocol

Worked out from asetek's two Windows programs and checked on a real VapoChill
LS controller (firmware 3.21, board revision 3.2) in December 2026.
"2.0" is VapoChill Control Panel 2.0 build 19 (2005), "1.0" is WinCC3 1.0 (2004).

How sure each item is: **[HW]** seen on the real controller, **[S]** shown on
screen by 2.0 when fed made-up data, **[2]** the same in both programs,
**[1]** one program only, **[?]** inferred.

The bridge in this repository implements the **old protocol** (section 2) only.
Byte offsets are hex and count the report ID (byte 0, always 00). That byte is
not sent on the wire.

## 0. Measured on a real controller [HW]
- 1267:B101, bcdDevice 0x0321 = firmware 3.21, so it uses the **old protocol**. Product "VapoChill ChillControl (TM)", maker "asetek Inc (c)2004".
- Input report 41 bytes (ID + 5 records), output 73 bytes (ID + 9 records): exactly the section 2 sizes. No feature report.
- Sends reports by itself about every 160 ms, no request needed.
- **Record order is not fixed.** Reports can start at any tag and skip one, so always parse by tag, never by position.
- Seen with no sensors or fans reporting: tag 01 and temp4/5 = FF FF (treat as "no sensor"), tachos 0, fan and heater settings 0 %.
- Tag 04: backlight C8 = 100 %, contrast byte 00 = 100 %. Tag 05: A7 8C 59 = startup -10, warning 0, shutdown +20 C.
- Undocumented bytes: tag 02 data bytes 5-6 change slightly (F1F1, F1B1, F272; same shape as a 10-bit reading, maybe a sixth input), tag 03 bytes 5-7 = 84 60 then a value that changes (F0, F2), tag 04 byte 7 = FF.

### Write results on the bare board (USB only; no sensors, fans, LCD or relay/PSU board) [HW]
- The 73-byte section 2 packet is accepted. Changes show in the reports within about 0.5 s.
- Confirmed by read-back: backlight (100 -> 80 %, C8 -> A0) and startup setpoint (-10 -> -11 C, A7 -> A9). Both restored.
- Byte 38 of the packet comes back as tag 04 byte 7 (sent 5A, read 5A). Sending 00, 01 or FF there made no difference to the fans.
- Its value before the first write shows how the board started. 01, with fans at 75 % and heaters at 25/25/0/0: fan and heater changes work. FF, with all outputs at 0: the board shows a fan change for at most one report, then returns it to 0. FF was seen on USB power alone; connecting 12 V before USB is the likely cure, but the exact condition is not proven.
- Because of that, a change only counts as accepted once it has been reported for a second.
- Fan bytes 32-35 are the right ones: 50 % on fan 1 read back as 32 00 00 00, 100 % on all as 64 64 64 64. But each time the value lasted one report (~160 ms) and then went back to 0, so the firmware overrides it [see the next section]. Heater values never showed at all.
- After the first write, tag 03 bytes 5-6 went from 84 60 to 00 00.
- **Never request missing string indexes or GET_REPORT(input)**: one of them hung the controller until it was power-cycled.
- Not tested: whether settings survive a power cycle.

### Over-range PWM test (fan 4, bytes 0..220) [HW]
- The run was cut off at byte 220; 221..255 were NOT tested.
- Tacho counts: 100 = 92 (peak), 105 = 81 (still slowing down), 110..220 = 69-70.
- About 69 counts is close to the 75 % reading (66-68), so the firmware may fall back to a 75 % default. Inferred only: tag 04 was not logged.
- **Software must clamp fan bytes to 0..100.** Heater bytes above 100 are untested: clamp them too.

### Commands the PC programs send [static]
- The senders in VapoChill 2.0 and WinCC3 use: 0x20 (request) + 0x21/0x22/0x23/0x31/0x32/0x33, settings tags 0x01-0x09, fill 0x63, alive 0x7b. A string search of both EXEs found no boot, flash or service commands. The 1.0 firmware-update menu has no code.
- This does NOT prove the firmware has no others. Only a firmware dump, or sending unknown tags, could show that.

### High-current fan, careful 1 %-step ramp on fan 4 (2026-12-23) [HW]
- Starts turning at **2 % PWM**, first tacho raw 18 (~430-540 RPM). Stopped there on purpose (test goal: find breakaway without driving near full). A low-stiction/high-current fan can start at a far lower PWM than the earlier fan (~10 %).
- Lesson: offer a slow soft-start and never assume a fan needs >2 % to move.

### Fan curve, fan 4 (2026-12-23) [HW]
Tacho counts. "Down" = 100 to 10 % in steps of about 3 s, last reading of each step, so the fan may still have been slowing. "Up" = the later sweep in 5 % steps, possibly still speeding up.

| Set % | 10 | 20 | 25 | 30 | 40 | 50 | 60 | 70 | 75 | 80 | 90 | 100 |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| Down | 27 | 32 | 35 | 35 | 42 | 49 | 56 | 64 | - | 72 | 84 | 95 |
| Up | 15 | 27 | 32 | 37 | 40 | 46 | 51 | 65 | 66 | 69 | 78 | 92 |

- Up sweep: stopped at 0 and 5 %, turning at 10 %.
- The board drives the fan below 20 %, although asetek's help says that counts as 0 %.
- RPM = counts * 24 or * 30 (unresolved). The original 2.0 software shows count * 24 on firmware 3.21 (94 counts = 2256 RPM on screen). The board refreshes the count about every 1.07 s, which for 2 pulses per turn suggests about 28-30. Need the fan's rated RPM.
- The `7B` flag set to 00 and the WinCC3 all-09 "exit" packet had no visible effect in a few seconds.

### With one fan connected (fan input 3/4) [HW]
- Fan AND heater settings now stick and read back (fans 50/75/100 %, heaters 25/100 %). So the earlier override was not caused by missing temperature sensors (still none). Probably the 12 V supply was missing before [?].
- On first contact the board reported fans 75 %, heaters 25/25/0/0, tag 04 byte 7 = 01, although we had left them at 0: power-up defaults or stored values, not known which.
- Tacho: 0 % = 0, 75 % = about 68 counts, 100 % = about 92. At 24 or 30 RPM per count that is 1630/2040 and 2210/2760 RPM.
- Settings hold for at least 6 s without resending.
- Floating temp inputs mostly read 1023, but also 1022, 1021 and 1019 (5 of 1257 readings): treat ADC >= 1012, about -79 C, as "no sensor".

### Connector ratings (asetek help, vc_pcblayout.html, board revision 3.2)
- Heater 1-4: 12 V, 2 A max, PWM, no tacho; usable as extra fan outputs. Fan 3 and 4: 12 V, 2 A max, PWM, tacho. Fans 1 and 2 are on the External PSU/FAN/TEMP connector.
- Temp sensors: NTC 10k at 25 C. Temp 1 is the evaporator sensor.
- Fan speeds below 20 % count as 0 % (vc_troubleshoot.html).

## 1. Finding the device
- USB HID, VID `1267`. PID `B101` = VapoChill LS [2], `B104` = Xtreme II [1], `B105`-`B107` = WaterChill pumps [1].
- Firmware version = HID attribute VersionNumber (USB bcdDevice) as hex text: 0x0400 -> "400" [1].
- Version below 400 = **old protocol**, 400 or above = **new protocol** [1]. 1.0 only speaks the old one and never checks the version.
- Take the report lengths from HidP_GetCaps. Plain interrupt ReadFile/WriteFile, no feature reports. 1.0 read timeout: 6 s.
- All reports: byte 0 = report ID 00, then 8-byte records `[tag][7 data bytes]`. Offsets below include byte 0.

## 2. Old protocol (firmware < 4.00)
### PC -> controller: 9 records (bytes 00-48), 1.0 sends it every 500 ms [1]
| Bytes | Tag | Data |
|---|---|---|
| 01-30 | 01-06 | LCD text, see section 4 |
| 31-38 | 07 | fan1-4 % (raw), backlight*2, contrast (100-%)*0.8 as in 2.0 (1.0 used 200-2*%), 00 |
| 39-40 | 08 | heater1-4 % (raw), startup, warning, shutdown setpoints |
| 41-48 | 09 | `7B`, then 00 |
Tags 07, 08 and `09 7B` are the same in 2.0 [2]. 2.0 applies its contrast scaling (section 3) here too.
- On exit 1.0 sends nine records of `09 00 00 00 00 00 00 00` [1]. So `7B` looks like a "PC connected" flag that is cleared on exit [?].
- Output report must be at least 0x43 bytes. This is why 2.0 crashed in old mode with our faked 0x41-byte report.
- 2.0 sends settings and LCD text separately and presets unused bytes to 0x63 [1].

### Controller -> PC: 5 records [1]
| Tag | Data |
|---|---|
| 01 | temp1, temp2, temp3 (2 bytes each) |
| 02 | temp4, temp5 (2 bytes each) |
| 03 | fan1-4 tacho |
| 04 | fan1-4 setting %, backlight*2, 200-contrast*2 |
| 05 | heater1-4 setting %, startup, warning, shutdown setpoints |

No request is needed: 1.0 just reads.

## 3. New protocol (firmware >= 4.00)
Request = `[20][cmd][00 x6]` repeated 8 times. Then read; use the first 3 records.
| Cmd | Reply tag | Data | |
|---|---|---|---|
| 31 readings | 31 | fan1, fan2, fan3, temp1 (2), temp2 (2) | [S] |
| | 32 | fan4, temp3 (2), temp4 (2), temp5 (2) | [S] |
| 21 settings | 21 | fan1-4 (byte/2.55 = %), backlight*2, contrast byte | [S] |
| | 22 | heater1-4 (byte/2.55 = %), startup, warning, shutdown | [S] |

Reply tags 33 and 23 are accepted but carry no data the app uses.

### Writing settings (2.0, 0x469de0) [1]
| Bytes | Tag | Data |
|---|---|---|
| 01-08 | 01 | fan1-4 = %*2.55, backlight*2, contrast = 200-2*(0.4*%+60), 00 |
| 09-10 | 02 | heater1-4 = %*2.55, startup, warning, shutdown |
| 11-18 | 03 | 00 |

The write tags (01/02) differ from the read tags (21/22). Whether the controller stores settings permanently is unknown.

2.0 polls about once a second: LCD text, then `20 31`, then read.

## 4. LCD text: 2 lines x 20 characters, 6 records
Tags are 01-06 (old) or 04-09 (new). Characters per record, for each line: 7, 7, 6.
- New: `04 7B` + 6 chars, `05` + 7, `06` + 7, `07 00` + 6, `08` + 7, `09` + 7 [1, seen in the app's own output]
- Old, 1.0: `01` + 7, `02` + 7, `03 00` + 6, `04` + 7, `05` + 7, `06 00` + 6 [1]
- The degree sign is sent as 00. 1.0 also turns ',' into '.'.

## 5. Conversions
- **Temperature**: ADC = b0*4 + (b1>>6); V = ADC/1023*3.3 + 0.001; R = 22*V/(3.3-V);
  T = 1/(A + B lnR + C (lnR)^3) - 273.15
  A = 0.0026815759, B = 0.00028962019, C = 5.8005651e-07 (exact doubles: 3f65f7ac1580e1d3, 3f32fb05437dd2bb, 3ea376a5b0d91c70). [S]
  **Do not copy 1.0's version**: it squares lnR instead of cubing it and leaves out the 0.001. It is up to 5.5 C off between -50 and +50 C.
- **Setpoint byte** = ADC/4. 1.0 formula, exact round trip for every whole degree from -30 to +30 (computed):
  raw = Int(-2.81611103034908e-10 t^6 - 6.90577217111582e-08 t^5 - 6.31232397767367e-07 t^4 + 0.000434716057498008 t^3 + 0.00101380085106939 t^2 - 2.72498940962279 t + 140.810745239258)
  t = Int(-9.9574738776787e-12 b^6 + 8.02539101840694e-09 b^5 - 2.62168286325743e-06 b^4 + 0.000433555949712172 b^3 - 0.0366704766527936 b^2 + 0.981267 b + 42.5106201171875)
  Not valid far outside that range.
- **2.0 on firmware 3.21, captured:** every slider was stepped from end to end while logging the packets. Fans and heaters 0-100 % in steps of 5, sent unchanged. Backlight byte = %*2. Contrast byte = (100-%)*0.8, so 80 down to 0. Limits -50 to +50 C in 1 C steps, startup < warning < shutdown enforced, using a table (`setpoint` in core/chill.c). This project uses those values.
- **Fan RPM**: new = byte*24 [S]. Old in 1.0 = byte*30 [1].
- Fan/heater voltage label in 1.0 = %*12/100 V.

## 6. Limits and safety rules
| Setting | Range | 1.0 "Default" button |
|---|---|---|
| Fans | 30-100 %, or 0 when switched off (fans 3 and 4 only) | 75 % |
| Heaters (also usable as extra fan outputs) | 0-100 % | 50 % |
| Startup / warning / shutdown | 1.0: -30 to +30 C, 2.0: -50 to +50 C | not changed |
| Condenser hold (unfinished) | 20-60 C | |

- Keep startup < warning < shutdown, at least 1 C apart. 1.0 moves the neighbouring sliders to enforce this.
- Warn when the warning or shutdown setpoint is less than 5 C from the current evaporator temperature (temp1).
- "Maximum performance" = all fans 100 %, all heaters 0 %. "User defined" restores the saved values.

## 7. Feature list
**Working in 1.0:** live readings, C/F, tray temperature icons, 600-point chart (10 s per point), rename sensors, start minimised,
PC info (board, BIOS, CPU, OS), performance modes, setpoint warning, LCD views: 3 fixed, toggle, scroll all, custom text with
`TEMP1`-`TEMP5` and `FAN1`-`FAN4` codes.

**Shown in 1.0 but unfinished (no working code):**
- "Check for updates" (`mnuFWUpdate`): no handler, so no firmware update protocol to recover.
- Fan calibration: the slider only changes the button text, and the button does nothing.
- Condenser temperature hold and cool-down period: never sent to the controller.
- Logging: creates and closes the file but never writes to it.
- Evaporator min/max/average: a fixed text (-52.3 / -27.9 / -35.4).
- Open/save configuration and the View menu.

**Added by 2.0:** new protocol, Xtreme II support, min/mean/max, graph with selectable series, profiles field (not implemented), debug window.

## 8. Open questions, need a real controller
1. (answered: firmware 3.21, old protocol)
2. (answered: input 41, output 73)
3. Whether settings survive a power cycle.
4. What tag 03 and `7B` do.
5. Fan pulses per revolution (24 or 30 RPM per count).
