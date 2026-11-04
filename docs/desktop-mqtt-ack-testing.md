# 电脑客户端两节点 MQTT 与 ACK 测试

更新时间：2026-11-04。本文根据 GitHub `main`、ECS live ACL 和运行中 EMS 容器配置核对。

## 先看结论

- Broker：`120.55.184.134:8883`，TLS 必须开启并验证仓库 CA `esp32/certs/ca.crt`。
- 电脑端使用临时用户名 `esp32-002-pc-test`；密码由服务器负责人私下发放，仓库不保存密码。
- 电脑测试账号可查看 `esp32-001`、`esp32-002` 的 telemetry/status/ack，并读取/发布这两个设备的 command。
- `esp32-002-pc-test` 是登录用户名，不是当前 EMS 的设备 ID。Topic 使用 `esp32-001` 或 `esp32-002`；不要把用户名后缀拼进 Topic。
- 当前 EMS 映射是 `1:esp32-001,2:esp32-002,3:pending-node-3`，且 `MQTT_COMMANDS_ENABLED=false`。全三节点决策未就绪，EMS 不会自动发 command。

## 账号角色和 ACL

| MQTT 身份 | 可发布 | 可订阅 | 用途 |
| --- | --- | --- | --- |
| `esp32-001` | 自己的 telemetry/status/ack | 自己的 command | 设备或 001 模拟节点 |
| `esp32-002` | 自己的 telemetry/status/ack | 自己的 command | ESP-05 mock 或 002 模拟节点 |
| `esp32-002-pc-test` | `esp32-001/command`、`esp32-002/command` | 两节点的 telemetry/status/ack/command | 电脑端观察、手动发命令和核对 ACK |
| `ems` | EMS 服务按配置发布映射节点的 command | EMS 服务读取节点数据 | 云端服务；运行时命令开关目前关闭 |

设备账号不能发布 command，这是设备端角色的预期权限。电脑端测试账号也不能写 telemetry/status/ack、不能访问 esp32-003、不能访问任意通配 Topic。

Topic 全名如下；电脑账号订阅时请添加完整 Topic：

```text
capstone/v1/esp32-001/telemetry
capstone/v1/esp32-001/status
capstone/v1/esp32-001/ack
capstone/v1/esp32-001/command
capstone/v1/esp32-002/telemetry
capstone/v1/esp32-002/status
capstone/v1/esp32-002/ack
capstone/v1/esp32-002/command
```

以下 Topic 不在授权范围，也不属于当前 EMS 映射：

```text
capstone/v1/esp32-002-test/command
capstone/v1/esp32-002-pc-test/command
```

若 MQTTX 对以上 Topic 返回 `Not authorized (135)`，这是预期拒绝。正确的第二节点命令 Topic 是 `capstone/v1/esp32-002/command`。

## MQTTX 连接设置

| 字段 | 值 |
| --- | --- |
| Name | 自选，例如 `Capstone-ACK-Test` |
| Host | `120.55.184.134` |
| Port | `8883` |
| Protocol | MQTT 3.1.1 |
| SSL/TLS | 开启，加载 `esp32/certs/ca.crt` 并保持证书校验 |
| Username | `esp32-002-pc-test` |
| Password | 由服务器负责人私下发放 |
| Client ID | 每个并发连接使用不同值 |

连接后可以逐条订阅上表中的 telemetry/status/ack Topic。查看到 `status` 或 `telemetry` 只能证明该消息到达订阅客户端；发送端显示本地 publish 成功也不等于 EMS 已接受数据。

## ESP-05 mock 的 command/ACK 测试

当前仓库电脑 ACK 脚本固定操作 `esp32-002`，并会先检查新鲜 status/telemetry 中的 mock 标记。需让测试板运行 ESP-05 mock 固件，以 `esp32-002` 设备账号订阅自己的 command，并确保未连接真实执行器。然后在仓库 `esp32` 目录运行：

```powershell
python -m pip install -r requirements.txt
python tools/command_ack/mqtt_command_test.py --username esp32-002-pc-test --ca certs/ca.crt --case valid --test-only
```

确认 valid 用例成功后再运行完整 mock 用例：

```powershell
python tools/command_ack/mqtt_command_test.py --username esp32-002-pc-test --ca certs/ca.crt --case all --test-only
```

该脚本连接服务器 Broker，向 `capstone/v1/esp32-002/command` 发布 QoS 1、Retain=false 的 mock 命令，再等待同一 `command_id` 的 ACK。它不验证 esp32-001 的 ACK 闭环。尽管测试账号获准发布 001 command，只有 001 mock 节点订阅并发布 ACK 后，才能验收 001 闭环。

## 电脑遥测模拟的 EMS 限制

`esp32/tools/telemetry_sim/mqtt_telemetry_sim.py` 当前只有 `esp32-001` 和 `esp32-002-pc-test` profile。第二个 profile 会把用户名和消息里的 `device_id` 都设为 `esp32-002-pc-test`，发布到 `capstone/v1/esp32-002-pc-test/telemetry`。该测试 Topic 不在 EMS 映射里，不能用于证明 EMS 把样本作为 `esp32-002` 输入或完成两节点决策。要验证当前映射中的 001/002 输入，需要使用 `esp32-001` 与 `esp32-002` 的身份，或先由代码维护者把模拟器与 EMS map 配置一致。

第三个 EMS 节点仍为占位名 `pending-node-3`。因此两节点消息、Broker 权限或本地脚本通过都不能单独证明完整三节点 EMS 决策。

## 安全和验收边界

- 测试账号拥有两个 live command Topic 的读写权限。连接到这些 Topic 的真实设备也可能收到命令。仅在 ESP-05 mock 下测试，或先让真实执行器与测试设备断开，并确认现场处于安全状态。
- `--test-only` 是主机脚本的显式确认开关，不会创建隔离 Broker，也不会拦截其他客户端。
- `MQTT_COMMANDS_ENABLED=false` 只关闭 EMS 自动 command 发布；它不会阻止获授权的电脑客户端手动发布。
- 本文和 ACL 记录授权范围，不代表 2026-11-04 已通过真实服务器 ACK 闭环。服务器端仍需看到脚本相关 ID 的 ACK，组员再保存测试日志。
- 测试结束后，服务器负责人应从 ACL 移除临时账号规则、删除其密码哈希，并通过受控 Broker 管理流程应用变更。不要只删 GitHub 文件而留下 live 权限。

相关资料：[MQTT topic contract](mqtt-contract.md)、[ESP32 联调步骤](../esp32/docs/SETUP.md)、[command/ACK mock 协议](../esp32/docs/COMMAND_ACK_PROTOCOL.md)。
