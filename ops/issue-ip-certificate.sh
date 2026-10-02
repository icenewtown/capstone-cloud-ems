#!/usr/bin/env bash
set -euo pipefail

[[ $# -eq 3 ]] || {
  echo "Usage: sudo $0 <public-ip> <username> <runtime-tls-directory>" >&2
  exit 2
}
[[ ${EUID} -eq 0 ]] || { echo "Run as root." >&2; exit 1; }

public_ip=$1
username=$2
tls_dir=$3
home_dir=$(getent passwd "$username" | cut -d: -f6)
primary_group=$(id -gn "$username")
ca_dir=/root/capstone-cloud-ems-ca

IFS=. read -r octet1 octet2 octet3 octet4 extra <<< "$public_ip"
[[ -z ${extra:-} ]] || { echo "Expected an IPv4 address." >&2; exit 1; }
for octet in "$octet1" "$octet2" "$octet3" "$octet4"; do
  [[ $octet =~ ^(0|[1-9][0-9]{0,2})$ ]] || { echo "Invalid IPv4 address." >&2; exit 1; }
  (( 10#$octet <= 255 )) || { echo "Invalid IPv4 address." >&2; exit 1; }
done
[[ $tls_dir == "$home_dir/"* ]] || { echo "TLS directory must be under the account home." >&2; exit 1; }
[[ ! -e $ca_dir && ! -e $tls_dir/privkey.pem ]] || {
  echo "A CA or server key already exists; refusing to overwrite it." >&2
  exit 1
}

install -d -m 0700 "$ca_dir"
install -d -m 0700 -o "$username" -g "$primary_group" "$tls_dir"
umask 077

openssl req -x509 -newkey rsa:3072 -sha256 -nodes -days 3650 \
  -subj '/CN=CAPSTONE Cloud EMS CA' \
  -addext 'basicConstraints=critical,CA:TRUE' \
  -addext 'keyUsage=critical,keyCertSign,cRLSign' \
  -keyout "$ca_dir/ca.key" -out "$ca_dir/ca.crt"

openssl req -new -newkey rsa:2048 -sha256 -nodes \
  -subj "/CN=$public_ip" \
  -keyout "$tls_dir/privkey.pem" -out "$ca_dir/server.csr"

cat > "$ca_dir/server.ext" <<EOF
basicConstraints=critical,CA:FALSE
keyUsage=critical,digitalSignature,keyEncipherment
extendedKeyUsage=serverAuth
subjectAltName=IP:$public_ip
EOF

openssl x509 -req -sha256 -days 365 \
  -in "$ca_dir/server.csr" -CA "$ca_dir/ca.crt" -CAkey "$ca_dir/ca.key" \
  -CAcreateserial -extfile "$ca_dir/server.ext" -out "$tls_dir/server.crt"
cat "$tls_dir/server.crt" "$ca_dir/ca.crt" > "$tls_dir/fullchain.pem"
install -m 0644 "$ca_dir/ca.crt" "$tls_dir/ca.crt"
chown "$username:$primary_group" "$tls_dir/privkey.pem" "$tls_dir/server.crt" \
  "$tls_dir/fullchain.pem" "$tls_dir/ca.crt"

openssl verify -CAfile "$ca_dir/ca.crt" "$tls_dir/server.crt"
openssl x509 -in "$tls_dir/server.crt" -noout -ext subjectAltName
echo "CA private key: $ca_dir/ca.key (root only)"
echo "Distribute $tls_dir/ca.crt to the ESP32 team."
