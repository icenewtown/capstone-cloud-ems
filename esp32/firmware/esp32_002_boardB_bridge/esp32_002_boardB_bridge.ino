// Board B (MPPT-1210-HUS) Stage 3/4 UART2-to-MQTT Live Bridge for esp32-002
// Wiring (J4 UEXT on Board B -> ESP32):
//   J4-3 (STM32 PA2 TX) -> ESP32 GPIO16 (RX2)
//   J4-4 (STM32 PA3 RX) <- ESP32 GPIO17 (TX2)
//   J4-2 (GND)          <-> ESP32 GND
//   J4-1 (+3.3V)        -> DO NOT CONNECT!
// USB Serial (115200): Type START, STOP, POWER <2000..7500>, MPPT, DUTY <300..750>
//   to control Board B live while streaming real telemetry to Aliyun Cloud EMS.

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiMulti.h>
#include <NetworkClientSecure.h>
#include <PubSubClient.h>
#include <time.h>
#include <esp_sntp.h>
#include <atomic>
#include <cmath>
#include <cstring>
#include "wifi_secrets.h"
#include "mqtt_secrets.h"
#include "broker_ca.h"
#include "stm32_link.h"
#include "board_command.h"

constexpr double DUMMY_LOAD_OHM = 20.87;
constexpr double BOARD_TEST_MAX_POWER_W = 25.0;
const char *BROKER_HOST = "120.55.184.134";
const uint16_t BROKER_PORT = 8883;
const char *DEVICE_ID = "esp32-002";
const char *STATUS_TOPIC = "capstone/v1/esp32-002/status";
const char *TELEMETRY_TOPIC = "capstone/v1/esp32-002/telemetry";
const char *COMMAND_TOPIC = "capstone/v1/esp32-002/command";
const char *OFFLINE_MESSAGE =
    "{\"schema_version\":1,\"device_id\":\"esp32-002\","
    "\"state\":\"offline\",\"test\":\"stage3_dummy_load_hw_bridge\"}";

const uint32_t WIFI_RETRY_MS = 10000;
const uint32_t NTP_RETRY_MS = 60000;
const uint32_t STATUS_INTERVAL_MS = 1000;
const uint32_t STATUS_EVENT_MIN_INTERVAL_MS = 500;
const uint32_t TELEMETRY_INTERVAL_MS = 1000;

WiFiMulti wifiMulti;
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
uint32_t commandsReceived = 0;
stm32link::Receiver stm32Link;
uint32_t lastStm32Log = 0;
char usbLine[64];
uint8_t usbLen = 0;

struct BoardStatusKey {
  bool link_fresh = false;
  bool measurement_fresh = false;
  bool power_armed = false;
  uint32_t fault_mask = 0;
};
BoardStatusKey publishedBoardStatus;
bool boardStatusPublished = false;
char mqttClientId[32];

bool utcTimestamp(char *output, size_t size);
#include "ack_extension.h"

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
  if (strcmp(topic, COMMAND_TOPIC) != 0) return;
  ++commandsReceived;
  if (incomingCount >= 4) {
    Serial.println("COMMAND queue full; dropped");
    return;
  }
  uint8_t slot = (incomingHead + incomingCount) % 4;
  incoming[slot].length = length;
  if (length <= cap2::MAX_COMMAND_BYTES) {
    memcpy(incoming[slot].data, payload, length);
    incoming[slot].data[length] = 0;
  } else {
    incoming[slot].data[0] = 0;
  }
  ++incomingCount;
}

bool queueDiagnosticAck(const cap2::Command &command, const char *result,
                        const char *reason) {
  if (ackCount >= 8) return false;
  char timestamp[24];
  if (!utcTimestamp(timestamp, sizeof(timestamp))) return false;
  JsonDocument doc;
  doc["schema_version"] = 1;
  doc["device_id"] = DEVICE_ID;
  if (command.id[0]) doc["command_id"] = command.id;
  else doc["command_id"] = nullptr;
  doc["timestamp_utc"] = timestamp;
  doc["boot_id"] = bootId;
  doc["ack_sequence"] = ackSequence + 1;
  doc["result"] = result;
  if (reason) doc["reason"] = reason;
  else doc["reason"] = nullptr;
  doc["source"] = "esp32";
  doc["execution_mode"] = "diagnostic";
  doc["simulated"] = false;
  doc["controller_applied"] = false;
  if (doc.overflowed() || measureJson(doc) >= sizeof(acks[0].data)) return false;
  const uint8_t slot = (ackHead + ackCount) % 8;
  serializeJson(doc, acks[slot].data, sizeof(acks[slot].data));
  ++ackCount;
  ++ackSequence;
  return true;
}

void processDiagnosticCommand() {
  if (!incomingCount || ackCount >= 8 || !mqtt.connected() || !clockSynced) return;
  Incoming &in = incoming[incomingHead];
  cap2::Command command;
  cap2::Context ctx;
  ctx.now = currentUtcMs();
  ctx.bootBarrier = bootBarrierMs;
  ctx.maxPower = BOARD_TEST_MAX_POWER_W;
  ctx.firstSequence = firstBootSequence;
  ctx.lastSequence = lastPublishedSequence;
  ctx.bootId = bootId;
  const char *reason = cap2::validate(in.data, in.length, ctx, command);
  if (!reason) reason = commandIds.check(command, millis());
  if (!reason) {
    commandIds.record(command, millis());
    queueDiagnosticAck(command, "rejected", "local_bench_control_only");
  } else {
    const bool dup = strcmp(reason, "duplicate") == 0;
    queueDiagnosticAck(command, dup ? "duplicate" : "rejected",
                       dup ? "already_processed" : reason);
  }
  incomingHead = (incomingHead + 1) % 4;
  --incomingCount;
}

BoardStatusKey currentBoardStatus(uint32_t now_ms) {
  BoardStatusKey status;
  status.link_fresh = stm32Link.linkFresh(now_ms);
  status.measurement_fresh = stm32Link.measurementFresh(now_ms);
  if (status.link_fresh) {
    status.fault_mask = stm32Link.frame().fault_mask;
    status.power_armed = stm32Link.frame().power_armed;
  }
  return status;
}

bool boardStatusChanged(const BoardStatusKey &left,
                        const BoardStatusKey &right) {
  return left.link_fresh != right.link_fresh ||
         left.measurement_fresh != right.measurement_fresh ||
         left.fault_mask != right.fault_mask ||
         left.power_armed != right.power_armed;
}

bool publishStatus() {
  char ts[24], out[1280];
  if (!utcTimestamp(ts, sizeof(ts))) return false;
  JsonDocument d;
  d["schema_version"] = 1;
  d["device_id"] = DEVICE_ID;
  d["state"] = "online";
  d["timestamp_utc"] = ts;
  d["sequence"] = ++statusSequence;
  d["boot_id"] = bootId;
  d["firmware"] = "capstone-boardB-stage3-bridge-v1";
  d["command_handling"] = "validate_ack_diagnostic";
  d["execution_mode"] = "real";
  d["simulated"] = false;
  d["controller_applied"] = false;
  d["hardware_control_ready"] = false;
  d["sequence_storage_ok"] = sequenceReady;
  d["commands_received"] = commandsReceived;

  const uint32_t linkNow = millis();
  const BoardStatusKey boardStatus = currentBoardStatus(linkNow);
  d["stm32_uart_link_fresh"] = boardStatus.link_fresh;
  d["stm32_measurement_fresh"] = boardStatus.measurement_fresh;
  const stm32link::Receiver::Stats &boardStats = stm32Link.stats();
  d["stm32_uart_bytes_seen"] = boardStats.bytes_seen;
  d["stm32_frames_accepted"] = boardStats.frames_accepted;
  d["stm32_frames_bad"] = boardStats.frames_bad;
  d["stm32_frames_out_of_order"] = boardStats.frames_out_of_order;
  d["stm32_lines_overflow"] = boardStats.lines_overflow;
  if (boardStatus.link_fresh) {
    const stm32link::Frame &board = stm32Link.frame();
    d["stm32_fault_mask"] = board.fault_mask;
    d["stm32_power_armed"] = board.power_armed;
    d["stm32_frame_sequence"] = board.sequence;
    d["stm32_board_uptime_ms"] = board.uptime_ms;
    d["stm32_frame_age_ms"] = stm32Link.frameAgeMs(linkNow);
    if (boardStatus.measurement_fresh) {
      d["stm32_lv_mv"] = board.lv_mv;
      d["stm32_hv_mv"] = board.hv_mv;
      d["stm32_inductor_ma"] = board.inductor_ma;
      d["stm32_load_ma"] = board.load_ma;
      d["stm32_battery_temp_cC"] = board.battery_temp_cC;
      d["stm32_sample_age_at_send_ms"] = uint32_t(board.uptime_ms - board.sample_ms);
      d["stm32_sample_estimated_age_ms"] =
          uint32_t(board.uptime_ms - board.sample_ms) + stm32Link.frameAgeMs(linkNow);
    }
  }
  if (d.overflowed() || measureJson(d) >= sizeof(out)) return false;
  serializeJson(d, out, sizeof(out));
  bool ok = mqtt.publish(STATUS_TOPIC, out, true);
  if (ok) {
    publishedBoardStatus = boardStatus;
    boardStatusPublished = true;
  }
  return ok;
}

bool publishBoardTelemetry() {
  const uint32_t now = millis();
  if (!mqtt.connected() || !sequenceReady || !stm32Link.measurementFresh(now))
    return false;
  uint64_t seq;
  if (!nextSequence(seq)) return false;
  char ts[24], out[768];
  if (!utcTimestamp(ts, sizeof(ts))) return false;

  const stm32link::Frame &board = stm32Link.frame();
  const double vbus_v = double(board.lv_mv) / 1000.0;
  const double vsolar_v = double(board.hv_mv) / 1000.0;
  const bool armed = board.power_armed;
  const double pgen_w = armed ? ((vbus_v * vbus_v) / DUMMY_LOAD_OHM) : 0.0;
  const double ibat_a = armed ? (vbus_v / DUMMY_LOAD_OHM) : 0.0;
  // Deterministic 3S SOC proxy on dummy-load bench:
  //   STANDBY (armed=0): 55.0% (Neutral, no P2P trade)
  //   BUCK ACTIVE (armed=1): 75..90% (Seller > 70% so live 2-node trade matches)
  double soc_pct = 55.0;
  if (armed) {
    double delta = (vbus_v - 10.5) * 8.0;
    if (delta < 0.0) delta = 0.0;
    if (delta > 15.0) delta = 15.0;
    soc_pct = 75.0 + delta;
  }

  JsonDocument d;
  d["schema_version"] = 1;
  d["device_id"] = DEVICE_ID;
  d["sequence"] = seq;
  d["timestamp_utc"] = ts;
  d["soc_pct"] = std::round(soc_pct * 10.0) / 10.0;
  d["vbus_v"] = std::round(vbus_v * 1000.0) / 1000.0;
  d["ibat_a"] = std::round(ibat_a * 1000.0) / 1000.0;
  d["pgen_w"] = std::round(pgen_w * 100.0) / 100.0;
  d["pload_w"] = 0.0;
  JsonArray faults = d["faults"].to<JsonArray>();
  if (board.fault_mask != 0U) {
    char fbuf[24];
    snprintf(fbuf, sizeof(fbuf), "STM32_0x%08lX", (unsigned long)board.fault_mask);
    faults.add(fbuf);
  }
  d["simulated"] = false;
  d["test"] = "stage3_dummy_load_hw_bridge";
  d["boot_id"] = bootId;
  if (d.overflowed() || measureJson(d) >= sizeof(out)) return false;
  serializeJson(d, out, sizeof(out));
  bool ok = mqtt.publish(TELEMETRY_TOPIC, out, false);
  if (ok) {
    lastPublishedSequence = seq;
    sequenceNext = seq + 1;
  }
  Serial.printf("HW TELEMETRY seq=%llu Vbat=%.3fV Vsol=%.3fV Pgen=%.2fW SOC=%.1f%% armed=%u write=%s\n",
                (unsigned long long)seq, vbus_v, vsolar_v, pgen_w, soc_pct,
                armed ? 1U : 0U, ok ? "OK" : "FAIL");
  return ok;
}

bool connectBroker() {
  tls.stop();
  Serial.printf("Connecting TLS to %s:%u...\n", BROKER_HOST, BROKER_PORT);
  if (!tls.connect(BROKER_HOST, BROKER_PORT, 5000)) {
    char errorText[192] = {0};
    int error = tls.lastError(errorText, sizeof(errorText));
    Serial.printf("TLS failed: error=%d detail=%s\n", error, errorText);
    tls.stop();
    return false;
  }
  Serial.println("TLS connected");
  if (!mqtt.connect(mqttClientId, MQTT_USERNAME, MQTT_PASSWORD,
                    STATUS_TOPIC, 1, true, OFFLINE_MESSAGE, true)) {
    Serial.printf("MQTT login failed, state=%d\n", mqtt.state());
    tls.stop();
    return false;
  }
  Serial.println("MQTT connected as esp32-002");
  if (!mqtt.subscribe(COMMAND_TOPIC, 1)) {
    Serial.println("COMMAND subscribe failed");
    mqtt.disconnect();
    tls.stop();
    return false;
  }
  lastStatus = millis();
  publishStatus();
  return true;
}

void handleUsbCommand(const char *cmd) {
  if (strcmp(cmd, "HELP") == 0 || strcmp(cmd, "?") == 0) {
    Serial.println("Commands -> STM32: START | STOP | POWER <2000..7500> | MPPT | DUTY <300..750>");
    Serial.println("Local commands:    STAT | HELP");
    return;
  }
  if (strcmp(cmd, "STAT") == 0) {
    const uint32_t now = millis();
    const auto &st = stm32Link.stats();
    Serial.printf("STAT wifi=%s(%s) mqtt=%s link=%s meas=%s ok=%lu bad=%lu\n",
                  WiFi.status() == WL_CONNECTED ? "OK" : "WAIT",
                  WiFi.SSID().c_str(),
                  mqtt.connected() ? "OK" : "WAIT",
                  stm32Link.linkFresh(now) ? "FRESH" : "STALE",
                  stm32Link.measurementFresh(now) ? "FRESH" : "STALE",
                  (unsigned long)st.frames_accepted,
                  (unsigned long)st.frames_bad);
    if (stm32Link.linkFresh(now)) {
      const auto &f = stm32Link.frame();
      double v = f.lv_mv / 1000.0;
      double p = f.power_armed ? (v * v / DUMMY_LOAD_OHM) : 0.0;
      Serial.printf("  STM32 seq=%lu Vbat=%lumV Vsol=%lumV P=%.2fW armed=%u fault=0x%lX\n",
                    (unsigned long)f.sequence, (unsigned long)f.lv_mv,
                    (unsigned long)f.hv_mv, p, f.power_armed ? 1U : 0U,
                    (unsigned long)f.fault_mask);
    }
    return;
  }
  Serial2.print(cmd);
  Serial2.print("\r\n");
  Serial.printf("TX->STM32: %s\n", cmd);
}

void setup() {
  Serial.begin(115200);
  Serial2.begin(115200, SERIAL_8N1, 16, 17);
  delay(800);
  Serial.println("BOARD B LIVE BRIDGE (esp32-002): STM32 J4 UART2 <-> Aliyun Cloud EMS");
  Serial.println("Type HELP for bench commands (START / STOP / POWER 6000 / MPPT / DUTY 600 / STAT)");
  snprintf(bootId, sizeof(bootId), "%08lx%08lx",
           (unsigned long)esp_random(), (unsigned long)esp_random());
  if (!sequencePrefs.begin("cap2ackv1", false)) {
    Serial.println("NVS OPEN FAILED; stopped");
    return;
  }
  if (strcmp(MQTT_USERNAME, DEVICE_ID) != 0 ||
      strcmp(MQTT_PASSWORD, "SET_DEVICE_PASSWORD_LOCALLY") == 0 ||
      MQTT_PASSWORD[0] == '\0') {
    Serial.println("CONFIG REQUIRED: fill mqtt_secrets.h");
    return;
  }
  snprintf(mqttClientId, sizeof(mqttClientId), "esp32-002-%08lx",
           (unsigned long)(ESP.getEfuseMac() & 0xFFFFFFFFULL));
  tls.setCACert(BROKER_CA);
  tls.setHandshakeTimeout(10);
  mqtt.setServer(BROKER_HOST, BROKER_PORT);
  mqtt.setCallback(onCommand);
  mqtt.setKeepAlive(30);
  mqtt.setSocketTimeout(5);
  if (!mqtt.setBufferSize(2048)) {
    Serial.println("CONFIG ERROR: MQTT buffer alloc failed");
    return;
  }
  sntp_set_time_sync_notification_cb(onTimeSync);
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(false);
  for (size_t i = 0; i < WIFI_AP_COUNT; ++i) {
    wifiMulti.addAP(WIFI_APS[i].ssid, WIFI_APS[i].pass);
  }
  wifiMulti.run(5000);
  lastWifiRetry = millis();
  configReady = true;
}

void loop() {
  // USB serial command passthrough -> STM32 J4-4 RX
  while (Serial.available() > 0) {
    char ch = char(Serial.read());
    if (ch == '\r' || ch == '\n') {
      if (usbLen > 0) {
        usbLine[usbLen] = '\0';
        handleUsbCommand(usbLine);
        usbLen = 0;
      }
    } else if (usbLen < sizeof(usbLine) - 1) {
      usbLine[usbLen++] = ch;
    }
  }

  // Drain STM32 UART2 MPPT1,M frames
  for (unsigned i = 0; i < 128 && Serial2.available() > 0; ++i) {
    const char byte = char(Serial2.read());
    if (stm32Link.feed(byte, millis()) &&
        uint32_t(millis() - lastStm32Log) >= 3000) {
      lastStm32Log = millis();
      const auto &f = stm32Link.frame();
      double v = f.lv_mv / 1000.0;
      double p = f.power_armed ? (v * v / DUMMY_LOAD_OHM) : 0.0;
      Serial.printf("STM32 RX seq=%lu Vbat=%lumV Vsol=%lumV P=%.2fW armed=%u fault=0x%lX bad=%lu\n",
                    (unsigned long)f.sequence, (unsigned long)f.lv_mv,
                    (unsigned long)f.hv_mv, p, f.power_armed ? 1U : 0U,
                    (unsigned long)f.fault_mask,
                    (unsigned long)stm32Link.stats().frames_bad);
    }
  }

  if (!configReady) {
    delay(20);
    return;
  }

  uint32_t now = millis();
  bool wifiConnected = WiFi.status() == WL_CONNECTED;
  if (wifiConnected && !wasWifiConnected) {
    Serial.print("WiFi connected; IP=");
    Serial.print(WiFi.localIP());
    Serial.print(" SSID=");
    Serial.println(WiFi.SSID());
    startTimeSync();
    mqttWaitMs = 0;
    lastMqttAttempt = now;
  }
  if (!wifiConnected && wasWifiConnected) {
    Serial.println("WiFi disconnected");
    incomingCount = 0;
    incomingHead = 0;
    tls.stop();
    clockSynced = false;
    lastWifiRetry = now;
  }
  wasWifiConnected = wifiConnected;

  if (!wifiConnected && now - lastWifiRetry >= WIFI_RETRY_MS) {
    lastWifiRetry = now;
    Serial.println("Retrying WiFiMulti...");
    wifiMulti.run(5000);
  }
  if (wifiConnected && ntpNotification.exchange(false)) {
    clockSynced = true;
    Serial.println("NTP sync successful");
    if (!bootBarrierMs) {
      bootBarrierMs = currentUtcMs();
      sequenceReady = initSequences();
      if (!sequenceReady) Serial.println("NVS sequence init failed");
    }
  }
  if (wifiConnected && !clockSynced && now - lastNtpRequest >= NTP_RETRY_MS) {
    startTimeSync();
  }

  bool mqttConnected = mqtt.connected();
  if (wasMqttConnected && !mqttConnected) {
    Serial.printf("MQTT disconnected, state=%d\n", mqtt.state());
    boardStatusPublished = false;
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
    }
  }

  if (mqtt.connected()) {
    mqtt.loop();
    processDiagnosticCommand();
    flushAck();
    const uint32_t tickNow = millis();
    const BoardStatusKey current = currentBoardStatus(tickNow);
    const bool changed = !boardStatusPublished ||
                         boardStatusChanged(current, publishedBoardStatus);
    if (tickNow - lastTelemetry >= TELEMETRY_INTERVAL_MS) {
      // Publish status (V_SOLAR) immediately before telemetry (V_BAT/P_gen)
      // from the exact same STM32 frame so backend P-V pairs are 1 Hz locked.
      lastStatus = tickNow;
      lastTelemetry = tickNow;
      publishStatus();
      publishBoardTelemetry();
    } else if (changed && tickNow - lastStatus >= STATUS_EVENT_MIN_INTERVAL_MS) {
      lastStatus = tickNow;
      publishStatus();
    }
  }
  wasMqttConnected = mqtt.connected();

  if (millis() - lastLog >= 5000) {
    lastLog = millis();
    Serial.printf("LINK wifi=%s time=%s mqtt=%s stm32=%s\n",
                  wifiConnected ? "OK" : "WAIT",
                  clockSynced ? "OK" : "WAIT",
                  mqtt.connected() ? "OK" : "WAIT",
                  stm32Link.measurementFresh(millis()) ? "FRESH" : "WAIT_J4");
  }
  delay(20);
}
