# CAPSTONE Dashboard v1

Blue real-time DC microgrid dashboard for the CAPSTONE project. The public UI is
read-only; a separate operator login exposes commands for **one** mapped
STM32–ESP32 pair (`esp32-002`). The three-node EMS simulation is on its own page
and is always marked synthetic.

The header offers Chinese and English. The choice is saved in browser local
storage and applies to the live view, EMS simulation, operator view, chart
labels, and known API status/reason codes. Unknown device reason codes remain
visible verbatim for diagnosis; switching languages never changes MQTT or
control payloads.

## Evidence and release state (2026-11-28)

The dashboard is deployed as a private server preview on loopback port 18080.
Its MQTT observer uses a dedicated account, the project CA, and verified Broker
IP identity. The Experiments tab presents reviewed,
archived physical measurements independently of live telemetry and simulation.
The 27 November Solar comparison has five points, four independent MQTT frames
per point, maximum voltage error 115.25 mV and maximum relative error 0.604%.
Faults were zero and the power stage was locked in all selected test frames.
The complete Stage 1 gate, protected 3S Buck charging, and actual STM32 command
execution remain outstanding. Keep
`DASHBOARD_CONTROLS_ENABLED=false` and `MQTT_COMMANDS_ENABLED=false` until the
hardware acceptance gate below is complete. No BMS or verified cell model has
been provided yet, so do not connect a 3S pack for charging.

### Reviewed experiment archive

On 28 November the user also explicitly approved public display of device
connectivity, diagnostic Solar/battery voltages, currents, temperature, faults,
power-lock state and update times. `/api/public/diagnostics` is a read-only
projection of MQTT status, polled every five seconds. Cached, stale, simulated,
or disconnected data cannot appear as current physical measurements. A fresh
fault remains visible when measurements are invalid. The projection never
feeds validated telemetry or command readiness.

`DASHBOARD_MQTT_READ_ONLY=true` blocks client publications. Keep server controls
disabled. The observer has explicit read grants for status/telemetry/ack on
esp32-001/002/003, with no real-device command grants. Existing global Broker
username patterns also grant each account its own username namespace; these
patterns remain unchanged and the observer is not a physical node identity.
Credentials remain in server-only ignored configuration. The server-root helper
`tools/configure_readonly_mqtt.py` backs up authentication/configuration files,
adds the observer in place, reloads Mosquitto, and installs the public CA file.

The user separately authorized a public, read-only experiment archive on
27 November 2026 for access over mobile data. It uses the isolated
`src/public-main.jsx` entry point, built with
`npx vite build --config vite.public.config.js` into `frontend/dist-public/`.
Copy the reviewed `app/data/experiments.json` into that output directory.
Nginx serves these static files using `deploy/experiments-http.conf`; only
`GET`/`HEAD`, the static `/api/public/experiments` archive and the explicitly
approved diagnostic projection are served. Other `/api/*` paths return 404.
This site has no login or device control component. Host firewall
and cloud security-group reachability must be checked before giving a mobile
access URL. The private dashboard release gates below continue to apply to
publishing live telemetry and device control.

Open `/#experiments` for the dated comparison, error charts, test conditions,
remaining checks, and JSON/CSV downloads. The public read-only endpoint is
`/api/public/experiments`. Archived results never populate the live topology,
history database, command readiness, or the EMS simulation.

The packaged data lives in `dashboard/app/data/experiments.json`. Reproduce it
from the CAPSTONE experiment evidence using the project Conda environment:

```powershell
python dashboard/tools/export_stage1_results.py <CAPSTONE>/logbook/stage1_20261127/esp32_mqtt_restore
```

The exporter checks the reviewed comparison and shutdown records and records
SHA-256 hashes of its evidence inputs. The DMM readings were supplied manually;
meter model and calibration status are unregistered. This is a high-range
consistency check, with no claim of completed charging or absolute calibration.

## Local development

Create the project's Conda environment and run the backend:

```powershell
cd dashboard
conda env create -f environment.yml
conda run -n capstone-dashboard python -m unittest discover -s tests -v
conda run -n capstone-dashboard uvicorn app.main:app --host 127.0.0.1 --port 8000
```

From `dashboard/frontend`, run `npm ci` and `npm run build` to serve the static
UI through the backend. `npm run dev` starts Vite with `/api` and `/health`
proxied to port 8000. On a cloud-synced Windows drive, npm unpacking may fail;
build in a local temporary checkout and copy `package-lock.json` and `dist/`
back for local preview. The container build installs dependencies from the
lock file directly inside its build stage.

The runtime `.env` is copied from `.env.example`, kept outside Git, and loaded
into the process/container environment. Use a random session secret of at least
32 characters. For local HTTP testing set `DASHBOARD_SECURE_COOKIE=false`;
production HTTPS must use `true`. Create an operator after the private Compose
volume exists:

```sh
docker compose -p capstone_dashboard_staging -f dashboard/compose.private.yaml run --rm dashboard \
  python create_operator.py operator /app/runtime/operators.json
```

The password is entered without echo and stored as a scrypt hash in the private
runtime volume. Sessions last eight hours and use HttpOnly, SameSite=Strict
cookies plus Origin and CSRF checks. Login allows five failures per username/IP
in 15 minutes. Use a reverse proxy only after the release gate.

## Data contract and semantics

The dashboard subscribes to `capstone/v1/<device_id>/{status,telemetry,ack}` and
publishes only to `capstone/v1/esp32-002/command`, QoS 1 without retain. Give
it a **separate** MQTT account with only those ACL rights. The existing EMS
account remains command-disabled. The browser never receives MQTT credentials.

Public measurements require a fresh, non-retained, real-mode status with a
fresh STM32 UART link and zero STM32 fault mask. Telemetry must match the status
`boot_id`, set `simulated:false`, `measurement_validated:true`, and
`measurement_source:"stm32"`. Only the names in `validated_fields` are exposed;
supported names are `vbus_v`, `vsolar_v`, `vbat_v`, `ibat_a`, `idcdc_a`, and
`battery_temp_c`. SOC, PV input power, load power, and efficiency are never
presented as board measurements by this version. The board has no dedicated PV
input current sensor. The history API samples at most 1,200 points evenly from
the requested interval and excludes data from another boot or an active fault.

Example future **contract**, not an observed device message:

```json
{"schema_version":1,"device_id":"esp32-002","sequence":13,"timestamp_utc":"2026-11-25T08:00:00Z","boot_id":"boot-1","simulated":false,"measurement_validated":true,"measurement_source":"stm32","validated_fields":["vbat_v","ibat_a"],"vbat_v":11.4,"ibat_a":0.3}
```

Operator CHARGE requests need fresh verified battery voltage/current, fresh
real status, explicit hardware readiness, power stage armed and zero faults.
STOP bypasses the board-readiness gate once server controls are enabled, so an
operator can request shutdown during a fault. The STM32 must independently
enforce limits, stale-data rejection, command expiry, duplicate IDs, faults and
local timeout/STOP; this web service is supervisory only. Command states are
`queued`, `published`, `publish_unknown`, `accepted`, `rejected`, `applied`,
`verified_output`, `publish_failed`, `timed_out`, or `output_unverified`.
`published` means Broker QoS 1 accepted the message, never that charging began.
If PUBACK times out, `publish_unknown` records that delivery is uncertain;
another CHARGE request stays blocked until a later STOP has STM32 execution
feedback and verified zero output. An `accepted`/`applied` transition
requires a fresh `source:"stm32"`, `simulated:false` ACK for the same command,
device and boot. `verified_output` additionally needs a newer individually
validated battery-side power measurement. The present ESP32 firmware does not
yet produce this full contract; the operator gate therefore stays closed.

`GET /api/public/snapshot`, `/history`, `/stream` and `/simulation` are public.
`/api/session`, `/api/operator/*`, and command submission require login. The
simulation is read from `cloud_ems_python/ems_24h_log.csv` and never feeds
the live control gate.

## Private server staging

The Compose file publishes only `127.0.0.1:18080`; it does not open a public
port or alter Home Assistant or the owner-managed Broker. Build as the
non-privileged rootless Docker owner from the repository root:

```sh
cp dashboard/.env.example dashboard/.env
# edit the ignored .env; keep controls disabled
docker compose -p capstone_dashboard_staging -f dashboard/compose.private.yaml config
docker compose -p capstone_dashboard_staging -f dashboard/compose.private.yaml up -d --build
curl -fsS http://127.0.0.1:18080/health
```

On a small ECS, build the verified frontend on a development machine, transfer
only `frontend/dist/` into the private staging checkout, then use the
Python-only `Dockerfile.prebuilt` to avoid running Vite on the server:

```sh
docker compose -p capstone_dashboard_staging -f dashboard/compose.private.yaml \
  -f dashboard/compose.private.prebuilt.yaml build
docker compose -p capstone_dashboard_staging -f dashboard/compose.private.yaml \
  -f dashboard/compose.private.prebuilt.yaml up -d --no-build
```

The static files must correspond to the same Git revision as the backend.
They are ignored by Git and are never a source of verified live telemetry.

For private review, use an SSH local port forward to `127.0.0.1:18080`. There
is no need to open 18080 in the cloud firewall. The container has a read-only
filesystem, a small writable runtime volume, no capabilities, and one Uvicorn
worker. SQLite retains 30 days by default.

**Server MQTT connection is a separate gate.** The existing Broker certificate
is for the public IP, while the ECS reportedly cannot reach its own public IP.
Connecting to loopback with the current certificate would fail hostname
validation. Resolve this with the infrastructure owner using a reachable
endpoint covered by a trusted Broker certificate, then test TLS and a
least-privilege dashboard account. Do not disable TLS hostname checks.

## Public HTTPS release gate

Before exposing the UI, collect: actual STM32 reject and apply ACKs through
the ESP32/MQTT path; telemetry field calibration and current direction; stale,
bad-frame, duplicate, disconnect and fault outcomes; a specified 3S cell and
matching BMS/fuse; and a low-power Buck charge/STOP record with per-cell voltage,
pack current and temperature. Keep three-node automatic EMS dispatch disabled.

Once accepted, confirm the ECS public IP is stable, add only ports 80/443 in
the host/cloud firewall, and have the owner install the reviewed
`nginx-ip.example.conf` with `PUBLIC_IP` substituted. IP certificates are
available from Let's Encrypt using Certbot 5.4+ `--webroot --ip-address` with
the `shortlived` profile. They expire in 160 hours, so automated renewal and a
web-server reload must be proven before release. Test staging issuance first,
then production issuance and external HTTPS. Relevant official guidance:
[Let's Encrypt IP GA](https://letsencrypt.org/2026/01/15/6day-and-ip-general-availability)
and [Certbot IP instructions](https://letsencrypt.org/2026/03/11/shorter-certs-certbot).

Only after the physical control gate passes should the owner set a measured
`DASHBOARD_MAX_CHARGE_W` and change `DASHBOARD_CONTROLS_ENABLED=true`.
The dashboard remains limited to the single mapped device; three-node
simulation has no command path.
