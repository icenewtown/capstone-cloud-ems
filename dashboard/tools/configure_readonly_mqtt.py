"""Server-root provisioning for the dashboard observer. Never prints credentials."""

from datetime import datetime, timezone
import json
import os
from pathlib import Path
import pwd
import secrets
import shutil
import subprocess


USERNAME = "capstone-dashboard-readonly"
BROKER = "capstone-mqtt-mqtt-1"
ROOT = Path("/home/emsdev/apps/capstone-dashboard-staging/dashboard")
RUNTIME = Path("/srv/capstone-mqtt/runtime")
ACL = Path("/srv/capstone-mqtt/mosquitto/acl")
SECRET = Path("/root/capstone-cloud-ems-credentials/capstone-dashboard-readonly.password")


def command(args, **kwargs):
    result = subprocess.run(args, capture_output=True, **kwargs)
    if result.returncode:
        raise RuntimeError(f"Administrative command failed (exit {result.returncode})")
    return result.stdout


def append_preserving_prefix(path, suffix):
    before = path.read_bytes()
    with path.open("ab") as handle:
        handle.write((b"" if before.endswith(b"\n") else b"\n") + suffix)
    if not path.read_bytes().startswith(before):
        raise RuntimeError("Existing authentication content changed")


def main():
    if os.geteuid() != 0:
        raise SystemExit("Run on the deployment server as root")
    backup = SECRET.parent / ("dashboard-mqtt-backup-" + datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%SZ"))
    backup.mkdir(parents=True, mode=0o700)
    for path in [RUNTIME / "passwords", ACL, ROOT / ".env"]:
        shutil.copy2(path, backup / path.name)
        (backup / path.name).chmod(0o600)
    usernames = [line.partition(b":")[0] for line in (RUNTIME / "passwords").read_bytes().splitlines()]
    if USERNAME.encode() not in usernames:
        if SECRET.exists():
            password = SECRET.read_text().strip()
        else:
            password = secrets.token_urlsafe(36)
            SECRET.write_text(password + "\n")
            SECRET.chmod(0o600)
        temporary = "/tmp/capstone-dashboard-readonly-passwords"
        command(["docker", "exec", "-i", BROKER, "mosquitto_passwd", "-c", temporary, USERNAME],
                input=(password + "\n" + password + "\n").encode())
        hashed = command(["docker", "exec", BROKER, "cat", temporary])
        if len(hashed.splitlines()) != 1 or not hashed.startswith(USERNAME.encode() + b":"):
            raise RuntimeError("Unexpected password tool output")
        append_preserving_prefix(RUNTIME / "passwords", hashed)
    elif not SECRET.is_file():
        raise RuntimeError("Observer account exists without its managed credential; refusing to reset it")
    else:
        password = SECRET.read_text().strip()
    topics = [f"capstone/v1/esp32-00{i}/{kind}" for i in (1, 2, 3) for kind in ("status", "telemetry", "ack")]
    stanza = "\n# Dashboard observer: no writes to registered device topics.\nuser " + USERNAME + "\n"
    stanza += "".join(f"topic read {topic}\n" for topic in topics)
    if f"user {USERNAME}" not in ACL.read_text().splitlines():
        append_preserving_prefix(ACL, stanza.encode())
    # Mosquitto reloads these bind-mounted files in place; do not replace inodes.
    command(["docker", "kill", "--signal=HUP", BROKER])
    target = ROOT / ".env"
    values = {
        "DASHBOARD_MQTT_HOST": "120.55.184.134", "DASHBOARD_MQTT_PORT": "8883",
        "DASHBOARD_MQTT_USERNAME": USERNAME, "DASHBOARD_MQTT_PASSWORD": password,
        "DASHBOARD_MQTT_READ_ONLY": "true", "DASHBOARD_CONTROLS_ENABLED": "false",
        "DASHBOARD_MAX_CHARGE_W": "0",
    }
    lines = [line for line in target.read_text().splitlines() if line.partition("=")[0] not in values]
    target.write_text("\n".join(lines + [f"{key}={value}" for key, value in values.items()]) + "\n")
    target.chmod(0o600)
    owner = pwd.getpwnam("emsdev")
    os.chown(target, owner.pw_uid, owner.pw_gid)
    ca = ROOT / "ca" / "ca.crt"
    ca.parent.mkdir(exist_ok=True)
    shutil.copyfile(RUNTIME / "tls" / "ca.crt", ca)
    ca.chmod(0o644)
    os.chown(ca, owner.pw_uid, owner.pw_gid)
    print(json.dumps({"observer": USERNAME, "read_topics": topics,
                      "registered_device_command_grants": False, "client_publish_disabled": True,
                      "backup_directory": str(backup), "credentials_printed": False}))


if __name__ == "__main__":
    main()
