# TEST-01 · 主机端指令校验测试

`test_validation.cpp` 包含 46 组校验断言及 10000 个有界随机输入，调用与 ESP-05 相同的 `command_validation.h`。本次只调整 include 相对路径和文件说明；测试逻辑保留。运行方法见 [SETUP](../docs/SETUP.md)。

它不验证 MQTT 网络、NVS、ACK 队列或 STM32/UART；本次实际运行情况见 [验证记录](../evidence/VALIDATION_20261104.md)。
