// 代码编号：ESP-04 | 用途：每秒模拟遥测与 MQTT 下行打印测试
// 原始位置：capstone_mqtt_test_copy/capstone_mqtt_test_copy.ino
// 文件说明见 esp32/docs/CODE_INDEX.md；UART 交接见 esp32/docs/UART_HANDOFF.md。
// 保留现有 wifi_secrets.h、mqtt_secrets.h、broker_ca.h。
// 软件成员确认模拟数据接收环境、禁用真实控制后，
// 将 ENABLE_SIM_TELEMETRY 改为 true。
// simulated 字段仅用于标记，服务器不会据此自动隔离数据。
// 遥测序号重启后归零，需要与软件成员协调接收器状态。
// 本程序只打印下行消息，不执行硬件控制，也不发送控制 ACK。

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

const char *BROKER_HOST = "120.55.184.134";
const uint16_t BROKER_PORT = 8883;

const char *DEVICE_ID = "esp32-002";

const char *STATUS_TOPIC =
    "capstone/v1/esp32-002/status";

const char *TELEMETRY_TOPIC =
    "capstone/v1/esp32-002/telemetry";

const char *COMMAND_TOPIC =
    "capstone/v1/esp32-002/command";

// 确认测试接收环境后改为 true，再上传。
const bool ENABLE_SIM_TELEMETRY = true;

const char *OFFLINE_MESSAGE =
    "{\"schema_version\":1,\"device_id\":\"esp32-002\","
    "\"state\":\"offline\",\"test\":\"transport_only\"}";

const uint32_t WIFI_RETRY_MS = 15000;
const uint32_t NTP_RETRY_MS = 60000;
const uint32_t STATUS_INTERVAL_MS = 15000;
const uint32_t TELEMETRY_INTERVAL_MS = 1000;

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
uint32_t lastTelemetry = 0;
uint32_t lastLog = 0;

uint32_t statusSequence = 0;
uint32_t telemetrySequence = 0;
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

  return clockSynced &&
         gmtime_r(&currentTime, &info) != nullptr &&
         strftime(
             output,
             size,
             "%Y-%m-%dT%H:%M:%SZ",
             &info
         ) > 0;
}

void onCommand(
    char *topic,
    byte *payload,
    unsigned int length
) {
  if (strcmp(topic, COMMAND_TOPIC) != 0) {
    return;
  }

  if (length > 1024) {
    Serial.println(
        "COMMAND ignored: exceeds transport test limit"
    );
    return;
  }

  commandsReceived++;

  Serial.printf(
      "COMMAND RECEIVED bytes=%u; LOG ONLY, NOT EXECUTED\n",
      length
  );

  Serial.write(payload, length);
  Serial.println();

  // 尚未进行正式命令校验，因此不发送 accepted ACK。
}

bool publishStatus() {
  char timestamp[24];
  char payload[384];

  if (!utcTimestamp(timestamp, sizeof(timestamp))) {
    return false;
  }

  int size = snprintf(
      payload,
      sizeof(payload),
      "{\"schema_version\":1,"
      "\"device_id\":\"%s\","
      "\"state\":\"online\","
      "\"timestamp_utc\":\"%s\","
      "\"sequence\":%lu,"
      "\"test\":\"transport_only\","
      "\"command_handling\":\"log_only\","
      "\"commands_received\":%lu}",
      DEVICE_ID,
      timestamp,
      (unsigned long)++statusSequence,
      (unsigned long)commandsReceived
  );

  if (size <= 0 || (size_t)size >= sizeof(payload)) {
    Serial.println("STATUS formatting failed");
    return false;
  }

  bool written = mqtt.publish(
      STATUS_TOPIC,
      payload,
      true
  );

  Serial.println(
      written
          ? "STATUS write OK; observer must confirm receipt"
          : "STATUS write failed"
  );

  return written;
}

bool publishSimulatedTelemetry() {
  if (!ENABLE_SIM_TELEMETRY || !mqtt.connected()) {
    return false;
  }

  char timestamp[24];
  char payload[512];

  if (!utcTimestamp(timestamp, sizeof(timestamp))) {
    Serial.println("TELEMETRY skipped: UTC unavailable");
    return false;
  }

  uint32_t nextSequence = telemetrySequence + 1;

  // 以下数值全部是模拟数据，不是硬件测量值。
  int length = snprintf(
      payload,
      sizeof(payload),
      "{\"schema_version\":1,"
      "\"device_id\":\"%s\","
      "\"sequence\":%lu,"
      "\"timestamp_utc\":\"%s\","
      "\"soc_pct\":50.0,"
      "\"vbus_v\":48.0,"
      "\"ibat_a\":0.0,"
      "\"pgen_w\":120.0,"
      "\"pload_w\":120.0,"
      "\"faults\":[],"
      "\"simulated\":true,"
      "\"test\":\"telemetry_integration\"}",
      DEVICE_ID,
      (unsigned long)nextSequence,
      timestamp
  );

  if (length <= 0 || (size_t)length >= sizeof(payload)) {
    Serial.println("TELEMETRY formatting failed");
    return false;
  }

  // PubSubClient 此发布接口使用 QoS 0，retain=false。
  // 写出成功不等于服务器已接纳，需要在接收端验证。
  bool written = mqtt.publish(
      TELEMETRY_TOPIC,
      payload,
      false
  );

  if (written) {
    telemetrySequence = nextSequence;
  }

  Serial.printf(
      "SIM TELEMETRY seq=%lu write=%s; confirm at receiver\n",
      (unsigned long)nextSequence,
      written ? "OK" : "FAIL"
  );

  return written;
}

bool connectBroker() {
  tls.stop();

  Serial.printf(
      "Connecting TLS to %s:%u...\n",
      BROKER_HOST,
      BROKER_PORT
  );

  // 使用字符串形式的 Host，保留服务器身份验证。
  if (!tls.connect(BROKER_HOST, BROKER_PORT, 5000)) {
    char errorText[192] = {0};

    int error = tls.lastError(
        errorText,
        sizeof(errorText)
    );

    Serial.printf(
        "TLS failed: error=%d detail=%s\n",
        error,
        errorText
    );

    tls.stop();
    return false;
  }

  Serial.println(
      "TLS connected; CA and server identity verification enabled"
  );

  // cleanSession=true，每次登录后重新订阅。
  if (!mqtt.connect(
          mqttClientId,
          MQTT_USERNAME,
          MQTT_PASSWORD,
          STATUS_TOPIC,
          1,
          true,
          OFFLINE_MESSAGE,
          true
      )) {
    Serial.printf(
        "MQTT login failed, state=%d\n",
        mqtt.state()
    );

    tls.stop();
    return false;
  }

  Serial.println("MQTT connected as esp32-002");

  // 返回成功仅代表订阅请求写出，需要下行消息验证。
  if (!mqtt.subscribe(COMMAND_TOPIC, 1)) {
    Serial.println(
        "COMMAND subscribe request write failed"
    );

    mqtt.disconnect();
    tls.stop();
    return false;
  }

  Serial.println(
      "COMMAND subscribe request sent; incoming test must confirm"
  );

  lastStatus = millis();
  publishStatus();

  return true;
}

void setup() {
  Serial.begin(115200);
  delay(1000);

  Serial.println(
      "Capstone MQTT/TLS simulated telemetry test started"
  );

  Serial.println(
      ENABLE_SIM_TELEMETRY
          ? "SIM TELEMETRY ENABLED: all measurement values are artificial"
          : "SIM TELEMETRY DISABLED: confirm EMS test isolation before enabling"
  );

  Serial.println(
      "Command handling: LOG ONLY; no hardware control"
  );

  if (
      strcmp(MQTT_USERNAME, DEVICE_ID) != 0 ||
      strcmp(
          MQTT_PASSWORD,
          "SET_DEVICE_PASSWORD_LOCALLY"
      ) == 0 ||
      MQTT_PASSWORD[0] == '\0' ||
      strcmp(
          WIFI_SSID,
          "SET_WIFI_NAME_LOCALLY"
      ) == 0
  ) {
    Serial.println(
        "CONFIG REQUIRED: fill local secret headers, then upload again"
    );
    return;
  }

  snprintf(
      mqttClientId,
      sizeof(mqttClientId),
      "esp32-002-%08lx",
      (unsigned long)(
          ESP.getEfuseMac() & 0xFFFFFFFFULL
      )
  );

  Serial.print("MQTT client ID: ");
  Serial.println(mqttClientId);

  tls.setCACert(BROKER_CA);
  tls.setHandshakeTimeout(10);

  mqtt.setServer(BROKER_HOST, BROKER_PORT);
  mqtt.setCallback(onCommand);
  mqtt.setKeepAlive(30);
  mqtt.setSocketTimeout(5);

  if (!mqtt.setBufferSize(2048)) {
    Serial.println(
        "CONFIG ERROR: could not allocate MQTT message buffer"
    );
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

  bool wifiConnected =
      WiFi.status() == WL_CONNECTED;

  if (wifiConnected && !wasWifiConnected) {
    Serial.print("WiFi connected; Local IP: ");
    Serial.println(WiFi.localIP());

    startTimeSync();

    mqttWaitMs = 0;
    lastMqttAttempt = now;
  }

  if (!wifiConnected && wasWifiConnected) {
    Serial.println(
        "WiFi disconnected; closing broker connection"
    );

    tls.stop();
    clockSynced = false;
    lastWifiRetry = now;
  }

  wasWifiConnected = wifiConnected;

  if (
      !wifiConnected &&
      now - lastWifiRetry >= WIFI_RETRY_MS
  ) {
    lastWifiRetry = now;

    Serial.println("Retrying WiFi...");
    WiFi.reconnect();
  }

  if (
      wifiConnected &&
      ntpNotification.exchange(false)
  ) {
    clockSynced = true;
    Serial.println("NTP sync successful");
  }

  if (
      wifiConnected &&
      !clockSynced &&
      now - lastNtpRequest >= NTP_RETRY_MS
  ) {
    startTimeSync();
  }

  bool mqttConnected = mqtt.connected();

  if (wasMqttConnected && !mqttConnected) {
    Serial.printf(
        "MQTT disconnected, state=%d\n",
        mqtt.state()
    );
  }

  if (
      wifiConnected &&
      clockSynced &&
      !mqttConnected &&
      now - lastMqttAttempt >= mqttWaitMs
  ) {
    bool success = connectBroker();

    lastMqttAttempt = millis();

    if (success) {
      mqttWaitMs = 5000;
    } else {
      mqttWaitMs =
          mqttWaitMs == 0
              ? 5000
              : mqttWaitMs * 2;

      if (mqttWaitMs > 30000) {
        mqttWaitMs = 30000;
      }

      Serial.printf(
          "Broker retry in %lu ms\n",
          (unsigned long)mqttWaitMs
      );
    }
  }

  if (mqtt.connected()) {
    mqtt.loop();

    if (
        millis() - lastStatus >=
        STATUS_INTERVAL_MS
    ) {
      lastStatus = millis();
      publishStatus();
    }

    if (
        ENABLE_SIM_TELEMETRY &&
        millis() - lastTelemetry >=
        TELEMETRY_INTERVAL_MS
    ) {
      lastTelemetry = millis();
      publishSimulatedTelemetry();
    }
  }

  wasMqttConnected = mqtt.connected();

  if (millis() - lastLog >= 5000) {
    lastLog = millis();

    Serial.printf(
        "LINK wifi=%s time=%s mqtt=%s\n",
        wifiConnected ? "OK" : "WAIT",
        clockSynced ? "OK" : "WAIT",
        mqtt.connected() ? "OK" : "WAIT"
    );
  }

  delay(20);
}
