# 测试脚本和复现说明

以下步骤用于项目授权的 mock 环境。运行前核对测试 EMS 与设备所在的 broker、映射、下发账号 ACL 和模拟执行状态。密码按提示输入，固件凭据文件在本地创建。

## 实体板的指令校验

- Arduino IDE 选择 ESP32 Dev Module 与实际串口，串口监视器使用 115200 baud。固件目录为 [capstone_mqtt_ack_test](scripts/firmware/capstone_mqtt_ack_test/)。
- 将两个 `*.example.h` 复制为本地的 `wifi_secrets.h` 和 `mqtt_secrets.h`，填入本机凭据。归档的源快照为 `SIM_PROFILE=0`。最终三节点 002 买方工况使用 `SIM_PROFILE=1`。
- 依赖为 Arduino-ESP32 3.3.10、PubSubClient 2.8 和 ArduinoJson 7.4.2。Python 脚本需要 Python 3.10 以上及 `paho-mqtt==2.1.0`。

在本归档目录的 `scripts` 下运行。手动测试阶段先关闭 EMS 自动下发。

```powershell
python -m pip install -r requirements.txt
python .\mqtt_command_test.py --username esp32-002-pc-test --ca .\ca.crt --case valid --test-only
python .\mqtt_command_test.py --username esp32-002-pc-test --ca .\ca.crt --case all --test-only
```

## 三节点 mock 联调及离线恢复

映射为 `1:esp32-001,2:esp32-002,3:esp32-003`。实体板 002 跑买方 mock 固件，001 与 003 分别用下面两条命令在独立 PowerShell 窗口启动。`mqtt_telemetry_sim.py` 保留历史 001/PC-test 版本。`mqtt_telemetry_sim_node3.py` 从保存的模拟器源码按最终 003 配置重建，003 发电与负载均为 120 W。

```powershell
python .\mqtt_telemetry_sim.py --device esp32-001 --ca .\ca.crt --seconds 0 --test-only
python .\mqtt_telemetry_sim_node3.py --device esp32-003 --ca .\ca.crt --seconds 0 --test-only
```

1. 测试 EMS 收齐三节点新遥测和启动状态后，先保存 dry-run 决策，再启用 mock 下发。以匹配的设备 ACK 建立基线。
2. 只在 003 窗口按 `Ctrl+C`。保留 001、002 和同一个测试 EMS 进程。查到 003 遥测过期后，核对 EMS 在这段时间没有新的指令下发。
3. 用同一命令重启 003。记录新 `boot_id`，确认 EMS 收到新遥测后恢复决策与下发。按新 `command_id` 对照应用层 ACK。
4. 测试完成后关闭 mock 自动下发。保存两个电脑模拟器自动生成的 `scripts/logs/*.jsonl` 和本轮 EMS 原始日志。

## 归档副本检查

在 `scripts` 下运行 `python -m unittest discover -s tests -q`。归档前复跑通过 22 项电脑模拟器测试，MQTT 流程测试使用本地 loopback。另检查了 003 复现脚本的参数和 profile。本次归档未重新烧录实体板。
