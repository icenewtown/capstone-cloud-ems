#!/usr/bin/env bash
set -euo pipefail

[[ $# -eq 1 ]] || { echo "Usage: sudo $0 <username>" >&2; exit 2; }
[[ ${EUID} -eq 0 ]] || { echo "Run as root." >&2; exit 1; }

username=$1
home_dir=$(getent passwd "$username" | cut -d: -f6)
primary_group=$(id -gn "$username")
ssh_dir="$home_dir/.ssh"
repo_dir="$home_dir/apps/cloud-ems"
deploy_key="$ssh_dir/github_capstone_cloud_ems"
expected_fingerprint='SHA256:+DiY3wvvV6TuJJhbpZisF/zLDA0zPMSvHdkr4UvCOqU'

[[ -f $deploy_key ]] || { echo "Deploy key missing." >&2; exit 1; }
[[ ! -e $repo_dir ]] || { echo "Repository directory already exists." >&2; exit 1; }

hostkey_tmp=$(mktemp)
trap 'rm -f "$hostkey_tmp"' EXIT
ssh-keyscan -T 10 -t ed25519 github.com 2>/dev/null > "$hostkey_tmp"
actual_fingerprint=$(ssh-keygen -lf "$hostkey_tmp" -E sha256 | awk '{print $2}')
[[ $actual_fingerprint == "$expected_fingerprint" ]] || {
  echo "GitHub SSH host key fingerprint mismatch; refusing to clone." >&2
  exit 1
}

install -m 0644 -o "$username" -g "$primary_group" "$hostkey_tmp" "$ssh_dir/known_hosts"
cat > "$ssh_dir/config" <<EOF
Host github.com
  HostName github.com
  User git
  IdentityFile $deploy_key
  IdentitiesOnly yes
  StrictHostKeyChecking yes
EOF
chown "$username:$primary_group" "$ssh_dir/config"
chmod 0600 "$ssh_dir/config"

runuser -u "$username" -- git clone --branch main \
  git@github.com:icenewtown/capstone-cloud-ems.git "$repo_dir"
runuser -u "$username" -- git -C "$repo_dir" rev-parse --short HEAD
