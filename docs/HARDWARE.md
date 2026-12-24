# ChillControl board notes

## USB
- Low speed, 1267:B101. Interrupt IN endpoint 1 and OUT endpoint 2, 8 bytes each,
  requested interval 250 ms. Windows polls it about every 32 ms per packet.
- Claims self-powered and 0 mA, but the bare board runs from USB power alone.
- **It can hang.** A probe asked for every USB string index and for an input
  report over the control pipe. The controller stopped answering until it was
  power-cycled. Which request did it is not known: make neither.

## Outputs and sensors
- Fans 3 and 4: 12 V, 2 A max, PWM, with tacho. Fans 1 and 2 are on the external
  PSU/fan/temperature connector.
- Heaters 1-4: 12 V, 2 A max, PWM, no tacho. A load must therefore be at least
  6 ohms.
- Temperature inputs: NTC thermistor, 10k at 25 C. Input 1 is the evaporator.
- Fans and heaters did not hold their settings on a bare USB-powered board.
  They did later, with a fan fitted. Missing 12 V is the likely reason, not proven.

## Temperature range (calculated from the 10-bit reading, not measured)

| Temperature | Step | Sensor resistance |
|---|---|---|
| +100 C | 1.0 C | 1k |
| +50 C | 0.2 C | 4k |
| 0 C | 0.1 C | 28k |
| -40 C | 0.2 C | 195k |
| -50 C | 0.3 C | 337k |
| -60 C | 0.5 C | 640k |
| -94 C | 3.3 C | 6000k |

-94 C is the lowest value that can be told apart from an open input. Below
about -50 C neither the formula nor the sensor has been checked.

## Microcontroller
- Marked EM78E611 (Elan) as far as it could be read; no datasheet found under
  that name. An unpopulated header beside it looks like a programming port.
- Relatives: EM78M611 (reprogrammable) and EM78P611S (one-time). The EM78P611S
  has 6K x 13-bit program memory, a read-protect option and, per its datasheet,
  no A/D converter, so it is not a replacement.
- The firmware has not been dumped. A small 24-series EEPROM may also be fitted;
  not confirmed.

## Still unknown
- RPM per tacho count: 24 (2.0) or 30 (1.0).
- Whether settings survive a power cycle.
- The start-up, relay and shutdown behaviour. It has not been observed.
