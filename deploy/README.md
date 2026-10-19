# Broker deployment handoff

## Current provisioning status (verified 2026-10-19)

- Private repository: `https://github.com/icenewtown/capstone-cloud-ems`.
- ECS: Ubuntu 26.04 at `120.55.184.134`; Home Assistant remains on the existing host Docker daemon.
- EMS developer account `emsdev` has no sudo and no membership in the host `docker` group. Its separate rootless Docker daemon is installed for EMS workloads.
- Mosquitto runs as a non-root container in the owner-managed host Docker daemon. Home Assistant uses the same daemon but is outside the delegated Broker command. `ning292` can operate only the root-owned `/usr/local/sbin/capstone-brokerctl` through the exact `/etc/sudoers.d/ning292-capstone-broker` rule; she is not in the host `docker` group and cannot use general sudo or the host Docker CLI. Compose, image, mounts and host port remain owner-managed.
- TLS with the public-IP SAN, username/password authentication, per-device ACLs, and port 8883 are configured. The local CA certificate is `deploy/ca.crt`; it is public material and is not a private key.
- ECS-side smoke tests pass for device telemetry to EMS, EMS command to device, device command-publish denial, and anonymous-publish denial.
- The security group was updated to allow TCP 8883 from `61.6.126.50/32` and `218.208.8.121/32`. Recheck from one of those actual source networks before claiming public reachability. The ECS itself cannot connect to its own public IP `120.55.184.134:8883`; loopback TLS verification succeeds with explicit `-verify_ip 120.55.184.134`.
- Teammate account `ning292` has a dedicated SSH login, rootless Docker daemon, and a writable checkout under `/home/ning292/apps/cloud-ems`. The checkout was clean at `88b8829` during the 2026-10-19 delegation test. Her only sudo permission is the fixed Broker management command. The existing CA private key is copied to her 0700 private directory as a 0600 file; the original remains under `/root`. No CA rotation occurred.
- The broker now has a separate `emsdev-ning292` MQTT account: it can read existing telemetry/ack/status and read/write `capstone/v1/dev-ning292/#` and `capstone/dev/ning292/#`, but cannot publish commands to other device topics. Its private credential is in `/home/ning292/.config/cloud-ems/mqtt-dev.env` (mode 0600), and the public CA is in the same directory. `ops/grant-ning292-mqtt-dev-access.sh` retains a root-only backup and reloads ACL/password data without restarting Home Assistant. The positive test-topic and negative command-permission checks passed.
- Delegated acceptance passed: status, a no-op test configuration publish, restart, MQTT account add/remove, invalid configuration rejection with unchanged live file, and TLS. Home Assistant remained running. Root transaction backups are under `/root/capstone-mqtt-admin-backups`. Positive server-certificate replacement and CA rotation were not performed. See [BROKER_ADMIN_HANDOFF.md](BROKER_ADMIN_HANDOFF.md) for the exact commands, scope, certificate procedure and CA-rotation gate.
- Confirm `ning292` has GitHub write access before she pushes changes. Her ECS deploy key is a separate read-only repository key. Do not share the `emsdev` account or private keys.

The runbook below describes the reproducible setup and account lifecycle. Items already provisioned above do not need to be repeated.

## Server owner checklist

1. Confirm Linux distribution, ECS address/domain, SSH port, and the team member's public SSH key.
2. On Ubuntu, use `ops/provision-ubuntu-user.sh <username> [public-key-file]` as root to create a non-sudo SSH account and install rootless prerequisites. The public key can be added later. Run `ops/setup-rootless-docker.sh <username>` as root to start a separate user-scoped Docker daemon; it uses `--force` because the host Docker daemon serves Home Assistant. Verify rootless mode before deploying. Do not add the account to the host `docker` group or grant access to the host Docker socket.
3. Restrict the ECS firewall/security group to required inbound ports. Keep SSH limited to approved source addresses when possible. Expose MQTT only on TLS port 8883.
4. With no domain, run `ops/issue-ip-certificate.sh <public-ip> <username> <runtime-tls-directory>` as root. It creates an IP-SAN server certificate and a private project CA. Keep the owner copy of the CA private key under `/root`; for the authorized Broker maintainer, install a separate 0600 copy under her 0700 private directory. Distribute only `ca.crt` to ESP32 clients. Install `fullchain.pem` and `privkey.pem` under `deploy/runtime/tls/`; place the Mosquitto password database at `deploy/runtime/passwords`. These paths are ignored by Git. Replace the server certificate before its one-year expiry or when the ECS IP changes.
5. Run `ops/init-broker-credentials.sh <username> <device-id>` as root to create separate broker identities for `ems` and the first ESP32. The script keeps plaintext passwords in a root-only directory and grants only container UID 1883 read access to its hashed password file and TLS key. Each device username must match its `<device_id>` in the topic contract.
6. On the confirmed Ubuntu 26.04 ECS, keep the EMS developer's rootless Docker for EMS code and use `ops/deploy-owner-broker.sh <source-repository-directory>` as root for initial Broker provisioning. It copies the Broker configuration and secrets to `/srv/capstone-mqtt`, grants only UID 1883 the required file access, validates Compose, and starts the owner-managed container. After reviewing the management script from a trusted owner-controlled copy, install `ops/capstone-brokerctl` as root:root 0755 at `/usr/local/sbin/capstone-brokerctl` and `deploy/sudoers.d/capstone-broker` as root:root 0440 at `/etc/sudoers.d/ning292-capstone-broker`; run `visudo -cf` on the installed rule. Do not run the privileged copy from the developer-owned checkout.
7. Test authenticated publish/subscribe in both permitted and forbidden directions, reconnect, restart persistence, and certificate validation from a client before sharing credentials.

The EMS developer must supply a separate client service in the rootless Docker daemon, trust the project CA, and validate the broker's IP identity. The ECS cannot currently connect to its own public IP, while the certificate covers the public IP rather than loopback. Resolve that endpoint/identity mismatch before claiming the server-side EMS client works; for current development, use an allowed external source network. Inject credentials through local runtime secrets or environment variables, never commit them. `ning292` may now publish Broker configuration and ACL changes through the restricted management command. Changes to the root-owned management command, sudo rule or Compose remain subject to owner review and installation.

## GitHub access

Grant the collaborator access to this private repository with the minimum role needed for code changes. Run `ops/create-repo-deploy-key.sh <username>` as root, add its public key to GitHub as a read-only deploy key, and use it for ECS pulls. Do not copy a person's GitHub private key or token to the server.

## Hardware gate

Keep outputs disabled during transport tests. The ESP32/STM32 team must agree on valid modes, units, ranges, command expiry, and a cloud-loss fallback before the first powered closed-loop test.
