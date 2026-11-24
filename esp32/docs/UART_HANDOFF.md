# 给硬件成员：ESP32 ↔ STM32 串口交接

## 先确认当前边界

2026-11-24 实物接线使用 STM32 板的 J4 UEXT：J4-3（USART2 TX／PA2）→ ESP32 GPIO16，J4-2（GND）→ ESP32 GND。STM32 已烧录 `BOARD_LINK_UEXT=1`、`POWER_STAGE_ARMED=0` 的 Buck 镜像；ESP32 USB UART 探针实收连续 `MPPT1` 帧（序号 13–22），其中 `power_armed=0`。探针启动文字仍写 J7，这是旧接线说明，实际接收引脚 GPIO16 没变。随后烧录并校验了本地只读 MQTT 集成固件；ESP32 连接 `Staff` Wi-Fi、NTP 和 Broker TLS/MQTT。独立 MQTT 订阅者于 2026-11-24T04:27:12Z 收到非 retained 的新 `esp32-002/status`：`execution_mode=diagnostic`、`simulated=false`、`controller_applied=false`、`stm32_uart_link_fresh=true`、`stm32_frame_sequence=1120`、`stm32_fault_mask=65537`、`stm32_power_armed=false`。这证实只读状态送达 Broker；原始 ADC 值未经实物校准、故障位非零，尚不能当作完整 EMS telemetry。

GitHub `main` 的 ESP-05 实际运行路径：`模拟数值 → ESP32 → MQTT/TLS → EMS`，以及 `EMS command → ESP32 校验/去重 → 模拟接受 → mock ACK`。

要补齐的硬件路径：`STM32 测量帧 → ESP32 解析 → telemetry`，以及 `有效 command → ESP32 串口发送 → STM32 本地检查/执行 → 反馈帧 → ESP32/EMS`。

**GitHub `main` 没有已实现的 UART 线缆协议。下表中的 MQTT JSON 字段已存在；本地只读候选的帧结构与引脚见下文，双向控制事务和实物联调仍待完成。本文件不能被当成已落地的双向 STM32 串口协议。**

2026-11-23 本地对接分支 `codex/stm32-uart-readonly` 增加了一个**尚未联调的只读候选**：MPPT-1210-HUS 的 STM32 USART1 以 115200 8N1 发出 `MPPT1` 测量/无效帧，ESP-05 的 `Serial2` 在 GPIO16 接收并校验 CRC、字段、序号和静默超时。板端 J7-3 TX 接 ESP32 GPIO16 RX，J7-4 接 ESP32 GND；ESP32 TX 未分配，J7-2 暂不接。这只是源码实现与主机测试，用户确认尚未接线。完整字段、CRC 和缺失测量边界见板端仓库的 `ESP32_UART_LINK.md`。接收值只进入 ESP32 状态诊断，不转发云端命令。此本地分支默认 `CAPSTONE_BOARD_LINK_DIAGNOSTIC=1`：不订阅命令、不发布模拟或真实遥测；原 ESP-05 模拟遥测与 mock ACK 仅在显式设为 0 时运行。其余 UART 事务、真实功率限值和 MQTT 映射仍按下表待确定。

候选分支的 `status` 消息增加 `stm32_uart_link_fresh` 和 `stm32_measurement_fresh`。仅在收到新鲜板端帧时附带 `stm32_fault_mask`、`stm32_power_armed`、`stm32_frame_sequence`；仅在测量帧也新鲜时附带 `stm32_lv_mv`、`stm32_hv_mv`、`stm32_inductor_ma`、`stm32_load_ma`、`stm32_battery_temp_cC`。这些名称是原始板级诊断，不是 `telemetry` 的 SOC、母线、发电或负载功率字段。`status` 常规每 15 秒一次；在只读模式下，链路/测量新鲜状态、故障位或功率锁状态变化时，最多每秒额外尝试一次更新。接收端新鲜阈值为 3 秒；观察者仍应检查消息时间，不能把 retained status 当作当前实测。`mqtt.publish()` 成功只证明本地写入，并非 Broker/EMS 已收到。

`status` 还给出从 ESP32 启动起的 `stm32_uart_bytes_seen`、`stm32_frames_accepted`、`stm32_frames_bad`、`stm32_frames_out_of_order`、`stm32_lines_overflow`。它们帮助区分无字节、坏帧、旧序号和超长行；32 位计数会回绕。

链路新鲜时，`status` 给出 `stm32_board_uptime_ms` 与 `stm32_frame_age_ms`（ESP32 收到该帧至发布状态的时间）。测量也新鲜时，另给出 `stm32_sample_age_at_send_ms`（板端打帧时的 ADC 年龄）及两段时间相加的 `stm32_sample_estimated_age_ms`。后者是诊断估计值，未计入串口在途延迟；所有年龄只随对应的新鲜字段一起出现，不把旧测量重新标成当前值。

独立的 [USB 串口诊断固件](../firmware/stm32_uart_probe/stm32_uart_probe.ino) 已在 2026-11-23 烧录到 COM5 的 ESP32-D0WD-V3，Flash 写入校验通过，USB 串口可见每 5 秒一次的 `UART_PROBE` 心跳。用户确认此时只连了 ESP32 USB，两板没有接线；`bytes=0` 是预期结果。此诊断固件不联网、不发布 MQTT、不发送 UART 命令。烧录前的 4 MB Flash 完整备份位于用户电脑的本地 Temp 目录，文件名 `capstone-esp32-COM5-before-uart-probe-20261123.bin`；其中可能包含原有设备凭据，需私下保存。

当前帧没有板端启动 ID。ESP32 在 3 秒链路新鲜窗口内只接受向前递增的帧序号；单凭板端 uptime 变小不能判为重启。超过 3 秒无有效帧后允许重新建立序号基线。这样板端快速重启时最多会暂时丢弃新帧，避免在线期间把倒退的旧帧当作新测量；在引入控制命令前仍需设计明确的板端会话标识与防重放规则。

## STM32 → ESP32：测量与状态

硬件成员需要提供以下测量内容。右栏区分由哪一侧生成，避免要求 STM32 实现 MQTT/UTC/NVS。

| MQTT 字段 | 类型 / 单位 | STM32 / ESP32 分工 |
| --- | --- | --- |
| soc_pct | 有限数值，%（0–100） | STM32 提供真实 SOC；估算方法由硬件组确定 |
| vbus_v | 有限数值，V | STM32 提供母线电压 |
| ibat_a | 有限数值，A | STM32 提供电池电流；充放电正负号待双方确定 |
| pgen_w | 有限数值，W | STM32 提供发电功率；采样位置与计算方式待确定 |
| pload_w | 有限数值，W | STM32 提供负载功率；采样位置与计算方式待确定 |
| faults | 字符串数组；正常为 [] | STM32 提供保护/故障状态；二进制故障位到字符串的映射待确定 |
| schema_version | 整数 1 | ESP32 封装 MQTT 时生成 |
| device_id | esp32-002 | ESP32 配置，与 MQTT 用户名/主题一致 |
| sequence | 整数，不超过 2^53−1 | ESP32 使用已实现的 NVS 预留序号；STM32 若有帧序号，应单独命名 |
| timestamp_utc | UTC 字符串 | ESP32 校时后生成；UART 应另带采样计数/时刻以判断数据年龄 |
| boot_id | 启动标识字符串 | ESP32 生成，供会话关联 |

当前 ESP-05 每 1000 ms 发布一条模拟遥测；这不是已经约定的 STM32 采样频率。默认 SIM_PROFILE=0 的固定值为 SOC=50、Vbus=48、Ibat=0、Pgen=120、Pload=120；SIM_PROFILE=1 是另一模拟场景。真实版本必须替换这些值及模拟标记，并增加“完整帧有效 + 测量未过期”检查，不能用固定值或零填补缺失测量。

## ESP32 → STM32：有效控制目标

| 字段 | 已有云端语义 | 串口实现需要保留的含义 |
| --- | --- | --- |
| command_id | 1–64 字符；字母、数字、-_.: | 命令关联、反馈和去重；若映射成短事务号，ESP32 必须保留映射 |
| action | CHARGE / DISCHARGE | 明确方向；当前以电池充/放电命名，物理电流方向要共同确认 |
| target_power_w | 有限非负数，单位 W | 与 action 分开表达；不转换成带符号功率，除非双方确定映射 |
| expires_at_utc | 命令到期 UTC | ESP32 校验；UART 有效时长/STM32 单调截止时刻的传递规则待确定 |
| mode | 当前只允许 NORMAL | 是云端运行模式，不是 PWM、占空比或 MPPT 参数 |
| device_id / target_boot_id | 设备与可选会话约束 | ESP32 校验；如需要控制板会话防重放，应另加 STM32 会话标识 |
| source_sequences / trading_price_token_per_Wh | 数据溯源 / 价格审计 | 在 ESP32/EMS 保留，当前不用于实时功率环 |

云端新命令有效期必须大于 0 且不超过 30 s；现有测试脚本用 15 s。**300 W 是 mock 软件上限，真实设备功率限值尚未确定。** 0 W 目前只表示零功率目标，不等于已经定义的急停或故障复位。现有校验器不接受 action=STOP，增加指令类型需同步升级双方协议。

## STM32 → ESP32：命令反馈

硬件组需要与 ESP32 组确定反馈至少包含：原事务/命令关联、接收/拒绝结果、原因、当前控制模式、本地保护状态、反馈序号和时刻。是否已应用设定值、是否达到目标功率应分开表达；前者也不能替代真实测量。

现有 MQTT ACK 的 `result=accepted`、`execution_mode=mock`、`simulated=true`、`controller_applied=false` 固定描述模拟控制器。未来真实版本必须另行确定 ACK 和控制板反馈的状态机，不能只把 `controller_applied` 改成 true。无 ACK、无串口反馈、超时或断线，都不能推断已执行；重复命令不能再次施加动作。

## 改哪几处代码

| 接入点 | 文件 / 函数 | 当前行为 | 后续工作 |
| --- | --- | --- | --- |
| A：云端接收 | [主程序](../firmware/capstone_mqtt_ack_test/capstone_mqtt_ack_test.ino) `onCommand()` | 原始 JSON 入队 | 保持回调短小；不要未校验就转发 UART |
| B：测量上报 | 同上 `publishSimulatedTelemetry()` | 固定模拟测量 + ESP32 元数据 | 用有效 STM32 采样快照替换模拟值；真实上报函数另命名 |
| C：目标分发 | [ack_extension.h](../firmware/capstone_mqtt_ack_test/ack_extension.h) `processCommand()` | `validate()` → 去重 → 排队 ACK → 更新 mock 状态 | 增加有界 UART 发送、事务映射、反馈/超时处理；保留验证/去重语义 |
| D：输入规则 | [command_validation.h](../firmware/capstone_mqtt_ack_test/command_validation.h) `validate()` / `Deduper` | JSON、设备、功率、TTL、启动与去重 | 硬件组确定真实限值后，另行实现真实控制策略 |
| E：回执上报 | `ack_extension.h` `queueAck()` / `flushAck()` | 生成 mock ACK；QoS 0 发布 | 将真实执行反馈与接受状态区分；保留命令关联 |
| F：后台循环 | 主程序 `setup()` / `loop()` | 网络、校时、MQTT、mock 生命周期 | 另加 UART 初始化与非阻塞收帧；不得让串口等待阻塞 MQTT 维护 |

## 串口参数与帧规则：待双方填写

| 项目 | 当前状态 |
| --- | --- |
| STM32 具体型号/板卡、使用的 USART/UART、ESP32 的 UART 实例 | 待确定 |
| 两端 TX/RX/GND 引脚、接口电气标准/电平/是否需要转换器 | 待硬件成员确定 |
| 波特率、数据位、校验位、停止位、流控 | 待确定；电脑日志 115200 不代表数据接口参数 |
| 二进制帧 / 文本帧、帧头/尾、长度、版本、消息类型 | 待确定；本次没有私自指定 JSON 行或二进制格式 |
| 字节序、浮点或定点、比例系数、CRC 算法与覆盖范围 | 待确定 |
| 最大帧长、截断/粘包/错帧后的恢复、接收超时 | 待确定 |
| 采样周期、上报周期、心跳周期、数据过期阈值 | 待确定 |
| 命令序号/关联、去重窗口、重发次数与超时 | 待确定 |
| 断网/断串口/过期/重启后的本地策略、功率和电流限值 | 待硬件/控制组确定 |
| 故障码、故障锁存/复位、保护优先级 | 待硬件/控制组确定 |

## 双方联调验收顺序

1. 确认上表后，先验证测量帧解析、单位、方向和故障码；对照真实或受控输入，不使用模拟 telemetry 证明采样已接通。
2. 测试分段帧、连续帧、损坏校验、超长帧、静默和过期；确认不会产生伪测量。
3. 在约定的台架条件下验证合法目标、拒绝、重复、过期、超限、STM32 无反馈和本地保护覆盖；逐条保存相同 command_id 的上下行记录。
4. 对照 UART 反馈、MQTT ACK 与后续 telemetry，再确认硬件执行。当前仓库的 mock 测试不覆盖这些硬件验收项。
