# 环境、配置与联调

## Arduino 工程

| 项目 | 版本/设置 |
| --- | --- |
| 板卡 | ESP-WROOM-32；Arduino IDE 选择 ESP32 Dev Module |
| Arduino-ESP32 | 3.3.10 |
| PubSubClient | 2.8（ESP-03/04/05 需要） |
| ArduinoJson | 7.4.2（ESP-05 和主机 C++ 校验测试需要） |
| FQBN | esp32:esp32:esp32 |
| 电脑调试串口 | 115200 baud；COM 端口按实际选择 |
| Python | >=3.10，paho-mqtt==2.1.0 |

1. 阅读对应工程 README。每次只打开 `firmware/<工程名>/<工程名>.ino`，目录名与 `.ino` 名保持一致。
2. 将该目录的 `wifi_secrets.example.h` 复制为 `wifi_secrets.h`，仅在本地填写。MQTT 工程同样复制 `mqtt_secrets.example.h` 为 `mqtt_secrets.h`。ESP-00 不需要配置。
3. 安装上表依赖、验证编译后按实际端口上传。保持既有成功的板卡/Flash 设置；ESP-05 使用 NVS 保存遥测序号，不要在联调中随意擦除 NVS。
4. MQTT endpoint 保持原程序 `120.55.184.134:8883`，公共 CA 已在 MQTT 工程的 `broker_ca.h`；验证服务器证书。用户名为设备 `esp32-002`，密码由负责人私下提供。

## 电脑模拟与 command/ACK 联调

以下命令在仓库的 `esp32` 目录执行。脚本把密码交互式读入，不保存到日志或仓库。

```powershell
python -m pip install -r requirements.txt
```

### 先区分设备 ID 和登录用户名

Broker 登录用户名不自动决定 EMS Topic。当前运行时 EMS 映射为 `1:esp32-001,2:esp32-002,3:pending-node-3`。Topic 和 JSON 的 `device_id` 必须使用本次测试约定的节点 ID。

- `esp32-001` 和 `esp32-002` 是当前映射中的两个设备 ID。
- `esp32-002-pc-test` 是电脑测试账号名；它可以登录 Broker，但不是当前 EMS 映射中的设备 ID。
- `capstone/v1/esp32-002-test/command` 和 `capstone/v1/esp32-002-pc-test/command` 都不是当前节点 Topic。第二个节点使用 `capstone/v1/esp32-002/command`。
- 目前电脑 telemetry 模拟器只提供 `esp32-001` 和 `esp32-002-pc-test` 两个数据 profile。后者发出的样本不会被当前 EMS 设备映射当作 `esp32-002` 输入。不要把其本地 publish 成功当作 EMS 接收或决策通过。

### 电脑测试账号权限

截至 2026-11-04，Broker 的临时账号 `esp32-002-pc-test` 已获准：

| 权限 | Topic |
| --- | --- |
| 读取 | `capstone/v1/esp32-001/telemetry`、`status`、`ack` |
| 读取/发布 | `capstone/v1/esp32-001/command` |
| 读取 | `capstone/v1/esp32-002/telemetry`、`status`、`ack` |
| 读取/发布 | `capstone/v1/esp32-002/command` |

使用此账号的密码须由服务器负责人私下提供。不要把密码写入 GitHub、源码、日志或截图。该账号没有权限访问 `esp32-003`、`esp32-002-test`、`esp32-002-pc-test` 对应的 Topic 或任意其他设备。不要因为发布被拒绝就把权限扩成 `capstone/v1/#`。

设备账号 `esp32-001` / `esp32-002` 保持设备角色：各自发布自己的 `telemetry`、`status`、`ack`，订阅自己的 `command`。设备账号不能向 command 发布；电脑测试账号承担手动发 command 和查看 ACK 的角色。

### MQTTX 配置

- Host：`120.55.184.134`
- Port：`8883`
- MQTT 版本：`3.1.1`
- TLS：开启；使用仓库公共 CA 文件 `esp32/certs/ca.crt`，保持服务器证书和 IP 身份验证，不要关闭校验。
- Username：`esp32-002-pc-test`
- Password：由负责人私下提供。
- 并发连接使用不同 Client ID。

分别订阅需要观察的精确 Topic，例如：

```text
capstone/v1/esp32-001/telemetry
capstone/v1/esp32-001/status
capstone/v1/esp32-001/ack
capstone/v1/esp32-002/telemetry
capstone/v1/esp32-002/status
capstone/v1/esp32-002/ack
```

### 运行 ESP-05 mock ACK 测试

仓库里的 `tools/command_ack/mqtt_command_test.py` 当前固定针对 `esp32-002`。将 ESP-05 mock 固件烧录到测试板，板端用 `esp32-002` 设备账号登录并订阅其 command；电脑测试脚本用 `esp32-002-pc-test` 账号发布命令、订阅状态/遥测/ACK：

```powershell
python tools/command_ack/mqtt_command_test.py --username esp32-002-pc-test --ca certs/ca.crt --case valid --test-only
```

确认单条 valid 测试通过后，再运行 `--case all`。这个脚本目前不为 `esp32-001` 运行 ACK 闭环；虽然电脑账号有 001 command 权限，但必须有订阅该 Topic 且能按协议发布 ACK 的 001 mock 节点，才可以验证它的闭环。

### 当前验证边界

ECS EMS 容器运行镜像为 `cloud-ems-ecs:8aa8529`，当前设备映射仍包含 `pending-node-3`，且 `MQTT_COMMANDS_ENABLED=false`。因此：

- 当前电脑账号可以手动向 001/002 command Topic 发布；EMS 不会自动发布控制命令。
- 允许发布只表示 Broker 接受消息。若真实 ESP32 正订阅对应 Topic，它仍可能收到 command。测试时只使用 ESP-05 mock 固件并断开实际执行器，或确认设备处于安全测试状态；`--test-only` 只是电脑脚本的确认开关，不会隔离生产 Broker。
- 两节点或三节点的 EMS 决策/ACK 闭环尚不能仅凭此 ACL 变更宣称通过。需先将模拟器 profile、EMS 的设备映射和测试方案统一，并在服务器日志中确认 `TELEMETRY_ACCEPTED` 与相关 ACK。
- 当前变更解决的是电脑测试账号在 Broker 上的授权拒绝。该测试账号是临时权限，结束后应由负责人从 ACL 和密码库撤销。

相关 Topic 字段见 [MQTT contract](../../docs/mqtt-contract.md)，设备端 command/ACK 行为见 [COMMAND_ACK_PROTOCOL.md](COMMAND_ACK_PROTOCOL.md)。

## 编译与验证记录

本次整理的检查结果见 [VALIDATION_20261104.md](../evidence/VALIDATION_20261104.md)。[原始 2026-11-03 验证说明](../evidence/ORIGINAL_VALIDATION_20261103.txt) 和既有日志保留为溯源记录，不等于本次重新完成实物验证。

有原生 C++ 编译器时，可使用以下命令运行现有断言（`<ArduinoJson目录>` 为自行安装的 7.4.2 库目录，编译时不要定义 NDEBUG）：

```text
g++ -std=c++17 -I<ArduinoJson目录>/src tests/test_validation.cpp -o test_validation
./test_validation
```

输入规则测试不需要真实硬件。当前没有 STM32 UART 驱动或协议，因此其编译、线缆联通与硬件执行不在现有测试范围内。
