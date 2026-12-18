# 单套 STM32–ESP32 拒绝闭环实测（2026-11-25）

## 接线与软件

- STM32L072CZ 板 J4-3（PA2/USART2 TX）→ ESP32 GPIO16（RX2）；ESP32 GPIO17（TX2）→ J4-4（PA3/USART2 RX）；J4-2 → ESP32 GND。用户确认三根线已连接，两板分别由 J-Link 和 USB 供电。
- STM32 Buck 镜像 `BOARD_LINK_UEXT=1`、`POWER_STAGE_ARMED=0`，HEX SHA-256 `302093B5D758E84053B1B76ED54B375A6A7CFD747BD272F37E0EE3AD253A6D59`，J-Link 烧录后 39,424 个 HEX 数据字节读回一致。
- ESP32 的无网络串口探针和 MQTT 拒绝测试固件均由 Arduino CLI 上传并逐段校验。MQTT 固件只在显式 `CAPSTONE_BOARD_LINK_CONTROL_TEST=1` 构建时订阅命令；默认源码仍为 0。测试环境使用本地忽略的凭据文件，未入 Git。
- J-Link V9.78 首次对运行中的 STM32 烧录时，RAMCode 在 `0x20000078` 读回不一致。失败前后完整 192 KiB Flash SHA-256 均为 `AD945A281278B11A223348ECED5CA8DDC3873D9D6303F9D1CAE541F4A25CD346`，说明该次失败未改写 Flash。停核后的 RAM 测试受运行中 DMA 影响；复位后立即停核，同址 8 字节写入、读回、恢复通过。随后以 100 kHz 复位即停核完成烧录和读回校验。探针固件未更新。

## 实物 UART 结果

第一次新镜像使用主循环轮询 RX 时，三次命令无 ACK；改为 USART2 RX 中断缓冲后，第 2、3 次收到 ACK，第 1 次仍因启动时串口半帧超时。加入串口启动换行同步和 100 ms 半帧空闲清理后，连续三次均收到 `hardware_locked`、`fault=0x00010001`、`power_armed=0`。随后执行六用例：

| 用例 | STM32 实测结果 |
| --- | --- |
| 有效 1 W CHARGE | `hardware_locked`，`power_armed=0` |
| 同一命令 ID 重发 | `duplicate` |
| 旧状态帧序号 | `stale_frame` |
| 1 ms TTL | `expired` |
| 损坏 CRC | 无 ACK，探针超时；未将其视为执行成功 |
| 坏帧后新命令 | `hardware_locked`，确认恢复 |

探针最终打印 `SUITE_PASS power_armed=0`。接收端仍报告板级故障 `0x00010001`；传感器及故障位需另行核对。

## Broker 命令路径

ESP32 固件串口日志显示 `wifi=OK time=OK mqtt=OK`、STM32 帧持续递增、`telemetry=disabled`。授权 EMS MQTT 客户端收到新状态后，以 QoS 1、Retain=false 发送单条 1 W、5 秒 TTL 的 `CHARGE` 人工命令 `board-check-8b70dae81157`。Broker 返回同 ID 的 ACK：`result=rejected`、`reason=hardware_locked`、`source=stm32`、`stm32_fault_mask=65537`、`stm32_power_armed=false`、`controller_applied=false`、`simulated=false`。测试程序输出 `BOARD_REJECTION_PATH_OK`。ESP32 后来恢复为同一 MQTT 测试镜像，上传校验通过。

断线模拟：在功率级锁定条件下，由 J-Link 暂停 STM32 6 秒再恢复。Broker 观察者先收到 `stm32_uart_link_fresh=false` 的新状态，随后收到 `true` 的恢复状态，输出 `LINK_STALE_REPORTED` 和 `LINK_RECOVERED_REPORTED`。该测试模拟板端停止发帧，未拔动实体线；未在静默窗口内发送命令。

电脑时钟在测试时比云服务器 UTC 快约 246 秒；人工命令按实测时差调整签发时间。未修改电脑系统时钟。此时差若不处理，ESP32 会把从电脑直接签发的命令视为未来时间。

## 尚未验收

- 当前故障 `0x00010001` 包含传感器故障；电压、电流方向、温度与 SOC 未校准，未发布真实 MQTT telemetry。
- 未实现或测试功率设定值执行、充电、停机和三节点自动下发。EMS 自动命令保持关闭。
- 用户目前只知电芯是 18650/标称 3.7 V，具体型号未知且没有 3S BMS。按项目 `manual/2-safety.md` 的锂电池要求，实际 3S 充电需先确定电芯型号与数据手册、匹配的 3S BMS、正极保险丝及逐节电压，再用限流电源低功率验收；本次未连接电池。
