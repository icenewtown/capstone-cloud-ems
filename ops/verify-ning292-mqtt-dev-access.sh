#!/usr/bin/env bash
set -euo pipefail

[[ ${EUID} -eq 0 ]] || { echo 'Run as root.' >&2; exit 1; }

ca=/srv/capstone-mqtt/runtime/tls/ca.crt
password_file=/root/capstone-cloud-ems-credentials/emsdev-ning292.password
password=$(cat "$password_file")
topic="capstone/dev/ning292/access-probe-$$"
temporary=$(mktemp -d)
trap 'rm -rf "$temporary"' EXIT

client() {
  local program=$1
  shift
  docker run --rm --network host \
    --mount "type=bind,src=$ca,dst=/ca.crt,readonly" \
    --entrypoint "$program" eclipse-mosquitto:2.0 \
    -h 127.0.0.1 -p 8883 --cafile /ca.crt --insecure \
    -u emsdev-ning292 -P "$password" "$@"
}

client mosquitto_sub -t "$topic" -C 1 -W 8 > "$temporary/received" \
  2> "$temporary/sub-error" &
subscriber=$!
sleep 2
client mosquitto_pub -V mqttv5 -q 1 -t "$topic" -m dev-probe
wait "$subscriber"
[[ $(cat "$temporary/received") == dev-probe ]] || {
  cat "$temporary/sub-error" >&2
  echo 'Development topic delivery failed.' >&2
  exit 1
}
echo 'PASS: development topic publish and subscribe'

set +e
client mosquitto_sub -d -t 'capstone/v1/+/telemetry' -C 1 -W 2 \
  > "$temporary/live-read" 2>&1
read_status=$?
set -e
[[ $read_status == 0 || $read_status == 27 ]] || {
  cat "$temporary/live-read" >&2
  echo "Unexpected production subscription exit: $read_status" >&2
  exit 1
}
grep -q 'received CONNACK (0)' "$temporary/live-read"
grep -q 'received SUBACK' "$temporary/live-read"
echo 'PASS: production telemetry subscription accepted (no message required)'

set +e
client mosquitto_pub -d -V mqttv5 -q 1 \
  -t "capstone/v1/not-a-real-device-$$/command" -m forbidden \
  > "$temporary/denied" 2>&1
publish_status=$?
set -e
if ! grep -Eqi 'not auth|RC: 135|Reason code: 135' "$temporary/denied"; then
  cat "$temporary/denied" >&2
  echo "FAIL: no MQTT authorization rejection observed (exit $publish_status)." >&2
  exit 1
fi
echo 'PASS: command publish outside development namespace denied'
