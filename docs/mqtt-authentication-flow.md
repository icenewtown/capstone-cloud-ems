# Authentication and request flow

This note describes the authentication that exists in the repository. It distinguishes GitHub/ECS access from MQTT application access. It does not record any live password, private key, or production environment file.

## At a glance

| Boundary | Identity / proof | What it controls |
| --- | --- | --- |
| GitHub repository | GitHub collaborator permission; the ECS pull uses a separate read-only deploy key | Who can read or push repository code |
| ECS administration | Individual SSH account and public-key login; narrowly scoped sudo rule for the broker maintainer | Shell access and the exact permitted broker operation |
| MQTT broker | Per-client username/password over TLS, then Mosquitto ACL checks | Which MQTT topics the connected identity can publish or subscribe to |
| Command safety | JSON/schema, device, expiry, power, boot/session, and duplicate checks in firmware | Whether a received command is accepted by the mock firmware |

The application does **not** use OAuth access tokens, JWTs, or client-certificate authentication. MQTT passwords are client credentials; the TLS CA certificate is public trust material, not a credential.

## MQTT connection flow

```mermaid
sequenceDiagram
    participant Client as ESP32 or EMS
    participant TLS as TLS listener :8883
    participant Broker as Mosquitto
    participant ACL as Password file and ACL
    Client->>TLS: TCP + TLS handshake
    TLS-->>Client: Server certificate
    Client->>Broker: MQTT 3.1.1 CONNECT with username/password
    Broker->>ACL: Check password and anonymous-login policy
    ACL-->>Broker: Authenticated identity or reject
    Client->>Broker: PUBLISH / SUBSCRIBE request
    Broker->>ACL: Check identity against topic permissions
    ACL-->>Client: Deliver, grant, or reject
```

1. The client connects to the broker on TCP 8883. Mosquitto disables anonymous access and requires TLS (`deploy/mosquitto/mosquitto.conf`).
2. The client validates the broker certificate using the repository's public CA certificate and verifies the server identity. Python's shared setup calls `tls_set(ca_certs=...)` and keeps `tls_insecure_set(False)` in `cloud_ems_python/mqtt_transport.py`. The ESP-05 code also enables CA and server-identity verification.
3. After TLS is established, the client sends its MQTT username/password in the MQTT CONNECT packet. TLS protects these credentials in transit.
4. Mosquitto checks the password database. A successful login does not grant general topic access: the broker checks the ACL for each publish and subscription.
5. MQTT delivery/QoS is not an execution acknowledgement. Firmware validates command contents and freshness; its current ACK path is explicitly a mock.

## Identities and permissions

The tracked baseline policy is in `deploy/mosquitto/acl`. Runtime accounts and ACL additions may differ from that baseline; see [the deployment handoff](../deploy/README.md) and [desktop ACK test notes](desktop-mqtt-ack-testing.md) for dated provisioning evidence.

- **ESP32 device account**: its username must equal its `device_id`. The `%u` ACL patterns allow it to publish only its own telemetry, ACK, and status topics and subscribe only to its own command topic. It cannot publish commands.
- **EMS account**: can read registered-device telemetry, ACK, and status, and can publish to registered-device command topics. The EMS service subscribes to the mapped devices' three inbound topics in `cloud_ems_python/mqtt_ems.py`.
- **Development / desktop accounts**: deliberately scoped to the test topics and devices documented in the deployment handoff. They are not substitutes for the EMS or device identities.

The broker's username/password check and the topic ACL are separate controls. Do not broaden ACLs to `#` or give a device the EMS identity.

## Where credentials live

- `ops/init-broker-credentials.sh` generates separate random passwords for `ems` and a device. The owner keeps plaintext copies in a root-only directory; Mosquitto receives a hashed password database readable by the broker container.
- `ops/grant-ning292-mqtt-dev-access.sh` creates a separate development identity, writes a 0600 local environment file for its recipient, and updates the live ACL/password database through the documented broker-management flow.
- ESP32 firmware reads local `mqtt_secrets.h`, created from `mqtt_secrets.example.h`. The example contains only a placeholder. The real file/password must stay on the device developer's machine and be excluded from Git.
- The EMS reads `MQTT_USERNAME` and `MQTT_PASSWORD` from its runtime environment, along with `MQTT_TLS_CA_FILE`; it fails to start if required values are missing. These are injected at deployment time, not stored in source.
- The public CA file (for example `deploy/ca.crt` or `esp32/certs/ca.crt`) can be distributed to clients. The CA private key, broker private key, plaintext passwords, and production `.env` files must not be committed.

Do not copy a teammate's GitHub private key or personal token to the ECS. Repository pulls use a distinct read-only deploy key; SSH administration uses individual public-key accounts. Those credentials are unrelated to MQTT usernames/passwords.

## Authentication versus command validation

Authentication answers “which client connected?” and the ACL answers “which topics may it use?” Neither proves that a command is valid or physically executed.

The ESP-05 mock firmware additionally checks JSON shape, device identity, permitted action, power limit, issue/expiry times, boot/session constraints, and duplicate IDs in `esp32/firmware/capstone_mqtt_ack_test/command_validation.h`. It then returns a mock acceptance ACK. `command_id`, `expires_at_utc`, and `target_boot_id` are message-level freshness/correlation fields, **not access tokens**. The current mock has no UART link to STM32 and no actuator execution; see [the UART handoff](../esp32/docs/UART_HANDOFF.md).

## Operational checks

- Keep broker port 8883 restricted to approved source addresses.
- Deliver passwords through a private channel and rotate/revoke a client by changing the broker password/ACL and removing its local secret.
- Keep device, EMS, desktop-test, and GitHub/SSH identities separate.
- Test both an allowed and a forbidden topic for each role after an ACL change.
- Treat the dated server state in deployment notes as evidence from that date, not as a live status check.
