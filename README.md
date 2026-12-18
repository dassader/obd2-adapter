# ESP32-C6 CAN and LIN adapter

This firmware connects a browser to an ESP32-C6 over Wi-Fi. It supports up to
two TWAI CAN ports, two RMT LIN ports and three LED outputs. The adapter stores
its hardware profile, network settings, identity and app list in nonvolatile storage.

The board serves a small launcher at `/`. A separate React application provides
Apps and Settings. The browser downloads `settings.js` and connects to the board
at `/ws`. The board itself can be offline.

## Build

Use a 4 MiB ESP32-C6 board, Python 3.13, Git, Make, CMake, Ninja, Node.js and npm.
The setup script installs the pinned ESP-IDF v6.1 toolchain. The first build
downloads the mDNS component and a minifier for the embedded launcher.

```sh
make setup
make build
```

The application image is `build/gcc/obd2_adapter.bin`. For a first installation
use `make flash PORT=/dev/your-serial-port` with the appropriate serial device.
Use `make monitor PORT=/dev/your-serial-port` to view logs.

## Choose a UI host

The [launcher build](components/host_link/CMakeLists.txt) defaults to
[`https://dassader.github.io/obd2-adapter-settings/`](https://dassader.github.io/obd2-adapter-settings/).
To use a deployment you control, build the separate `obd2-adapter-settings`
project and host its static files. For a GitHub Pages project site, pass the
directory URL with the trailing slash when configuring this build.

```sh
./tools/idf.sh -D SETTINGS_URL=https://OWNER.github.io/obd2-adapter-settings/ reconfigure
make build
```

CMake caches this URL for subsequent builds. Changing the embedded URL requires
a firmware update. Updating `settings.js` at the same URL only requires
reloading the interface after the browser cache expires.

## Connect

1. Check the [default wiring and transceiver requirements](components/host_link/README.md)
   before connecting a bus. The default CAN pins are TX 21 / RX 17 and TX 18 / RX 19.
2. On first boot, join the open `OBD2-xxxxxx` access point. Open
   [the adapter](http://192.168.4.1/) while retaining internet access for the UI.
3. Use the gear to configure Wi-Fi, mDNS, buses, LEDs and identity. Save the
   hardware profile and restart the adapter to activate new pin assignments.

Use a trusted network. The adapter accepts WebSocket connections from other
origins, and the local connection is unencrypted. Only load UI scripts and apps
you trust with access to the buses, network credentials and firmware updates.

See the [command and connection guide](components/host_link/README.md) for
the app protocol, hardware configuration, terminal commands and OTA details.

## Verify

- `make test-host` runs the host tests with a C11 and C++20 compiler.
- `make test-web` exercises the launcher using local Chrome and a simulated adapter.
- `SETTINGS_BUNDLE=../obd2-adapter-settings/dist/settings.js make test-web`
  also exercises the built React UI and socket handoff.
- `make check` runs host tests, formatting checks, the firmware build and Clang analysis.
