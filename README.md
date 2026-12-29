# Ultimate Gauge Board - Aston Martin Edition

An automotive gauge display built on the ESP32-S3 with the LVGL graphics library. It shows live data from a MoTeC M1 ECU over CAN, with a boot animation, eight data screens, status icons, ECU warnings, peak recall, and an odometer with two trip meters.

## Features

- **Data screens**: eight screens of two values each, cycled by button or CAN keypad, plus a cruise control screen that appears automatically
- **Status icons**: cruise control, traction control, launch control, 2-step, exhaust bypass, and peak recall
- **ECU warnings**: the display turns red and names the highest-priority active M1 warning
- **Peak recall**: shows the maximum value of each signal, recorded whichever screen is shown at the time; hold to clear the peaks for the current screen
- **Odometer and two trip meters**: distance integrated from vehicle speed and saved to NVS flash
- **Color-coded values**: thresholds per value (for example, red for low oil pressure)
- **Missing-data indication**: values show `--` when their CAN data stops arriving
- **CAN robustness**: driver start retries, bus-off recovery, RX queue overflow handling, and watchdog logging
- **Updates and settings over CAN**: new firmware and settings (backlight, color thresholds) from the AstoCAN Config app on the chassis bus, without USB. A new firmware goes back to the previous one by itself unless the app confirms it

## Hardware

- ESP32-S3 with OPI PSRAM
- HD371001C40 3.7" 240×960 bar panel (Adafruit 5799), ST7701S over SPI (init) + RGB. The controller scans 360×960 with the first 120 columns hidden, so the 240×960 UI is drawn at x offset 120 (`LVGL_Driver.cpp`). Pixel clock and refresh rate are set in `Display_ST7701.h`; `PANEL_TIMING_LEGACY` restores the old 960×960 timing
- TCA9554PWR I2C GPIO expander (I2C on GPIO 15 SDA / 7 SCL) for the display reset and chip select, plus button inputs
- CAN transceiver on GPIO 5 (TX) / GPIO 4 (RX), 500 kbps

### Boards

`GaugeBoard.h` holds everything that differs between boards.

| Board | Build it with |
|---|---|
| Original (above) | ESP32S3 Dev Module, the settings under [Building](#building) |
| Rev A (`hardware/gauge_s31`), ESP32-S31 module | ESP32S31 Dev Module, USB CDC On Boot: Enabled, Flash Size: 16MB, Partition Scheme: 16M Flash (3MB APP/9.9MB FATFS) |
| Rev A, ESP32-S3-WROOM-1U-N16R8 module | Uncomment the `#define GAUGE_BOARD` line in `GaugeBoard.h`. ESP32S3 Dev Module, USB CDC On Boot: Enabled, PSRAM: OPI PSRAM, Flash Size: 16MB, the same partition scheme |

Rev A has not been built yet: its firmware compiles, but has never run on hardware.

- **Display:** on rev A the panel's SPI clock and data are also LCD_B0 and LCD_B1, so the SPI bus is released before the RGB peripheral starts.
- **CAN driver:** the ESP32-S31 needs ESP-IDF's newer TWAI driver; `CANBus_Driver.cpp` makes both behave alike. Setting `CAN_NODE_DRIVER` to 1 in `CANBus_Driver.h` runs the newer one on an ESP32-S3, to try it on the original board.
- **CAN2** (ESP32-S31 only) listens at 500 kbps and counts frames (`status`). Nothing decodes them yet: that goes in `can2_task()`.
- **Updates over CAN:** a rev A image names its board (`ASTONGAUGE-HW:`), and a gauge on 1.4.0 or later refuses an image for another board. Older firmware doesn't check, so never send a rev A image to a gauge running it.

## Controls

### Physical buttons (TCA9554 inputs; on rev A the solder holes NEXT, RESET, TRIP)

| Pin | Function | Action |
|-----|----------|--------|
| P5  | Screen change | Next screen. Held 5 s: the [Wi-Fi](#wi-fi-to-can-bridge) on or off |
| P6  | Trip reset | Reset the trip meter currently shown |
| P7  | Trip switch | Toggle between Trip 1 and Trip 2. Held 5 s: the [status screen](#status-screen-and-restart-log) |
| P8  | Reserved | Not used |

Inputs trigger on a falling edge (pulled to ground) and are polled every 50 ms. A failed I2C read is skipped rather than treated as a button press.

### CAN keypad (0x17C, byte 1)

| Bit | Function |
|-----|----------|
| 4 | Next screen (rising edge, so one screen per press) |
| 5 | Previous screen (rising edge) |
| 6 | Peak recall (held = 1). A press shows peaks while held plus 2 s. Holding for 3 s clears the peaks for the current screen |

## Screens

Every screen also shows the odometer and the selected trip meter. The last screen used is restored on boot.

These are the built-in screens. Since firmware 1.1.0 the screens are a **layout** the gauge keeps in flash: up to 16 screens, each half showing a built-in value or any CAN signal, with its own title, unit, decimals, colors and words. It is changed with the AstoCAN Config app's screen designer, over CAN (see [Screen layout](#screen-layout)). Without a saved layout the gauge shows the screens below.

| # | Left | Right |
|---|------|-------|
| 0 | Coolant temp (°F). Blue < 100, red ≥ 210 | Oil pressure (PSI). Red < 20 |
| 1 | AFR bank 1. Green 12–16, red outside | AFR bank 2. Green 12–16, red outside |
| 2 | Boost (PSI, MAP minus ambient pressure) | Speed (MPH) |
| 3 | Low-side fuel pressure (PSI). Red < 40 | Injector duty (%). Red ≥ 85 |
| 4 | Ethanol content (%) | Battery voltage (V) |
| 5 | Oil temp (°F). Blue < 150, red ≥ 260 | Intake air temp (°F). Red ≥ 140 |
| 6 | Gearbox temp (°F). Red ≥ 250 | Fuel temp (°F). Red ≥ 140 |
| 7 | Ignition timing (°) | Knock retard (°) of the worst cylinder, named in the title ("Knock Cyl 3"). Red ≥ 1.0 |
| 8 | Cruise engaged: On (green) / Off | Cruise set speed (MPH) |

Peaks are tracked for every signal all the time, so peak recall on a screen shows the highest value since the last clear even if that screen wasn't shown when it happened. Clearing restarts a screen's peaks from the current values. On the knock screen, peak recall names the cylinder that set the peak.

**Cruise screen (8):**
- You can only select it while cruise is enabled (0x661 `Cruise_Enable` = 1, Cruise Control, or 2, Speed Limit). Otherwise screen cycling skips it.
- The gauge switches to it automatically when a set speed first appears (`Cruise_Speed_Display` goes from 0 to non-zero). You can still navigate away while cruise stays set.
- If cruise is disabled, or 0x661 stops arriving, while it is shown, the gauge returns to the last regular screen.
- It is never saved as the boot screen.

Boost is MAP minus the M1's `Ambient_Pressure` (0x64A), used whenever the ECU sends a plausible value (60–110 kPa). Until then it uses standard sea-level pressure, 101.3 kPa (`AMBIENT_FALLBACK_KPA`). This only reads correctly if the M1's MAP and ambient readings agree with the engine off. Check that in M1 Tune if boost doesn't read about 0.0 with the key on and the engine off.

If a value gets no CAN update for 500 ms, it shows `--` in white. During peak recall, `--` means that signal has never been received.

## ECU Warnings (0x64C)

When any warning bit is set, the screen background turns dark red and both gauges show the highest-priority warning. Warnings clear 500 ms after the last 0x64C message.

Priority, highest first:
1. Knock
2. Oil pressure
3. Fuel pressure
4. Coolant temperature
5. Oil temperature
6. Coolant pressure
7. Crankcase pressure
8. Engine speed

## Low Battery Notice (from 1.8.0)

A box over the left gauge when the ECU's battery voltage (0x649) has been low for 10 s:

| | Below | Setting |
|---|---|---|
| **Battery low**, engine off | 11.8 V | `batt_low` |
| **Battery not charging**, engine running (400 rpm or more, for 20 s) | 12.8 V | `batt_run_low` |

It goes after 15 s, with a button press, or when the voltage is back, and returns every 5 minutes while it lasts. The starter doesn't set it off. ECU warnings, the layout's warnings, updates, the status screen and the Wi-Fi box come first. 0 turns either off. Without an engine speed (0x640) the engine counts as off.

## Status Icons

| Icon | CAN ID | Signal | Behavior |
|------|--------|--------|----------|
| Cruise Control | 0x661 | Cruise_Enable = 1 or 2 | Shown while cruise (or Speed Limit) is enabled (500 ms timeout) |
| Traction Control | 0x64E | B3 bit 4 | Shown while active (500 ms timeout) |
| Launch Control | 0x64E | B3 bit 5 | Shown while active (500 ms timeout) |
| 2-Step | 0x650 | B7 bit 6 | Shown while active (500 ms timeout) |
| Exhaust Bypass | 0x6A8 | B5 (non-zero) | Shown while active (500 ms timeout) |
| Logging (from 1.8.0) | 0x178 | B0 bit 6 | Red record symbol left of the odometer, shown while the ECU records a log (500 ms timeout) |
| Peak Recall | 0x17C | B1 bit 6 | Shown during peak recall. Swaps to the "clear" image after a 3 s hold |

All icons are shown for 2 s after the boot screen finishes.

## CAN Messages

The TWAI controller accepts all IDs. Filtering is done in software in `receive_can_task()`. Byte positions follow the M1 DBCs (`M1 General 0x640 0x650 0x670 Ver5.dbc` and `M1_Cruise_0x661_v1 (Match Master Channel List).dbc`, big-endian / Motorola order).

| ID | Signals used | Scaling |
|----|--------------|---------|
| 0x178 | Steering wheel button light: ECU logging (B0 bit 6) | bit flag |
| 0x17C | Keypad: next / previous screen, peak recall | bit flags (see Controls) |
| 0x640 | Engine_Speed (B0-1), Inlet_Manifold_Pressure (B2-3), Inlet_Air_Temperature (B4-5, signed) | ×1 rpm, ×0.1 kPa absolute, ×0.1 °C |
| 0x642 | Ignition_Timing (B4-5, signed) | ×0.1 ° |
| 0x641 | Fuel_Pressure_Sensor (B4-5), Fuel_Injector_Primary_Duty_Cycle (B6) | ×0.1 kPa, ×1 % |
| 0x644 | Engine_Oil_Pressure (B6-7) | ×0.1 kPa |
| 0x649 | Coolant_Temperature (B0), Engine_Oil_Temperature (B1), Fuel_Temperature (B2), ECU_Battery_Voltage (B5) | ×1 −40 °C, ×0.1 V |
| 0x64B | Ignition_Cyl_1..8_Trim_Knock (B0-7) | ×0.1 ° |
| 0x64A | Ambient_Pressure (B6-7, signed) | ×0.1 kPa |
| 0x64C | Warning flags (B5 bits 0–7, B6 bit 7) | bit flags |
| 0x64E | Traction control (B3 bit 4), launch control (B3 bit 5) | bit flags |
| 0x64F | Gearbox_Temperature (B4) | ×1 −40 °C |
| 0x650 | 2-step (B7 bit 6) | bit flag |
| 0x651 | Exhaust_Lambda_Bank_1 (B2), Exhaust_Lambda_Bank_2 (B3) | ×0.01 λ (×14.7 for AFR) |
| 0x659 | Vehicle_Speed (B4-5) | ×0.1 km/h |
| 0x661 | Cruise_Enable (B0 bits 7-6), Cruise_State_On (B0 bit 5), Cruise_Speed_Display (B1 bits 3-0 + B2) | enum, flag, ×0.1 km/h |
| 0x670 | Fuel_Composition (B5) | ×1 % |
| 0x6A8 | Exhaust bypass (B5) | non-zero = active |
| 0x6F1 | Aston CAN BCM BodyLightingStatus: Headlamp_Dip_On (B0 bit 1) | 1 = headlights on: dims the backlight |

### Backlight dimming

The backlight runs at the `bl_day` setting (30 %) and drops to `bl_night` (10 %) while 0x6F1 reports the dipped headlamps on. 0x6F1 comes from the Aston CAN BCM (`wiper_stalk.dbc` in that project, Intel bit order) every 100 ms. If it stops arriving for 1 s (`LIGHTING_TIMEOUT_MS`), the gauge goes back to day brightness.

## Settings

Changed from the AstoCAN Config app's gauge page, or with `set` on the console; kept in NVS (namespace `gcfg`) and applied at once. Values are in the units shown on the gauge.

| Setting | Default | Meaning |
|---|---|---|
| `bl_day`, `bl_night` | 30, 10 % | Backlight by day, and with the dipped headlamps on |
| `ect_cold`, `ect_hot` | 100, 210 °F | Coolant: blue below, red at or above |
| `oil_psi_low` | 20 PSI | Oil pressure: red below (while above 0) |
| `afr_low`, `afr_high` | 12.0, 16.0 | AFR: red outside, green inside |
| `fuel_psi_low` | 40 PSI | Low-side fuel pressure: red below (while above 0) |
| `inj_duty_high` | 85 % | Injector duty: red at or above |
| `oil_cold`, `oil_hot` | 150, 260 °F | Oil temp: blue below, red at or above |
| `iat_hot` | 140 °F | Intake air: red at or above |
| `trans_hot` | 250 °F | Gearbox temp: red at or above |
| `fuel_temp_hot` | 140 °F | Fuel temp: red at or above |
| `knock_red` | 1.0 ° | Knock retard: red at or above |
| `batt_low`, `batt_run_low` | 11.8, 12.8 V | Low battery notice: below, with the engine off and running. 0 = never |

## Console (USB serial, 115200, and over CAN)

| Command | |
|---|---|
| `status [json]` | Every gauge value as shown, odometer, trips, backlight, CAN counters; the layout's warnings (`"warnings":[{"text","on"}]`) and the alert shown (`"alert"`) |
| `config [json]` | The settings, with defaults and limits |
| `set <setting> <value>` | Change a setting; `set` alone lists them |
| `reset <setting>` / `reset all` | Back to the default |
| `layout [show]` | The screen layout (below) |
| `layout keys [json]` | The built-in values a layout can show |
| `layout begin`, `layout add <line>`, `layout check`, `layout commit` | A new layout, a line at a time: `check` only checks it; `commit` checks it, keeps it in flash and shows it (nothing changes if it has a mistake) |
| `layout reset` | Back to the built-in screens |
| `screen [<n>]` | The screen shown, or show screen n |
| `canconf [on\|off\|prefix <n>\|node <n>\|node auto]` | Configuration over CAN: on by default, prefix 0x1FFA, node from the MAC address |
| `version`, `restart`, `help` | |

## Screen layout

`Layout.h`. The screens and what each half shows, as text kept in NVS (namespace `glay`), one item a line, `#` for comments:

```
s                     a new screen ("s cruise": the cruise screen, see above; at most one)
l <key=value ...>     its left gauge;  r ...  its right gauge;  + ...  more keys for the gauge above
```

A gauge shows a built-in value, `b=<key>` (`layout keys` lists them: `ect`, `oil_psi`, `afr1`, … `cruise_set`), or a CAN signal described as in a DBC file: `c=<id>` `x=1` (29-bit id) `p=<start bit>` `n=<length, 1–32>` `o=m|i` (Motorola, the DBC's @0, or Intel, @1; the start bit numbered as DBC numbers it) `u=s|u` (signed) `f=<factor>` `a=<offset>`. Then, all optional for a built-in value:

| Key | |
|---|---|
| `t="<title>"` | The title (needed for a CAN signal). Up to 19 bytes, in what the fonts can draw: letters, digits, space, `%&'()*+,-./` and `°` |
| `m=<multiply> k=<add>` | A unit change after the value is decoded: °C to °F is `m=1.8 k=32` |
| `d=0\|1\|2` | Decimals |
| `col=…` | `def` (a built-in value's own colors, thresholds from the settings), `none`, `above:<red at or above>`, `below:<red below>`, `below0:<red below, while above 0>`, `temp:<blue below>:<red at or above>`, `range:<low>:<high>` (green between, red outside), in the unit shown |
| `graph=<low>:<high>` | The last 10 seconds under the number, on this scale (in the unit shown), with grey lines where its color changes. The two AFRs have one from 10 to 18 without asking; `graph=off` takes it away. The ECU's warning text takes its place while a warning is on |
| `bar=<low>:<high>` | Instead of a graph (from 1.8.0): a bar on this scale. With limits it has a zone for each of the number's colors and a marker at the value; without, it fills, from 0 if that's on the scale (boost). A tick shows the peak, or for a value that's only bad when low (oil and fuel pressure) the lowest since the engine has run for 10 s; clearing the peaks clears both. For `b=knock` it's a small bar for each of the 8 cylinders, with a line at the limit. During peak recall it shows the peaks. Coolant, oil, intake, gearbox and fuel temperature, oil and fuel pressure, boost, injector duty and knock have one without asking; `bar=off` takes it away |
| `map=<raw>:<text>,…` | A word instead of the number for these raw values: up to 8, 7 characters each (more `map=` keys add to the list) |

For example, the M1's coolant temperature from its DBC, in °F, blue when cold and red when hot, and the built-in battery voltage with two decimals:

```
s
l c=0x649 p=7 n=8 o=m u=u a=-40 t="Water °F" m=1.8 k=32 col=temp:100:220
r b=battery t="Volts" d=2
```

Over CAN a command is at most 150 characters, so the app sends a long gauge line as `l …` then `+ …` lines. A CAN signal's peaks, `--` after 500 ms without data, and peak recall work as for the built-in values. Lines starting `#@` are the designer's notes (the DBC signal's name, unit and range); the gauge ignores them.

### Warnings (firmware 1.2.0)

A layout can also hold up to 8 warnings, after its screens. Each watches a value, given as for a gauge (`b=` or `c=`…, with `m=`/`k=` for the unit of the limit):

```
w <value> above=<limit>|below=<limit> t="<alert text>" [ms=<500>] [go=0] [alert=0]
i <value> above=<limit>|below=<limit>      optional, once, right after its w: the warning counts only while this is true too
```

A warning goes on when its value has been past the limit (`above`: at or above) for `ms` milliseconds, and off a second after it is back (or when the value stops arriving). Then, unless `go=0`, the gauge shows the first screen showing that value (a layout with `go=1` and no such screen is refused) and goes back to the screen it was on when the warning is over; unless `alert=0`, the alert text (19 bytes, as titles) covers both gauges in red until a button press (Next/Prev/P5) or the warning ending. The first warning in the list wins when several are on. For example, oil pressure under 15 PSI for a second while moving faster than 20 mph, and fuel pressure low without an alert (the engine speed, from the ECU's DBC, would do as well with `i c=…`):

```
w b=oil_psi below=15 t="OIL PRESSURE" ms=1000
i b=speed above=20
w b=fuel_psi below=35 go=1 alert=0
```

## Firmware updates over CAN

The gauge answers the AstoCAN Config app (`github.com/analoghan/AstoCAN-Config`) on the chassis bus as device type 3, "Aston Gauge" (`CanConf.h`, same protocol and update steps as the Aston CAN BCM and the CANisolator). In the app, **Update firmware…** on the gauge's card sends a new image: it is written to the other app slot while the gauge keeps running (from 1.4.0-dev2 the backlight is off meanwhile, as flash writes garble the picture; the app shows the progress), checked (SHA-256 and the `ASTONGAUGE-FW:AstonGauge:<version>:` tag), and the gauge restarts into it. The app then confirms it. Without that confirm within 2 minutes, or after a crash, the gauge restarts into its previous firmware. Odometer and trips are saved before the restart. Do it parked.

**Once, by USB:** updates over CAN need two app slots. Select **Tools → Partition Scheme → "8M with spiffs (3MB APP/1.5MB SPIFFS)"** (Flash Size 8MB) and upload once by USB. The settings area (NVS) is at the same place as in "Huge APP", so the odometer, trips and settings stay (keep "Erase All Flash Before Sketch Upload" disabled). From then on, **Sketch → Export Compiled Binary** makes the file to send: `build/esp32.esp32.esp32s3/Ultimate_Gauge_Board_AST_Animated_V2.ino.bin`. Bump `FW_VERSION_STR` for each release.

**Switching back** (firmware 1.2.0): the app's **Switch to X…** starts the firmware in the other slot (the one before the last update), on trial and confirmed the same way.

## Wi-Fi

`GaugeWifi.h` runs the radio, `WifiHome.h` keeps its settings. The gauge hosts its own WPA2 network, or joins your home network (firmware 1.8.0). It needs the module's antenna, and only sees 2.4 GHz networks. Set it up on the gauge's page in the AstoCAN Config app, or on the console (USB or CAN):

| Command | |
|---|---|
| `wifi on`, `wifi off` | The Wi-Fi and the bridge below; remembered after a restart |
| `wifi` | The network, the gauge's address and the app's password (`wifi json` for the app) |
| `wifi home "<name>" "<password>"` | Keep this home network and use it. Without a password: an open network. `\"` and `\\` for those two characters |
| `wifi home`, `wifi own` | Use the home network kept, or the gauge's own |
| `wifi forget` | Forget the home network and its password |

While the home network isn't there for 15 seconds, or refuses the password, the gauge hosts its own network, so the app can always reach it. It then looks for the home network every minute (every 10 minutes after a refusal), but never while something is connected to its own.

The home network's password is kept in the gauge's flash as plain text, so someone with the gauge in hand could read it out. It is never shown or sent again. The password of the gauge's own network, made once per gauge, is also what the app needs, on either network.

## Wi-Fi to CAN bridge

`Bridge.h` lets the AstoCAN Config app work without a USB-CAN adapter, through the gauge's Wi-Fi: listen to the CAN bus, find the car's AstoCAN devices, read and change their settings, and update their firmware, the gauge's own too.

What keeps it safe:

- The computer never sends CAN frames and can't choose a CAN ID. It hands the gauge a whole request for one device, and the gauge makes the frames: only AstoCAN requests and their wake-up frame can come out.
- Nothing is sent while the car moves (1 mph or more, from the car's own speed on the bus). Listening still works.
- The computer and the gauge both prove that they know the password of the gauge's own Wi-Fi network (on a home network too), and every request carries a check value, so it can't be changed, repeated or slipped in by another device.

After an update of the gauge itself over Wi-Fi, the app has 5 minutes to confirm the new firmware (2 over CAN), because the computer may have to join the gauge's network again after the restart. Without that the gauge goes back to its previous firmware.

The protocol is described at the top of the file.

It is on whenever the gauge's Wi-Fi is on. **Hold Next for 5 seconds, on the gauge (P5) or the CAN keypad,** to turn the Wi-Fi on or off (`wifi on` and `wifi off` on the console do the same). The gauge remembers it after a restart. The Wi-Fi logo to the left of the trip shows that it's on; no logo means off.

When the button turns it on, the left gauge shows the network and its password (or the home network and the gauge's address there) for 2 minutes, until a computer connects, the car moves or the button is pressed. They are never shown while the car moves. `bridge` on the console shows who is connected, and the frames streamed and dropped.

If the last start ended in a crash, the Wi-Fi stays off for the next one, so a fault in it can't restart the gauge over and over. The saved choice is used again at the start after that.

On the computer, on the same network as the gauge, choose *Gauge Wi-Fi* in the app, or from the AstoCAN Config folder: `cd app && python3 -m astocan scan --wifi` (also `info`, `cmd`, `monitor` and `listen`).

## Status screen and restart log

Hold **Prev on the CAN keypad, or Trip switch (P7), for 5 seconds**: the left gauge shows why the gauge last started, how long it had run and the battery voltage before that, how long it has run now and its firmware. The right gauge shows the Wi-Fi's state, network and password, the battery, the CAN traffic and the free memory. It goes away after 2 minutes, at a button press, or when an alert or an update needs the screen. The password isn't shown while the car moves.

`restarts` on the console lists the last 12 starts (`RestartLog.h`), `restarts clear` empties the list:

| Why | |
|---|---|
| `power on`, `brownout, power off` | The power was off: normal after a key cycle. What came before is up to a minute old (10 s in the first minute) |
| `brownout, short` | The gauge's supply was gone or too low for a few seconds at most: the key off and on again quickly or, if nobody touched it, the wiring, the 5 V supply or a weak battery |
| `restart (asked)` | An update, the `restart` command, or going back to the previous firmware |
| `CRASH`, `HUNG (watchdog)` | The firmware |

The battery voltage is the ECU's (0x649), several times a second: a dip shorter than that doesn't show in it.

## Screen preview (sim/)

`sim/` compiles this sketch, unchanged, to WebAssembly for the AstoCAN Config app's **gauge preview** (home page → *Gauge preview*, or *Preview screens* on a gauge's page): the real `setup()`, `loop()`, tasks, CAN decoding, screen table, colours, warnings, peak recall, cruise screen, odometer, fonts and images, on LVGL 9.6.1 with the same `lv_conf.h`, drawn into a 960×240 canvas. The page feeds it M1 frames made from sliders and switches (or the real gauge's live readings), presses the keypad (0x17C) and the P5–P7 buttons, plays scenarios, shows the update overlay, and runs the USB console.

Only the hardware is replaced, by stand-ins in `sim/hw/`: display and backlight, TWAI, the buttons, NVS (kept in the page), FreeRTOS (each task is a fiber on a simulated clock, so the preview can pause and run faster) and `CanConf.h` (updates over CAN aren't simulated).

**Editing without the gauge, in the app:** AstoCAN Config's *Firmware editor* (home page) opens this folder, edits it with the preview beside it (rebuilt after every save, compiler errors linked to their lines), builds the real firmware with the Arduino IDE's compiler, and keeps the image to send to the gauge over CAN later, when it's on the bus. It needs the Arduino IDE (esp32 boards and the libraries this sketch uses) and Emscripten on that computer.

**Or in a browser:** run

```bash
brew install emscripten          # once
python3 sim/build.py --watch     # Ctrl-C stops
```

It opens the preview in your browser (the AstoCAN Config app's server, run from `~/Documents/AstoCANConfig`) and rebuilds whenever you save the sketch, `Screens.cpp`, a font, an image or anything in `sim/hw` (about 2 s). The page loads each new build by itself and keeps its readings, switches and settings; if the build fails it shows the compiler's errors and keeps running the last good build. `python3 sim/build.py` alone builds once. Either way the result is copied into the app's source (`app/astocan/web/static/gaugesim/`); run its `mac/build.sh` to put it in the Mac app too. Check the real build in the Arduino IDE (or arduino-cli) before flashing: the preview doesn't compile the hardware files.

`build.py` adds the function prototypes the Arduino IDE would add, so a sketch that compiles in the IDE builds here too.

## Odometer and Trip Meters

- Distance is the speed (0.1 mph resolution), read ten times a second, times the time that really passed. It is stored in hundredths of a mile.
- Both trips accumulate all the time. A reset only clears the trip currently shown.
- Values are saved to NVS every 10 s when they change, and immediately after a trip reset. All flash writes go through one task.
- Defaults for a fresh board are set in `load_persistent_data()`.

## Architecture

| Task | Core | Role |
|------|------|------|
| `loop()` (Arduino) | 1 | LVGL (~60 Hz), display updates (10 Hz), buttons, icons, warnings |
| `RX_CAN` | 0 | Receives and decodes CAN into the shared `signals[]` array. Priority 5, the others here have 1: they can't make it miss frames |
| `RX_CAN2` | 0 | ESP32-S31 only: receives and counts CAN2 frames |
| `Init_CAN` | 1 | Starts the TWAI driver 5 s after boot (retrying every 5 s on failure), then exits |
| `Odometer` | 0 | Integrates distance from speed |
| `Save_NVS` | 0 | Writes the odometer, trips, and screen to flash |
| `CanConf` | 0 | Configuration and firmware updates over CAN (`CanConf.h`): gets its frames from `RX_CAN`, sends its own |

All LVGL calls happen in the main loop. Other tasks hand off work through flags or shared state: `signals[]` is protected by `display_data_mutex`, and the odometer counters by `odometer_mux`.

## Building

### Requirements
- Arduino IDE (or `arduino-cli`) with the ESP32 Arduino core (built against 4.0.0-alpha1)
- Board: ESP32S3 Dev Module, PSRAM: OPI PSRAM, Flash Size: 8MB, Partition Scheme: 8M with spiffs (3MB APP/1.5MB SPIFFS)
- LVGL 9.x (built against 9.6.0)
- `lv_conf.h` in your Arduino `libraries/` folder with:
  - `LV_COLOR_DEPTH 16`
  - `LV_FONT_MONTSERRAT_28` and `LV_FONT_MONTSERRAT_48` enabled (fallback fonts for glyphs the custom fonts don't include, such as space)
  - `#define LV_FONT_CUSTOM_DECLARE LV_FONT_DECLARE(aston_28) LV_FONT_DECLARE(aston_48)`

### Compile and upload
1. Open `Ultimate_Gauge_Board_AST_Animated_V2.ino`
2. Select the board and PSRAM settings above
3. Upload

Or `tools/build.sh`: builds `build/<version>/CURRENT-GAUGE_<version>.bin` for an update over CAN or Wi-Fi, without this computer's folder names in it (a build in the Arduino IDE has them).

### Tests
`tests/run.sh` runs the sketch and its Wi-Fi code on a Mac, against stand-ins for the hardware (what it needs is at its top). The screenshots go to `build/tests/screens/`.

## File Structure

```
.
├── Ultimate_Gauge_Board_AST_Animated_V2.ino  # App: CAN decoding, built-in values, odometer, tasks
├── Screens.cpp/h                              # LVGL screen layout, styles, boot animation
├── CANBus_Driver.cpp/h                        # TWAI (CAN) setup
├── CanConf.h                                  # Configuration and firmware updates over CAN (AstoCAN protocol)
├── Graph.h                                   # A value's last 10 seconds, or a bar, drawn under its number
├── RestartLog.h                              # Why the gauge last started, and what was going on before
├── GaugeWifi.h                                # The Wi-Fi radio: the gauge's own network, or a home network
├── WifiHome.h                                 # The home network's settings and the 'wifi' commands
├── Layout.h                                   # The screen layout: screens, built-in values and CAN signals
├── Display_ST7701.cpp/h                       # ST7701 panel init and backlight
├── LVGL_Driver.cpp/h                          # LVGL display, draw buffers, flush
├── GaugeBoard.cpp/h                           # Which board: pins, buttons, display reset and select
├── I2C_Driver.cpp/h                           # I2C helpers
├── TCA9554PWR.cpp/h                           # GPIO expander driver
├── aston_28.c, aston_48.c                     # Custom fonts (compiled; must stay in the sketch root)
├── fonts/                                     # Font source (Optima Roman.ttf)
├── images/                                    # LVGL image assets (.h) and source images
├── M1 General 0x640 0x650 0x670 Ver5.dbc      # M1 CAN definitions
├── M1_Cruise_0x661_v1 (...).dbc               # M1 cruise control CAN definitions
├── tests/                                     # Tests that run on the computer: run.sh
├── tools/build.sh                             # Builds the firmware image
└── sim/                                       # Screen preview: build.py and hardware stand-ins (hw/)
```

## Customization

### Changing or adding a screen
Most changes need no firmware: a [screen layout](#screen-layout) can reorder, hide or add screens and show any CAN signal, made in the AstoCAN Config app's screen designer (from DBC files) and sent over CAN.

A new built-in value, for something a layout can't express (a value worked out from several signals, as boost and knock are), is an entry in `BUILTINS` near the top of the `.ino`: its key, title, signal, scale function, decimals, color rule and unit. It can also give a `text` function to show words instead of a number (see `cruise`), and a `dynamic_title` function for a title that follows the data (see `knock`). Signed CAN values must be sign-extended when decoded (`(int16_t)be16(...)`) so their peaks track correctly. Then:
1. Add an entry to `enum SignalId`
2. Decode it in `receive_can_task()` with `update_signal()`
3. Add it to `BUILTINS`, and to `DEFAULT_LAYOUT` in `Layout.h` if the built-in screens should show it

### Thresholds and colors
The built-in values' thresholds are settings (`set`, or the app's gauge page). Their color rules are the lambdas in `BUILTINS`. A layout can give any gauge its own rule (`col=`).

### Fonts and styles
Edit `init_styles()` in `Screens.cpp`. The UI is laid out landscape (960×240, as seen in the car), and `lvgl_flush_callback()` in `LVGL_Driver.cpp` rotates it onto the sideways-mounted panel, so labels and images need no rotation of their own. Images in `images/` are stored upright (landscape). To regenerate a font, use the `lv_font_conv` options recorded in the header of each font file.

## License

MIT License - see LICENSE for details.
