// 代码编号：ESP-02 | 用途：Wi-Fi 与 NTP UTC 校时测试
// 原始位置：capstone_time_test/capstone_time_test.ino
// 文件说明见 esp32/docs/CODE_INDEX.md；UART 交接见 esp32/docs/UART_HANDOFF.md。
#include <Arduino.h>
#include <WiFi.h>
#include <time.h>
#include <esp_sntp.h>
#include <atomic>
#include "wifi_secrets.h"

const unsigned long WIFI_RETRY_MS = 15000;
const unsigned long NTP_RETRY_MS = 60000;
const unsigned long LOG_INTERVAL_MS = 5000;

unsigned long lastWifiRetry = 0;
unsigned long lastNtpRequest = 0;
unsigned long lastLog = 0;

bool wasConnected = false;
bool clockSynced = false;

// NTP 回调与主程序之间安全传递同步通知。
std::atomic<bool> ntpNotification{false};

void onTimeSync(struct timeval *tv) {
  ntpNotification.store(true);
}

void startTimeSync() {
  clockSynced = false;
  ntpNotification.store(false);
  lastNtpRequest = millis();

  // 使用 UTC：时区偏移和夏令时偏移均为 0。
  configTime(0, 0, "pool.ntp.org", "time.nist.gov");

  Serial.println("Requesting UTC time from NTP...");
}

void setup() {
  Serial.begin(115200);
  delay(1000);

  Serial.println("Capstone WiFi + UTC test started");

  sntp_set_time_sync_notification_cb(onTimeSync);

  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(false);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  lastWifiRetry = millis();
  Serial.println("Connecting to WiFi...");
}

void loop() {
  unsigned long now = millis();
  bool connected = (WiFi.status() == WL_CONNECTED);

  if (connected && !wasConnected) {
    Serial.println("WiFi connected");

    Serial.print("SSID: ");
    Serial.println(WiFi.SSID());

    Serial.print("Local IP: ");
    Serial.println(WiFi.localIP());

    startTimeSync();
  }

  if (!connected && wasConnected) {
    Serial.println("WiFi disconnected");
    clockSynced = false;
    lastWifiRetry = now;
  }

  wasConnected = connected;

  if (!connected && now - lastWifiRetry >= WIFI_RETRY_MS) {
    lastWifiRetry = now;
    Serial.println("Retrying WiFi...");
    WiFi.reconnect();
  }

  if (connected && ntpNotification.exchange(false)) {
    clockSynced = true;
    Serial.println("NTP sync successful");
  }

  if (connected && !clockSynced &&
      now - lastNtpRequest >= NTP_RETRY_MS) {
    Serial.println("No NTP response yet; retrying...");
    startTimeSync();
  }

  if (now - lastLog >= LOG_INTERVAL_MS) {
    lastLog = now;

    if (!connected) {
      Serial.print("WiFi not connected, status = ");
      Serial.println((int)WiFi.status());
    } else if (!clockSynced) {
      Serial.println("WiFi OK; waiting for NTP...");
    } else {
      time_t currentTime = time(nullptr);
      struct tm utcTime;
      char timestamp[24];

      if (gmtime_r(&currentTime, &utcTime) != nullptr &&
          strftime(timestamp, sizeof(timestamp),
                   "%Y-%m-%dT%H:%M:%SZ", &utcTime) > 0) {
        Serial.print("UTC: ");
        Serial.println(timestamp);
      } else {
        Serial.println("Could not format UTC time");
      }
    }
  }

  delay(20);
}
