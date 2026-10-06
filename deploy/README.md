# Broker deployment handoff

## Current provisioning status (2026-10-02)

- Private repository: `https://github.com/icenewtown/capstone-cloud-ems`.
- ECS: Ubuntu 26.04 at `120.55.184.134`; Home Assistant remains on the existing host Docker daemon.
- EMS developer account `emsdev` has no sudo and no membership in the host `docker` group. Its separate rootless Docker daemon is installed for EMS workloads.
- Mosquitto is running as a non-root container in the owner-managed host Docker daemon. Rootless Mosquitto could not read its mounted config on this host, so broker ownership stays with the infrastructure owner. The EMS account cannot administer the host daemon.
- TLS with the public-IP SAN, username/password authentication, per-device ACLs, and port 8883 are configured. The local CA certificate is `deploy/ca.crt`; it is public material and is not a private key.
- ECS-side smoke tests pass for device telemetry to EMS, EMS command to device, device command-publish denial, and anonymous-publish denial.
- **Still required:** allow inbound TCP 8883 in the Alibaba Cloud ECS security group. The host listens on 8883, but an external TCP probe currently fails. Do not hand the broker endpoint to ESP32 clients until the rule is active and tested from outside.
- Teammate account `ning292` has a dedicated SSH login and rootless Docker daemon. The supplied SSH key is installed, the account is not sudo-enabled and is not in the host `docker` group, and the latest private repository checkout is at `883fc84` under `/home/ning292/apps/cloud-ems`.
- **Still required:** the GitHub Write invitation to `ning292` must be accepted before she can push changes. Her ECS deploy key is a separate read-only repository key. Do not share the `emsdev` account or private keys.

The runbook below describes the reproducible setup and account lifecycle. Items already provisioned above do not need to be repeated.

## Server owner checklist

1. Confirm Linux distribution, ECS address/domain, SSH port, and the team member's public SSH key.
2. On Ubuntu, use `ops/provision-ubuntu-user.sh <username> [public-key-file]` as root to create a non-sudo SSH account and install rootless prerequisites. The public key can be added later. Run `ops/setup-rootless-docker.sh <username>` as root to start a separate user-scoped Docker daemon; it uses `--force` because the host Docker daemon serves Home Assistant. Verify rootless mode before deploying. Do not add the account to the host `docker` group or grant access to the host Docker socket.
3. Restrict the ECS firewall/security group to required inbound ports. Keep SSH limited to approved source addresses when possible. Expose MQTT only on TLS port 8883.
4. With no domain, run `ops/issue-ip-certificate.sh <public-ip> <username> <runtime-tls-directory>` as root. It creates an IP-SAN server certificate and a private project CA. Keep the CA private key under `/root`; distribute only `ca.crt` to the ESP32 team. Install `fullchain.pem` and `privkey.pem` under `deploy/runtime/tls/`; place the Mosquitto password database at `deploy/runtime/passwords`. These paths are ignored by Git. Replace the server certificate before its one-year expiry or when the ECS IP changes.
5. Run `ops/init-broker-credentials.sh <username> <device-id>` as root to create separate broker identities for `ems` and the first ESP32. The script keeps plaintext passwords in a root-only directory and grants only container UID 1883 read access to its hashed password file and TLS key. Each device username must match its `<device_id>` in the topic contract.
6. On the confirmed Ubuntu 26.04 ECS, keep the EMS developer's rootless Docker for EMS code and use `ops/deploy-owner-broker.sh <source-repository-directory>` as root for the Broker. It copies the Broker configuration and secrets to `/srv/capstone-mqtt`, grants only UID 1883 the required file access, validates Compose, and starts the owner-managed container. The two Docker daemons stay separate; the host Docker also contains Home Assistant.
7. Test authenticated publish/subscribe in both permitted and forbidden directions, reconnect, restart persistence, and certificate validation from a client before sharing credentials.

The EMS developer must supply a separate container service in the rootless Docker daemon that connects to the Broker's public IP over TLS, trusting the project CA. The application should receive credentials through local runtime secrets or environment injection and must not commit them. Broker configuration and ACL changes go through repository review and owner deployment.

## GitHub access

Grant the collaborator access to this private repository with the minimum role needed for code changes. Run `ops/create-repo-deploy-key.sh <username>` as root, add its public key to GitHub as a read-only deploy key, and use it for ECS pulls. Do not copy a person's GitHub private key or token to the server.

## Hardware gate

Keep outputs disabled during transport tests. The ESP32/STM32 team must agree on valid modes, units, ranges, command expiry, and a cloud-loss fallback before the first powered closed-loop test.
