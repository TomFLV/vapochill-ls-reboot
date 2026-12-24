# The original asetek software

Neither program nor any part of them is included here.

| Program | Date | Notes |
|---|---|---|
| WinCC3 1.0 | March 2004 | old protocol only |
| VapoChill Control Panel 2.0 build 19 | September 2005 | both protocols; newest version found |

- Both are native-compiled Visual Basic 6 and use the standard Windows HID driver.
- 2.0 closes itself at start-up if no controller is found.
- 2.0 contains a debug window (`frmDEBUG`) that is loaded but never shown. It has
  an event log and switches for the update timers. Its USB traffic lists are empty.
- `CONFIG ENABLED=1` with `XE_II_DISPLAY=1` in `VapoChill.ini` should show the LCD
  page on an Xtreme II. Read from the code, not tried.
- The "Check for updates" menu in 1.0 has no code behind it, and neither package
  contains controller firmware.
- 1.0's temperature formula squares a term that should be cubed. It is up to
  5.5 C wrong between -50 and +50 C.
- 1.0's fan calibration, condenser temperature hold, cool-down period and data
  logging appear on screen but do nothing.
