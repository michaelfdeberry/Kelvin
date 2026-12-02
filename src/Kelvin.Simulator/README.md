# Kelvin Simulator

CLI simulator for manually testing Kelvin with gateway-like sensor packets.

## What it does

- Opens a serial port as a gateway emulator.
- Responds to the `info` handshake Kelvin.Server uses to discover gateways.
- Emits sensor packets using the same packet shape as the current device firmware.
- Starts with 5 simulated sensors by default.
- Starts with 1 simulated HMI (wall panel) by default. Each HMI sends its onboard reading every
  interval (registering it with the server), can send thermostat commands on demand, and prints every
  downlink message the server sends it (thermostat state, control state, environment readings).
- Starts with 1 simulated humidifier by default. It is powered only while the last polled server
  control state is enabled and calling for heat; the ambient scenario does not control its power.
  At each power-up it sends a `KHUM` check-in, then checks in every 5 minutes and applies and
  acknowledges every state the server pushes. The relay releases on power loss or if no state arrives
  for 2 minutes. Server state is polled at `--interval`; between polls humidifier traffic runs independently.
- Uses a shared ambient temperature that rises/falls gradually, plus per-sensor room drift.
- Polls Kelvin.Server's `/api/thermostat` and `/api/control/state` endpoints so the `auto` scenario
  can track the server's real heating/cooling/idle state.

## CLI options

- `--server-url` Kelvin.Server base URL. Defaults to `http://localhost:5000`.
- `--port` virtual COM port. Required.
- `--sensor-count` starting sensor count. Defaults to 5.
- `--hmi-count` starting HMI count. Defaults to 1 (0 disables HMIs).
- `--humidifier` includes the humidifier (the default); `--no-humidifier` excludes it.
- `--base-temp` starting environment temperature in Celsius. Defaults to 21.5.
- `--interval` packet emit cadence (e.g. `00:00:30`). Defaults to 30 seconds.
- `--non-interactive` disables the live command loop for scripted runs.
- `--debug` (or `--debug=info`) logs on every call/mode/target change plus any HTTP
  errors/exceptions talking to Kelvin.Server. `--debug=verbose` additionally logs the raw
  request/response (URI, status code, body) for every poll and the resolved ambient directive
  every simulation tick.

Options taking values also accept an `=` form, e.g. `--port=COM5`.

## Live commands

When running interactively, the simulator accepts these commands:

- `base <temp>` changes the shared environment temperature.
- `base humidity <percent>` sets the baseline humidity for all sensors and HMIs (0-100%).
- `base co2 <ppm>` sets the baseline CO2 level for all sensors (0-65535 ppm, whole numbers).
  These commands also apply to devices added later; readings fluctuate slightly around the baseline.
- `add` adds one sensor.
- `remove <index>` removes a sensor by index.
- `enable <index>` marks one sensor online.
- `disable <index>` marks one sensor offline.
- `enable all` marks every sensor online.
- `disable all` marks every sensor offline.
- `scenario <auto|idle|heating|cooling>` switches the ambient trend mode. `auto` follows the
  server's control call state first, then falls back to thermostat mode; the others force a fixed
  ambient target direction.
- `list` prints the current sensor roster.
- `status` prints the current simulator state.
- `humidifier add` adds the humidifier if absent.
- `humidifier remove` removes the humidifier, stopping check-ins and ignoring pushed states. This does not
  delete the device's existing registration on Kelvin.Server.

### HMI commands

Fleet management mirrors the sensor commands:

- `hmi add`, `hmi remove <index>`, `hmi enable <index|all>`, `hmi disable <index|all>`, `hmi list`.

Device commands take an optional HMI index (defaults to `0`); temperatures are in Celsius:

- `hmi [index] state` prints the last thermostat state, control state, and environment reading
  received from the server.
- `hmi [index] reading` sends the onboard sensor reading immediately.
- `hmi [index] mode <disabled|off|heating|cooling|automatic>`
- `hmi [index] fan <on|off>`
- `hmi [index] setpoint <heating|cooling> <temp>`
- `hmi [index] schedule add <heating|cooling> <HH:mm> <HH:mm> <temp>`
- `hmi [index] schedule update <n> <heating|cooling> <HH:mm> <HH:mm> <temp>`
- `hmi [index] schedule remove <n>` - `<n>` is the schedule index shown by `hmi state`, so the HMI
  must have received a thermostat state first.
- `hmi [index] lockouts <heatingTemp|none> <coolingTemp|none>`
- `hmi help` prints this list.

Disabled (offline) HMIs neither send nor receive. Received messages are printed as they arrive,
prefixed with `[hmi #NN MAC] <-`; sent commands are prefixed with `->`.

The HMI envelope is 9 bytes: `[type:1][index:1][count:1][body length:2 LE][message ID:4 LE]`.
Reassembly matches the panel firmware: one pending message per downlink type, at most 2048 bytes,
consecutive indices, and consistent chunk counts and message IDs. Build this simulator with the matching
Kelvin.Server and HMI firmware; the previous 5-byte envelope is incompatible. Gateway and Node are unchanged.

All HMI bodies now use the versioned CBOR maps documented in the shared
[HMI protocol contract](../../docs/HMI%20Protocol.md). Update the simulator, server, and all panels together;
positional binary payloads are no longer supported.

Any unrecognized input prints `status`.

## Current scope

- CLI-only.
- Windows-first.
- Designed to run against a virtual COM pair created by an OS-level serial driver.
  - [Free Virtual Serial Ports](https://freevirtualserialports.com/) was used for development.
  - Only requires a simple bridge between COM ports.

## Virtual serial port dependency

The end-to-end smoke check (Kelvin.Server discovering the simulated gateway) depends on a working
virtual serial port setup. That means:

- the OS driver must already be installed,
- the virtual COM pair must exist,
- one end must be assigned to the simulator via `--port`,
- and the other end must be visible to Kelvin.Server so it can discover the gateway.

## Code layout

- `GatewaySimulator` coordinates polling, commands, fleets, and device routing.
- `AmbientSimulation` resolves scenario targets and advances the shared temperature with fleet-bias correction.
- `SimulatorCommandParser` parses live commands into the records in `SimulationContracts`.
- `KelvinServerClient` retrieves server snapshots and preserves the previous snapshot on request or decoding errors.
- `GatewayProtocol` encodes gateway frames and incrementally parses discovery probes and device downlinks.
- `GatewayConnection` owns the serial port and dispatches the parsed messages.
- `HmiController` sends HMI commands and readings, applies replies, and prints HMI state.

## Tests

Run the standalone simulator tests from the repository root:

```powershell
dotnet test src/Kelvin.Simulator.Tests/Kelvin.Simulator.Tests.csproj
```

Tests cover device and fleet behavior, ambient targets and temperature movement, active-fleet bias,
command parsing, serial wire formats and fragmented input, HTTP snapshots and failures, and HMI commands
and reply handling. These tests do not require Kelvin.Server or a virtual serial port; the live serial
connection still requires the end-to-end setup above.
