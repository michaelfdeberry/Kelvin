# Kelvin Humidifier — Wiring Diagram

ESP32 humidifier controller, powered from the humidifier's heat-switched transformer. Part of the [Kelvin Project Wiring Diagram](Kelvin%20Project%20Diagram.md) set. Firmware and protocol details are in the [Humidifier README](../src/Kelvin.Devices/Humidifier/README.md).

---

## How it works

The humidifier transformer is energized during an actual heating cycle, not merely when the thermostat is set to heat. It powers the ESP32 and relay module through AC-to-DC conversion. The ESP32 checks in with the Gateway at each boot and every 5 minutes over ESP-NOW (`KHUM` frames), and the server pushes whether the humidifier should run, resending every 30 seconds while it should. The ESP32 acknowledges each push and drives a relay that switches the transformer's 24V AC to the solenoid valve.

The relay is released when:

- the server says the humidifier should be off, or
- no state has arrived from the server for 2 minutes (firmware fail-safe), or
- heating stops and the transformer and controller lose power.

While unpowered the controller cannot report or acknowledge messages. The server's existing state expiration handles a missing device after 150 seconds without a report; a new heating cycle boots with the relay off and triggers a new check-in. A legacy thermostat's heat call can also power the controller, but the server will not enable the relay unless Kelvin is in control and calling for heat.

## Wiring

```mermaid
flowchart LR
    PSU["24V AC -> 5V DC<br/>converter"]
    MCU["ESP32"]
    RELAY["Relay module<br/>3.3V logic input"]
    XFMR["Humidifier transformer<br/>24V AC"]
    SOL["Humidifier solenoid valve<br/>24V AC"]
    SNUB["RC snubber<br/>(in parallel with solenoid)"]

    XFMR -- "24V AC" --> PSU
    PSU -- "5V via USB" --> MCU
    PSU -- "5V / GND" --> RELAY
    MCU -- "GPIO 26 -> IN" --> RELAY
    XFMR -- "24V AC hot -> COM" --> RELAY
    RELAY -- "NO -> solenoid" --> SOL
    SOL -- "return" --> XFMR
    SNUB --- SOL
    MCU -. "ESP-NOW, KHUM" .-> GW["Gateway ESP32"]
```

## Pin map

| Signal      | Pin                                  |
| :---------- | :----------------------------------- |
| Relay IN    | GPIO 26 (`RELAY_PIN` in `Config.h`)  |
| Relay VCC   | 5V from the 24V AC to 5V DC supply   |
| Relay GND   | Common ground with the ESP32         |
| ESP32 power | USB, 5V from the 24V AC to 5V supply |

`RELAY_ACTIVE_HIGH` in `Config.h` must match the relay module. The firmware writes the off level before enabling the pin so the solenoid isn't pulsed at boot.

## Power

Use a single 24V AC-input to 5V DC converter for the ESP32 USB input and relay module. Size it for ESP32 Wi-Fi transmit peaks and the relay coil, and verify that the transformer has enough VA capacity for these loads and the solenoid. Never connect 24V AC directly to the ESP32 or relay logic supply.

The transformer's no-load voltage can read well above its 24V AC label (about 30V AC is typical, roughly 42V peak). Select an AC-input converter rated for the actual voltage range, and rate the relay contacts and snubber accordingly. Verify that the transformer is switched by the furnace's heating output; have a qualified HVAC/electrical technician confirm the wiring and ratings.

## Solenoid switching

- Switch the solenoid's 24V AC through the relay's **COM / NO** contacts so a released relay (or an unpowered ESP32) leaves the valve closed.
- An **RC snubber is required in parallel with the solenoid**. The solenoid is inductive; the snubber absorbs the voltage spike when the relay opens, protecting the relay contacts and reducing interference that can reset the ESP32 or corrupt ESP-NOW traffic. Use a capacitor rated well above 24V AC (an X2-rated part is a common choice).
