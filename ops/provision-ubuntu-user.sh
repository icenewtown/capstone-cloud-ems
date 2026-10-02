#!/usr/bin/env bash
set -euo pipefail

usage() {
  echo "Usage: sudo $0 <username> <public-ssh-key-file>" >&2
  exit 2
}

[[ $# -eq 2 ]] || usage
[[ ${EUID} -eq 0 ]] || { echo "Run as root." >&2; exit 1; }

username=$1
public_key=$2

[[ $username =~ ^[a-z_][a-z0-9_-]{0,30}$ ]] || { echo "Invalid username." >&2; exit 1; }
[[ -f $public_key ]] || { echo "Public key file does not exist." >&2; exit 1; }
[[ $(wc -l < "$public_key") -eq 1 ]] || { echo "Provide exactly one public SSH key." >&2; exit 1; }
ssh-keygen -lf "$public_key" >/dev/null

if id "$username" >/dev/null 2>&1; then
  echo "Account already exists; refusing to change it." >&2
  exit 1
fi

. /etc/os-release
[[ $ID == ubuntu ]] || { echo "This script supports Ubuntu only." >&2; exit 1; }

command -v docker >/dev/null || { echo "Install Docker Engine first." >&2; exit 1; }
command -v dockerd-rootless-setuptool.sh >/dev/null || {
  echo "Install docker-ce-rootless-extras first." >&2
  exit 1
}

apt-get update
apt-get install -y uidmap dbus-user-session

useradd --create-home --shell /bin/bash --user-group "$username"
home_dir=$(getent passwd "$username" | cut -d: -f6)
primary_group=$(id -gn "$username")

install -d -m 0700 -o "$username" -g "$primary_group" "$home_dir/.ssh"
install -m 0600 -o "$username" -g "$primary_group" "$public_key" "$home_dir/.ssh/authorized_keys"
install -d -m 0750 -o "$username" -g "$primary_group" "$home_dir/apps"
loginctl enable-linger "$username"

if id -nG "$username" | tr ' ' '\n' | grep -qx docker; then
  echo "Unexpected docker-group membership; inspect this account before use." >&2
  exit 1
fi

echo "Created restricted SSH account: $username"
echo "Next: log in as $username, run 'dockerd-rootless-setuptool.sh install',"
echo "then verify that 'docker info' reports rootless mode before deploying."
