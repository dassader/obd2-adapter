# CAN and LIN adapter

The board serves a static home page. Opening `/` loads the public
React bundle once in a sandboxed `srcdoc` iframe
with an opaque origin. By default the phone needs both
internet access to load the interface and a local connection to the adapter.
An [offline build](../../README.md#optional-offline-setup) includes the interface in the board’s response.
The gear at the top right of **Apps** opens **Settings** inside React.
Back and the browser's Back gesture return through the same screens. Both
URLs stay unchanged and the iframe stays mounted. Apps and Settings share one WebSocket
until the user opens an installed app or leaves the page. Only installed apps open their own URLs. See the [build instructions](../../README.md) to configure the bundle URL.
Build the React app separately in the sibling `obd2-adapter-settings` project.

Open **Settings → CAN** or **Settings → LIN** to configure the XIAO ESP32-C6. Tap a port
to edit its TX and RX pins or remove it. Add CAN (TWAI) or LIN (RMT) ports
up to two of each. Keep at least one port. Ports are numbered in order
within each protocol. Removing the first CAN port renumbers CAN2 to CAN1.

**Save settings** writes the complete profile to the board's NVS. The active
ports and GPIO levels stay unchanged. Reopening the page shows the saved
profile. Expand **Active ports** to compare it with the running configuration.
Use **Restart adapter** when ready or power cycle the board. **Restore defaults**
only edits the selected CAN or LIN group and still requires saving. Missing or invalid profiles fall
back to the original wiring with LIN and LEDs disabled.

**Settings → LED** configures up to three active-high PWM outputs on free GPIOs
16–23. Use **+ Add LED** and select a pin. Expand a row to change the pin or
remove that LED. The order of the rows sets the animation order. For a board
wired to GPIO22, GPIO23 and GPIO20, add the outputs in that order. Removing
all rows disables the LEDs and releases the LED timer and task on next boot.

During startup and Wi-Fi search, the lights sweep in order every 1.2 seconds.
When Wi-Fi is ready and no app is connected, three lights sweep back and forth
every 1.8 seconds with a fading trail.
Two lights alternate, and a single light fades in and out. In access point mode
all lights breathe together every 2.8 seconds while waiting for a client.
On connection, a single 850 ms wave runs from the first output to the last.
A strong beat followed by a softer echo then repeats every 1.5 seconds.

| Outputs | With a connected client | CAN activity |
| --- | --- | --- |
| 1 | Double pulse | Bright flash on the same output |
| 2 | Breathing first light, double pulse on the second | Flash on the second |
| 3 | Breathing first light, double pulse on the second | Flash on the third |

Successful CAN transfers across all configured ports trigger 100 ms flashes.
A new CAN bit error, ACK error or bus-off event triggers synchronized double
flashes once per second until two seconds after the last error. The current network pattern then resumes.

| Default port | TX GPIO | RX GPIO | Select |
| --- | --- | --- | --- |
| CAN1 | 21 | 17 | `AT+CANBUS=1` |
| CAN2 | 18 | 19 | `AT+CANBUS=2` |

Each port requires its own appropriate external transceiver. The firmware
accepts GPIO1 and GPIO16–23 and rejects repeated or reserved pins. GPIO0/2
remain dedicated to board transceiver control and GPIO3/14 to the antenna.
USB Serial/JTAG remains available for flashing and logs.

## Ports and commands

Use `AT+CANBUS?` to query the CAN selection. Close the current protocol with
`ATPC` before switching. Active periodic traffic and retained TP contexts
can prevent a switch. A connector in use by another session returns `BUS BUSY`.
The two CAN clients have independent selections. Existing AT/ST commands
operate on the selected logical CAN port. The MS-CAN preset still selects CAN2.

The following commands use the primary session. Hardware settings describe
which buses exist. Session selections, CAN diagnostic protocols, LIN roles
and bitrates remain runtime operations on those buses.

| Command | Effect |
| --- | --- |
| `AT+BUSLIST?` | List active logical ports with their driver names |
| `AT+LED?` | Read each active LED controller duty in order (10-bit PWM). Returns `OFF` with no LEDs or `ERROR` if configured outputs did not start. |
| `AT+CANSTATS?` | Read per-port counts since boot and the first bit or ACK error of the latest transmission (`TX_ECC`, decimal). Each new transmission clears this field. On TWAI, 3 indicates a start-of-frame bit error, 10 a data bit error, and 217 a missing ACK. |
| `AT+HWDRIVERS?` | List protocol, driver and maximum count |
| `AT+HWPINS?` | List allowed GPIOs |
| `AT+HWDEFAULT?` | Read factory wiring |
| `AT+HW?` | Read the profile loaded at boot |
| `AT+HWSAVED?` | Read the profile for the next boot |
| `AT+HW=TWAI,21,17;PWM,22;PWM,23;PWM,20` | Save CAN1 and three LED outputs in display order |
| `AT+HW=TWAI,21,17;RMT,22,23` | Save a complete example profile with one CAN and one LIN port. Each entry is driver, TX, RX |
| `AT+RST` | Restart the adapter, including the network connection |
| `AT+LINBUS=2`, `AT+LINBUS?` | Select LIN2 or query the LIN selection |

Each LIN port has its own role, frame registrations, polling schedule and
results queue. Switching ports preserves their state. Losing the primary
connection closes both LIN ports. Close open LIN ports before saving hardware
settings, restarting or updating firmware. A missing port returns `?`.

| LIN command | Effect |
| --- | --- |
| `LTI`, `LTC` | Read status or close the selected LIN port |
| `LTM19200`, `LTS19200` | Open as master or slave at 19200 baud. RMT supports 1000–20000 baud, default 19200 |
| `LTW12,1234`, `LTR12,8` | Publish two bytes or request eight bytes for ID 0x12 |
| `LTSP12,1234`, `LTSR12,8` | Register a slave response or receive subscription |
| `LTSD12`, `LTQ` | Remove a registration or read the next received frame |
| `LTMADD100,12,8`, `LTMWADD100,12,1234` | Schedule a read or publish every 100 ms |
| `LTMPHASE12,10`, `LTMUPDATE12,5678` | Set the first poll offset or update a scheduled payload |
| `LTMLIST`, `LTMSTART`, `LTMSTOP` | Inspect, start or stop polling |
| `LTMSTAT12`, `LTMQ`, `LTMDEL12`, `LTMCLEAR` | Read statistics, pop a result, delete a slot or clear the schedule |

## Driver boundaries

The board loader in `main/hardware.cpp` binds the validated profile to
`can::Bus` and `lin::Bus` implementations once at startup. The bus manager
owns selection and CAN reservations. The CAN runtime handles shared TP traffic.
The LIN runtime checks driver capabilities and owns polling. The RMT driver
encodes and captures LIN pulses and uses MCPWM capture for slave reception.
To add a controller, implement the corresponding bus interface and extend
the board profile, advertised driver list and startup bindings. The command
parsers use logical ports and have no dependency on TWAI or RMT.

## Wi-Fi and command stream

Open **Settings → Wi-Fi** to scan nearby networks by signal strength.
Use **Rescan** to refresh. Select a network, enter a password if required
and press **Connect**. **Settings → Access point** reads the fallback name
and channel. **Save** stores them for next time. **Save and start** also
switches to the open access point immediately.

On boot the ESP32-C6 tries the last station credentials saved after DHCP succeeded.
If there are none, association fails, IPv4 takes longer than 15 seconds, or the
station disconnects, the adapter starts its own open 2.4 GHz network. The default
SSID is OBD2- followed by the last six lowercase hex digits of the station MAC.
A previously configured AP name and channel are reused without its password.
The AP accepts one associated device. Its DHCP server assigns a local address
on 192.168.4.0/24 and omits the router and DNS server options (3 and 6).
This lets a phone keep another connection for internet traffic. The phone
chooses the route and may prompt to stay connected to a network without
internet. Rejoin the AP after updating to renew the DHCP lease.

Open http://192.168.4.1/ on the AP. In station mode use the address assigned by
DHCP or the local address shown in **Settings → mDNS**. The default hostname is
the 12 lowercase station MAC digits followed by `.local`. Saving a new name
updates discovery on the current network without restarting Wi-Fi. If you
opened the page with the previous hostname, use the new link for future visits.
The fallback AP name is independent of mDNS. A single `GET /`
returns the same static iframe shell for every app list. The shell paints the same
dark background as React. Before the remote script loads, the Apps frame
shows a local pulse indicator that respects reduced motion. Retry appears
after 10 seconds without cancelling the download, or immediately on a network
error. It reloads only the frame.
The build minifies and precompresses the static HTML, CSS and JavaScript.
The ESP32 serves these gzip bytes directly from flash. The React iframe
opens the primary WebSocket and reads the app list with `AT+APPS?`.
Each installed app links to `/apps/{id}`.
For installed apps the UI and the board derive a 16-digit lowercase hexadecimal ID from
the exact UTF-8 URL using FNV-1a 64. Renaming an app or changing the list order
preserves its link. Changing its URL creates a new link. The ID is a routing
key and provides no authentication. mDNS advertises
`_http._tcp` (80, `/`), `_ws._tcp` (80, `/ws`) and `_obd._tcp` (35000).

Tap **Add app** at the end of the list to enter a URL, choose an icon and
optionally set a name. The pencil opens the editor and a delete option with
confirmation. Before saving, the UI rechecks the list on the same
connection and rejects stale edits. Changes are saved in NVS (`apps_v1`).
Returning from Settings or reconnecting refreshes the list from the board.

The board stores UTF-8 text with one `name<TAB>url[<TAB>icon]` per line,
separated by LF with no trailing newline. The optional icon is a single
lowercase base-36 digit (`0–9`, `a–z`). Existing numeric IDs are unchanged.
Old rows without an icon use the first icon. The list can use
up to 2000 bytes. Apps reads the same bytes as hex with `AT+APPS?` (reply `+APPS:<hex>`)
and replaces them with `AT+APPS=<hex>`. Empty `AT+APPS=` clears the list.
Settings is built into the React interface and has no entry in this list.

The phone needs network access to load the app's HTTP or HTTPS URL.
A direct `GET /apps/{id}` returns a page with one full-screen iframe. The board
looks up only the selected record for the response and returns HTTP 404 for a missing or
ambiguous ID. Apps own their headers and navigation. A user gesture can
navigate the top window back to the adapter, releasing the app session.
For example, include this link in an app's header.

```html
<a id="back" target="_top">Back</a>
<script>
  document.getElementById('back').href = new URL('/', window.name).href;
</script>
```

An external app without a Back link relies on browser navigation.

### Connecting an app

For direct WebSocket access, add the URL of a trusted, self-contained classic
script such as `https://example.com/tools/app.js?v=4`. The launcher recognizes a
URL path ending in `.js` and creates a sandboxed `srcdoc` document with a
`#root` element. The browser downloads the script over HTTPS. Relative asset
URLs resolve from the script directory. The frame has an opaque origin, so
avoid dependencies on cookies or local storage. A Back link should target
`_top` and use the adapter address as shown above.

The home iframe releases its WebSocket before launching an installed app.
Each external iframe manages its own connection.
The launcher sets the iframe name to its own origin. An app can read the
adapter address from `window.name` even after a reload. This works with the
AP address and with a station hostname. The Settings app uses this approach.

```js
const adapter = new URL(window.name);
const socket = new WebSocket('ws://' + adapter.host + '/ws');
socket.onopen = () => socket.send('ATI\r');
socket.onmessage = event => console.log(event.data);
```

Other URLs open as ordinary iframe pages. The browser may require local
network permission or block an insecure WebSocket from an HTTPS page even
when the launcher delegates local network access to that iframe.

**Access** — the AP is always open. HTTP, WebSocket and legacy TCP are plaintext.
Anyone with network access can issue commands, change settings or install an
image. Station credentials are sent in cleartext during setup. Use a trusted
environment. The SHA-256 check detects corruption and does not authenticate the
publisher.

## Remote

Remote is off by default. After joining Wi-Fi as a station, the adapter can
open an outbound WebSocket to a server and run CAN diagnostics over it. The
normal local WebSocket and TCP listener stay available. Keep the computer
and adapter on trusted networks. The bridge grants command access to anyone
who can reach its LAN port. It does not ask for credentials.

### Connect through this computer

1. Run `make remote` in the firmware project for a LAN connection, or
   `make remote-tunnel` for a temporary Cloudflare Quick Tunnel. Both use
   Node.js and npm. The tunnel also requires `cloudflared` on the computer.
2. In **Settings → Remote**, paste the printed adapter URL and press
   **Enable Remote**. Use the complete `wss://…trycloudflare.com/adapter/…`
   address for the tunnel or `ws://192.168.1.10:35001/adapter` with the
   computer's LAN address. Connection status and counters update once per second while the screen is visible.
   A new tunnel name can take a little time to resolve.
3. Connect a diagnostic client to `ws://127.0.0.1:35001/ws` on the computer
   or substitute its LAN address on another device. Send the existing
   CR-terminated command stream. Collect text or binary replies through the
   prompt. For example, this Node.js 24 snippet reads the adapter identity.

   ```js
   const ws = new WebSocket('ws://127.0.0.1:35001/ws')
   ws.binaryType = 'arraybuffer'
   let reply = ''
   ws.onopen = () => ws.send('ATI\r')
   ws.onmessage = ({ data }) => {
     reply += typeof data === 'string' ? data : new TextDecoder().decode(data)
     if (reply.endsWith('>')) {
       console.log(reply)
       ws.close()
     }
   }
   ```

4. **Disable Remote** clears the saved URL and stops retries. Stop the
   computer's server with Ctrl+C. A Quick Tunnel gets a new URL each run.

Only the adapter connects through the tunnel. By default the bridge binds the tunnel
listener to `127.0.0.1:35002` and accepts only the printed adapter path there.
For a named Cloudflare Tunnel, route it to `http://127.0.0.1:35002` and run
`REMOTE_PATH=/adapter/garage make remote` to keep a stable path.
For a connector on another host, set `REMOTE_INGRESS_HOST` to the computer's
LAN IP and `REMOTE_INGRESS_PORT` to the connector’s configured origin port. Keep port
35001 private. A client at `/ws` can issue arbitrary CAN commands, including
writes. The adapter URL is stored in NVS and visible to local settings clients.

One client at a time can control the bridge. A missing adapter or busy session
returns HTTP 503. Closing either socket ends both sessions to discard partial
commands and stop remote periodic traffic. Wait for the adapter to reconnect
before starting another client. No commands are replayed by the bridge.

### Firmware behavior

Remote shares the secondary TCP session slot and starts on CAN1. A physical
bus already in use can return `BUS BUSY`. Remote supports the secondary
session's AT/ST diagnostics, including `AT+CANBUS`. LIN, TP2.0, firmware updates
and adapter management remain on the primary session. **Disconnect all clients**
pauses Remote until **Resume Remote** or a reboot.

| Local command | Effect |
| --- | --- |
| `AT+REMOTE=ws://192.168.1.10:35001/adapter` | Save the URL and start connecting |
| `AT+REMOTE?` | Return `+REMOTE:OFF` or `+REMOTE:status,url` followed by `+REMOTESTATS:seconds,received,sent,reconnects` |
| `AT+REMOTE=0` | Disable and forget the URL |

Seconds count the current connection. Received and sent bytes count WebSocket
payload from the adapter's perspective. Totals and successful reconnects
survive a dropped connection and reset on configuration changes or reboot.

Status is `WIFI` while waiting for station mode, `WAITING` while waiting for the
server or secondary slot, `CONNECTED` while the WebSocket is open or `PAUSED`
after recovery. The adapter retries at most once every five seconds for the
same configuration. URLs accept up to 255 printable ASCII characters, a DNS
name or IPv4 address, an optional port and an optional path. Use `ws://` for
plain WebSocket or `wss://` for TLS using the ESP-IDF certificate bundle.
The build checks the certificate chain and host name. Certificate date
checks are disabled in the current SDK configuration.

## Adapter identity

Open **Settings → Identity** to edit replies. **Save settings** writes changed
fields to the board's NVS. The next query uses the new reply without a reboot.
**Restore defaults** fills the form. Save to apply those values.

| Query | Default reply | Limit in UTF-8 bytes |
| --- | --- | --- |
| `ATI` | `ESP32` | 31 |
| `STI` | `ESP32` | 31 |
| `STMFR` | `?` when the field is empty | 47 |

Text is case-sensitive and spaces are preserved. Control characters are
rejected. The reset banner also uses the saved ATI reply. Existing ATI
values written by `STSATI` survive an update. A secondary TCP client
reads the board identity unless it has set its own session override.

The primary client can send `AT+ID?` to read the three fields. Each line
has a `+ATI:`, `+STI:` or `+STMFR:` prefix followed by hex-encoded UTF-8.
An empty manufacturer has an empty encoded value. To change one field, send
`AT+ID=STMFR,41636D65` for Acme or `AT+ID=STMFR,` to clear it. Replace
`STMFR` with `ATI` or `STI` to change either of the other replies.

## Client contract

Connect to ws://192.168.4.1/ws or the same path on the station address.
The adapter accepts any `Origin`, including `null`, and clients without that
header. Any website that can reach the endpoint can issue commands, change
settings and install firmware, even outside the launcher.
The primary session is exclusive, shared with
legacy raw TCP on port 35000. A busy WebSocket handshake returns HTTP 503.
Close the Apps tab to release the primary session for a TCP client.

If a session is stuck, use **Disconnect all clients** in Apps. Confirming
submits an empty `POST /disconnect` from JavaScript to the top window.
GET requests and speculative loads do not trigger recovery. This ends the
command WebSocket and both raw TCP sessions, including active diagnostics or
an unfinished upload. The adapter stays on Wi-Fi and returns HTTP 303 to `/`.
Apps pauses automatic retries on WebSocket close code 4001. A short-lived
cookie gives the redirected launcher up to 10 seconds to claim the primary
session before other clients can reconnect. The launcher clears the cookie
and the reservation ends on the first successful claim or timeout.
The recovery endpoint is unauthenticated like the command channel.

For simultaneous access, open the primary session first, then a second TCP
connection to port 35000. Select a different CAN port on each connection.
Adapter management and TP2.0 use the primary session.

Send text or binary data, at most 4096 bytes per frame. Send ATI followed by
CR to query identification. Accumulate replies until the prompt (>). A frame
can carry part of a command, multiple commands or part of a reply. There is no
JSON envelope or automatic line terminator. ASCII output is text, and chunks
containing other bytes are binary. Disconnect discards unfinished input and
uncommitted OTA transfers.

| Command | Effect |
| --- | --- |
| AT+CWMODE? | 1 for station, 2 for AP |
| AT+MDNS? | Read the configured address as `+MDNS:name.local` |
| AT+MDNSDEFAULT? | Read the MAC-based default address in the same format |
| AT+MDNS="garage-1" | Persist a single hostname label in NVS. Use 1–63 ASCII letters, digits or internal hyphens. Letters are stored in lowercase. |
| AT+MDNS="" | Restore the MAC-based address |
| AT+CWSAPDEFAULT? | Read the factory access point profile in the same format as AT+CWSAP? |
| AT+CWLAP | Scan without stopping the host link |
| AT+CWJAP="ssid","password" | Try the new network, preserving the previous credentials on failure |
| AT+CWMODE=1 | Retry the saved station |
| AT+CWSAP? | Read the saved fallback AP name and channel, or the factory values if unset, as `+CWSAP:"ssid","",channel,0` |
| AT+CWSAP="ssid","",channel,0 | Store the open AP name and channel (1–11) |
| AT+CWMODE=2 or AT+CWQAP | Switch to the open AP |

Escape double quotes, commas and backslashes with a backslash in quoted fields.
Encode bytes above ASCII as \xHH. A mode change returns OK before closing the
old link. Reconnect on the selected network. AP scans temporarily enable the
station interface without connecting to an external network.

## ST commands

Use `ATPC` to close the protocol and `ATCSM0` for normal monitoring.
The former spellings `STPC` and `STCMM1` now return `?`.
For silent monitoring, `STCMM0` remains available while TP2.0 owns the bus.
In that state `ATCSM1` returns `BUS BUSY`.

| Function | Commands |
| --- | --- |
| Protocol and bitrate | `STP`, `STPO`, `STPR`, `STPRS`, `STPBR`, `STPBRR` |
| Send and address | `STPX`, `STCAF` |
| ISO-TP flow-control pairs | `STCFCPA`, `STCFCPC` |
| Segmentation and assembly | `STCSEGT0`, `STCSEGT1`, `STCSEGR0`, `STCSEGR1` |
| Timing | `STCSTM`, `STCTOR`, `STPTO`, `STPTOT`, `STPTRQ` |
| Monitoring | `STM`, `STMA`, `STCMM0` |
| Automatic filtering and reset | `STFA`, `STFAC` |
| Pass filters | `STFPA`, `STFPC` |
| Block filters | `STFBA`, `STFBC` |
| Flow-control filters | `STFFCA`, `STFFCC` |
| J1939 PGN filters | `STFPGA`, `STFPGC` |
| Periodic messages | `STPPMA`, `STPPMD`, `STPPMC` |
| Batching | `STBC0`, `STBC1`, `STBCOF` |
| Identity | `STI`, `STMFR`, `STSATI`, `STS@1` |

### Migrating ST commands

The following aliases now return `?`. Replace only the command name and keep
the same arguments. This applies to both WebSocket and TCP clients.

| Removed | Use |
| --- | --- |
| `STPRBR` | `STPBRR` |
| `STCAFCP` | `STCFCPA` |
| `STCCFCP` | `STCFCPC` |
| `STFCA` | `STFAC` |
| `STFAP` | `STFPA` |
| `STFCP` | `STFPC` |
| `STFAB` | `STFBA` |
| `STFCB` | `STFBC` |
| `STFAFC` | `STFFCA` |
| `STFCFC` | `STFFCC` |
| `STFCPG` | `STFPGC` |

## OTA

Use **Settings → Firmware** with `build/gcc/obd2_adapter.bin`.
For a native client, disable echo with ATE0 and send AT+OTABEGIN=size,"sha256".
Wait for OK and the prompt. For each block send AT+OTAWRITE=offset,length and
CR, wait for the bare >, then send exactly length binary bytes without CR or LF.
Wait for OK and the prompt before starting another block. Offsets start at zero.
The maximum block size is 4096 bytes and its receive deadline is 10 seconds.
After AT+OTACOMMIT succeeds, use AT+RST to reboot. AT+OTA? reports the running
and selected slots. The rollback-enabled bootloader requires confirmation after
the command service, HTTP/WS routes, Wi-Fi IPv4 and TCP listener are ready.
No client needs to connect for confirmation.

## Local checks

Install Node.js and npm before building. `tools/pack_web.sh` uses npm to
install html-minifier-terser in the build directory and Node's built-in
zlib to precompress the home page. The first
build needs access to the npm registry unless the packages are cached.
Run `make build` or its alias `make dual-can-build` for the same firmware.
Run `make test-dhcp` to check the AP's DHCP option filter on the host.
Run `make test-buses` for profile validation, simulated NVS and board startup,
port selection, CAN ownership, LIN parsing and RMT pulse round trips.
Run `make test-identity` for identity replies with simulated NVS and session overrides.
Run `make check` for the host tests, firmware build and static analysis. On a
previously configured build directory, regenerate the cached sdkconfig from
the current defaults to enable HTTPD WebSocket and the pre-handshake callback.
Run `make test-web` for the host frame tests and the browser test with a loopback
WebSocket server. The test covers the static gzip and installed app renderer
using Node.js, Playwright and local Chrome.
To also test the React bundle, session handoff and client recovery,
run `SETTINGS_BUNDLE=../obd2-adapter-settings/dist/settings.js make test-web` after building Settings.
