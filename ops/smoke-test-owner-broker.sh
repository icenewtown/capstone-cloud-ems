#!/usr/bin/env bash
set -euo pipefail

[[ ${EUID} -eq 0 ]] || { echo "Run as root on the ECS." >&2; exit 1; }

secret_dir=/root/capstone-cloud-ems-credentials
ca_file=/srv/capstone-mqtt/runtime/tls/ca.crt
ems_password=$(cat "$secret_dir/ems.password")
device_password=$(cat "$secret_dir/esp32-001.password")
temporary_dir=$(mktemp -d)
trap 'rm -rf "$temporary_dir"' EXIT

client() {
  local program=$1
  shift
  docker run --rm --network host \
    --mount "type=bind,src=$ca_file,dst=/ca.crt,readonly" \
    --entrypoint "$program" eclipse-mosquitto:2.0 \
    -h 127.0.0.1 -p 8883 --cafile /ca.crt --insecure "$@"
}

telemetry="broker-smoke-telemetry-$$"
client mosquitto_sub -u ems -P "$ems_password" \
  -t capstone/v1/esp32-001/telemetry -C 1 -W 10 \
  > "$temporary_dir/telemetry" 2> "$temporary_dir/sub-error" &
subscriber_pid=$!
sleep 2
client mosquitto_pub -u esp32-001 -P "$device_password" \
  -t capstone/v1/esp32-001/telemetry -q 1 -m "$telemetry"
wait "$subscriber_pid"
[[ $(cat "$temporary_dir/telemetry") == "$telemetry" ]] || {
  cat "$temporary_dir/sub-error" >&2
  echo "Telemetry delivery failed." >&2
  exit 1
}
echo "PASS device telemetry -> EMS"

command="broker-smoke-command-$$"
client mosquitto_sub -u esp32-001 -P "$device_password" \
  -t capstone/v1/esp32-001/command -C 1 -W 10 \
  > "$temporary_dir/command" 2> "$temporary_dir/sub-error" &
subscriber_pid=$!
sleep 2
client mosquitto_pub -u ems -P "$ems_password" \
  -t capstone/v1/esp32-001/command -q 1 -m "$command"
wait "$subscriber_pid"
[[ $(cat "$temporary_dir/command") == "$command" ]] || {
  cat "$temporary_dir/sub-error" >&2
  echo "Command delivery failed." >&2
  exit 1
}
echo "PASS EMS command -> device"

client mosquitto_sub -u esp32-001 -P "$device_password" \
  -t capstone/v1/esp32-001/command -C 1 -W 4 \
  > "$temporary_dir/denied-received" 2> "$temporary_dir/sub-error" &
subscriber_pid=$!
sleep 1
kill -0 "$subscriber_pid" 2>/dev/null || {
  echo "FAIL command subscriber did not start." >&2
  exit 1
}
client mosquitto_pub -u esp32-001 -P "$device_password" \
  -V mqttv5 -t capstone/v1/esp32-001/command -q 1 -m forbidden \
  > "$temporary_dir/denied" 2>&1 || true
wait "$subscriber_pid" || true
[[ ! -s $temporary_dir/denied-received ]] || {
  echo "FAIL device received its unauthorized command." >&2
  exit 1
}
echo "PASS device command publish denied"

if client mosquitto_pub -t capstone/v1/esp32-001/telemetry -m anonymous \
  > "$temporary_dir/anonymous" 2>&1; then
  echo "FAIL anonymous publish was allowed." >&2
  exit 1
fi
echo "PASS anonymous publish denied"
