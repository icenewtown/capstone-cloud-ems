# MPPT-1210-HUS 软件迁移审计（2026-10-22）

## 2026-11-23 串口对接阶段更新

本地 GitHub ESP-05 原先只有模拟遥测和 mock ACK，没有 STM32 UART 帧协议。现已在本仓库加入只读候选 `MPPT1` 帧（`App/Src/mppt_esp_link.c`、`ESP32_UART_LINK.md`），正常锁定构建由 USART1 PA9 每秒发出带 CRC 的新鲜测量或不含测量数值的无效帧。ESP32 独立本地分支 `codex/stm32-uart-readonly` 已加入 GPIO16 `Serial2` 接收、严格解析和状态诊断；默认不订阅命令，也不发布模拟或真实 telemetry。用户确认两板尚未接线；ESP32 已通过 USB 烧录独立只读串口探针并验证串口心跳，尚无物理 STM32 UART 实收或真实 MQTT 联调结果。此前 STM32 烧录的仅是 LED 诊断 HEX，正常固件未烧录。板上电感、两颗最大电容和 F1 仍未确认装好，功率级保持编译硬锁。

本阶段重新执行 `tools/test_host.ps1` 通过；`tools/build_locked_profiles.ps1 -Profile all` 的 Buck、Boost、Auto、LED 四档均为 0 Error / 0 Warning。另用 `tools/export_locked_hex.ps1 -Profile buck` 重建并导出完整功率锁定 Intel HEX，校验记录校验和、Flash 地址、向量表和 EOF；具体结果见 `ESP32_UART_LINK.md`。ESP32 只读诊断模式与显式 mock 模式均用 Arduino-ESP32 3.3.8 和占位配置编译通过，但集成联网固件未烧录，电脑上没有实际网络凭据。当前尚缺实物串口接收、采样/电流方向校准、SOC 来源、母线与功率字段定义、控制事务和真实执行反馈；不能解除功率锁。

## 证据边界

以下保留 2026-10-22 原始迁移阶段的审计快照；其中“本轮”指当时的迁移工作。最新串口、Git 和烧录状态以上方 2026-11-23 更新为准。

本仓库以本地 KiCad 图纸 `mppt-1210-hus.kicad_sch` 的 rev 0.7.1、上游
`E:\1.MCU\libresolar` 的 `mppt_1210_hus.dts` 和现有 STM32L072 Keil/CubeMX 工程为依据。
引脚表是**图纸/上游代码核对结果**，不是对已焊实板的电气验收。
本轮只有主机单元测试与 Keil 编译，没有烧录、示波器测量或真实能量流测试。

默认 `POWER_STAGE_ARMED=0`，且当前 `main.c` 对非零值直接报编译错误；要解除硬锁，
必须在今后的硬件验收后明确修改源代码并重新审计。持久化配置只恢复电池种类、节数、容量和 2 A 以内的软件限流；
功率、负载和 USB 的使能请求上电均为零。GEL 六节是软件示例预设，**不是连接真实电池的许可**。

## 三方对照

| 板级功能 | v0.7.1 / 上游引脚 | CubeMX / 本地代码 | 当前状态 |
|---|---|---|---|
| 低压/高压母线 | PA0 / PA1，ADC 0 / 1 | ADC 扫描第 0 / 1 路 | 生成并编译；比例待实测 |
| 负载/电感电流 | PA5 / PA6，ADC 5 / 6 | ADC 扫描第 2 / 3 路 | 生成；零点与方向待实测 |
| 电池/MCU 温度、VREF | PA7；ADC 18 / 17 | 扫描次序 PA7、VREFINT、TEMPSENSOR | 生成；NTC/校准待实测 |
| 电流基准 DAC | PA4，DAC OUT1 | CubeMX DAC1 CH1；启动时写 409/4095 | 编译；电压待实测 |
| 半桥 | PB0/PB1，TIM3 CH3/CH4 | 中心对齐，ARR=320、PSC=0；应用层 CH4 反相和 7 tick 比较错位 | 仅软件配置；无死区实测 |
| 负载、USB、PV 分压、BOOT0 | PC13、PB10、PC14、PB12 | 默认低；PV 分压采样时高；BOOT0 始终低 | 引脚配置完成，极性待实测 |
| LED Charlieplex | PB13、PB14、PB2 | `Led_Update` / 静态诊断构建 | 软件已编译；当前固件未重烧 |
| 调试/UEXT 串口 | USART1 PA9/PA10；USART2 PA2/PA3 | 115200，CSV / 自定义 `V1` 命令 | 编译；线路通信待实测 |
| UEXT I²C/SPI | PB6/PB7；PB3/PB4/PB5，PA15 CS | 初始化，CS 默认高 | 没有外设事务驱动 |
| 调试口 | PA13/PA14 | SWD 保留 | 已配置 |
| 独立看门狗 | IWDG / LSI | 约 2 s，调度正常时每 250 ms 刷新 | 编译；复位行为待实测 |

## 上游功能 → 目标模块 → 迁移状态

| 上游功能 | 本地实现 | 状态与差异 |
|---|---|---|
| `dcdc.cpp` / `half_bridge.c` | `mppt_core.c`、`main.c` 的受控 TIM3 接口 | Buck/Boost/Auto 的基本判定、软启动、CC/CV/MPPT 请求已实现；尚不是逐状态等价移植。Boost/Auto 能量流未实板验证。 |
| `bat_charger.cpp` | `mppt_profile.c`、`mppt_core.c` | Flooded/GEL/AGM/LFP/NMC/NMC-HV 参数和 Bulk/Topping/Float 框架；主动均衡未开放，完整阶段/恢复/温补行为仍待上游逐条对照。 |
| `daq.cpp` / `daq_driver.c` | CubeMX ADC/DMA、`mppt_sensor.c`、`main.c` | 七路采样、VREF 修正、零点校准及超时/饱和检查；分压、电流正反向与 25 °C NTC 换算已有主机用例，实板精度与保护时延待验证。 |
| `load.cpp` / `load_driver.c` | `mppt_core.c`、PC13/PB10 输出 | 欠压断开与 60 s 恢复、手动请求；负载短路硬件比较器仅其他板适用，本板按采样电流判定。 |
| ThingSet/存储 | `mppt_protocol.c`、`mppt_storage.c`、`mppt_eeprom_hal.c` | 不兼容 ThingSet；USART2 `V1` 查询/修改/保存、CRC 双槽。EEPROM 断电写入仅主机模型通过，物理 EEPROM 未测。无持久故障日志。 |
| LED / IWDG | `main.c`、CubeMX | LED 调度和独立看门狗已编译；故障状态看门狗仍刷新，只有调度停滞才停喂。 |
| 上游主动熔断保险丝动作 | 无 | 刻意不迁移；仅锁存高边疑似短路。 |
| PWM-switch / OLED | 无 | 本板不适用。 |

## 已执行的软件门槛

1. `tools/test_host.ps1` 用 MinGW GCC 的 `-std=c11 -Wall -Wextra -Werror -pedantic`
   编译并运行通过；覆盖三种方向基本转移、软启动失败、过压、正反向过流、温度、
   ADC 停更/饱和/VREF/NTC/工厂常数错误、分压及电流换算、疑似高边短路、掉源、计时回绕、
   串口畸形/溢出、双槽 CRC 与提交中断。
2. `tools/build_locked_profiles.ps1 -Profile all` 全量构建 Buck、Boost、Auto、LED 四档，
   每档均为 0 Error / 0 Warning，且生成项目的 `POWER_STAGE_ARMED=0`。
   LED 档仅对刻意未引用的正常控制函数抑制 unused 警告。
3. Keil 输出位于忽略的 `Objects/`、`Listings/`。`libersolar.cgen.yml` 已同步新增 HAL
   依赖；CubeMX 再生成后须检查该清单以及 `main.c` User Code 是否保留。

本轮最终构建的映像尺寸与 SHA-256（AXF，含调试信息；不是已烧录映像）：

| 档位 | Code / RO / RW / ZI 字节 | AXF SHA-256 |
|---|---|---|
| Buck | 39052 / 1276 / 12 / 3036 | `F71B74A96100D3D5F5CDA499705442C66531DAD67E4E1A01C752C4882BFD8793` |
| Boost | 39040 / 1276 / 12 / 3036 | `76C5CED63DABFB3CB7836739F1205EB9C36858241D587C5EB49134BC1895FB82` |
| Auto | 39040 / 1276 / 12 / 3036 | `C6DB5C49D475A4F856C608FB4D03DF6A8EC9DAE4ED6F5929B71B437FF8238793` |
| LED | 16068 / 288 / 12 / 2364 | `E996B6AF1A050E2B7B2A6B2E7B04FBC7C913CD08B86F50F2A218354BBBA63277` |

静态段大小已记录；栈高水位和堆栈最坏情况仍没有运行证据。旧固定占空比和
示波器诊断控制分支已删除，正常构建只经新的纯控制核申请输出。

CubeMX 6.18.1 CLI 加载此 `.ioc` 时仍报告一个 `VP_RIF_VS_RIF1` 虚拟引脚诊断和
ADC DMA 参数 `currently not set` 诊断；随后显示 `OK` 并生成了七路 ADC、DMA1 Channel1
循环半字配置、TIM3 与 IWDG。**不能据此把 `.ioc` 判定为无警告**；以后需在图形界面核对
DMA 请求绑定，并排除版本/数据库导入差异。

## 尚未达到的发布门槛

- 软件功能等价性：上游 Nanogrid 模式与完整充电阶段还需逐状态对照和轨迹回归；
  当前控制器是安全锁定的第一版重实现，不是可用于真实电池的完整产品固件。
- 结构：零点校准、LED、串口轮询和半桥寄存器封装仍有逻辑留在 `main.c` User Code；
  下一步应继续提取板级驱动并让 `main.c` 只负责启动和调度。
- 可靠性：持久故障记录、EEPROM 物理写入/断电验证、看门狗停调度复位、栈高水位测试未完成。
- 上板：PWM 两路极性/无重叠、约 219 ns 比较错位的真实门极死区、50 kHz、ADC 精度、
  快速保护时延、MOSFET 温升、Boost/Auto 能量方向均未验证。**不得解锁功率构建**。
- 实板版本、蓄电池化学体系/节数、BMS、保险丝、外部电源可吸能能力仍须人工核实。

## 下一轮纯软件工作顺序

1. 解决 CubeMX 的虚拟引脚/DMA 导入诊断，在 GUI 核对后重新导出 `.ioc`，并增加自动生成差异检查。
2. 提取 `main.c` 中的零点校准、半桥、LED 与串口适配，使入口只做初始化和定时调度。
3. 对照上游各充电状态及 Nanogrid 判据编制逐项轨迹用例；加入 Buck/Boost/Auto 模式切换、CC/CV 边界、故障优先级及温补的黄金数据回归。
4. 加入持久故障记录和保存中断/磨损策略；通过存储桩模拟每一个字写入后的断电，校验双槽回退。
5. 增加看门狗调度停滞模型、RAM/栈预算和静态检查；全部软件门槛关闭后才准备硬件阶段 A–F 的验收表。此轮不移除编译期硬锁。

## 复现与版本控制

Git 基线为 `cabc717`；开始本轮时已有用户未提交的 CubeMX/时钟/UART 改动，均保留。
本轮没有 Git 提交或复位，便于你审计差异后决定如何提交。构建脚本生成的
`.mppt-*.uvprojx` 与二进制均被忽略。详细的阶段 A–F 实板测试应在硬件可用且
上述软件/安全门槛关闭之后重新制定，不能按历史 `BRINGUP_MPPT1210.md` 直接启用。
