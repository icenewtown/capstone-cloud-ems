# TEST-01 · 主机端指令校验测试

`test_validation.cpp` 包含 46 组校验断言及 10000 个有界随机输入，调用与 ESP-05 相同的 `command_validation.h`。本次只调整 include 相对路径和文件说明；测试逻辑保留。运行方法见 [SETUP](../docs/SETUP.md)。

它不验证 MQTT 网络、NVS、ACK 队列或 STM32/UART；本次实际运行情况见 [验证记录](../evidence/VALIDATION_20261104.md)。

`test_stm32_link.cpp` 是本地 `codex/stm32-uart-readonly` 分支新增的纯 C++ 测试，使用板端 `MPPT1` 黄金帧检查 ESP32 只读解析器，并覆盖损坏 CRC、缺字段、越界、重复帧、在线旧帧拒绝和静默后序号恢复。可用 `g++ -std=c++17 -Wall -Wextra -Werror -pedantic tests/test_stm32_link.cpp -o test_stm32_link` 编译运行。它没有覆盖 ESP32 实物 GPIO、Arduino `Serial2` 收发或 MQTT Broker。
