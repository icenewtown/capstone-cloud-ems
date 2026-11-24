// 代码编号：ESP-05 | 用途：指令校验、去重、ACK、NVS 序号和模拟遥测
// 原始位置：capstone_mqtt_ack_package/capstone_mqtt_ack_test/capstone_mqtt_ack_test.ino
// 文件说明见 esp32/docs/CODE_INDEX.md；UART 交接见 esp32/docs/UART_HANDOFF.md。
// Capstone2 command validation and ACK. MOCK CONTROLLER ONLY.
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
#include "stm32_link.h"

// Board-link branch defaults to read-only diagnostics. Set to 0 explicitly
// only when running the original isolated ESP-05 mock test.
#ifndef CAPSTONE_BOARD_LINK_DIAGNOSTIC
#define CAPSTONE_BOARD_LINK_DIAGNOSTIC 1
#endif
static_assert(CAPSTONE_BOARD_LINK_DIAGNOSTIC == 0 ||
              CAPSTONE_BOARD_LINK_DIAGNOSTIC == 1,
              "CAPSTONE_BOARD_LINK_DIAGNOSTIC must be 0 or 1");
constexpr bool BOARD_LINK_DIAGNOSTIC = CAPSTONE_BOARD_LINK_DIAGNOSTIC == 1;
constexpr bool ENABLE_MOCK_COMMANDS = !BOARD_LINK_DIAGNOSTIC;
const char *BROKER_HOST = "120.55.184.134";
const uint16_t BROKER_PORT = 8883;
const char *DEVICE_ID = "esp32-002";
const char *STATUS_TOPIC = "capstone/v1/esp32-002/status";
const char *TELEMETRY_TOPIC = "capstone/v1/esp32-002/telemetry";
// Mock telemetry is enabled only in the explicit, isolated ESP-05 test mode.
constexpr bool ENABLE_SIM_TELEMETRY = !BOARD_LINK_DIAGNOSTIC;
const uint32_t TELEMETRY_INTERVAL_MS = 1000;
uint32_t lastTelemetry = 0;
// Telemetry sequence uses persistent, pre-reserved uint64 blocks.

const char *COMMAND_TOPIC = "capstone/v1/esp32-002/command";
const char *OFFLINE_MESSAGE =
    "{\"schema_version\":1,\"device_id\":\"esp32-002\","
    "\"state\":\"offline\",\"test\":\"transport_only\"}";

const uint32_t WIFI_RETRY_MS = 15000;
const uint32_t NTP_RETRY_MS = 60000;
const uint32_t STATUS_INTERVAL_MS = 15000;
const uint32_t STATUS_EVENT_MIN_INTERVAL_MS = 1000;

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
stm32link::Receiver stm32Link;
uint32_t lastStm32Log = 0;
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
// ACK extension is included after transport globals.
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

// UART 接入点 A：本回调只入队；校验通过前不得转交 STM32。
void onCommand(char *topic, byte *payload, unsigned int length) {
  if (strcmp(topic, COMMAND_TOPIC) != 0) return;
  ++commandsReceived;
  if(incomingCount>=4){Serial.println("COMMAND queue full; not applied; observer must treat missing ACK as unknown");return;}
  uint8_t slot=(incomingHead+incomingCount)%4;
  incoming[slot].length=length;
  if(length<=cap2::MAX_COMMAND_BYTES){memcpy(incoming[slot].data,payload,length);incoming[slot].data[length]=0;}
  else incoming[slot].data[0]=0;
  ++incomingCount;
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
  // The full board diagnostic status exceeds 768 bytes; MQTT uses 2048.
  char ts[24], out[1280];if(!utcTimestamp(ts,sizeof(ts)))return false;
  JsonDocument d;d["schema_version"]=1;d["device_id"]=DEVICE_ID;d["state"]="online";
  d["timestamp_utc"]=ts;d["sequence"]=++statusSequence;d["boot_id"]=bootId;
  d["firmware"]=BOARD_LINK_DIAGNOSTIC ? "capstone-board-link-diagnostic-v1" : "capstone-ack-mock-v1";
  d["command_handling"]=ENABLE_MOCK_COMMANDS ? "validate_ack_mock" : "disabled";
  d["execution_mode"]=BOARD_LINK_DIAGNOSTIC ? "diagnostic" : "mock";
  d["simulated"]=!BOARD_LINK_DIAGNOSTIC;d["controller_applied"]=false;
  d["hardware_control_ready"]=false;
  if(ENABLE_MOCK_COMMANDS){
    d["mock_max_power_w"]=MOCK_MAX_POWER_W;d["mock_apply_count"]=mockApplyCount;
    d["mock_active"]=mockActive;d["sequence_storage_ok"]=sequenceReady;
    d["commands_received"]=commandsReceived;
  }
  const uint32_t linkNow=millis();
  const BoardStatusKey boardStatus=currentBoardStatus(linkNow);
  const bool boardLinkFresh=boardStatus.link_fresh;
  const bool boardMeasurementFresh=boardStatus.measurement_fresh;
  d["stm32_uart_link_fresh"]=boardLinkFresh;
  d["stm32_measurement_fresh"]=boardMeasurementFresh;
  const stm32link::Receiver::Stats &boardStats=stm32Link.stats();
  d["stm32_uart_bytes_seen"]=boardStats.bytes_seen;
  d["stm32_frames_accepted"]=boardStats.frames_accepted;
  d["stm32_frames_bad"]=boardStats.frames_bad;
  d["stm32_frames_out_of_order"]=boardStats.frames_out_of_order;
  d["stm32_lines_overflow"]=boardStats.lines_overflow;
  if(boardLinkFresh){
    const stm32link::Frame &board=stm32Link.frame();
    d["stm32_fault_mask"]=board.fault_mask;
    d["stm32_power_armed"]=board.power_armed;
    d["stm32_frame_sequence"]=board.sequence;
    d["stm32_board_uptime_ms"]=board.uptime_ms;
    d["stm32_frame_age_ms"]=stm32Link.frameAgeMs(linkNow);
    if(boardMeasurementFresh){
      // Raw board diagnostics only. These are not MQTT telemetry fields.
      d["stm32_lv_mv"]=board.lv_mv;
      d["stm32_hv_mv"]=board.hv_mv;
      d["stm32_inductor_ma"]=board.inductor_ma;
      d["stm32_load_ma"]=board.load_ma;
      d["stm32_battery_temp_cC"]=board.battery_temp_cC;
      d["stm32_sample_age_at_send_ms"]=uint32_t(board.uptime_ms-board.sample_ms);
      d["stm32_sample_estimated_age_ms"]=
          uint32_t(board.uptime_ms-board.sample_ms)+stm32Link.frameAgeMs(linkNow);
    }
  }
  if(d.overflowed()||measureJson(d)>=sizeof(out))return false;
  serializeJson(d,out,sizeof(out));
  bool ok=mqtt.publish(STATUS_TOPIC,out,true);
  if (ok) {
    publishedBoardStatus=boardStatus;
    boardStatusPublished=true;
  }
  Serial.println(ok?"STATUS write OK; observer must confirm receipt":"STATUS write failed");
  return ok;
}

// UART 接入点 B：目前为固定模拟数值；未来由已校验的 STM32 完整采样帧提供测量值。
bool publishSimulatedTelemetry() {
  if(!ENABLE_SIM_TELEMETRY||!mqtt.connected())return false;
  uint64_t seq;if(!nextSequence(seq))return false;
  char ts[24],out[768];if(!utcTimestamp(ts,sizeof(ts)))return false;
  JsonDocument d;d["schema_version"]=1;d["device_id"]=DEVICE_ID;d["sequence"]=seq;
  d["timestamp_utc"]=ts;d["soc_pct"]=SIM_PROFILE==1?20.0:50.0;
  d["vbus_v"]=48.0;d["ibat_a"]=0.0;d["pgen_w"]=SIM_PROFILE==1?0.0:120.0;
  d["pload_w"]=SIM_PROFILE==1?200.0:120.0;
  d["faults"].to<JsonArray>();d["simulated"]=true;d["test"]="command_ack_mock";
  d["boot_id"]=bootId;
  if(d.overflowed()||measureJson(d)>=sizeof(out))return false;
  serializeJson(d,out,sizeof(out));
  bool ok=mqtt.publish(TELEMETRY_TOPIC,out,false);
  if(ok){lastPublishedSequence=seq;sequenceNext=seq+1;}
  Serial.printf("SIM TELEMETRY seq=%llu write=%s; confirm at receiver\n",(unsigned long long)seq,ok?"OK":"FAIL");
  return ok;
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
  if (ENABLE_MOCK_COMMANDS) {
    if (!mqtt.subscribe(COMMAND_TOPIC, 1)) {
      Serial.println("COMMAND subscribe request write failed");
      mqtt.disconnect();
      tls.stop();
      return false;
    }
    Serial.println("COMMAND subscribe request sent; incoming test must confirm");
  } else {
    Serial.println("BOARD DIAGNOSTIC: command subscription disabled");
  }
  lastStatus = millis();
  publishStatus();
  return true;
}

void setup() {
  Serial.begin(115200);
  // Board link: MPPT J4-3 UEXT (USART2 TX) -> GPIO16 RX, J4-2 -> GND.
  // No TX pin is assigned; this candidate cannot drive the board's RX line.
  Serial2.begin(115200, SERIAL_8N1, 16, -1);
  delay(1000);
  Serial.println(BOARD_LINK_DIAGNOSTIC
      ? "BOARD DIAGNOSTIC: raw STM32 status only; no telemetry or commands"
      : "ESP-05 MOCK TEST: simulated telemetry and ACK; no hardware output");
  snprintf(bootId,sizeof(bootId),"%08lx%08lx",(unsigned long)esp_random(),(unsigned long)esp_random());
  if (ENABLE_MOCK_COMMANDS)
    Serial.printf("BOOT ID %s; MOCK_MAX_POWER_W=%.1f; SIM_PROFILE=%d\n",bootId,MOCK_MAX_POWER_W,SIM_PROFILE);
  else
    Serial.printf("BOOT ID %s; read-only board link\n",bootId);
  if(!BOARD_LINK_DIAGNOSTIC &&
     !sequencePrefs.begin("cap2ackv1",false)){
    Serial.println("NVS OPEN FAILED; stopped");return;
  }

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
  if (ENABLE_MOCK_COMMANDS) mqtt.setCallback(onCommand);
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
  // Bound UART work so a burst or malformed line cannot starve MQTT upkeep.
  for (unsigned i = 0; i < 96 && Serial2.available() > 0; ++i) {
    if (stm32Link.feed(char(Serial2.read()), millis()) &&
        uint32_t(millis() - lastStm32Log) >= 5000) {
      lastStm32Log = millis();
      Serial.printf("STM32 UART frame seq=%lu measurement=%s fault=0x%08lx power_armed=%u; telemetry=%s\n",
                    (unsigned long)stm32Link.frame().sequence,
                    stm32Link.frame().measurement_valid ? "FRESH" : "INVALID",
                    (unsigned long)stm32Link.frame().fault_mask,
                    stm32Link.frame().power_armed ? 1U : 0U,
                    ENABLE_SIM_TELEMETRY ? "simulated" : "disabled");
    }
  }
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
    mockActive=false;incomingCount=0;incomingHead=0;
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
    if(!BOARD_LINK_DIAGNOSTIC && !bootBarrierMs){bootBarrierMs=currentUtcMs();sequenceReady=initSequences();if(!sequenceReady)Serial.println("NVS sequence reservation failed; no telemetry/mock actions");}
  }
  if (wifiConnected && !clockSynced && now - lastNtpRequest >= NTP_RETRY_MS) {
    startTimeSync();
  }

  bool mqttConnected = mqtt.connected();
  if (wasMqttConnected && !mqttConnected) {
    Serial.printf("MQTT disconnected, state=%d\n", mqtt.state());
    boardStatusPublished=false;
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
    if (ENABLE_MOCK_COMMANDS) {
      processCommand();
      flushAck();
      if(mockActive && currentUtcMs()>=mockExpiresMs){mockActive=false;Serial.println("MOCK SETPOINT EXPIRED; no active mock target");}
    }
    const uint32_t statusNow=millis();
    const BoardStatusKey current=currentBoardStatus(statusNow);
    const bool changed=!boardStatusPublished ||
        boardStatusChanged(current,publishedBoardStatus);
    if (statusNow - lastStatus >= STATUS_INTERVAL_MS ||
        (BOARD_LINK_DIAGNOSTIC && changed &&
         statusNow - lastStatus >= STATUS_EVENT_MIN_INTERVAL_MS)) {
      lastStatus = statusNow;
      publishStatus();
    }
    if (ENABLE_SIM_TELEMETRY &&
        millis() - lastTelemetry >= TELEMETRY_INTERVAL_MS) {
      lastTelemetry = millis();
      publishSimulatedTelemetry();
    }
  }
  if(wasMqttConnected && !mqtt.connected()){
    mockActive=false;
    boardStatusPublished=false;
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
