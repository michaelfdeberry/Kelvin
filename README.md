# Kelvin

Kelvin is a smart thermostat platform with remote sensor nodes.
It monitors temperature, CO2, and humidity across the home, then helps manage HVAC behavior from one place.

Built as a full-stack system, Kelvin combines:

- embedded sensors and gateway devices,
- a backend service for automation and data handling,
- a web app for monitoring and control,
- and a simulator for local development/testing.

## Kelvin Client

The web app lives in [src/Kelvin.Client/README.md](src/Kelvin.Client/README.md).
Built with Lit + TypeScript and communicates with Kelvin.Server over REST and SignalR.

On connect and reconnect, SignalR sends an authoritative notification snapshot containing
undismissed toasts without a timeout and the latest undismissed banner. The browser reconciles
server alerts by ID, including clearing them on an empty snapshot. Local-only toasts are unaffected.

Banners are reserved for emergencies. An emergency shutdown raises one only when no other banner is
active, and all banners are dismissed when the thermostat leaves Disabled mode. Every active notification
is dismissed when the server starts; a condition that still applies raises a new one.

## Kelvin Devices

Device firmware lives in [src/Kelvin.Devices/README.md](src/Kelvin.Devices/README.md).
Includes HMI, Sensor Node, Gateway, and Kiosk implementations.

## Kelvin Server

The backend lives in [src/Kelvin.Server/README.md](src/Kelvin.Server/README.md).
It hosts APIs, runs control/sensing services, and stores data in SQLite via EF Core.

## Kelvin Simulator

The environment simulator lives in [src/Kelvin.Simulator/README.md](src/Kelvin.Simulator/README.md).
Requires a working virtual serial port setup being installed and configured on the host OS.
