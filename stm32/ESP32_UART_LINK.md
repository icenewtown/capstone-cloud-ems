# STM32L072 -> ESP32 UART handoff draft (2026-11-23)

The GitHub ESP-05 firmware currently has no STM32 UART receive path. Its
`Serial.begin(115200)` is a PC debug console, and its telemetry and ACK are
mock data. This document defines the **board-side read-only candidate** now
emitted by the normal, locked MPPT firmware. The ESP32 side now has a candidate
receiver on a local branch; the J4 UEXT link was physically tested on 2026-11-24.

## Physical interface

On 2026-11-24 the user confirmed the cable uses J4 UEXT pin 3 to ESP32
GPIO16 and J4 pin 2 to ESP32 GND. The user later reported connecting ESP32
GPIO17 TX to J4-4 USART2 RX on PA3. On 2026-11-25 this return path received
real board ACKs in a six-case UART probe, and a Broker command received a
correlated `source=stm32` rejection ACK. Locked profile builds define
`BOARD_LINK_UEXT=1`: `MPPT1` frames use USART2 at 115200 8N1. The older
USART2 `V1` local command parser is compiled out; a CRC-protected
rejection-only command handler now uses USART2 RX. The older LED image still in
Flash sent over USART1, so the ESP32's earlier zero-byte result did not
test this cable. The UEXT Buck image was then programmed and verified by
J-Link; the ESP32 USB UART probe received continuous `MPPT1` frames with
sequence 13-22. Frame 13's CRC16 was independently checked (`9E35`).
The observed frames reported `power_armed=0` and `fault_mask=65537`;
their ADC values are not yet calibrated board measurements.

The J7 mapping below applies to older `BOARD_LINK_UEXT=0` builds:

- STM32 USART1 TX = PA9 (U2 pin 30), through R21 to J7 pin 3.
- STM32 USART1 RX = PA10 (U2 pin 31), through R18 to J7 pin 2; this release
  does not parse ESP32 commands on USART1.
- J7 pin 4 = common GND. The board UART is 3.3 V logic, 115200 8N1,
  no flow control. The proposed ESP-WROOM-32 mapping is J7-3 -> GPIO16 RX,
  J7-4 -> ESP32 GND. ESP32 TX is unassigned and J7-2 remains disconnected
  during this read-only stage. This was the original J7 proposal, not the
  present J4 UEXT wiring.
- The USART2 `V1` local configuration interface is disabled in UEXT builds.
  Do not bridge cloud commands into it.

## Board output

Once per second, the normal firmware emits a single ASCII line. The CRC is
CRC-16/CCITT-FALSE (initial value `FFFF`, polynomial `1021`, no reflection,
no final XOR), computed over all bytes before `*`; the four hex digits are
uppercase. A line ends `\r\n`. `M` means a converted ADC snapshot is at most
100 ms old at serialization. `I` means the snapshot is missing or stale;
it carries no measurement values. The sequence increments per attempted
report and wraps at 32 bits. All integers use base 10.

```
MPPT1,M,sequence,uptime_ms,sample_ms,lv_mv,hv_mv,inductor_ma,load_ma,battery_temp_cC,fault_mask,power_armed*CCCC\r\n
MPPT1,I,sequence,uptime_ms,fault_mask,power_armed*CCCC\r\n
```

`lv_mv` is the local low side/battery voltage; `hv_mv` is the high side/PV
voltage. `inductor_ma` is positive for high-side to low-side current in the
control model. `load_ma` is the separate sensed load current. The physical
current sign and sensor accuracy still need a board test. `fault_mask` uses
the low 16 bits for the board flags in `main.c` and upper bits for
`MpptController.fault_latch`. `power_armed` is fixed at 0 by a compile-time
interlock. `M` does not assert that all readings are calibrated or safe;
the consumer must also examine fault flags and the measured age.

The receiver should bound line length, require exact field counts, reject
bad CRC and nonnumeric/overflow fields, ignore repeated or backward sequence
within a boot, and expire data on silence. `uptime_ms` is a monotonic board
counter, **not UTC**; wrap and reset require separate handling.

The locked build accepts a syntactically valid, CRC-protected command line
for rejection testing. ESP32 supplies a fresh frame sequence, 1–5000 ms
remaining TTL, `CHARGE` or `DISCHARGE`, and target power in mW. STM32 checks
CRC, ID, frame age, TTL and duplicate ID. Every valid command is rejected
while `POWER_STAGE_ARMED=0`; invalid CRC or malformed lines receive no ACK.

```
MPPT1,C,command_id,frame_sequence,ttl_ms,CHARGE|DISCHARGE,target_mw*CCCC\r\n
MPPT1,A,command_id,REJECTED,reason,uptime_ms,fault_mask,power_armed*CCCC\r\n
```

An ACK from the board proves command reception and board rejection, not
charge execution. ESP32 reports a missing board ACK as `unknown`. The
USART2 RX interrupt buffers bytes with their arrival time; a 100 ms idle
gap discards a partial command. At ESP32 UART startup a newline clears
stray partial input. On real hardware the probe observed `hardware_locked`,
`duplicate`, `stale_frame`, `expired`, no ACK for bad CRC, then recovery
to `hardware_locked`; all six cases passed with `power_armed=0`.

## MQTT mapping boundary

The GitHub handoff requests `soc_pct`, `vbus_v`, `ibat_a`, `pgen_w`,
`pload_w`, and `faults`. This board presently has no validated SOC estimate,
independent PV current reading, or agreed current sign convention. Its low
and high side voltages also cannot be identified as the project's `vbus_v`
without agreeing which bus is meant. The ESP32 must not fill missing fields
with constants or zeros, publish this frame as complete real telemetry, or
claim `controller_applied=true`. It may report a separate diagnostic/link
status after implementing and testing a receiver. The local ESP32 board-link
branch defaults to no command subscription and no telemetry publication. Its
original ESP-05 mock mode is available only when explicitly selected. A
separate ESP32 rejection-test build can subscribe to commands and forward
them to the locked STM32. It still publishes no real telemetry and reports
`hardware_control_ready=false`. Actual power control needs calibrated
sensors, a verified battery profile, local setpoint control and separate
hardware acceptance.

The ESP32 has a separately flashed USB serial UART probe. The UEXT Buck
image was built, Intel HEX validated, flashed and verified. The ESP32
probe received continuous frames over J4. Sensor calibration, MQTT
delivery and complete telemetry mapping remain open checks. Later the
ESP32 read-only diagnostic build was flashed and verified. An independent
MQTT subscriber received a fresh, non-retained `esp32-002/status` message
at 2026-11-24T04:27:12Z with `stm32_uart_link_fresh=true`, frame sequence
1120, fault mask 65537, `stm32_power_armed=false`, `simulated=false`, and
`controller_applied=false`. This verifies status delivery to the Broker;
complete EMS telemetry mapping remains open.

## Reproduce the locked STM32 image

Run `& .\tools\export_locked_hex.ps1 -Profile buck` from this repository in
PowerShell. It rebuilds with `POWER_STAGE_ARMED=0`, exports the complete Keil
load image with `fromelf --i32`, then checks Intel HEX record checksums, Flash
address range, EOF, initial stack pointer and Thumb reset vector. The output
is `Objects\buck\mppt_buck_locked_full.hex`; it is local and ignored by Git.
This is the image flashed by J-Link `loadfile`, avoiding the earlier
AXF-only programming mistake. As of 2026-11-24, the UEXT Buck export passed
with 36,528 data bytes and SHA-256
`68C5446AC650C69F99D4A9911DC7BDD2939954D4D593F7328304742234F2BFD8`.
