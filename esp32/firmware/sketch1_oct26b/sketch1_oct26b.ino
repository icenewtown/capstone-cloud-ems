// 代码编号：ESP-00 | 用途：最小启动与电脑调试串口计数测试
// 原始位置：sketch1_oct26b/sketch1_oct26b.ino
// 文件说明见 esp32/docs/CODE_INDEX.md；UART 交接见 esp32/docs/UART_HANDOFF.md。
#include <Arduino.h>

unsigned long counter = 0;

void setup() {
  Serial.begin(115200);
  delay(1000);
  Serial.println("Capstone ESP32 started");
}

void loop() {
  Serial.print("ESP32 running, count = ");
  Serial.println(++counter);
  delay(1000);
}
