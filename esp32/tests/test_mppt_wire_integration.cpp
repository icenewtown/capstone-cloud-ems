#include "../firmware/capstone_mqtt_ack_test/stm32_link.h"
#include "../firmware/capstone_mqtt_ack_test/board_command.h"
extern "C" {
#include "mppt_esp_link.h"
}

#include <cassert>
#include <cstring>
#include <iostream>

static bool feed(stm32link::Receiver &receiver, const char *data,
                 size_t length, uint32_t now_ms) {
  bool accepted = false;
  for (size_t i = 0; i < length; ++i)
    if (receiver.feed(data[i], now_ms)) accepted = true;
  return accepted;
}

int main() {
  MpptEspSnapshot snapshot = {};
  snapshot.sequence = 1;
  snapshot.uptime_ms = 1000;
  snapshot.sample_ms = 950;
  snapshot.fault_mask = 0x1234;
  snapshot.lv_mv = 12000;
  snapshot.hv_mv = 18000;
  snapshot.inductor_ma = -50;
  snapshot.load_ma = 25;
  snapshot.battery_temp_cC = 2400;
  snapshot.sample_valid = 1;

  char wire[160];
  size_t length = MpptEsp_FormatFrame(&snapshot, wire, sizeof(wire));
  assert(length > 0 && length < sizeof(wire));
  assert(wire[length - 2] == '\r' && wire[length - 1] == '\n');

  stm32link::Frame decoded;
  assert(stm32link::parse(wire, length - 1, decoded));
  assert(decoded.measurement_valid && decoded.sequence == snapshot.sequence);
  assert(decoded.uptime_ms == snapshot.uptime_ms);
  assert(decoded.sample_ms == snapshot.sample_ms);
  assert(decoded.fault_mask == snapshot.fault_mask);
  assert(decoded.lv_mv == snapshot.lv_mv && decoded.hv_mv == snapshot.hv_mv);
  assert(decoded.inductor_ma == snapshot.inductor_ma);
  assert(decoded.load_ma == snapshot.load_ma);
  assert(decoded.battery_temp_cC == snapshot.battery_temp_cC);
  assert(!decoded.power_armed);

  stm32link::Receiver receiver;
  assert(feed(receiver, wire, length, 2000));
  assert(receiver.linkFresh(2000) && receiver.measurementFresh(2000));
  assert(receiver.frameAgeMs(2100) == 100);
  assert(uint32_t(receiver.frame().uptime_ms - receiver.frame().sample_ms) +
             receiver.frameAgeMs(2100) == 150);

  char damaged[sizeof(wire)];
  std::memcpy(damaged, wire, length);
  damaged[8] = damaged[8] == '1' ? '2' : '1';
  assert(!stm32link::parse(damaged, length - 1, decoded));
  assert(!feed(receiver, damaged, length, 2100));
  assert(receiver.frame().sequence == 1);
  assert(receiver.stats().frames_bad == 1);

  snapshot.sequence = 2;
  snapshot.uptime_ms = 1200;
  // A stale ADC sample must produce an I frame without measurement values.
  length = MpptEsp_FormatFrame(&snapshot, wire, sizeof(wire));
  assert(length > 0 && wire[length - 1] == '\n');
  assert(stm32link::parse(wire, length - 1, decoded));
  assert(!decoded.measurement_valid && decoded.sequence == 2);
  assert(decoded.fault_mask == snapshot.fault_mask);
  assert(decoded.lv_mv == 0 && decoded.hv_mv == 0);
  assert(decoded.inductor_ma == 0 && decoded.load_ma == 0);
  assert(feed(receiver, wire, length, 2200));
  assert(receiver.linkFresh(2200) && !receiver.measurementFresh(2200));
  assert(receiver.stats().frames_accepted == 2);

  assert(MpptEsp_FormatFrame(&snapshot, wire, 8) == 0);
  char command_wire[160];
  const size_t command_length = boardcmd::format(command_wire,
      sizeof(command_wire), "manual-1", snapshot.sequence, 1000, true, 1000);
  assert(command_length > 0);
  MpptEspCommand board_command = {};
  assert(MpptEsp_ParseCommand(command_wire, command_length - 1,
                              &board_command));
  assert(std::strcmp(board_command.id, "manual-1") == 0);
  assert(board_command.frame_sequence == snapshot.sequence);
  assert(board_command.target_mw == 1000 && board_command.charge);
  assert(MpptEsp_RejectCommand(&board_command, snapshot.sequence, 100, 10,
                               0x10001, 0, 0, 0) == MPPT_ESP_REJECT_LOCKED);
  char ack_wire[160];
  const size_t ack_length = MpptEsp_FormatAck(&board_command,
      MPPT_ESP_REJECT_LOCKED, 1300, 0x10001, 0, ack_wire,
      sizeof(ack_wire));
  assert(ack_length > 0);
  boardcmd::Ack ack;
  assert(boardcmd::parseAck(ack_wire, ack_length - 1, ack));
  assert(std::strcmp(ack.id, "manual-1") == 0);
  assert(std::strcmp(ack.reason, "hardware_locked") == 0);
  assert(ack.fault_mask == 0x10001 && !ack.power_armed);
  boardcmd::Receiver ack_receiver;
  for (size_t i = 0; i < ack_length; ++i) {
    ack_receiver.feed(ack_wire[i]);
    receiver.feed(ack_wire[i], 2300);
  }
  boardcmd::Ack consumed;
  assert(ack_receiver.take(consumed));
  assert(std::strcmp(consumed.id, "manual-1") == 0);
  assert(receiver.stats().frames_bad == 1);
  ack_wire[ack_length - 4] = '0';
  assert(!boardcmd::parseAck(ack_wire, ack_length - 1, ack));
  std::cout << "STM32 formatter and ESP32 parser interoperated\n";
}
