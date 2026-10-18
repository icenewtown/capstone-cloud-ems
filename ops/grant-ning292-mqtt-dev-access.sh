#!/usr/bin/env bash
set -Eeuo pipefail

[[ ${EUID} -eq 0 ]] || { echo 'Run as root.' >&2; exit 1; }

broker=capstone-mqtt-mqtt-1
broker_dir=/srv/capstone-mqtt
acl=$broker_dir/mosquitto/acl
passwords=$broker_dir/runtime/passwords
ca=$broker_dir/runtime/tls/ca.crt
secret_dir=/root/capstone-cloud-ems-credentials
secret=$secret_dir/emsdev-ning292.password
team_dir=/home/ning292/.config/cloud-ems
team_config=$team_dir/mqtt-dev.env
dev_user=emsdev-ning292

[[ $(docker inspect -f '{{.State.Running}}' "$broker") == true ]] || {
  echo 'Broker is not running.' >&2; exit 1;
}
[[ -f $acl && -f $passwords && -f $ca && -d $secret_dir ]] || {
  echo 'Broker files are missing.' >&2; exit 1;
}
[[ ! -e $secret && ! -e $team_config ]] || {
  echo 'Development credential already exists; refusing to replace it.' >&2; exit 1;
}
if grep -q "^user $dev_user$" "$acl" || grep -q "^$dev_user:" "$passwords"; then
  echo 'Development account already exists; refusing to duplicate it.' >&2
  exit 1
fi

backup_root=/root/capstone-mqtt-backups
install -d -m 0700 "$backup_root"
backup=$(mktemp -d "$backup_root/ning292-dev-XXXXXXXX")
chmod 0700 "$backup"
cp -p "$acl" "$backup/acl"
cp -p "$passwords" "$backup/passwords"
temporary=$(mktemp "$backup/new-user-XXXXXXXX")
chmod 0600 "$temporary"
changed=0

finish() {
  status=$?
  trap - EXIT
  if [[ $status != 0 ]]; then
    if [[ $changed == 1 ]]; then
      cat "$backup/acl" > "$acl"
      cat "$backup/passwords" > "$passwords"
      docker kill --signal=HUP "$broker" >/dev/null || true
    fi
    rm -f "$secret" "$team_config"
    echo "Provisioning failed; original ACL and password file restored from $backup" >&2
  fi
  rm -f "$temporary"
  exit "$status"
}
trap finish EXIT

umask 077
openssl rand -hex 24 > "$secret"
printf '%s:%s\n' "$dev_user" "$(cat "$secret")" > "$temporary"
docker run --rm --user 0:0 \
  --mount "type=bind,src=$temporary,dst=/tmp/passwords" \
  --entrypoint mosquitto_passwd eclipse-mosquitto:2.0 -U /tmp/passwords
[[ $(cut -d: -f1 "$temporary") == "$dev_user" ]] || {
  echo 'Password hashing failed.' >&2; exit 1;
}

changed=1
cat "$temporary" >> "$passwords"
cat >> "$acl" <<'ACL'

# Development account: read live data and use isolated test topics only.
user emsdev-ning292
topic read capstone/v1/+/telemetry
topic read capstone/v1/+/ack
topic read capstone/v1/+/status
topic readwrite capstone/v1/dev-ning292/#
topic readwrite capstone/dev/ning292/#
ACL

docker kill --signal=HUP "$broker" >/dev/null
[[ $(docker inspect -f '{{.State.Running}}' "$broker") == true ]] || {
  echo 'Broker stopped after reload.' >&2; exit 1;
}

install -d -o ning292 -g ning292 -m 0700 /home/ning292/.config "$team_dir"
install -o ning292 -g ning292 -m 0644 "$ca" "$team_dir/ca.crt"
{
  printf 'MQTT_HOST=120.55.184.134\n'
  printf 'MQTT_PORT=8883\n'
  printf 'MQTT_USERNAME=%s\n' "$dev_user"
  printf 'MQTT_PASSWORD=%s\n' "$(cat "$secret")"
  printf 'MQTT_TLS_CA_FILE=%s\n' "$team_dir/ca.crt"
  printf 'MQTT_TEST_TOPIC=capstone/v1/dev-ning292/#\n'
  printf 'MQTT_SCRATCH_TOPIC=capstone/dev/ning292/#\n'
} > "$temporary"
install -o ning292 -g ning292 -m 0600 "$temporary" "$team_config"
rm -f "$temporary"
echo "Provisioned $dev_user; backup: $backup; teammate config: $team_config"
