# ESP-05 · 指令校验、去重、ACK、NVS 序号和模拟遥测

状态：本地 `codex/stm32-uart-readonly` 分支默认 `CAPSTONE_BOARD_LINK_DIAGNOSTIC=1`、`CAPSTONE_BOARD_LINK_CONTROL_TEST=0`，只接收 STM32 UART 帧并在 MQTT `status` 发布原始诊断；不订阅 `command`，不发布模拟或真实 `telemetry`，不发送 UART 命令。显式编译 `CAPSTONE_BOARD_LINK_CONTROL_TEST=1` 时，才订阅命令并经 GPIO17→J4-4 发给功率锁定的 STM32；仅在收到板端拒绝帧后发布 `source=stm32` 的拒绝 ACK。断线或板端超时报告未知结果，`hardware_control_ready` 和 `controller_applied` 始终为 false。设置 `CAPSTONE_BOARD_LINK_DIAGNOSTIC=0` 才进入原 ESP-05 模拟遥测与 mock ACK 模式。

在 Arduino IDE 中打开同目录 `capstone_mqtt_ack_test.ino`，不能把不同工程的 `.ino` 合并编译。电脑串口监视器和 STM32 ↔ ESP32 UART 均为 **115200 8N1**。2026-11-25，J4-3→GPIO16、GPIO17→J4-4、J4-2→GND 三线已实物验证；Broker 的 1 W 人工命令收到 STM32 的 `hardware_locked` ACK。默认诊断模式需要实际 Wi-Fi/MQTT 凭据；无凭据时可用独立的 `stm32_uart_rejection_probe` USB 串口固件。真实遥测、功率设定和充电尚未实现或验收。

先复制 `wifi_secrets.example.h` 为 `wifi_secrets.h`，仅在本地填写 Wi-Fi。
再复制 `mqtt_secrets.example.h` 为 `mqtt_secrets.h`，仅在本地填写设备密码。
同目录还需 `ack_extension.h`、`command_validation.h`、`broker_ca.h`。

查看 [环境和操作](../../docs/SETUP.md)、[文件索引](../../docs/CODE_INDEX.md)、[硬件串口交接](../../docs/UART_HANDOFF.md)。

原始工程：`capstone_mqtt_ack_package/capstone_mqtt_ack_test`。本地对接分支的默认模式已改为只读板端诊断，原模拟测试行为保留为显式选择。
