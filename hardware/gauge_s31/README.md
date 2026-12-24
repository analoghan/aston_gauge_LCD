# Gauge controller, rev A (not yet built or tested)

26 x 63.1 mm, 4 layers, all parts on one side. Drives the HD371001C40 panel and hides behind it.

| Connection | Pins |
|---|---|
| J1, Molex DuraClik 6-way (502352-0600, mates with housing 502351-0600) | 1 +12V, 2 GND, 3 CAN1 H, 4 CAN1 L, 5 CAN2 H, 6 CAN2 L |
| J4, 1.0 mm solder holes, 2 mm pitch | NEXT, RESET, TRIP, AUX, GND (square pad). Switches close to GND |
| J2, 40-pin FPC | Panel tail, folded back behind the panel, contacts facing the PCB |
| J3, USB-C | Flashing, serial console, bench power |

JP1 / JP2: bridge only if the gauge is at the end of CAN1 / CAN2 (120 ohm). S1 = reset, S2 = boot.

## Modules
* ESP32-S31-WROOM-1U-N16R16V: the intended part, both CAN channels.
* ESP32-S3-WROOM-1U-N16R8: same pads, CAN1 only. **Leave U6 off**: its TX pad is the S3's PSRAM bus.
* The S31's inner lands (42-64) are left unsoldered under solder mask.

## Before ordering
1. J2 pin order was checked against Adafruit's Qualia S3 RGB666 board file (used with this panel, Adafruit 5799): with the cable slot facing you and
   contacts down, panel pin 1 is on the right on both boards, and all 40 positions agree. J2 pad 1 takes panel pin 40. Still try the real tail on a 1:1 print:
   its contacts must face the PCB once it is folded back.
2. JLC rotations and centres were checked pad by pad against JLC/EasyEDA's own footprints on 2026-12-23 (67 of 68 parts; U3 has no JLC footprint to compare).
   Still look at the placement preview: U3's pin 1 must be top left with J1 at the top, and J3's opening must face the board edge.
3. U3's land pattern matches datasheet v0.5 (preliminary, still the current one on 2026-12-23). Check for a newer version when ordering.
   U3 must be the **1U**. The WROOM-1 (on-module antenna) is 5 mm longer and hits the power supply.
4. J1's housing 502351-0600 takes Molex 560085 terminals, 26 to 22 AWG, per Farnell's listing.

## Firmware
The gauge firmware (repository root) builds for this board: see "Boards" in the main README. It includes `gauge_pins.h` from here. Untested on hardware.
The LCD SPI clock/data share LCD_B0/LCD_B1, so the panel init finishes before the RGB peripheral starts. LCD reset and chip select are UART0's default pins:
keep USB CDC On Boot enabled. Red and blue sit on the same panel pins as on the Qualia.

## Files
`fab/`: Gerbers, BOM and placement (S31 and S3 stopgap), schematic PDF. The `_vendor_` BOM and placement files are for assembly houses other than JLC: manufacturer part numbers, and rotations without the JLC corrections. `scripts/run.sh` rebuilds and checks the board, `scripts/make_fab.sh` exports `fab/`.
