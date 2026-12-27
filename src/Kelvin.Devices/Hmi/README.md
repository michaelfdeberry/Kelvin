# Kelvin Hmi Panel

Firmware for the Kelvin wall-mounted thermostat panel: a 7" touch display that mirrors the Node's onboard
environment reading and adds full thermostat control (mode, set points, schedules, forecast lockouts) sent
to a Kelvin gateway over ESP-NOW, using the same wire protocol documented in `Common/src/HmiProtocol.h`.

## Board

Waveshare **ESP32-S3-Touch-LCD-7B** (the "B" revision - not the plain "-7"; the two look similar but have
different resolutions/timings/IO-expander chips, see below). The esp32 Arduino core has no dedicated board
definition for the "7B" specifically, so this sketch uses the generic `waveshare_esp32_s3_touch_lcd_7` FQBN
(same ESP32-S3 module/pinout/flash/PSRAM); the panel timing is configured in `src/display/RgbPanel.cpp`.

1024x600 IPS RGB-parallel LCD (Waveshare's docs call the chip "ST7701", but the official demo code drives
it with zero init commands, so it is driven as a plain RGB panel via `esp_lcd`) + a register-mapped "IO EXTENSION" helper chip
(I2C address `0x24`, driven by `src/io/IoExtension.h`) for backlight/touch-reset + GT911 capacitive touch
over I2C. Battery monitoring uses a separate Adafruit LC709203F fuel gauge at `0x0B`. All display
pin/timing/register values are confirmed via Waveshare's official Arduino demo source
(`github.com/waveshareteam/ESP32-S3-Touch-LCD-7B`, `examples/Arduino/examples/16_LVGL_V9_DEMO`), not
guessed. The ESP32_Display_Panel library is deliberately not used: its I2C code uses the legacy ESP-IDF I2C
driver, which aborts at boot when linked alongside `Wire` on arduino-esp32 3.3.x.

Arduino CLI fully qualified board name (PSRAM is on-board and required for the framebuffer; the "Huge APP"
partition scheme is needed because the UI's LVGL widget tree plus the display panel library already use a
large share of the default partition's app space):

```text
esp32:esp32:waveshare_esp32_s3_touch_lcd_7:PSRAM=enabled,PartitionScheme=huge_app
```

## Setup

Install the required Arduino libraries and LVGL config from the Hmi directory:

```powershell
.\Hmi.bat
```

This installs `Adafruit LC709203F` and its `Adafruit BusIO` dependency along with the sensor and UI libraries,
and pins `TinyCBOR@0.5.3002` for CBOR payload decoding.

Compile from the repository root.

```powershell
arduino-cli compile --fqbn "esp32:esp32:waveshare_esp32_s3_touch_lcd_7:PSRAM=enabled,PartitionScheme=huge_app" --libraries "src/Kelvin.Devices" "src/Kelvin.Devices/Hmi"
```

Upload from the repository root.

```powershell
arduino-cli compile --fqbn "esp32:esp32:waveshare_esp32_s3_touch_lcd_7:PSRAM=enabled,PartitionScheme=huge_app" --libraries "src/Kelvin.Devices" --upload -p COMX "src/Kelvin.Devices/Hmi"
```

Replace `COMX` with the board's actual serial port.

## Message reassembly

HMI messages use a 9-byte envelope: `[type:1][chunk index:1][chunk count:1][body length:2 LE][message ID:4 LE]`,
followed by the body. Every chunk of one message shares the same ID. The panel retains one assembly for
each of the six downlink types, up to 2048 body bytes each, separately from the completed-message buffer.
Only consecutive indices starting at zero, with matching IDs and chunk counts, can complete a message.
Malformed frames, gaps, duplicate continuations, changed IDs/counts, and overflow invalidate the affected
assembly; a fresh chunk zero starts it again. Other message types can arrive between its chunks.

This replaces the previous 5-byte envelope and is not wire-compatible with it. Deploy Kelvin.Server,
rebuild Kelvin.Simulator, and reflash all HMI panels together. Gateway and Node firmware need no update.
IDs identify assemblies, not acknowledgements or guaranteed delivery; interrupted messages still require
a new full snapshot. IDs can repeat after sender restart or counter wraparound.

All HMI payloads now use integer-keyed versioned CBOR maps, decoded only after reassembly. See the shared
[HMI protocol contract](../../../docs/HMI%20Protocol.md) for field IDs, extension rules, and migration status.
Update the server, simulator, and panels together; positional binary payloads are no longer supported.

The native regression tests compile the real reassembler, uplink encoder, and CBOR decoder without Arduino
hardware. After installing TinyCBOR, run from the repository root in an MSVC Developer PowerShell:

```powershell
$tinyCbor = "$env:USERPROFILE/Documents/Arduino/libraries/TinyCBOR/src"
$testOutput = Join-Path $env:TEMP "kelvin-hmi-protocol-tests"
New-Item -ItemType Directory -Force $testOutput | Out-Null
cl /nologo /std:c++17 /EHsc /W4 /I src/Kelvin.Devices/Common/src /I "$tinyCbor" src/Kelvin.Devices/Hmi/tests/HmiFrameReassemblerTests.cpp src/Kelvin.Devices/Hmi/src/protocol/HmiFrameReassembler.cpp src/Kelvin.Devices/Hmi/src/protocol/HmiCommandEncoder.cpp src/Kelvin.Devices/Hmi/src/protocol/EnvironmentReadingParser.cpp src/Kelvin.Devices/Hmi/src/protocol/ThermostatStateParser.cpp src/Kelvin.Devices/Hmi/src/protocol/ControlStateParser.cpp src/Kelvin.Devices/Hmi/src/protocol/PreferencesParser.cpp src/Kelvin.Devices/Hmi/src/protocol/NotificationParser.cpp "$tinyCbor/cborparser.c" "$tinyCbor/cborencoder.c" "$tinyCbor/cborencoder_close_container_checked.c" "/Fo:$testOutput/" "/Fe:$testOutput/HmiFrameReassemblerTests.exe"
& "$testOutput/HmiFrameReassemblerTests.exe"
```

Adjust `$tinyCbor` if the Arduino sketchbook is installed elsewhere. GCC/Clang can also compile these
sources; compile TinyCBOR's `cborparser.c` as C and link it with the C++ test sources.

## Settings and notifications

Auto shows both heating and cooling schedules and forecast lockouts. Heat shows only heating;
Cool shows only cooling. The settings button is disabled in Off and Disabled modes. A pushed mode
change closes any open schedule sheet; entering Off or Disabled returns to the main screen.
The server scopes set-point, schedule, and forecast commands to the current mode before validation,
preserving the inactive mode's settings. Heat and Cool can therefore be configured independently;
Auto still validates both together. Removing the last active schedule restores that mode's set point.

Notifications mirror the client alerts with severity colors, icons, optional headings, close buttons,
timed dismissal, and persistent banners. Up to four bottom-right toasts and one top banner appear
above either screen. Long content scrolls. Closing or timing out a stored notification dismisses it
across clients; a remote dismissal removes the matching alert. Gateway command failures appear only
on the requesting panel and refresh its settings without creating a global notification.

Restart the updated server and reflash the HMI together. Gateway and Node firmware are unchanged.
On hardware, verify all five modes, an invalid schedule/lockout error on only the originating panel,
cross-client dismissal, long alert text, toast timeouts, and active notification recovery after sleep.
Compilation and native protocol tests do not validate touch layout or radio delivery on the device.

## Battery and power

The panel is powered through USB from an external charger and regulated 5V boost converter. Its onboard
battery connector is left disconnected. An [Adafruit LC709203F (product 4712)](https://www.adafruit.com/product/4712)
monitors the actual single-cell 3.7V LiPo pack, not the boosted USB supply. Connect the battery directly
to the 6106 charger's BATT connector. Connect the charger's BAT pad to the positive contact of either
fuel-gauge battery JST-PH socket and charger GND to its negative contact; leave the other gauge socket
unused. This is a parallel sensing branch: panel load current stays in the charger/boost wiring, not
the gauge's connectors or PCB traces. Use BAT, not the boosted 5V output or power-path load output,
for this sensing connection. Verify connector polarity against the PCB markings before connecting.

Connect gauge VIN to the HMI's regulated **3.3V** rail, GND to common ground, SDA to GPIO8 and SCL to GPIO9.
It shares the existing 400kHz `Wire` bus with touch, the IO helper and the SHT40. Do not power gauge VIN
from USB 5V: its I2C pull-ups must be at the ESP32's 3.3V logic level. INT and THERM are not connected.
See the [HMI wiring guide](../../../docs/Kelvin%20HMI%20Wiring%20Diagram.md) for the full power path.

The [Adafruit bq25185 charger with 5V boost (6106)](https://www.adafruit.com/product/6106) supplies the
panel. Use its 5V/GND output to power
the panel's USB input through a suitable USB power adapter/cable; the charger's USB-C socket is an input.
Do not connect competing USB power sources to the panel. Check converter startup under the actual panel
load; Adafruit documents a startup-load limitation on the TPS61023 boost. The bq25185 also has a fixed
six-hour charging safety timeout: a depleted 10000mAh pack cannot fully charge at 1A within one such cycle.

Unlike the Node's BQ2562x, the bq25185 is a standalone charger: its charge current, battery regulation
voltage and input current limit are set by resistors, and it has no I2C or any other pin the firmware can
read or drive. There is therefore no charge enable to gate, so the panel cannot stop charging at a target
percentage the way Node does. Set `VSET` to a lower regulation voltage (the chip supports 4.02V and 4.1V
alongside 4.2V) if long storage life at a partial state of charge matters more than runtime.

`BatteryMonitor` reads the gauge's percentage directly, rounded to a whole percent, with CRC-checked
reads. Missing hardware, invalid readings or I2C errors produce `-1` (unknown), not an empty-battery
reading, and that uplink omits the battery field entirely so the server stores "no reading" instead of
an empty battery. Later polls retry: once the gauge has answered a valid read, a later failure only
re-checks that it is still on the bus, because reconfiguring it would restart the gauge's own state-of-charge
estimate. Only a gauge that never answered gets the full configuration again. The gauge stays operating
while the ESP32 sleeps.

Configuration in `Config.h`:

- `BATTERY_PACK_APA` is `0x36`, the largest typical value in the gauge's APA table. It adjusts the
  impedance around the battery and is not a capacity in mAh. See "Fuel gauge accuracy" below.
- `BATTERY_TEMPERATURE_C` defaults to 25 C. With no battery thermistor attached, firmware uses I2C
  temperature mode and supplies this fixed assumed pack temperature. Adjust it for the installation;
  this is not a battery-temperature measurement or charging-safety control.
- `BATTERY_CHARGE_DETECT_TENTHS` defaults to `10`, a 1% move in the gauge's 0.1%-resolution percentage.
  See the charging bolt below.

The charging bolt is inferred from successive valid fuel-gauge percentages, because the gauge has no
current sense and no charger-status register. A single reading can move a few tenths of a percent just
because display load sags the cell, so only a sustained move of at least `BATTERY_CHARGE_DETECT_TENTHS`
changes the indicator: a rise that large sets `charging` true, a fall that large clears it, and the
baseline then follows the reading so the next move is measured from there. Smaller moves, equal readings
and failed reads leave the state and baseline alone; the first reading after boot only sets a baseline
and starts without a bolt. Light sleep preserves both; in deep sleep a timer wake is a cold reboot, so the
baseline starts over on each wake and the bolt needs one more accepted move before it appears. On a
10000mAh pack, 1% is roughly 10-20 minutes of
charge or discharge, so the bolt lags a real plug change by that much - raise the threshold for a steadier
indicator, lower it for a faster one. This is still not a charger-status signal: the boosted USB supply is
present on both battery and charger power, and the gauge itself cannot distinguish them.

## Fuel gauge accuracy

The LC709203F has no current sense. Its HG-CVR algorithm estimates current by separating the measured
cell voltage into an open-circuit voltage and a load-dependent drop, and dividing that drop by an internal
impedance taken from lookup tables in the chip (datasheet sections "HG-CVR" and "Adjustment Pack
Application"). The percentage it reports is the output of that model.

APA (register `0x0B`, `BATTERY_PACK_APA`) is the one parameter the datasheet expects a user to tune. The
register description is "Sets Parasitic impedance" and the datasheet lists "Adjustment for the Parasitic
Impedance around the Battery" as a feature: APA compensates for the impedance of the wiring between the
pack and the gauge, not for the cell's own internal impedance, which comes from the profile lookup tables
selected by register `0x12`. Table 7 of the onsemi datasheet (document `LC709203F/D`,
[PDF](https://docs.rs-online.com/bf5f/0900766b815fe371.pdf)) gives typical values by design capacity per
cell, and the largest listed is 3000 mAh at `0x36`:

| Design capacity | 100 mAh | 200 mAh | 500 mAh | 1000 mAh | 2000 mAh | 3000 mAh |
| --- | --- | --- | --- | --- | --- | --- |
| APA | `0x08` | `0x0B` | `0x10` | `0x19` | `0x2D` | `0x36` |

Two consequences for this panel's 10000 mAh pack:

- APA is not a capacity field. Writing `10000` (or `0x37` and up as a capacity substitute) is outside the
  documented table, and the percentage must not be rescaled by pack capacity afterwards.
- The datasheet does not characterize what the gauge reports when the pack is larger than its table. The
  `tools/BatteryCal` rig measures the real relationship by discharging a full pack to a cutoff voltage and
  comparing elapsed time and cell voltage against the percentage the gauge claimed.

The register itself accepts the full `0x0000`-`0x00FF` range, and the datasheet says "the deeper adjustment
of APA may improve the accuracy" - values beyond the table are writable, not rejected. What they do is not
specified, and the datasheet does not state the sign of the effect, so this README makes no claim about
which direction an out-of-table APA would move the reading. The only observation the table supports is a
correlation: within the documented range, higher design capacity pairs with a higher APA value.

`BATTERY_TEMPERATURE_C` and the charge-inference threshold are described above. `BATTERY_PROFILE` is the
profile register (0x12), which selects between two voltage profiles (3.8 V/4.35 V and 3.7 V/4.2 V) and not
between capacities; `0x0001` matches this 3.7 V pack.

### Gauge initialization and ESP32 restarts

The gauge runs on its own supply and keeps its state-of-charge estimate across an ESP32 restart, a reflash,
or a deep-sleep wake. Two register writes throw that estimate away:

- Initial RSOC (register `0x07`, `initRSOC()`) re-derives RSOC from the single cell voltage sampled at
  that instant. The datasheet requires the sample with under 0.025 C of load or charge on the cell -
  250 mA for a 10000 mAh pack. Boot is the worst moment to take it: the panel's inrush through the boost
  converter is on the cell, so the sample is a sagged voltage and the estimate starts out low.
- Change of the Parameter (register `0x12`, `setBattProfile()`) "will execute LSI initialization like
  battery insertion", which resets all registers and restarts the estimate from scratch.

`Adafruit_LC709203F::begin()` writes register `0x12`, so calling it on every boot discards the estimate
before firmware has checked whether the gauge needed re-initializing at all. `BatteryMonitor` therefore
attaches to the bus without `begin()` and reasserts only the writes that are safe to repeat - power mode,
APA, temperature mode and cell temperature. It probes the voltage and indicator-to-empty registers first,
and issues the profile write and Initial RSOC only when those readings are implausible, which is the
substitute for the power-on-reset flag the chip does not expose. A gauge that lost power gets the full
initialization; one that did not keeps its estimate.

The probe also reads register `0x12` back and compares it with `BATTERY_PROFILE`. Plausible readings say the
gauge was initialized, not that it was initialized the way the current firmware would choose, so without the
comparison, changing `BATTERY_PROFILE` and reflashing while the gauge kept power would leave the new value
never written. The library's `getBattProfile()` is not used for this because a failed read returns `0`, which
is also a valid profile value.

### Touch wake via GT911 gesture mode

The touch controller stays powered while the ESP32 sleeps, so it has to be put into a low-power mode itself or
its running current dominates the idle budget. Its plain Sleep mode cannot be used here: the GT911 programming
guide states that in Sleep mode the host "can be awakened only by pressing Power key (or Home key)", and this
board has neither, so a finger would produce no wake.

Gesture mode (command `8` to `0x8046`, then to `0x8040`) is the mode that supports wake-without-keys. Per the
guide, a swipe, double-tap, or written letter then drives INT high or produces a pulse longer than 250us,
which is the level change the ESP32's EXT0 wake source watches for. The host then reads the gesture register
`0x814B`; if it records a gesture the host wakes and resets the controller, otherwise it clears the register
and keeps waiting. `Gt911Touch` implements that: `configureGesture()` enables the four swipes and double-tap
and sets the minimum swipe distance to four sixteenths of the panel, `enterGestureMode()` sends the two
command writes, and `readGesture()` reads and clears `0x814B`. A wake with nothing in `0x814B` is treated as
a timer wake, so a spurious INT edge does not relight the screen.

Three details come from the guide rather than from this board:

- Mode changes require a hardware reset first ("reset is required before sending command"), and the reset is
  also the only way back out of Gesture mode, so `Ui` pulses the reset line through the IO helper on both
  entry and exit.
- The guide documents the wake as INT outputting "a high level or a pulse that is greater than 250us", and
  the interrupt polarity register it reads (`0x804D`) is described in terms of touch-report frames, not wake
  pulses. So this code arms EXT0 and the RTC pad for a high level once Gesture mode is entered, and uses the
  polarity read from the controller only when Gesture mode is not used. Whether the polarity setting also
  inverts the wake pulse is not documented either way; this is inference from what the guide does state.
- Gesture settings live in the configuration area (`0x8047`-`0x80FE`), where section 4.4 requires updating
  `Config_Chksum` (`0x80FF`) and setting `Config_Fresh` (`0x8100`) or the writes are ignored. The area is
  read whole, patched and written back in 64-byte chunks, because Wire's buffers are 128 bytes by default.
- The guide's Green (low power) mode is automatic and needs no command: after a configurable idle period the
  controller slows its own scan rate and returns to normal scanning on touch.

None of this has been confirmed on hardware. If this board's controller rejects the configuration writes,
`configureGesture()` reports failure, the panel stays in Normal mode for the sleep window and logs it, and
`HMI_TOUCH_SLEEP_WHILE_IDLE 0` is the explicit way to stop attempting it.

## Screen timeout

The backlight turns off after 60 seconds without a touch, configured by `DISPLAY_IDLE_TIMEOUT_MS` in
`Config.h`. Touching the screen turns it back on; that first touch is ignored by the controls until
released, so waking the panel cannot accidentally change a setting. The timeout applies on both battery
and external power.

After the backlight turns off, the ESP32 sleeps with Wi-Fi/ESP-NOW stopped and the RGB panel driver
released. Which sleep it uses is `HMI_SLEEP_MODE` in `Config.h`:

- `HMI_SLEEP_MODE_LIGHT` (default) keeps RAM alive, so touch wake is instant and the current UI page
  survives. The catch is that "keeps RAM alive" also keeps the PSRAM, the panel's logic and the board's
  3.3V rail fully powered, and that is where most of the idle current actually is.
- `HMI_SLEEP_MODE_DEEP` powers the module down between sensor polls. Wake is a cold reboot, so the
  bootloader and PSRAM come up again (~1s) and the display and touch are fully re-initialized. On a timer
  wake, `setup()` detects the reset reason and skips LVGL entirely: it brings up only the touch controller,
  takes one sensor reading, uplinks it and goes back to sleep. The full UI is built only when a touch woke
  the panel, or when that minimal bring-up fails and the panel falls back to normal operation.

While asleep, the CPU is also left at `CPU_FREQUENCY_MHZ_IDLE` (80) instead of
`CPU_FREQUENCY_MHZ_ACTIVE` (240); the frequency is raised again on wake. The workload with the screen off
is I2C and radio waits rather than LVGL rendering, and Node makes the same cut. `HMI_TOUCH_SLEEP_WHILE_IDLE`
puts the GT911 into Gesture mode for the whole sleep window instead of leaving it running; see "Touch wake via
GT911 gesture mode" above for what that involves and what is still unverified.

The GT911 interrupt on GPIO4 is what wakes the ESP32, and the interrupt polarity is read from the
controller's configuration rather than assumed. In light sleep, RAM and the current UI page are retained.
The timeout applies on external power too.

A timer wakes the ESP32 for the normal sensor-reading interval without lighting the screen. Touch wake
restores the radio before restarting the RGB driver, redraws the screen, and resynchronizes RGB DMA
at VSYNC. The backlight stays off until complete frame boundaries have passed. This prevents radio
startup from interrupting a newly running RGB stream and avoids exposing a partially refreshed frame.
Unchanged preference replies do not rewrite NVS; actual preference changes redraw and resynchronize
RGB after the flash writes, which can otherwise disrupt PSRAM bounce-buffer delivery.
The panel takes a fresh sensor reading and requests thermostat settings,
control state and preferences. Requests repeat every five seconds until all three replies parse
successfully. Radio pushes sent while asleep are missed, so the wake snapshot restores changes made
while the panel was asleep. The server must be updated and restarted along with the firmware.

If sleep setup fails, the panel is restored to its normal on state and the error is logged; another idle
timeout retries sleep. Every failure path undoes the partial teardown first, because nothing polls touch while
the screen is dark - a panel left dark by a half-finished sleep attempt would never recover.

To check on hardware, leave the panel untouched for a minute, then touch a control while the screen is
dark: the screen should wake without changing the setting. Release and touch again to use the control.
Touching while the screen is on should restart the one-minute timeout, including on the settings page.
Also check that timer sensor updates continue with the screen dark, and change thermostat settings and
preferences from another client while asleep to verify that they refresh after touch wake. Measure idle
current on the real board to confirm power savings; light sleep does not power down every board component.

## Directory layout

- `Hmi.ino` - setup/loop: reads the sensor, drains downlink messages, ticks LVGL.
- `Config.h` - gateway MAC, sensor bus pins, display resolution (confirmed 1024x600), sleep mode and CPU frequency knobs.
- `src/display/RgbPanel.h`/`.cpp` - installs the ESP-IDF RGB panel driver (pins/timing from the official demo).
- `src/io/Gt911Touch.h`/`.cpp` - reads the GT911 touch controller over `Wire`.
- `src/io/IoExtension.h`/`.cpp` - drives the IO extension chip's Mode/Output registers directly (backlight,
  touch-reset).
- `src/battery/` - CRC-checked battery voltage/percentage reads via the external Adafruit LC709203F.
- `src/protocol/` - `HmiCommandEncoder` (builds outgoing command bytes), `HmiFrameReassembler` (reassembles
  any chunked downlink message via the shared DeviceEnvelope header, including the thermostat state pushes),
  `ThermostatStateParser` (decodes a reassembled state
  blob into a `ThermostatState` struct), `ControlStateParser` (decodes the small, unchunked
  `ControlStateChanged` push into a `ControlCallState` struct) and `EnvironmentReadingParser` (decodes the
  small, unchunked `EnvironmentReadingChanged` push - the real-time system-wide average reading - into an
  `EnvironmentAverageReading` struct).
- `src/ui/` - `Ui` (main screen: current temperature, stats, set point slider, mode/fan controls and the gear
  button), `SettingsPage` (full-screen page: heating/cooling schedule timelines + edit sheet, and forecast
  lockouts), `UiTheme` (shared colors/fonts), `UiWidgets` (shared flat button/slider styling),
  `TemperatureFormat` (Celsius wire values <-> the preferred-unit display synced via PreferencesChanged), and `fonts/` (generated 96px JetBrains Mono
  digits font under the OFL, see `UiTheme::fontHuge`, and a 14px Montserrat subscript two, also under the OFL, so body
  text can show CO₂, see `UiTheme::fontBody`).
- `../Common/src/HmiProtocol.h` - the wire message types and byte layouts, mirrored from Kelvin.Server's
  `Models/HmiMessageType.cs`/`Models/FrameTags.cs`/`Features/Hmi/HmiThermostatStateEncoder.cs`/
  `Features/Hmi/HmiControlStateEncoder.cs`. Keep them in sync if either side changes.

## Shared code

`Communicator` (ESP-NOW send/receive) and `EnvironmentMonitor` (SHT4x reading + change/heartbeat filtering)
now live in `../Common` alongside Node, since both devices need the same ESP-NOW framing and the same onboard
sensor. `Common` is a proper Arduino library (`library.properties` + `src/`) rather than a plain include
folder, specifically so its `.cpp` files get compiled once and linked into whichever sketch depends on it -
that's why compiling either Node or Hmi now requires the extra `--libraries "src/Kelvin.Devices"` flag.
