#!/usr/bin/env bash
set -euo pipefail

[[ $# -eq 1 ]] || { echo "Usage: sudo $0 <username>" >&2; exit 2; }
[[ ${EUID} -eq 0 ]] || { echo "Run as root." >&2; exit 1; }

username=$1
home_dir=$(getent passwd "$username" | cut -d: -f6)
primary_group=$(id -gn "$username")
key_path="$home_dir/.ssh/github_capstone_cloud_ems"

[[ ! -e $key_path && ! -e $key_path.pub ]] || {
  echo "Deploy key already exists; refusing to replace it." >&2
  exit 1
}

install -d -m 0700 -o "$username" -g "$primary_group" "$home_dir/.ssh"
runuser -u "$username" -- ssh-keygen -q -t ed25519 -N '' \
  -C "capstone-cloud-ems ECS deploy key" -f "$key_path"

echo "Add the following public key to the GitHub repository as read-only:"
cat "$key_path.pub"
