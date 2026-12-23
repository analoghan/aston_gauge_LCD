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
2. Check every part's rotation in JLC's placement preview, above all U1, U2, U4, U5, U6, J1, J2, J3. The corrections in `bom_cpl.py` are unconfirmed.
3. Check the S31 land pattern against the current datasheet (this used preliminary v0.5).
4. Confirm the DuraClik crimp terminal for the housing with Molex's drawing.

## Firmware
The gauge firmware (repository root) builds for this board: see "Boards" in the main README. It includes `gauge_pins.h` from here. Untested on hardware.
The LCD SPI clock/data share LCD_B0/LCD_B1, so the panel init finishes before the RGB peripheral starts. LCD reset and chip select are UART0's default pins:
keep USB CDC On Boot enabled. Red and blue sit on the same panel pins as on the Qualia.

## Files
`fab/`: Gerbers, BOM and placement (S31 and S3 stopgap), schematic PDF. The `_vendor_` BOM and placement files are for assembly houses other than JLC: manufacturer part numbers, and rotations without the JLC corrections. `scripts/run.sh` rebuilds and checks the board, `scripts/make_fab.sh` exports `fab/`.
