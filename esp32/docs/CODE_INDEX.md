# 代码编号与逐文件索引

主程序/头文件顶部均有编号、用途和原始位置；下面的路径按仓库整理后的布局。

| 编号 | 文件 | 职责 |
| --- | --- | --- |
| ESP-00 | [firmware/sketch1_oct26b/sketch1_oct26b.ino](../firmware/sketch1_oct26b/sketch1_oct26b.ino) | 最小启动与电脑调试串口计数测试 |
| ESP-01 | [firmware/capstone_wifi_test/capstone_wifi_test.ino](../firmware/capstone_wifi_test/capstone_wifi_test.ino) | Wi-Fi 接入、状态及 15 秒重连测试 |
| ESP-02 | [firmware/capstone_time_test/capstone_time_test.ino](../firmware/capstone_time_test/capstone_time_test.ino) | Wi-Fi 与 NTP UTC 校时测试 |
| ESP-03 | [firmware/capstone_mqtt_test/capstone_mqtt_test.ino](../firmware/capstone_mqtt_test/capstone_mqtt_test.ino) | MQTT/TLS 上下行联通性与状态测试 |
| ESP-03-CA | [firmware/capstone_mqtt_test/broker_ca.h](../firmware/capstone_mqtt_test/broker_ca.h) | MQTT TLS 公共 CA 信任证书；不是私钥 |
| ESP-04 | [firmware/capstone_mqtt_test_copy/capstone_mqtt_test_copy.ino](../firmware/capstone_mqtt_test_copy/capstone_mqtt_test_copy.ino) | 每秒模拟遥测与 MQTT 下行打印测试 |
| ESP-04-CA | [firmware/capstone_mqtt_test_copy/broker_ca.h](../firmware/capstone_mqtt_test_copy/broker_ca.h) | MQTT TLS 公共 CA 信任证书；不是私钥 |
| ESP-05 | [firmware/capstone_mqtt_ack_test/capstone_mqtt_ack_test.ino](../firmware/capstone_mqtt_ack_test/capstone_mqtt_ack_test.ino) | 默认只读状态；显式拒绝测试模式处理 MQTT 命令、STM32 串口反馈和 ACK；原 mock 模式保留 |
| ESP-05-UART | [firmware/capstone_mqtt_ack_test/stm32_link.h](../firmware/capstone_mqtt_ack_test/stm32_link.h) | 有界解析 `MPPT1` 测量/无效帧，校验 CRC、字段、序号与时效 |
| ESP-05-CMD | [firmware/capstone_mqtt_ack_test/board_command.h](../firmware/capstone_mqtt_ack_test/board_command.h) | 生成 CRC 命令帧、解析 STM32 拒绝 ACK |
| ESP-05-PROBE | [firmware/stm32_uart_rejection_probe/stm32_uart_rejection_probe.ino](../firmware/stm32_uart_rejection_probe/stm32_uart_rejection_probe.ino) | 不联网的串口拒绝测试，覆盖重复、旧序号、过期、坏 CRC 和恢复 |
| ESP-05-CA | [firmware/capstone_mqtt_ack_test/broker_ca.h](../firmware/capstone_mqtt_ack_test/broker_ca.h) | MQTT TLS 公共 CA 信任证书；不是私钥 |
| ESP-05-ACK | [firmware/capstone_mqtt_ack_test/ack_extension.h](../firmware/capstone_mqtt_ack_test/ack_extension.h) | 指令处理、模拟接受、ACK 队列与跨重启遥测序号 |
| ESP-05-VALIDATE | [firmware/capstone_mqtt_ack_test/command_validation.h](../firmware/capstone_mqtt_ack_test/command_validation.h) | 严格 JSON、设备/方向/功率/时效/启动校验与 RAM 去重 |
| PC-01 | [tools/telemetry_sim/mqtt_telemetry_sim.py](../tools/telemetry_sim/mqtt_telemetry_sim.py) | 电脑模拟节点遥测发布器；不运行在 ESP32 上 |
| PC-02 | [tools/command_ack/mqtt_command_test.py](../tools/command_ack/mqtt_command_test.py) | 向 mock 固件发送指令并订阅核对 ACK；不运行在 ESP32 上 |
| PC-03 | [tools/command_ack/mqtt_board_rejection_test.py](../tools/command_ack/mqtt_board_rejection_test.py) | 对功率锁定的板端发送单条 1 W 人工命令并核对源自 STM32 的拒绝 ACK |
| TEST-01 | [tests/test_validation.cpp](../tests/test_validation.cpp) | 主机端指令校验/去重断言与 10000 个随机输入 |
| TEST-02 | [tests/test_stm32_link.cpp](../tests/test_stm32_link.cpp) | 主机端 STM32 串口帧解析、坏 CRC、缺字段、数值边界、重复帧与超时断言 |

## 配置、依赖与辅助文件

| 文件/范围 | 用途 |
| --- | --- |
| 各工程 wifi_secrets.example.h | Wi-Fi 本地配置模板；同名去掉 .example 后的真实配置已忽略 |
| MQTT 工程 mqtt_secrets.example.h | 设备账号模板；只保留用户名和密码占位符 |
| requirements.txt | 电脑脚本依赖 paho-mqtt==2.1.0 |
| certs/ca.crt | 电脑脚本使用的公共 CA；与固件嵌入证书一致 |
| tests/README.md | 主机测试用途与运行说明 |
| evidence/ | 原始验证说明和既有 JSONL 日志；不代表真实控制已完成 |
| SOURCE_MANIFEST.json | 原文件路径、原始 SHA-256、上传 SHA-256 与整理改动 |

## 重复文件与收录范围

`mqtt_telemetry_sim.py` 与 `mqtt_sim/mqtt_telemetry_sim.py` 原始 SHA-256 完全相同，合并为 PC-01 一个入口，两个原始路径均记入 SOURCE_MANIFEST.json。各处公共 CA 也合并到 certs；固件所需的 broker_ca.h 仍随工程保留。

本地 6 个 .ino、ACK/校验头文件、两个不同功能的 Python 程序和既有 C++ 测试全部收录。第三方 libraries/ 按固定版本安装，不重新上传；通用 ESP-IDF 技能、通用参考文档和包装脚本不属于这些 Arduino 应用。真实 secrets、私钥、构建产物不收录。

## 最新版本主要函数

| 文件 | 函数/对象 | 作用 |
| --- | --- | --- |
| capstone_mqtt_ack_test.ino | setup / loop | 网络、校时、MQTT 与后台调度 |
| 同上 | onCommand | command 原始消息入有界队列 |
| 同上 | publishStatus / publishSimulatedTelemetry | 发布 mock 状态 / 固定模拟遥测 |
| ack_extension.h | initSequences / reserveSequences / nextSequence | UTC 毫秒与 NVS 预留块保证后续序号跨重启递增（保留 NVS） |
| 同上 | processCommand | 校验、去重、模拟目标接受 |
| 同上 | queueAck / flushAck | 生成并发布 mock ACK |
| command_validation.h | StrictJson / validate | 有界 JSON 与字段/时效/会话校验 |
| 同上 | Deduper | RAM 去重、同 ID 冲突、乱序与容量检查 |

UART 的下一步分工和接入位置见 [UART_HANDOFF.md](UART_HANDOFF.md)。
