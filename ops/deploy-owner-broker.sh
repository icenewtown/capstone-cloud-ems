#!/usr/bin/env bash
set -euo pipefail

[[ $# -eq 1 ]] || { echo "Usage: sudo $0 <source-repository-directory>" >&2; exit 2; }
[[ ${EUID} -eq 0 ]] || { echo "Run as root." >&2; exit 1; }

source_dir=$1
target_dir=/srv/capstone-mqtt
[[ -d $source_dir/deploy/runtime/tls ]] || { echo "Source TLS files missing." >&2; exit 1; }
[[ -f $source_dir/deploy/runtime/passwords ]] || { echo "Source password file missing." >&2; exit 1; }
[[ ! -e $target_dir ]] || { echo "Owner broker directory exists; refusing to overwrite." >&2; exit 1; }

install -d -m 0750 "$target_dir"
install -d -m 0755 "$target_dir/mosquitto"
install -d -m 0750 "$target_dir/runtime"
install -d -m 0700 "$target_dir/runtime/tls"

install -m 0644 "$source_dir/deploy/compose.yaml" "$target_dir/compose.yaml"
install -m 0644 "$source_dir/deploy/mosquitto/mosquitto.conf" \
  "$target_dir/mosquitto/mosquitto.conf"
install -m 0600 -o 1883 -g 1883 "$source_dir/deploy/mosquitto/acl" \
  "$target_dir/mosquitto/acl"
install -m 0600 -o 1883 -g 1883 "$source_dir/deploy/runtime/passwords" \
  "$target_dir/runtime/passwords"
install -m 0600 "$source_dir/deploy/runtime/tls/privkey.pem" \
  "$target_dir/runtime/tls/privkey.pem"
install -m 0644 "$source_dir/deploy/runtime/tls/fullchain.pem" \
  "$target_dir/runtime/tls/fullchain.pem"
install -m 0644 "$source_dir/deploy/runtime/tls/ca.crt" \
  "$target_dir/runtime/tls/ca.crt"

# The broker runs as UID 1883 in the owner-managed Docker container.
setfacl -m u:1883:--x "$target_dir" "$target_dir/runtime" "$target_dir/runtime/tls"
setfacl -m u:1883:r "$target_dir/runtime/tls/privkey.pem"

docker compose -p capstone-mqtt -f "$target_dir/compose.yaml" config -q
docker compose -p capstone-mqtt -f "$target_dir/compose.yaml" up -d --pull never
docker compose -p capstone-mqtt -f "$target_dir/compose.yaml" ps
