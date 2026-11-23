# ESP-05 · 指令校验、去重、ACK、NVS 序号和模拟遥测

状态：本地 `codex/stm32-uart-readonly` 分支默认 `CAPSTONE_BOARD_LINK_DIAGNOSTIC=1`，只接收 STM32 UART 帧并在 MQTT `status` 发布原始诊断；不订阅 `command`，不发布模拟或真实 `telemetry`，不发送 UART 命令。没有硬件控制。设置 `CAPSTONE_BOARD_LINK_DIAGNOSTIC=0` 才进入原 ESP-05 模拟遥测、校验与 mock ACK 测试模式；该模式须在隔离的 EMS 测试环境使用。

在 Arduino IDE 中打开同目录 `capstone_mqtt_ack_test.ino`，不能把不同工程的 `.ino` 合并编译。电脑串口监视器为 **115200 baud**；本地候选 STM32 ↔ ESP32 UART 也设为 115200 8N1，尚未实物接线联调。默认诊断模式需要实际 Wi-Fi/MQTT 凭据；没有凭据时，使用独立的 `stm32_uart_probe` USB 串口诊断固件。

先复制 `wifi_secrets.example.h` 为 `wifi_secrets.h`，仅在本地填写 Wi-Fi。
再复制 `mqtt_secrets.example.h` 为 `mqtt_secrets.h`，仅在本地填写设备密码。
同目录还需 `ack_extension.h`、`command_validation.h`、`broker_ca.h`。

查看 [环境和操作](../../docs/SETUP.md)、[文件索引](../../docs/CODE_INDEX.md)、[硬件串口交接](../../docs/UART_HANDOFF.md)。

原始工程：`capstone_mqtt_ack_package/capstone_mqtt_ack_test`。本地对接分支的默认模式已改为只读板端诊断，原模拟测试行为保留为显式选择。
