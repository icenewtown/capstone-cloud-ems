#!/usr/bin/env bash
set -euo pipefail

[[ $# -eq 2 ]] || { echo "Usage: sudo $0 <username> <device-id>" >&2; exit 2; }
[[ ${EUID} -eq 0 ]] || { echo "Run as root." >&2; exit 1; }

username=$1
device_id=$2
[[ $device_id =~ ^[a-zA-Z0-9_-]+$ ]] || { echo "Invalid device ID." >&2; exit 1; }

home_dir=$(getent passwd "$username" | cut -d: -f6)
uid=$(id -u "$username")
primary_group=$(id -gn "$username")
runtime_dir="/run/user/$uid"
repo_runtime="$home_dir/apps/cloud-ems/deploy/runtime"
secret_dir=/root/capstone-cloud-ems-credentials
password_file="$repo_runtime/passwords"
tls_dir="$repo_runtime/tls"

[[ -d $runtime_dir && -d $tls_dir ]] || { echo "Rootless Docker or TLS files missing." >&2; exit 1; }
[[ ! -e $secret_dir && ! -e $password_file ]] || {
  echo "Broker credentials already exist; refusing to overwrite them." >&2
  exit 1
}

subuid_start=$(awk -F: -v user="$username" '$1 == user { print $2; exit }' /etc/subuid)
[[ $subuid_start =~ ^[0-9]+$ ]] || { echo "No subordinate UID mapping found." >&2; exit 1; }
mapped_mosquitto_uid=$((subuid_start + 1882))

docker_as_user() {
  runuser -u "$username" -- env HOME="$home_dir" XDG_RUNTIME_DIR="$runtime_dir" \
    docker --context rootless "$@"
}

uid_map=$(docker_as_user run --rm --user 1883:1883 --entrypoint cat \
  eclipse-mosquitto:2.0 /proc/self/uid_map)
map_start=$(awk '$1 == 1 { print $2; exit }' <<< "$uid_map")
[[ $map_start == "$subuid_start" ]] || {
  echo "Container UID mapping differs from expected; refusing to set file ACLs." >&2
  exit 1
}

install -d -m 0700 "$secret_dir"
umask 077
openssl rand -hex 24 > "$secret_dir/ems.password"
openssl rand -hex 24 > "$secret_dir/$device_id.password"

temporary_file=$(mktemp "$runtime_dir/capstone-passwords.XXXXXX")
trap 'rm -f "$temporary_file"' EXIT
printf 'ems:%s\n%s:%s\n' \
  "$(cat "$secret_dir/ems.password")" "$device_id" \
  "$(cat "$secret_dir/$device_id.password")" > "$temporary_file"
chown "$username:$primary_group" "$temporary_file"

docker_as_user run --rm --user 0:0 \
  --mount "type=bind,src=$temporary_file,dst=/tmp/passwords" \
  --entrypoint mosquitto_passwd eclipse-mosquitto:2.0 -U /tmp/passwords

install -m 0600 -o "$username" -g "$primary_group" "$temporary_file" "$password_file"
setfacl -m "u:$mapped_mosquitto_uid:r" "$password_file" \
  "$tls_dir/privkey.pem" "$tls_dir/fullchain.pem"
setfacl -m "u:$mapped_mosquitto_uid:--x" "$home_dir" \
  "$home_dir/apps" "$tls_dir"

echo "Broker users created: ems, $device_id"
echo "Plaintext passwords are stored under $secret_dir for the infrastructure owner."
echo "Hashed password database and TLS key are accessible to container UID 1883 only."
