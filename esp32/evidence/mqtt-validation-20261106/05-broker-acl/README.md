# 5　Broker 发布权限排查

11 月 6 日的审计查到，历史测试 EMS 使用 `emsdev-ning292`。该账号能读取设备状态、遥测与 ACK，写入授权范围是开发测试 topic。对目标设备 `capstone/v1/esp32-001/command` 的发布受 ACL 限制。隔离复现记录显示，Mosquitto 拒绝写入时，MQTT 3.1.1 客户端仍可能显示 QoS 1 PUBACK。

- [项目审计报告及独立 Broker 复现](https://github.com/icenewtown/capstone-cloud-ems/blob/codex/ack-integration-audit-20261106/docs/ems_ack_integration_audit_20261106.md)
- [历史会话原始日志索引](https://github.com/icenewtown/capstone-cloud-ems/blob/codex/ack-integration-audit-20261106/evidence/teammate_live_command_audit_20261106.txt)
- [最终 mock 会话中配对的下发与设备 ACK](../07-offline-recovery/ems-events-with-line-numbers.txt)

历史截图里的 PUBACK 证明发布端完成了 MQTT 握手。最终联调中，同一 `command_id` 的 EMS `COMMAND_PENDING` 和设备 `COMMAND_ACK accepted` 证明应用层指令链路可用。
