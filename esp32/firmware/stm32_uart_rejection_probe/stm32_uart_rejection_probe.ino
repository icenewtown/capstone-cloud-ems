// USB-only board-link acceptance probe. Requires the compile-locked STM32
// image; sends bounded 1 W requests solely to verify rejection ACKs.
#include <Arduino.h>
#include "../capstone_mqtt_ack_test/stm32_link.h"
#include "../capstone_mqtt_ack_test/board_command.h"

stm32link::Receiver boardFrames;
boardcmd::Receiver boardAcks;
char pendingId[32] = {};
uint32_t lastSendMs = 0;
uint32_t deadlineMs = 0;
uint8_t attempts = 0;
bool pending = false;
bool casePassed[6] = {};
const char *const expectedReason[6] = {
  "hardware_locked", "duplicate", "stale_frame", "expired", nullptr,
  "hardware_locked"
};

void setup() {
  Serial.begin(115200);
  Serial2.begin(115200, SERIAL_8N1, 16, 17);
  Serial2.write('\n'); // Clear any partial line caused by UART pin setup.
  delay(500);
  Serial.println("UART_REJECTION_PROBE J4-3->GPIO16 GPIO17->J4-4 GND common");
  Serial.println("Requires STM32 POWER_STAGE_ARMED=0; no Wi-Fi or MQTT");
}

void loop() {
  for (unsigned i = 0; i < 96 && Serial2.available() > 0; ++i) {
    const char byte = char(Serial2.read());
    boardFrames.feed(byte, millis());
    if (boardAcks.feed(byte)) {
      boardcmd::Ack ack;
      if (boardAcks.take(ack)) {
        if (pending && strcmp(ack.id, pendingId) == 0) {
          const bool passed = expectedReason[attempts - 1] &&
                              strcmp(ack.reason, expectedReason[attempts - 1]) == 0 &&
                              !ack.power_armed;
          casePassed[attempts - 1] = passed;
          Serial.printf("BOARD_ACK case=%u id=%s reason=%s fault=0x%08lx armed=%u verdict=%s\n",
              unsigned(attempts),
              ack.id, ack.reason, (unsigned long)ack.fault_mask,
              ack.power_armed ? 1U : 0U, passed ? "PASS" : "FAIL");
          pending = false;
        } else {
          Serial.printf("UNMATCHED_ACK id=%s\n", ack.id);
        }
      }
    }
  }
  const uint32_t now = millis();
  if (pending && int32_t(now - deadlineMs) >= 0) {
    const bool passed = expectedReason[attempts - 1] == nullptr;
    casePassed[attempts - 1] = passed;
    Serial.printf("BOARD_TIMEOUT case=%u id=%s verdict=%s\n",
        unsigned(attempts), pendingId, passed ? "PASS_BAD_CRC_REJECTED" : "FAIL_UNKNOWN");
    pending = false;
  }
  if (!pending && attempts < 6 && uint32_t(now - lastSendMs) >= 3000 &&
      boardFrames.linkFresh(now) && !boardFrames.frame().power_armed) {
    char line[160];
    const uint8_t testCase = attempts;
    snprintf(pendingId, sizeof(pendingId), "probe-%u",
             unsigned(testCase == 1 ? 1 : testCase + 1));
    const uint32_t sequence = testCase == 2 ?
        boardFrames.frame().sequence - 1U : boardFrames.frame().sequence;
    const uint32_t ttl = testCase == 3 ? 1U : 1000U;
    const size_t length = boardcmd::format(line, sizeof(line), pendingId,
        sequence, ttl, true, 1000);
    if (testCase == 4 && length >= 7) line[length - 6] =
        line[length - 6] == '0' ? '1' : '0';
    if (length && Serial2.write(reinterpret_cast<const uint8_t *>(line),
                                length) == length) {
      ++attempts;
      lastSendMs = now;
      deadlineMs = now + 1500;
      pending = true;
      Serial.printf("SENT case=%u id=%s frame_seq=%lu ttl=%lu expected=%s\n",
                    unsigned(attempts), pendingId, (unsigned long)sequence,
                    (unsigned long)ttl,
                    expectedReason[testCase] ? expectedReason[testCase] : "no_ack_bad_crc");
    }
  }
  static uint32_t lastStatusMs = 0;
  if (uint32_t(now - lastStatusMs) >= 5000) {
    lastStatusMs = now;
    Serial.printf("LINK bytes=%lu frames=%lu fresh=%u attempts=%u\n",
        (unsigned long)boardFrames.stats().bytes_seen,
        (unsigned long)boardFrames.stats().frames_accepted,
        boardFrames.linkFresh(now) ? 1U : 0U, unsigned(attempts));
  }
  static bool summaryPrinted = false;
  if (attempts == 6 && !pending && !summaryPrinted) {
    summaryPrinted = true;
    bool all = true;
    for (bool passed : casePassed) all = all && passed;
    Serial.printf("SUITE_%s power_armed=0\n", all ? "PASS" : "FAIL");
  }
  delay(2);
}
