# MPPT-1210-HUS 固件移植与板级测试记录

> **历史记录，不能作为当前烧录/解锁步骤。** 本文记录早期 Buck 测试档，
> 其宏、CubeMX 状态和“尚无 Git 提交”等描述已过时。当前软件状态、四个锁定构建档、
> 未完成项与新的验收门槛见 [MIGRATION_STATUS.md](MIGRATION_STATUS.md)。
> 在实板 PWM 极性、死区、采样精度和保护时延核验前，不得按照下文 C–F 阶段开启功率输出。

## 已完成的软件基线

- 入口工程：`libersolar.uvprojx`，唯一自定义 C 代码在 `STM32CubeMX/Target 1/STM32CubeMX/Src/main.c` 的 User Code 区。
- 默认 `POWER_STAGE_ARMED=0`、`POWER_CONTROL_MODE=0`。此固件只采样、显示 LED、发送 UART，不启动半桥或负载。
- HSI16 经 PLL 至 32 MHz；TIM3 CH3/PB0 为高边驱动，CH4/PB1 为反相低边驱动；中心对齐 50 kHz，比较值错开 7 个时钟（理论 219 ns）。
- ADC1 + DMA1 Channel 1 双半缓冲循环采集：PA0 电池电压、PA1 PV 电压、PA5 负载电流、PA6 电感电流、PA7 NTC、内部 VREFINT、内部 MCU 温度。
- PA4/DAC1 输出约 0.1×VDDA 作为 U6/INA2181 的电流零点参考；前 64 次降采样帧在无电流条件下校准零点。DMA 半缓冲中断额外检查电感电流原始码，超过约 90% 的 2 A 测试上限时直接关闭 TIM3 输出。
- PC13 负载、PB10 USB 供电保持低；PC14 打开 PV 分压测量；PB12 拉低以保持 BOOT0 安全。PA8 拉低，选择板载 NTC。
- 串口：USART1 TX=PA9、RX=PA10，115200 8N1。CSV 的电压单位为 mV，电流为 mA，温度为 0.01 °C，占空比为 0.1%。
- 状态码：0=SAFE_IDLE，1=INPUT_QUALIFY，2=SOFT_START，3=BULK_MPPT，4=FAULT，5=BENCH_FIXED，6=SCOPE_TEST。故障位定义见 main.c。

当前仅通过 Keil 静态构建；以下板上测量均待执行。每次改变测试档位都应重新 Rebuild、Download，并核对编译宏与产物时间。

## A. 上电与锁定态

1. 断开 PV、电池/电池模拟器、外部负载和 USB 负载；用受限流的稳定电源给板上控制电路供电。确认 3.3 V、5 V、GND、BOOT0 和静态电流正常。
2. 保持 `POWER_STAGE_ARMED=0`、`POWER_CONTROL_MODE=0`，Keil Rebuild/Download。
3. J-Link Commander 连接 STM32L072CZ，执行 `r`、`g`、`sleep 1000`、`h`。PC 必须为 `0x0800....`。若为 `0x1FF0....`，先处理 BOOT0。
4. 用示波器检查 PB0/PB1 及驱动输入：均不应出现 PWM；PC13/PB10 为低。LED1 慢闪；USART1 每秒输出一行 CSV，初始 `state=0`、`duty=0`。
5. 如有 `fault != 0`，按位定位 VREF、NTC、电流放大器或 DMA；保持此档位直至清零。故障只能通过复位清除。

## B. 测量与换算

1. 继续保持输出锁定。在安全输入范围内逐点注入电池及 PV 电压，分别记录万用表电压、CSV `v_bat` / `v_solar` 与误差。两个分压通道按 105.6 kΩ : 5.6 kΩ 换算。
2. 不流过电流时重启，让前 64 个降采样帧完成电流零点校准；先在 PA4 与 I_DCDC/I_LOAD 放大器输出测到约 0.1×VDDA 的零点参考，再确认 CSV `i_dcdc` 和 `i_load` 接近 0 mA。随后使用已知小电流逐点检查方向与比例：3 mΩ 分流电阻、50 倍放大。
3. 验证板载 10 kΩ NTC 与电阻模拟温度，检查 `t_bat` 的变化方向和室温值；断开或短接传感器时应进入故障。
4. 验收：读数重复稳定、误差已记录、过量程与 DMA/传感器异常均使 `fault` 非零；整个阶段 PB0/PB1 始终无 PWM。

## C. 示波器 PWM 测试

1. 确认 PV、电池/模拟器、负载全部断开；普通示波器探头地夹只接板上系统 GND。
2. 将 `POWER_STAGE_ARMED=1`、`POWER_CONTROL_MODE=3`，重新构建和烧录。ADC/NTC 自检通过后，PB0/PB1 自动输出 50 kHz、50% 占空比约 5 秒，然后关断并锁存 `FAULT_TEST_DONE`。
3. 同时观察 PB0/PB1 与驱动器输入/栅极：确认两路极性正确，切换边缘无重叠，理论死区 219 ns 与实测值一致。若不一致，回到默认档位修正。
4. 验收：结束后两路均为安全低电平；PC13/PB10 仍低；故障状态及 UART 记录符合预期。

## D. 固定占空比低功率测试

1. 低压侧使用可吸收能量的电池模拟器或合格电池，串联保险；高压侧使用受限流 PV 模拟源。先核实极性、F1、大电容、电源轨、散热、门极驱动和电流零点。不要用只能供电的台式电源充当低压侧吸能设备。
2. 将 `POWER_STAGE_ARMED=1`、`POWER_CONTROL_MODE=1`。合格输入经过 1 秒稳定确认后，以接近 `V_BAT/(V_SOLAR−1 V)` 的占空比启动并保持，不运行 MPPT。
3. 外部限流依次设 0.25 A、0.5 A、1 A、2 A；每级记录电压、电流、输出功率、占空比、纹波、MOSFET 温度与运行时间。软件测试档上限为 2 A。
4. 每级人为撤去 PV 或触发保护，确认 PWM 立即关断；出现反向电流、异常温升或过冲时停在上一级排查。

## E. MPPT 测试

1. 仅在 D 的全部级别通过后，设 `POWER_STAGE_ARMED=1`、`POWER_CONTROL_MODE=2`。状态依次为输入确认、软启动、MPPT。
2. 用可编程 PV 模拟器改变电压和可用电流，记录 CSV 与输入/输出实测功率。当前硬件没有独立 PV 电流 ADC，代码用 `V_BAT × I_DCDC` 作为扰动观察的功率代理；最终 MPP 结论必须以外部 PV 电压、电流测量确认。
3. 检查 10 Hz 控制下占空比与功率变化、输入骤降、限流、过压、过温、ADC 异常。任何锁存故障都需要人工复位。
4. 验收：不突破 38 V PV、15.5 V 低压侧、2 A 电感电流的软件测试上限；无持续振荡或反向电流。

## F. 真实电池与负载

首版不含真实电池化学体系参数、吸收/浮充策略及负载/USB 自动开启。确认电池化学体系、串并联、BMS、保险丝和温度配置后，再实现对应充电状态与负载策略，并按低功率太阳能板、受控负载、目标电流逐级验收。不要把当前模拟器测试档直接用于真实电池长期充电。

## 再生成与版本控制

以上为早期历史流程。当前 `.ioc` 已包含 32 MHz、ADC+DMA、DAC、TIM3、USART1/2、I²C/SPI、IWDG 与安全 GPIO；Git 已有基线提交。重新生成后仍须审计 User Code、Keil/CubeMX 清单及全部锁定构建结果，具体以 `MIGRATION_STATUS.md` 为准。
