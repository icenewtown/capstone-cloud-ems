# ESP32 / EMS MQTT 联调验收归档

**范围**　2026 年 10 月 27 日至 11 月 6 日。归档对应工作汇报第 1–5 项及第 7 项。自动控制与异常恢复均为 mock 场景，设备 ACK 包含 `execution_mode=mock` 和 `controller_applied=false`。下表显示马来西亚时间（UTC+8），原始日志保留其 UTC 时间戳。

| 项目 | 验收记录 | 打开证据 |
| --- | --- | --- |
| **1　固件与网络** | 实体 `esp32-002` 通过串口启动、Wi-Fi/NTP 同步及 TLS 身份校验，MQTT 重新连通。串口与测试客户端分别记录连接恢复和恢复后合法指令通过。 | [TLS 与 MQTT 在线](01-firmware-network/01-tls-identity-and-mqtt-online.png) · [重试与恢复摘录](evidence-notes.md#网络重试与恢复) · [mock 固件串口](01-firmware-network/03-mock-firmware-serial.png) |
| **2　MQTT 双向通信** | MQTTX 收到实体板状态和遥测，串口收到重启后的探测指令 `after-reset-001`。实体板的应用层 ACK 见第 3 项。 | [MQTTX 状态摘录](evidence-notes.md#mqttx-状态) · [MQTTX 遥测](02-mqtt-transport/02-mqttx-telemetry.png) · [串口收到探测指令](02-mqtt-transport/03-esp32-received-after-reset-probe.png) · [指令与 ACK 协议](scripts/firmware/COMMAND_ACK_PROTOCOL.md) |
| **3　指令校验** | 实体板 mock 套件覆盖七类用例，共 9 个步骤通过。测试脚本和设备 ACK 可按 ID 对照。 | [完整套件摘录](evidence-notes.md#完整校验套件) · [另一轮的测试脚本与 EMS 收包截图](03-command-validation/02-manual-pass-and-ems-ack.jpg) · [完整套件 JSONL](03-command-validation/jsonl/command-ack-20261104T064445Z-23c7cf.jsonl) · [全部五份 JSONL](03-command-validation/jsonl/) |
| **4　三节点 mock 联调** | 早期三节点验证覆盖遥测和 dry-run。11 月 6 日最终映射为 001／002／003，EMS 向 001 发放电 200 W、向实体 002 发充电 200 W，003 为 Neutral。正式 mock 下发和两个设备 ACK 以原始 EMS 日志为证。 | [电脑节点启动](04-three-node/01-computer-simulators-online.png) · [早期 dry-run](04-three-node/02-early-three-node-dry-run.png) · [历史 PUBACK 截图](04-three-node/03-early-automatic-puback.png) · [电脑模拟器原始 JSONL](04-three-node/simulator-jsonl/) · [最终下发与 ACK](07-offline-recovery/ems-events-with-line-numbers.txt) |
| **5　Broker 发布权限** | 排查确定历史测试所用的开发账号可读设备数据，设备指令 topic 的发布受 ACL 限制。审计记录了拒绝发布仍出现 MQTT 3.1.1 PUBACK 的复现；最终有效链路由相同 ID 的设备 ACK 验证。 | [权限排查与证据边界](05-broker-acl/README.md) |
| **7　003 离线与恢复** | 003 遥测过期后，EMS 约 119 秒没有新决策或指令发布。003 重启后，EMS 恢复下发，001 与实体 002 返回新指令的 `accepted` ACK。 | [离线截图](07-offline-recovery/01-003-expired-no-decision.png) · [逐条关键日志](07-offline-recovery/ems-events-with-line-numbers.txt) · [完整 EMS 原始日志](07-offline-recovery/node-offline-recovery-ems.log.gz) |

## 第 3 项用例

| 用例 | 实体板 mock 回执 |
| --- | --- |
| 合法指令 | `accepted` |
| 同 ID、同内容重发 | `duplicate / already_accepted` |
| 同 ID、不同内容 | `rejected / command_id_conflict` |
| 过期指令 | `rejected / expired` |
| 错误设备 | `rejected / wrong_device` |
| 损坏 JSON | `rejected / invalid_json` |
| 功率超限 | `rejected / power_out_of_range` |

第 3 项的 EMS 收包截图和本地完整套件是不同场次，分别保留各自的 `command_id`。第 4 项历史模拟器 JSONL 来自 11 月 3 日，共 6 份，每份 300 条发送记录。当时电脑第三节点使用 `esp32-002-pc-test`。本次可获取材料中未发现 11 月 6 日 001/003 离线前后的电脑原始 JSONL，最终场次以 EMS 原始日志和截图核对。

## 第 7 项关键时间线

| 马来西亚时间 | EMS 原始日志 | 观察 |
| --- | --- | --- |
| 17:19:55–17:19:57 | 第 1067、1068–1072、1079 行 | 离线前的 001、002 自动指令均有对应 `accepted` ACK。 |
| 17:20:12.762 | 第 1131 行 | 单独记录 `esp32-003` 遥测过期并抑制决策。 |
| 17:20:12.762–17:22:11.801 | 第 1131–1151 行 | 无新 `DECISION_AUDIT`、`COMMAND_PENDING` 或指令 PUBACK。002 期间也短暂过期，告警在第 1137 行。第 1140 行再次单独记录 003 过期。 |
| 17:22:11.141–17:22:12.402 | 第 1151–1158 行 | 003 带新 `boot_id` 返回。EMS 使用三节点新遥测恢复决策，向 001 和 002 下发并分别收到 ACK。 |

恢复后指令 ID 为 001 的 `bf124289-079f-5b39-99ef-76eb1c0407de` 和 002 的 `22f6185a-b6a5-5603-b4a2-34611c08277b`。完整日志使用 gzip 无损保存。解压后 SHA-256 为 `ea5bc2753506647c9baab66740deac086611d9a33a164852dc233de7eb906882`。

[测试脚本与复现说明](REPRODUCE.md) · [证据来源与 SHA-256 清单](MANIFEST.tsv) · [延迟 ACK 补充材料](supplemental-delay/README.md)
