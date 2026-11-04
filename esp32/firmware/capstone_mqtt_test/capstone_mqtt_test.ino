// 代码编号：ESP-03 | 用途：MQTT/TLS 上下行联通性与状态测试
// 原始位置：capstone_mqtt_test/capstone_mqtt_test.ino
// 文件说明见 esp32/docs/CODE_INDEX.md；UART 交接见 esp32/docs/UART_HANDOFF.md。
#include <Arduino.h>
#include <WiFi.h>
#include <NetworkClientSecure.h>
#include <PubSubClient.h>
#include <time.h>
#include <esp_sntp.h>
#include <atomic>
#include <cstring>
#include "wifi_secrets.h"
#include "mqtt_secrets.h"
#include "broker_ca.h"

// This is a transport test. There is deliberately no actuator code.
const char *BROKER_HOST = "120.55.184.134";
const uint16_t BROKER_PORT = 8883;
const char *DEVICE_ID = "esp32-002";
const char *STATUS_TOPIC = "capstone/v1/esp32-002/status";
const char *COMMAND_TOPIC = "capstone/v1/esp32-002/command";
const char *OFFLINE_MESSAGE =
    "{\"schema_version\":1,\"device_id\":\"esp32-002\","
    "\"state\":\"offline\",\"test\":\"transport_only\"}";

const uint32_t WIFI_RETRY_MS = 15000;
const uint32_t NTP_RETRY_MS = 60000;
const uint32_t STATUS_INTERVAL_MS = 15000;

NetworkClientSecure tls;
PubSubClient mqtt(tls);
std::atomic<bool> ntpNotification{false};

bool configReady = false;
bool wasWifiConnected = false;
bool wasMqttConnected = false;
bool clockSynced = false;
uint32_t lastWifiRetry = 0;
uint32_t lastNtpRequest = 0;
uint32_t lastMqttAttempt = 0;
uint32_t mqttWaitMs = 0;
uint32_t lastStatus = 0;
uint32_t lastLog = 0;
uint32_t statusSequence = 0;
uint32_t commandsReceived = 0;
char mqttClientId[32];

void onTimeSync(struct timeval *) {
  ntpNotification.store(true);
}

void startTimeSync() {
  clockSynced = false;
  ntpNotification.store(false);
  lastNtpRequest = millis();
  configTime(0, 0, "pool.ntp.org", "time.nist.gov");
  Serial.println("Requesting UTC time from NTP...");
}

bool utcTimestamp(char *output, size_t size) {
  time_t currentTime = time(nullptr);
  struct tm info;
  return clockSynced && gmtime_r(&currentTime, &info) != nullptr &&
         strftime(output, size, "%Y-%m-%dT%H:%M:%SZ", &info) > 0;
}

void onCommand(char *topic, byte *payload, unsigned int length) {
  if (strcmp(topic, COMMAND_TOPIC) != 0) {
    return;
  }
  if (length > 1024) {
    Serial.println("COMMAND ignored: exceeds transport test limit");
    return;
  }
  commandsReceived++;
  Serial.printf("COMMAND RECEIVED bytes=%u; LOG ONLY, NOT EXECUTED\n", length);
  Serial.write(payload, length);  // MQTT payload is not necessarily NUL terminated.
  Serial.println();
  // Do not publish an 'accepted' acknowledgement: no control validation occurs.
}

bool publishStatus() {
  char timestamp[24];
  char payload[384];
  if (!utcTimestamp(timestamp, sizeof(timestamp))) {
    return false;
  }
  int size = snprintf(
      payload, sizeof(payload),
      "{\"schema_version\":1,\"device_id\":\"%s\",\"state\":\"online\","
      "\"timestamp_utc\":\"%s\",\"sequence\":%lu,"
      "\"test\":\"transport_only\",\"command_handling\":\"log_only\","
      "\"commands_received\":%lu}",
      DEVICE_ID, timestamp, (unsigned long)++statusSequence,
      (unsigned long)commandsReceived);
  if (size <= 0 || (size_t)size >= sizeof(payload)) {
    Serial.println("STATUS formatting failed");
    return false;
  }
  bool written = mqtt.publish(STATUS_TOPIC, payload, true);
  Serial.println(written ? "STATUS write OK; observer must confirm receipt"
                         : "STATUS write failed");
  return written;
}

bool connectBroker() {
  tls.stop();
  Serial.printf("Connecting TLS to %s:%u...\n", BROKER_HOST, BROKER_PORT);

  // Use the string overload so the IP identity is passed to certificate checks.
  // TCP connect timeout: 5 seconds; TLS handshake timeout is set in setup().
  if (!tls.connect(BROKER_HOST, BROKER_PORT, 5000)) {
    char errorText[192] = {0};
    int error = tls.lastError(errorText, sizeof(errorText));
    Serial.printf("TLS failed: error=%d detail=%s\n", error, errorText);
    tls.stop();
    return false;
  }
  Serial.println("TLS connected; CA and server identity verification enabled");

  // cleanSession=true: subscriptions are restored explicitly after each login.
  if (!mqtt.connect(mqttClientId, MQTT_USERNAME, MQTT_PASSWORD,
                    STATUS_TOPIC, 1, true, OFFLINE_MESSAGE, true)) {
    Serial.printf("MQTT login failed, state=%d\n", mqtt.state());
    tls.stop();
    return false;
  }
  Serial.println("MQTT connected as esp32-002");

  // PubSubClient's return value confirms the request write, not the SUBACK grant.
  if (!mqtt.subscribe(COMMAND_TOPIC, 1)) {
    Serial.println("COMMAND subscribe request write failed");
    mqtt.disconnect();
    tls.stop();
    return false;
  }
  Serial.println("COMMAND subscribe request sent; incoming test must confirm");
  lastStatus = millis();
  publishStatus();
  return true;
}

void setup() {
  Serial.begin(115200);
  delay(1000);
  Serial.println("Capstone MQTT/TLS transport test started");
  Serial.println("Command handling: LOG ONLY; no hardware control");

  if (strcmp(MQTT_USERNAME, DEVICE_ID) != 0 ||
      strcmp(MQTT_PASSWORD, "SET_DEVICE_PASSWORD_LOCALLY") == 0 ||
      MQTT_PASSWORD[0] == '\0' || strcmp(WIFI_SSID, "SET_WIFI_NAME_LOCALLY") == 0) {
    Serial.println("CONFIG REQUIRED: fill local secret headers, then upload again");
    return;
  }

  snprintf(mqttClientId, sizeof(mqttClientId), "esp32-002-%08lx",
           (unsigned long)(ESP.getEfuseMac() & 0xFFFFFFFFULL));
  Serial.print("MQTT client ID: ");
  Serial.println(mqttClientId);

  tls.setCACert(BROKER_CA);
  tls.setHandshakeTimeout(10);
  mqtt.setServer(BROKER_HOST, BROKER_PORT);
  mqtt.setCallback(onCommand);
  mqtt.setKeepAlive(30);
  mqtt.setSocketTimeout(5);
  if (!mqtt.setBufferSize(2048)) {
    Serial.println("CONFIG ERROR: could not allocate MQTT message buffer");
    return;
  }

  sntp_set_time_sync_notification_cb(onTimeSync);
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(false);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  lastWifiRetry = millis();
  configReady = true;
}

void loop() {
  if (!configReady) {
    delay(20);
    return;
  }
  uint32_t now = millis();
  bool wifiConnected = WiFi.status() == WL_CONNECTED;
  if (wifiConnected && !wasWifiConnected) {
    Serial.print("WiFi connected; Local IP: ");
    Serial.println(WiFi.localIP());
    startTimeSync();
    mqttWaitMs = 0;
    lastMqttAttempt = now;
  }
  if (!wifiConnected && wasWifiConnected) {
    Serial.println("WiFi disconnected; closing broker connection");
    tls.stop();
    clockSynced = false;
    lastWifiRetry = now;
  }
  wasWifiConnected = wifiConnected;

  if (!wifiConnected && now - lastWifiRetry >= WIFI_RETRY_MS) {
    lastWifiRetry = now;
    Serial.println("Retrying WiFi...");
    WiFi.reconnect();
  }
  if (wifiConnected && ntpNotification.exchange(false)) {
    clockSynced = true;
    Serial.println("NTP sync successful");
  }
  if (wifiConnected && !clockSynced && now - lastNtpRequest >= NTP_RETRY_MS) {
    startTimeSync();
  }

  bool mqttConnected = mqtt.connected();
  if (wasMqttConnected && !mqttConnected) {
    Serial.printf("MQTT disconnected, state=%d\n", mqtt.state());
  }
  if (wifiConnected && clockSynced && !mqttConnected &&
      now - lastMqttAttempt >= mqttWaitMs) {
    bool success = connectBroker();
    lastMqttAttempt = millis();
    if (success) {
      mqttWaitMs = 5000;
    } else {
      mqttWaitMs = mqttWaitMs == 0 ? 5000 : mqttWaitMs * 2;
      if (mqttWaitMs > 30000) mqttWaitMs = 30000;
      Serial.printf("Broker retry in %lu ms\n", (unsigned long)mqttWaitMs);
    }
  }

  if (mqtt.connected()) {
    mqtt.loop();
    if (millis() - lastStatus >= STATUS_INTERVAL_MS) {
      lastStatus = millis();
      publishStatus();
    }
  }
  wasMqttConnected = mqtt.connected();

  if (millis() - lastLog >= 5000) {
    lastLog = millis();
    Serial.printf("LINK wifi=%s time=%s mqtt=%s\n",
                  wifiConnected ? "OK" : "WAIT",
                  clockSynced ? "OK" : "WAIT",
                  mqtt.connected() ? "OK" : "WAIT");
  }
  delay(20);
}
