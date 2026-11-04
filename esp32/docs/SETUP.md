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

## 电脑脚本

以下命令均在仓库 `esp32` 目录执行。脚本使用工作目录下的 `logs/` 保存新日志（已忽略），不修改 `evidence/` 中的历史日志。

```powershell
python -m pip install -r requirements.txt
python tools/telemetry_sim/mqtt_telemetry_sim.py --device esp32-001 --ca certs/ca.crt --seconds 300 --test-only
python tools/telemetry_sim/mqtt_telemetry_sim.py --device esp32-002-pc-test --ca certs/ca.crt --seconds 300 --test-only
```

上述两条遥测命令对应两个独立进程/账号，可按已确认的节点映射选择运行。电脑模拟器没有 `esp32-002` 的设备 profile。不要把 `esp32-002-pc-test` 的密码当成实体账号密码；EMS 必须采用双方约定的 device map。`simulated=true` 不会自动阻止 EMS 使用模拟值，运行前保持约定的模拟环境、关闭真实控制。

command/ACK 测试只针对 ESP-05 mock 固件；保持测试 EMS 的 `MQTT_COMMANDS_ENABLED=false`，避免多个命令发布者并发。

```powershell
python tools/command_ack/mqtt_command_test.py --username esp32-002-pc-test --ca certs/ca.crt --case valid --test-only
python tools/command_ack/mqtt_command_test.py --username esp32-002-pc-test --ca certs/ca.crt --case all --test-only
```

脚本提示输入该电脑账号密码，先等待同一次启动的新鲜 mock status/telemetry，再发 QoS 1、Retain=false 的命令并核对 ACK。测试账号需要读 `esp32-002/{status,telemetry,ack}` 并写 `esp32-002/command` 的权限；权限是否仍有效由 Broker 负责人确认。ESP32 普通发布使用 QoS 0，本地 write OK 不能代替订阅端收包。

## 编译与验证记录

本次整理的检查结果见 [VALIDATION_20261104.md](../evidence/VALIDATION_20261104.md)。[原始 2026-11-03 验证说明](../evidence/ORIGINAL_VALIDATION_20261103.txt) 和既有日志保留为溯源记录，不等于本次重新完成实物验证。

有原生 C++ 编译器时，可使用以下命令运行现有断言（`<ArduinoJson目录>` 为自行安装的 7.4.2 库目录，编译时不要定义 NDEBUG）：

```text
g++ -std=c++17 -I<ArduinoJson目录>/src tests/test_validation.cpp -o test_validation
./test_validation
```

输入规则测试不需要真实硬件。当前没有 STM32 UART 驱动或协议，因此其编译、线缆联通与硬件执行不在现有测试范围内。
