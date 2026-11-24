// USB serial observer for the MPPT board's 3.3 V UART TX on J4-3 UEXT.
// ESP32 GPIO16 is RX. No UART TX pin, Wi-Fi, MQTT, or actuator is used.
#include <Arduino.h>

constexpr int BOARD_RX_PIN = 16;
constexpr uint32_t BOARD_BAUD = 115200;
constexpr uint32_t REPORT_INTERVAL_MS = 5000;

uint32_t bytesSeen = 0;
uint32_t linesSeen = 0;
uint32_t lastByteMs = 0;
uint32_t lastReportMs = 0;

void setup() {
  Serial.begin(115200);
  Serial2.begin(BOARD_BAUD, SERIAL_8N1, BOARD_RX_PIN, -1);
  delay(500);
  Serial.println("UART_PROBE ready: STM32 J4-3 -> GPIO16, J4-2 -> GND");
  Serial.println("UART_PROBE read only; no Wi-Fi, MQTT, or board commands");
}

void loop() {
  for (unsigned i = 0; i < 128 && Serial2.available() > 0; ++i) {
    int byteValue = Serial2.read();
    if (byteValue < 0) break;
    ++bytesSeen;
    lastByteMs = millis();
    if (byteValue == '\n') ++linesSeen;
    if (byteValue == '\r' || byteValue == '\n' ||
        (byteValue >= 0x20 && byteValue <= 0x7e)) {
      Serial.write(static_cast<uint8_t>(byteValue));
    } else {
      Serial.printf("<%02X>", static_cast<unsigned>(byteValue));
    }
  }
  const uint32_t now = millis();
  if (now - lastReportMs >= REPORT_INTERVAL_MS) {
    lastReportMs = now;
    Serial.printf("\nUART_PROBE bytes=%lu lines=%lu last_age_ms=",
                  static_cast<unsigned long>(bytesSeen),
                  static_cast<unsigned long>(linesSeen));
    if (bytesSeen == 0) Serial.println("never");
    else Serial.println(static_cast<unsigned long>(now - lastByteMs));
  }
  delay(10);
}
