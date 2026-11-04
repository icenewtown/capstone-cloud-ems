# ESP-05 · 指令校验、去重、ACK、NVS 序号和模拟遥测

状态：**当前软件接口参考；MOCK ONLY，未实现 STM32 UART 或真实控制**。

在 Arduino IDE 中打开同目录 `capstone_mqtt_ack_test.ino`，不能把不同工程的 `.ino` 合并编译。电脑串口监视器为 **115200 baud**；这不是已确定的 ESP32 ↔ STM32 UART 波特率。

先复制 `wifi_secrets.example.h` 为 `wifi_secrets.h`，仅在本地填写 Wi-Fi。
再复制 `mqtt_secrets.example.h` 为 `mqtt_secrets.h`，仅在本地填写设备密码。
同目录还需 `ack_extension.h`、`command_validation.h`、`broker_ca.h`。

查看 [环境和操作](../../docs/SETUP.md)、[文件索引](../../docs/CODE_INDEX.md)、[硬件串口交接](../../docs/UART_HANDOFF.md)。

原始工程：`capstone_mqtt_ack_package/capstone_mqtt_ack_test`。本次仅整理目录、补充注释，不改变控制行为。
