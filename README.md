# CAPSTONE cloud EMS

Private collaboration repository for the cloud EMS and the ESP32 MQTT link.

## Responsibility split

| Owner | Scope |
| --- | --- |
| Infrastructure owner | ECS, rootless Docker environment, restricted SSH account, private repository, DNS/certificates, firewall, backups and account lifecycle. |
| EMS developer | Port the validated rule-based EMS/trading algorithm, create the EMS container, define and implement MQTT messages, replay test data, and run integration tests. |
| STM32/ESP32 team | Sensor data, device transport, local command validation, converter control, and hardware protection. |

The cloud publishes supervisory setpoints. STM32 remains responsible for real-time PWM/MPPT/current and voltage control and protection.

## Milestone evidence

1. **Algorithm parity:** baseline input dataset, reference output, cloud output, and a difference report with declared tolerances.
2. **MQTT loop:** broker configuration, topic/payload contract, and a simulator demonstration of telemetry → EMS → command.
3. **ESP32 link:** logs for normal operation, reconnect, duplicate/expired command, malformed telemetry, and broker outage.
4. **System loop:** bench evidence of measurement → cloud decision → local acceptance/rejection → execution → feedback, including local protection override.

The provisional interface is in [docs/mqtt-contract.md](docs/mqtt-contract.md). Final units, sign conventions, ranges, and command authority must be agreed with the firmware team before energising hardware.

## Deployment

The infrastructure owner prepares a user-scoped Docker environment and credentials on the ECS. The EMS developer supplies the application image and Compose service. The broker example lives in `deploy/`; no passwords, private keys, or production `.env` files belong in Git.

Deployment is gated on the owner confirming the ECS OS, hostname, TLS certificate path, and rootless Docker context. See [deploy/README.md](deploy/README.md).
