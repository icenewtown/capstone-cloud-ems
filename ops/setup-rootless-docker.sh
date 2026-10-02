#!/usr/bin/env bash
set -euo pipefail

[[ $# -eq 1 ]] || { echo "Usage: sudo $0 <username>" >&2; exit 2; }
[[ ${EUID} -eq 0 ]] || { echo "Run as root." >&2; exit 1; }

username=$1
uid=$(id -u "$username")
home_dir=$(getent passwd "$username" | cut -d: -f6)
runtime_dir="/run/user/$uid"

if id -nG "$username" | tr ' ' '\n' | grep -qx docker; then
  echo "Refusing: $username is a member of the host docker group." >&2
  exit 1
fi

loginctl enable-linger "$username"
systemctl start "user@$uid.service"

runuser -u "$username" -- env \
  HOME="$home_dir" \
  XDG_RUNTIME_DIR="$runtime_dir" \
  DBUS_SESSION_BUS_ADDRESS="unix:path=$runtime_dir/bus" \
  dockerd-rootless-setuptool.sh install --force

runuser -u "$username" -- env \
  HOME="$home_dir" \
  XDG_RUNTIME_DIR="$runtime_dir" \
  DBUS_SESSION_BUS_ADDRESS="unix:path=$runtime_dir/bus" \
  docker --context rootless info --format '{{json .SecurityOptions}}'
