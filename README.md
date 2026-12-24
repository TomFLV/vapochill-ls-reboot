# VapoChill LS Reboot

### [⬇ Download ChillControl.exe for Windows](https://github.com/TomFLV/vapochill-ls-reboot/releases/latest/download/ChillControl.exe)

One file, nothing to install. Windows 10 or 11, 64-bit. **Beta, for bench
testing only:** no compressor, relay board or heaters connected yet.
[Test checklist](beta/BETA-TEST.txt)

New control software for the asetek VapoChill LS "ChillControl":

- **Windows:** a portable program that talks to the controller over USB.
- **Linux:** a small Docker container with the same controls in a web page.
- **DOS**, or anything else with a serial port: a Raspberry Pi Pico is the USB
  host for the controller and answers plain text commands on RS-232.

![The Windows program in demo mode](docs/windows.png)

    ChillControl --USB--> Pico --UART--> MAX3232 --RS-232--> COM port

The software for these controllers dates from 2004-2005. This project replaces
it. **chillbridge** is the serial bridge part.

## Inspired by Beaver's Electric Dam

<img src="docs/beaver.svg" width="90" alt="Cartoon beaver">

This project exists because of
[Beaver's Electric Dam](https://www.youtube.com/@BeaversElectricDam) and its
VapoChill videos:

- [CPU Cooled with a Fridge Compressor, part 1](https://www.youtube.com/watch?v=xrdHMj9TuHk)
- [Fridge Compressor PC Build, part 2](https://www.youtube.com/watch?v=QI3IoCNq7L4)
- [Improved Motherboard Cooling, part 3](https://www.youtube.com/watch?v=lDtZUbt1L_Q)
- [Core 2 Q9650 overclocked to 4.50 GHz, part 4](https://www.youtube.com/watch?v=wDfePfjnnwo)
- [My VapoChill CPU Cooler Was Almost Destroyed](https://www.youtube.com/watch?v=BsjDQ8eBAuk)

This is a fan project. The channel did not make it and does not endorse it.

## Status

| Part | State |
|---|---|
| Protocol core (`core/`) | tested, including against reports captured from a real controller |
| Simulator (`sim/`) | works |
| DOS program (`dos/`) | tested in DOSBox against the simulator, not yet on a real PC |
| Windows program (`win/`) | early version; reads and changes settings on a real controller |
| Linux web service (`linux/`) | tested in Docker with a virtual controller on the kernel's USB stack, not yet with a real one |
| Pico firmware (`pico/`) | **builds, not yet run on hardware** |

Supports the VapoChill LS (USB 1267:B101) with firmware below 4.00.
On newer firmware nothing is sent to the controller.

## Windows program

`ChillControl.exe` needs no installation, driver or administrator rights. Plug
the controller into USB and start it. Windows 10 or 11, 64-bit.

- **Connect 12 V to the controller first, then USB.** If it starts without 12 V
  it refuses all fan and heater changes. To recover, unplug both and reconnect
  them in that order. Keep heaters unplugged: the board can switch them on by
  itself at power-up.
- **Fan sliders act at once.** Heaters, limits and the LCD wait for **Apply**. The
  program reads settings back and says if the controller refused them.
- **Fan curves:** choose a fan, drag the six points, or start from *Quiet*,
  *Balanced* or *Cool*. Choose the sensor to follow and turn the curve on.
  *Copy to all fans* copies the curve, whether it is on, and the fan speed.
- **No sensor yet?** Press *Test curve* and drag the yellow line to set a pretend
  temperature. The real fan follows the curve. A test is not kept after closing.
- Moving a fan's slider turns its curve off.
- The program runs the curves, not the controller, so keep it open (minimized is
  fine). If a sensor is lost, its fan goes to 100 %. Closing the program also sets
  fans on a curve to 100 %. If the program or PC crashes, the fans stay at their
  last speed.
- **Reset** puts everything back to defaults: fans 75 %, heaters 0 %, limits
  -10 / 0 / 20 C, curves off.
- Keyboard: Tab or Up/Down to choose, Left/Right and PgUp/PgDn to change, Enter
  to apply, Esc to undo. On the graph, arrows move a point and PgUp/PgDn pick one.

### XOC mode

For extreme overclocking. One button sets all fans and fan graphs to 100 %,
startup to -50 C, warning to 49 C and shutdown to 50 C. Press it again to put
your old settings back.

![XOC mode in demo mode](docs/windows-xoc.png)

- **This effectively disables the cooler's protection.** The controller has no
  "off" setting, so XOC uses the highest limits it accepts. Watch the
  temperatures yourself.
- The startup limit is the temperature the evaporator must reach before the PC
  starts. It does not make the cooler run colder. If your PC does not start at
  -50 C, raise it.
- The limits stay in the controller if you close the program and choose to leave
  XOC on.
- Heaters are not changed.
- The settings were confirmed on a real controller, but not yet on a running
  cooler.

- Readings below -50 C are marked `~`: the sensor formula is unproven there.
- `ChillControl.exe --demo` runs with a simulated controller.
- **Something wrong?** Press **Debug log** at the bottom right, repeat the problem,
  then press **Stop log** and **Report**. A GitHub issue opens with the log
  already copied: press Ctrl+V to attach it, then submit. Issues are public and need a
  GitHub account. **Show file** opens the folder instead. Logging stays on if
  you restart the program, so problems at startup are caught too. It holds what
  you clicked, messages, readings, any LCD text you sent, your Windows version and
  the raw USB data. Nothing is sent anywhere by itself.
- Fan curves and the window position are kept in `ChillControl.ini` beside the program. Add
  `[display]` and `rpm_per_count=24` there for the other RPM scale.

## Linux, with Docker

    git clone https://github.com/TomFLV/vapochill-ls-reboot
    cd vapochill-ls-reboot
    docker compose up -d --build

Then open http://localhost:8267. Without a controller, set `CHILL_DEMO: "1"` in
`compose.yaml` to try it. This needs Docker on Linux itself: Docker Desktop on
Windows or macOS does not pass USB devices through.

- **There is no login.** The page is only reachable from the same machine unless
  you change `ports` in `compose.yaml`. Anyone who can reach it can control the
  cooler, so do not put it on the internet.
- To use a host name other than `localhost` or an IP address, list it in
  `CHILL_HOSTS`.
- The container needs access to USB devices only. It can be unplugged and
  replugged while running.
- While it runs, it takes the controller over from Linux's own HID driver.
- Linux polls this controller more slowly than Windows, so a change takes about
  two seconds to be confirmed.
- Add `?rpm=24` to the address for the other RPM scale.

For scripts, send the same text commands as the serial bridge, one per line.
They are applied together, or not at all if one is wrong:

    curl http://localhost:8267/api/status
    printf 'FAN 3 50\nLIGHT 80\n' | curl -H 'X-Chill: 1' --data-binary @- http://localhost:8267/api/command

`/api/history` has the last 10 minutes of temperatures, one row a second.

## Serial bridge wiring

Parts: Raspberry Pi Pico, MAX3232 board, micro-USB OTG adapter, 5 V supply.

| Pico pin | To |
|---|---|
| 1 (GP0, TX) | MAX3232 TTL input (often marked TXD or DIN; labels vary) |
| 2 (GP1, RX) | MAX3232 TTL output (often marked RXD or ROUT) |
| 36 (3V3 out) | MAX3232 VCC |
| 38 (GND) | MAX3232 GND and supply ground |
| 40 (VBUS) | +5 V from the supply; also powers the controller's USB |
| micro-USB | OTG adapter, then the controller |

- Power the MAX3232 from **3.3 V, not 5 V**. The Pico's inputs are 3.3 V only.
- **Disconnect the 5 V supply before plugging the Pico into a PC** to load
  firmware: both would feed the same pin.
- The PC needs to receive on DB9 pin 2, send on pin 3, ground on pin 5. If
  nothing answers, swap TX and RX once.

Load firmware: hold BOOTSEL, plug the Pico into a PC, copy `chillbridge.uf2`
to the drive that appears.

LED: on = controller working, slow blink = waiting for it, fast blink = no data.

## Before you connect anything

- Wrong fan, heater or temperature settings can damage a phase-change system.
  Try the bridge on a bare controller first, and use it at your own risk.
- Fan and heater outputs are rated 12 V, 2 A.

## Commands (9600 baud, 8N1, no handshake)

Each reply ends with a line `OK` or `ERR reason`.

| Command | |
|---|---|
| `STATUS` | all readings and settings |
| `FAN 1-4 0-100`, `FAN ALL 0-100` | fan output, percent |
| `HEAT 1-4 0-100`, `HEAT ALL 0-100` | heater output, percent |
| `LIMIT startup warning shutdown` | -50 to 50 C, each above the last |
| `LIGHT 0-100`, `CONTRAST 0-100` | LCD |
| `TEXT 1-2 text` | LCD line, up to 20 characters |
| `FAILSAFE seconds percent`, `FAILSAFE OFF` | set all fans to this if the PC goes quiet |
| `VER`, `HELP` | |

`OK` means the command was accepted. `SYNC` in `STATUS` shows whether the
controller took it: `BUSY`, `OK` or `FAILED`. LCD text cannot be read back.
The fail-safe is off after power-up. It leaves the heaters alone.

Each update carries every setting, so the bridge reads the controller first and
sends nothing until it has. The first change also blanks any LCD text shown.

## DOS program

    CHILL              full screen, COM1
    CHILL /C2 FAN 3 50 one command, for batch files
    CHILL /?           options

Exit codes: 0 OK, 1 refused, 2 no answer, 3 bad option or no such port.
The RPM scale is not certain: 30 per count by default, `/R24` for the other
candidate.

## Building

    make test          core tests (gcc)
    tests/usbip_fake.py  virtual controller for the Linux version, see the file
    make               simulator
    make web           build/chillweb (Linux, gcc)
    make win           build/ChillControl.exe (MinGW-w64)
    make dos           build/CHILL.EXE (Open Watcom v2)
    make pico          build/chillbridge.uf2 (Pico SDK 2.x)

## Documentation

- [USB protocol](docs/PROTOCOL.md)
- [Board notes](docs/HARDWARE.md)
- [The original software](docs/ORIGINAL-SOFTWARE.md)

## Contact

Open an [issue](https://github.com/TomFLV/vapochill-ls-reboot/issues).

Not affiliated with asetek. VapoChill and ChillControl are asetek's names.

## License

[MIT](LICENSE)
