# MQTT contract (provisional)

This document is a starting contract for the EMS and firmware teams. Do not treat field names or operating ranges as validated hardware facts until both teams sign off.

## Topics and access

`<device_id>` is a unique broker username assigned to one ESP32. The EMS service uses a separate `ems` account.

| Topic | Publisher | Subscriber | Purpose |
| --- | --- | --- | --- |
| `capstone/v1/<device_id>/telemetry` | ESP32 | EMS | Latest measurements |
| `capstone/v1/<device_id>/command` | EMS | ESP32 | Supervisory command |
| `capstone/v1/<device_id>/ack` | ESP32 | EMS | Command acceptance/rejection and execution status |
| `capstone/v1/<device_id>/status` | ESP32 | EMS | Online, offline, and fault state |

Use TLS and authenticated clients. Configure broker ACLs so a device can only read its own command and publish its own telemetry, acknowledgement, and status. No retained command messages. QoS 1 is acceptable for commands if the receiver deduplicates by `command_id`; MQTT delivery alone must not imply execution.

## Telemetry example

```json
{
  "schema_version": 1,
  "device_id": "esp32-001",
  "sequence": 42,
  "timestamp_utc": "2026-10-02T08:00:00Z",
  "soc_pct": 62.5,
  "vbus_v": 48.1,
  "ibat_a": -2.3,
  "pgen_w": 220.0,
  "pload_w": 180.0,
  "faults": []
}
```

The sign of `ibat_a`, sampling interval, clock source, missing-data behaviour, and valid ranges need agreement before implementation. Reject invalid/out-of-range values rather than silently substituting zero.

## Command example

```json
{
  "schema_version": 1,
  "device_id": "esp32-001",
  "command_id": "example-0001",
  "issued_at_utc": "2026-10-02T08:00:01Z",
  "expires_at_utc": "2026-10-02T08:00:06Z",
  "mode": "NORMAL",
  "target_power_w": 150.0
}
```

The firmware must check schema, target device, freshness, permitted mode, and local operating limits before forwarding a command. An expired or duplicate command must not reapply an actuator setting. On cloud loss, the local controller must move to a separately agreed safe operating policy.

## Acknowledgement example

```json
{
  "schema_version": 1,
  "device_id": "esp32-001",
  "command_id": "example-0001",
  "timestamp_utc": "2026-10-02T08:00:02Z",
  "result": "accepted",
  "reason": null
}
```

`accepted` means local validation accepted the command; it is not proof of achieved output power. Confirm physical execution through subsequent telemetry and STM32 state feedback.

## EMS command publication gate

The EMS parses telemetry from the three mapped devices for model decisions. It
publishes no commands by default. With `MQTT_COMMANDS_ENABLED=true`, it requires
each device's telemetry to say `simulated:false` and include a `boot_id` matching
its latest status. Each status must be online, schema version 1, recent (20 s
by default via `MQTT_STATUS_STALE_AFTER_S`), and explicitly report
`execution_mode:"real"`, `simulated:false`, `hardware_control_ready:true`,
`stm32_uart_link_fresh:true`, `stm32_measurement_fresh:true`,
`stm32_power_armed:true`, and `stm32_fault_mask:0`. A broker reconnect clears
the cached telemetry and status; fresh messages are required afterward.

`hardware_control_ready` is reserved for a future firmware that has been
validated for physical control. The present ESP32 mock and read-only diagnostic
firmware report `false`, so neither can trigger EMS command publication. The
readiness fields are supervisory evidence only: STM32 must still enforce its
own limits and reject unsafe commands locally.
