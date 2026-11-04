# 历史联调证据索引

这里保留本地已有日志；本次整理没有向 Broker 发送测试消息或烧录开发板。

| 日志 | 记录数 | 结果摘要 |
| --- | --- | --- |
| [command-ack-20261104T064308Z-b98b92.jsonl](command_ack/command-ack-20261104T064308Z-b98b92.jsonl) | 4 | suite_pass=[["valid"]] |
| [command-ack-20261104T064445Z-23c7cf.jsonl](command_ack/command-ack-20261104T064445Z-23c7cf.jsonl) | 28 | suite_pass=[["valid", "duplicate", "id-conflict", "expired", "wrong-device", "bad-json", "out-of-range"]] |
| [command-ack-20261104T065155Z-0f17fc.jsonl](command_ack/command-ack-20261104T065155Z-0f17fc.jsonl) | 4 | suite_pass=[["valid"]] |
| [command-ack-20261104T065250Z-a82c55.jsonl](command_ack/command-ack-20261104T065250Z-a82c55.jsonl) | 4 | suite_pass=[["valid"]] |
| [esp32-001-20261103T123331Z-ea531b.jsonl](telemetry_sim/esp32-001-20261103T123331Z-ea531b.jsonl) | 300 | 模拟遥测本地写出记录；不是 EMS 接收证明 |
| [esp32-001-20261103T125502Z-2da421.jsonl](telemetry_sim/esp32-001-20261103T125502Z-2da421.jsonl) | 300 | 模拟遥测本地写出记录；不是 EMS 接收证明 |
| [esp32-001-20261103T130648Z-cbc4fb.jsonl](telemetry_sim/esp32-001-20261103T130648Z-cbc4fb.jsonl) | 300 | 模拟遥测本地写出记录；不是 EMS 接收证明 |
| [esp32-002-pc-test-20261103T123006Z-505335.jsonl](telemetry_sim/esp32-002-pc-test-20261103T123006Z-505335.jsonl) | 300 | 模拟遥测本地写出记录；不是 EMS 接收证明 |
| [esp32-002-pc-test-20261103T125404Z-805a78.jsonl](telemetry_sim/esp32-002-pc-test-20261103T125404Z-805a78.jsonl) | 300 | 模拟遥测本地写出记录；不是 EMS 接收证明 |
| [esp32-002-pc-test-20261103T130720Z-0faf3a.jsonl](telemetry_sim/esp32-002-pc-test-20261103T130720Z-0faf3a.jsonl) | 300 | 模拟遥测本地写出记录；不是 EMS 接收证明 |

command/ACK 日志中的 execution_mode=mock 和 controller_applied=false 明确表示模拟接受。完整套件通过只代表日志对应的 mock 用例，不代表 STM32 已执行、实际功率达到目标或本次重新完成了联调。
