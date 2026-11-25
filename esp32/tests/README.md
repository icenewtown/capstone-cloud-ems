# TEST-01 · 主机端指令校验测试

`test_validation.cpp` 包含 46 组校验断言及 10000 个有界随机输入，调用与 ESP-05 相同的 `command_validation.h`。本次只调整 include 相对路径和文件说明；测试逻辑保留。运行方法见 [SETUP](../docs/SETUP.md)。

它不验证 MQTT 网络、NVS、ACK 队列或 STM32/UART；本次实际运行情况见 [验证记录](../evidence/VALIDATION_20261104.md)。

`test_stm32_link.cpp` 是本地 `codex/stm32-uart-readonly` 分支新增的纯 C++ 测试，使用板端 `MPPT1` 黄金帧检查 ESP32 只读解析器，并覆盖损坏 CRC、缺字段、越界、重复帧、在线旧帧拒绝和静默后序号恢复。可用 `g++ -std=c++17 -Wall -Wextra -Werror -pedantic tests/test_stm32_link.cpp -o test_stm32_link` 编译运行。它没有覆盖 ESP32 实物 GPIO、Arduino `Serial2` 收发或 MQTT Broker。

`test_mppt_wire_integration.cpp` 调用 STM32 仓库中真正的测量帧、命令解析、拒绝判断及 ACK 格式化函数，并与 ESP32 的测量解析、命令格式化及 ACK 解析互通。需要两个仓库：先用 C 编译器编译 `App/Src/mppt_esp_link.c`，包含 `App/Inc`，再用 C++17 编译器链接本测试。主机测试与 [2026-11-25 实物记录](../evidence/BOARD_REJECTION_20261125.md)分别给出证据；主机测试本身不证明板上运行。

接收器还分别统计 UART 字节数、有效帧数、格式/CRC 错帧数、序号拒绝数和超长行数；`test_stm32_link.cpp` 与跨仓库测试均检查相应计数。计数从 ESP32 启动开始，32 位回绕。
