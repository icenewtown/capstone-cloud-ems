# ESP32 代码与硬件串口交接

整理日期：2026-11-04（北京时间）。设备：ESP-WROOM-32 / ESP32 Dev Module，当前设备账号 `esp32-002`。

**硬件成员先看 [UART 交接说明](docs/UART_HANDOFF.md)，再看 [代码索引](docs/CODE_INDEX.md)。当前最新软件参考是 [ESP-05：指令校验与 ACK](firmware/capstone_mqtt_ack_test/)。**

## 目录导航

| 目录/文档 | 内容 | 使用者 |
| --- | --- | --- |
| [firmware/](firmware/) | 独立 Arduino 工程与无网络 UART 探针 | ESP32/硬件成员 |
| [UART_HANDOFF.md](docs/UART_HANDOFF.md) | STM32 上报字段、云端下发字段、代码接入点及待定串口参数 | 硬件成员优先 |
| [CODE_INDEX.md](docs/CODE_INDEX.md) | 各版本差异、逐文件职责、原始位置和校验和 | 全体成员 |
| [SETUP.md](docs/SETUP.md) | 依赖版本、配置模板、编译和电脑测试操作 | 联调成员 |
| [COMMAND_ACK_PROTOCOL.md](docs/COMMAND_ACK_PROTOCOL.md) | 已实现的云端 command 与 mock ACK 约束 | ESP32/EMS 成员 |
| [tools/](tools/) | 电脑模拟遥测及 command/ACK 测试脚本 | 软件联调 |
| [tests/](tests/) | 主机 C++ 校验测试 | ESP32 软件开发 |
| [evidence/](evidence/) | 既有测试日志、原始与本次验证记录 | 验收参考 |
| [certs/ca.crt](certs/ca.crt) | 公共 CA 证书 | TLS 配置 |
| [SOURCE_MANIFEST.json](SOURCE_MANIFEST.json) | 原文件与仓库路径、代码编号、SHA-256 | 溯源 |

## 各阶段能做什么

| 编号 | 工程 | 已实现 | 尚未实现 |
| --- | --- | --- | --- |
| ESP-00 | [sketch1_oct26b](firmware/sketch1_oct26b/) | 启动、调试串口计数 | 网络和 STM32 UART |
| ESP-01 | [capstone_wifi_test](firmware/capstone_wifi_test/) | Wi-Fi、断网重连 | MQTT 和 STM32 UART |
| ESP-02 | [capstone_time_test](firmware/capstone_time_test/) | Wi-Fi、UTC 校时 | MQTT 和 STM32 UART |
| ESP-03 | [capstone_mqtt_test](firmware/capstone_mqtt_test/) | TLS、status、接收打印 command | 遥测、校验、ACK 和 STM32 UART |
| ESP-04 | [capstone_mqtt_test_copy](firmware/capstone_mqtt_test_copy/) | ESP-03 加每秒模拟遥测 | ACK 和 STM32 UART；重启序号归零 |
| ESP-05 | [capstone_mqtt_ack_test](firmware/capstone_mqtt_ack_test/) | 默认只读状态；显式测试模式已有 MQTT→STM32 命令及板端拒绝 ACK 的实物验证；原 mock 模式保留 | 真实 MQTT 遥测、功率控制与充电验收 |

ESP-04 保留模拟遥测；ESP-05 默认不发布遥测。ESP-05 的显式拒绝测试模式通过 `Serial2` 双向收发，并只认 STM32 的实际拒绝反馈；两种模式的 `controller_applied` 都为 false，不代表充电。

本地分支 `codex/stm32-uart-readonly` 的三线 UEXT 串口和 MQTT 板端拒绝 ACK 于 2026-11-25 上板验证，详见 [UART 交接说明](docs/UART_HANDOFF.md)与[实测记录](evidence/BOARD_REJECTION_20261125.md)。模拟遥测和 mock ACK 仅在显式 mock 模式运行。

上传内容保留现有程序行为。真实 Wi-Fi/MQTT 配置文件不入库，各工程提供 `.example.h` 模板。第三方 ArduinoJson / PubSubClient 按 [SETUP](docs/SETUP.md) 安装；项目外的通用 ESP-IDF 技能、通用模板和工具包装脚本不是本 Arduino 应用代码。
