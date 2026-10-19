# Broker management for `ning292`

The server owner installs a root-owned copy of `ops/capstone-brokerctl` at
`/usr/local/sbin/capstone-brokerctl` and the reviewed sudoers template at
`/etc/sudoers.d/ning292-capstone-broker`. The copy under `/usr/local/sbin`
is the only privileged program. Changing the copy in this Git repository
does not change the installed program; the owner reviews and installs updates.

`ning292` has no general sudo or host Docker access. The command names a
single container, `capstone-mqtt-mqtt-1`. Compose, the image, host mounts and
port 8883 remain owner-managed. Broker changes cause a short disconnect.

## Daily operations

Run these as `ning292` on the ECS:

```sh
sudo -n /usr/local/sbin/capstone-brokerctl status
sudo -n /usr/local/sbin/capstone-brokerctl logs
sudo -n /usr/local/sbin/capstone-brokerctl publish
sudo -n /usr/local/sbin/capstone-brokerctl reload
sudo -n /usr/local/sbin/capstone-brokerctl restart
sudo -n /usr/local/sbin/capstone-brokerctl stop
sudo -n /usr/local/sbin/capstone-brokerctl start
```

Edit only `deploy/mosquitto/mosquitto.conf` and `deploy/mosquitto/acl` in
`/home/ning292/apps/cloud-ems` before `publish`. The command reads those
two fixed paths as `ning292`, checks mandatory listener/TLS/authentication
settings, starts an isolated Mosquitto with no network to validate the
candidate, then backs up and updates the live files. It restarts only the
Broker and verifies TLS. On failure it restores the previous files and
restarts the Broker. It never runs `docker compose` or changes Home Assistant.
Includes, plugins, bridges, extra listeners, anonymous access and changes to
the fixed auth/TLS file paths are rejected. A Broker feature needing any of
those changes requires owner review of the guard and Compose setup.

`reload` checks the current live files before sending HUP. Changes that need
a full restart should use `publish` or `restart`.

## MQTT accounts

Write a new password to the private file (do not put it in Git or a command
argument). Use a strong, single-line password of 12–128 characters without
a colon. Then run `sudo -n /usr/local/sbin/capstone-brokerctl account set NAME`.
This creates or changes a Broker account in the hashed password database.
Use `account delete NAME` to remove one. ACL grants are separate: update
`deploy/mosquitto/acl` and run `publish` to give the account topic access.
The password input stays in the private file until `ning292` removes it.

Private directory: `/home/ning292/.config/cloud-ems/broker-admin` (0700).
Password input: `account-password` (0600). The root-only transaction backup
contains the previous hashed password database. Avoid putting plaintext
passwords in shell history, chat, tickets or the repository.

## Server certificate and CA

An authorized copy of the current CA private key is available to `ning292` at
`/home/ning292/.config/cloud-ems/broker-admin/ca.key` (0600), with the
matching public `ca.crt`. The original and transaction backups stay under
`/root`. The key grants the ability to sign trusted server certificates;
protect it like a production secret and do not commit or send it to clients.
Clients need only `ca.crt`.

To deploy a replacement **server certificate under the current CA**, place
`fullchain.pem` and `privkey.pem` in the Git-ignored directory
`deploy/runtime/tls/` under the server checkout. Generate and sign a new
server key/CSR using the private CA; include `IP:120.55.184.134` in the
certificate SAN and `serverAuth` in Extended Key Usage. Then run
`sudo -n /usr/local/sbin/capstone-brokerctl cert deploy`. The command checks
the signature, IP identity, validity and key match before deployment.

**The CA is not rotated in this handoff.** For a future rotation, first
distribute and verify the new CA trust on every client. Then place the new
CA key and certificate as `next-ca.key` and `next-ca.crt` in the private
directory, and stage a server certificate/key signed by the new CA in the
Git-ignored `deploy/runtime/tls/`. Put the exact lowercase SHA-256 digest of
`next-ca.crt` alone in the private file `clients-ready-ca.sha256` to attest
client readiness. Run `sudo -n /usr/local/sbin/capstone-brokerctl ca rotate
--clients-ready`. The command validates the CA key and certificate pair and
the new server certificate, backs up the old CA under `/root`, updates only
the Broker, and copies the new CA into the private directory after success.
The attestation is an operator statement, not an automated check of every
client; confirm each client separately before executing it.

## Verification and recovery

After a change, check `status`, confirm TLS using the trusted CA and the
public IP identity, and test permitted and denied MQTT operations. Root
backups are in `/root/capstone-mqtt-admin-backups`. The command prints the
backup path after each successful publish. The server owner handles a
rollback if the automatic restore cannot return the Broker to service.
The `cert deploy` entry rejects missing input without touching the Broker;
a positive server-certificate replacement was not performed during this
handoff. The CA-rotation entry was not exercised.

The ECS currently cannot reach its own public IP `120.55.184.134:8883`.
Server-side EMS clients need a separately reviewed endpoint/identity fix.
External tests should originate from the two approved security-group IPs.
