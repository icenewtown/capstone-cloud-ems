# 截图摘录

以下四张原图涉及终端或配置界面。归档保留与验收相关的输出摘录，保留可对应的原始日志。

## 网络重试与恢复

- 串口截图 `image(20261104-070537).png` 记录 Wi-Fi 和时间同步为 `OK`、MQTT 为 `WAIT`。一次 TLS 连接报错后显示 `Broker retry in 30000 ms`。
- 随后的合法指令回归截图 `image(20261104-102138).png` 显示指令 `6690bb8d-3df4-4587-8166-cdfe18996aaf` 通过，设备返回 `accepted`，`mock_count=1`。串口与脚本截图为独立记录。[对应原始 JSONL](03-command-validation/jsonl/command-ack-20261104T102055Z-86f516.jsonl)

## MQTTX 状态

MQTTX 截图 `image(20261105-103822).png` 在 `capstone/v1/esp32-002/status` 显示 `state=online`、`firmware=capstone-ack-mock-v1`、`command_handling=validate_ack_mock`、`execution_mode=mock`、`controller_applied=false`、`sequence_storage_ok=true`。[MQTTX 遥测截图](02-mqtt-transport/02-mqttx-telemetry.png)

## 完整校验套件

本地测试截图 `image(20261104-064609).png` 显示 `ALL REQUESTED CASES PASSED`。完整套件记录了 9 个步骤，覆盖验收首页所列的 7 类用例。[完整套件原始 JSONL](03-command-validation/jsonl/command-ack-20261104T064445Z-23c7cf.jsonl)
