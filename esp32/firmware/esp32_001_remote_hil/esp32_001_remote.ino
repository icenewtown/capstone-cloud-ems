// 代码编号：ESP-05 | 用途：指令校验、去重、ACK、NVS 序号和模拟遥测
// 原始位置：capstone_mqtt_ack_package/capstone_mqtt_ack_test/capstone_mqtt_ack_test.ino
// 文件说明见 esp32/docs/CODE_INDEX.md；UART 交接见 esp32/docs/UART_HANDOFF.md。
// Capstone2 command validation and ACK. MOCK CONTROLLER ONLY.
#include <Arduino.h>
#include <WiFi.h>
#include <WiFiMulti.h>
WiFiMulti wifiMulti;
int hilRole = 1; // 1=Buyer(SOC20,0W/10W), 2=Seller(SOC85,15W/3W), 0=Neutral(SOC50,5W/5W)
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
#include "board_command.h"

// Board-link branch defaults to read-only diagnostics. Set to 0 explicitly
// only when running the original isolated ESP-05 mock test.
#ifndef CAPSTONE_BOARD_LINK_DIAGNOSTIC
#define CAPSTONE_BOARD_LINK_DIAGNOSTIC 0
#endif
static_assert(CAPSTONE_BOARD_LINK_DIAGNOSTIC == 0 ||
              CAPSTONE_BOARD_LINK_DIAGNOSTIC == 1,
              "CAPSTONE_BOARD_LINK_DIAGNOSTIC must be 0 or 1");
constexpr bool BOARD_LINK_DIAGNOSTIC = CAPSTONE_BOARD_LINK_DIAGNOSTIC == 1;
#ifndef CAPSTONE_BOARD_LINK_CONTROL_TEST
#define CAPSTONE_BOARD_LINK_CONTROL_TEST 0
#endif
static_assert(CAPSTONE_BOARD_LINK_CONTROL_TEST == 0 ||
              CAPSTONE_BOARD_LINK_CONTROL_TEST == 1,
              "CAPSTONE_BOARD_LINK_CONTROL_TEST must be 0 or 1");
static_assert(CAPSTONE_BOARD_LINK_CONTROL_TEST == 0 ||
              CAPSTONE_BOARD_LINK_DIAGNOSTIC == 1,
              "Board command test requires diagnostic mode");
constexpr bool BOARD_LINK_CONTROL_TEST = CAPSTONE_BOARD_LINK_CONTROL_TEST == 1;
constexpr double BOARD_TEST_MAX_POWER_W = 25.0; // Rejection test only, never actuator rating.
constexpr bool ENABLE_MOCK_COMMANDS = !BOARD_LINK_DIAGNOSTIC;
const char *BROKER_HOST = "120.55.184.134";
const uint16_t BROKER_PORT = 8883;
const char *DEVICE_ID = "esp32-001";
const char *STATUS_TOPIC = "capstone/v1/esp32-001/status";
const char *TELEMETRY_TOPIC = "capstone/v1/esp32-001/telemetry";
// Mock telemetry is enabled only in the explicit, isolated ESP-05 test mode.
constexpr bool ENABLE_SIM_TELEMETRY = !BOARD_LINK_DIAGNOSTIC;
const uint32_t TELEMETRY_INTERVAL_MS = 1000;
uint32_t lastTelemetry = 0;
// Telemetry sequence uses persistent, pre-reserved uint64 blocks.

const char *COMMAND_TOPIC = "capstone/v1/esp32-001/command";
const char *OFFLINE_MESSAGE =
    "{\"schema_version\":1,\"device_id\":\"esp32-001\","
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
boardcmd::Receiver boardAckReceiver;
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

struct BoardPending {
  bool active = false;
  cap2::Command command;
  uint32_t deadline_ms = 0;
};
BoardPending boardPending;

bool queueBoardAck(const cap2::Command &command, const char *result,
                   const char *reason, const char *source,
                   const boardcmd::Ack *board = nullptr) {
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
  doc["reason"] = reason;
  doc["source"] = source;
  doc["execution_mode"] = "diagnostic";
  doc["simulated"] = false;
  doc["controller_applied"] = false;
  if (board) {
    doc["stm32_uptime_ms"] = board->uptime_ms;
    doc["stm32_fault_mask"] = board->fault_mask;
    doc["stm32_power_armed"] = board->power_armed;
  }
  if (doc.overflowed() || measureJson(doc) >= sizeof(acks[0].data)) return false;
  const uint8_t slot = (ackHead + ackCount) % 8;
  serializeJson(doc, acks[slot].data, sizeof(acks[slot].data));
  ++ackCount;
  ++ackSequence;
  return true;
}

void handleBoardAck(const boardcmd::Ack &ack) {
  if (!boardPending.active || strcmp(ack.id, boardPending.command.id) != 0) {
    Serial.printf("Ignoring unmatched STM32 ACK id=%s\n", ack.id);
    return;
  }
  if (!queueBoardAck(boardPending.command, "rejected", ack.reason,
                     "stm32", &ack)) {
    Serial.println("STM32 ACK queue full; command result is unknown to broker");
  }
  Serial.printf("STM32 REJECT id=%s reason=%s fault=0x%08lx\n",
                ack.id, ack.reason, (unsigned long)ack.fault_mask);
  boardPending.active = false;
}

void processBoardCommand() {
  if (boardPending.active) {
    if (int32_t(millis() - boardPending.deadline_ms) >= 0) {
      queueBoardAck(boardPending.command, "unknown", "board_timeout",
                    "transport");
      Serial.printf("STM32 ACK timeout id=%s\n", boardPending.command.id);
      boardPending.active = false;
    }
    return;
  }
  if (!incomingCount || ackCount >= 8 || !mqtt.connected() ||
      !clockSynced) return;
  Incoming &item = incoming[incomingHead];
  cap2::Command command;
  cap2::Context context;
  context.now = currentUtcMs();
  context.bootBarrier = bootBarrierMs;
  context.maxPower = BOARD_TEST_MAX_POWER_W;
  context.bootId = bootId;
  const char *reason = cap2::validate(item.data, item.length, context, command);
  if (!reason) reason = commandIds.check(command, millis());
  if (!reason && !stm32Link.linkFresh(millis())) reason = "board_link_stale";
  if (reason) {
    queueBoardAck(command, "rejected", reason, "esp32");
  } else {
    char line[160];
    const int64_t remaining = command.expires - currentUtcMs();
    const uint32_t ttl = remaining > 5000 ? 5000U :
                         remaining > 0 ? uint32_t(remaining) : 0U;
    const uint32_t target_mw = uint32_t(std::lround(command.power * 1000.0));
    const size_t length = boardcmd::format(line, sizeof(line), command.id,
        stm32Link.frame().sequence, ttl, command.charge, target_mw);
    if (!length) {
      queueBoardAck(command, "rejected", "board_frame_invalid", "esp32");
    } else {
      const size_t written = Serial2.write(
          reinterpret_cast<const uint8_t *>(line), length);
      if (written != 0) commandIds.record(command, millis());
      if (written != length) {
        queueBoardAck(command, "unknown", "uart_write_incomplete",
                      "transport");
      } else {
        boardPending.active = true;
        boardPending.command = command;
        boardPending.deadline_ms = millis() + 1500U;
        Serial.printf("Forwarded command id=%s to STM32 for rejection test\n",
                      command.id);
      }
    }
  }
  incomingHead = (incomingHead + 1) % 4;
  --incomingCount;
}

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
  d["firmware"]=BOARD_LINK_CONTROL_TEST ? "capstone-board-rejection-test-v1" :
      BOARD_LINK_DIAGNOSTIC ? "capstone-board-link-diagnostic-v1" : "capstone-ack-mock-v1";
  d["command_handling"]=BOARD_LINK_CONTROL_TEST ? "stm32_rejection_test" :
      ENABLE_MOCK_COMMANDS ? "validate_ack_mock" : "disabled";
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
  double soc = (hilRole == 1) ? 20.0 : ((hilRole == 2) ? 85.0 : 50.0);
  double pgen = (hilRole == 1) ? 0.0 : ((hilRole == 2) ? 15.0 : 5.0);
  double pload = (hilRole == 1) ? 10.0 : ((hilRole == 2) ? 3.0 : 5.0);
  d["timestamp_utc"]=ts;d["soc_pct"]=soc;
  d["vbus_v"]=12.0;d["ibat_a"]=0.0;d["pgen_w"]=pgen;
  d["pload_w"]=pload;
  d["faults"].to<JsonArray>();d["simulated"]=true;d["test"]="hil_remote_node";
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
  Serial.println("MQTT connected as esp32-001");

  // PubSubClient's return value confirms the request write, not the SUBACK grant.
  if (ENABLE_MOCK_COMMANDS || BOARD_LINK_CONTROL_TEST) {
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
  // Board link: J4-3 TX -> GPIO16 RX; optional GPIO17 TX -> J4-4 RX;
  // J4-2 and ESP32 GND are common. TX is enabled only for rejection testing.
  Serial2.begin(115200, SERIAL_8N1, 16,
                BOARD_LINK_CONTROL_TEST ? 17 : -1);
  if (BOARD_LINK_CONTROL_TEST) Serial2.write('\n');
  delay(1000);
  Serial.println(BOARD_LINK_CONTROL_TEST
      ? "BOARD REJECTION TEST: STM32 commands and feedback; no power output"
      : BOARD_LINK_DIAGNOSTIC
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

  snprintf(mqttClientId, sizeof(mqttClientId), "esp32-001-%08lx",
           (unsigned long)(ESP.getEfuseMac() & 0xFFFFFFFFULL));
  Serial.print("MQTT client ID: ");
  Serial.println(mqttClientId);

  tls.setCACert(BROKER_CA);
  tls.setHandshakeTimeout(10);
  mqtt.setServer(BROKER_HOST, BROKER_PORT);
  if (ENABLE_MOCK_COMMANDS || BOARD_LINK_CONTROL_TEST)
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
  for (size_t i = 0; i < WIFI_AP_COUNT; ++i) { wifiMulti.addAP(WIFI_APS[i].ssid, WIFI_APS[i].pass); } wifiMulti.run(5000);
  lastWifiRetry = millis();
  configReady = true;
}

void loop() {
  while (Serial.available() > 0) {
    char cmd = char(Serial.read());
    if (cmd == 'b' || cmd == 'B') { hilRole = 1; Serial.println("HIL ROLE -> BUYER (SOC=20%, Pgen=0W, Pload=10W)"); }
    else if (cmd == 's' || cmd == 'S') { hilRole = 2; Serial.println("HIL ROLE -> SELLER (SOC=85%, Pgen=15W, Pload=3W)"); }
    else if (cmd == 'n' || cmd == 'N') { hilRole = 0; Serial.println("HIL ROLE -> NEUTRAL (SOC=50%, Pgen=5W, Pload=5W)"); }
  }
  // Bound UART work so a burst or malformed line cannot starve MQTT upkeep.
  for (unsigned i = 0; i < 96 && Serial2.available() > 0; ++i) {
    const char byte = char(Serial2.read());
    if (BOARD_LINK_CONTROL_TEST && boardAckReceiver.feed(byte)) {
      boardcmd::Ack ack;
      if (boardAckReceiver.take(ack)) handleBoardAck(ack);
    }
    if (stm32Link.feed(byte, millis()) &&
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
    Serial.print(WiFi.localIP()); Serial.print(" SSID="); Serial.println(WiFi.SSID());
    startTimeSync();
    mqttWaitMs = 0;
    lastMqttAttempt = now;
  }
  if (!wifiConnected && wasWifiConnected) {
    Serial.println("WiFi disconnected; closing broker connection");
    mockActive=false;incomingCount=0;incomingHead=0;
    boardPending.active=false;
    tls.stop();
    clockSynced = false;
    lastWifiRetry = now;
  }
  wasWifiConnected = wifiConnected;

  if (!wifiConnected && now - lastWifiRetry >= WIFI_RETRY_MS) {
    lastWifiRetry = now;
    Serial.println("Retrying WiFi...");
    wifiMulti.run(5000);
  }
  if (wifiConnected && ntpNotification.exchange(false)) {
    clockSynced = true;
    Serial.println("NTP sync successful");
    if(!bootBarrierMs) {
      bootBarrierMs=currentUtcMs();
      if (ENABLE_MOCK_COMMANDS) {
        sequenceReady=initSequences();
        if(!sequenceReady)Serial.println("NVS sequence reservation failed; no telemetry/mock actions");
      }
    }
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
    if (BOARD_LINK_CONTROL_TEST) {
      processBoardCommand();
      flushAck();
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
