// 代码编号：ESP-01 | 用途：Wi-Fi 接入、状态及 15 秒重连测试
// 原始位置：capstone_wifi_test/capstone_wifi_test.ino
// 文件说明见 esp32/docs/CODE_INDEX.md；UART 交接见 esp32/docs/UART_HANDOFF.md。
#include <Arduino.h>
#include <WiFi.h>
#include "wifi_secrets.h"

const unsigned long RETRY_INTERVAL_MS = 15000;
const unsigned long LOG_INTERVAL_MS = 5000;

unsigned long lastRetry = 0;
unsigned long lastLog = 0;
bool wasConnected = false;

void setup() {
  Serial.begin(115200);
  delay(1000);

  Serial.println("Capstone WiFi test started");

  WiFi.mode(WIFI_STA);

  // 本测试统一由 loop() 每隔15秒尝试重连。
  WiFi.setAutoReconnect(false);

  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  lastRetry = millis();

  Serial.println("Connecting to WiFi...");
}

void loop() {
  unsigned long now = millis();
  bool connected = (WiFi.status() == WL_CONNECTED);

  if (connected && !wasConnected) {
    Serial.println("WiFi connected");

    Serial.print("Local IP: ");
    Serial.println(WiFi.localIP());

    Serial.print("RSSI: ");
    Serial.print(WiFi.RSSI());
    Serial.println(" dBm");
  }

  if (!connected && wasConnected) {
    Serial.println("WiFi disconnected");
    lastRetry = now;
  }

  wasConnected = connected;

  if (!connected && now - lastRetry >= RETRY_INTERVAL_MS) {
    lastRetry = now;
    Serial.println("Retrying WiFi...");
    WiFi.reconnect();
  }

  if (now - lastLog >= LOG_INTERVAL_MS) {
    lastLog = now;

    if (connected) {
      Serial.println("WiFi OK");
    } else {
      Serial.print("WiFi not connected, status = ");
      Serial.println((int)WiFi.status());
    }
  }

  delay(20);
}
