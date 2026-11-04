# ESP-04 · 每秒模拟遥测与 MQTT 下行打印测试

状态：**保留备份；ENABLE_SIM_TELEMETRY=true，重启遥测序号归零，无 ACK**。

在 Arduino IDE 中打开同目录 `capstone_mqtt_test_copy.ino`，不能把不同工程的 `.ino` 合并编译。电脑串口监视器为 **115200 baud**；这不是已确定的 ESP32 ↔ STM32 UART 波特率。

先复制 `wifi_secrets.example.h` 为 `wifi_secrets.h`，仅在本地填写 Wi-Fi。
再复制 `mqtt_secrets.example.h` 为 `mqtt_secrets.h`，仅在本地填写设备密码。


查看 [环境和操作](../../docs/SETUP.md)、[文件索引](../../docs/CODE_INDEX.md)、[硬件串口交接](../../docs/UART_HANDOFF.md)。

原始工程：`capstone_mqtt_test_copy`。本次仅整理目录、补充注释，不改变控制行为。
