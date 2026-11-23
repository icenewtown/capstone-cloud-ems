#include "../firmware/capstone_mqtt_ack_test/stm32_link.h"
#include <cassert>
#include <cstring>
#include <cstdio>
#include <iostream>

static bool send(stm32link::Receiver &receiver, const char *text, uint32_t ms) {
  bool accepted = false;
  for (const char *p = text; *p; ++p)
    if (receiver.feed(*p, ms)) accepted = true;
  return accepted;
}

static bool parsesBody(const char *body) {
  char line[180];
  int n = std::snprintf(line, sizeof(line), "%s*%04X\r", body,
                        unsigned(stm32link::crc16(body, std::strlen(body))));
  stm32link::Frame frame;
  return n > 0 && size_t(n) < sizeof(line) &&
         stm32link::parse(line, size_t(n), frame);
}

int main() {
  using namespace stm32link;
  const char *good =
      "MPPT1,M,7,1000,950,12000,18000,-50,25,2400,0,0*DF5B\r\n";
  Frame frame;
  assert(parse(good, strlen(good) - 1, frame));
  assert(frame.measurement_valid && frame.sequence == 7 &&
         frame.lv_mv == 12000 && frame.inductor_ma == -50 &&
         !frame.power_armed);
  char damaged[160];
  strcpy(damaged, good);
  damaged[24] = '9';
  assert(!parse(damaged, strlen(damaged) - 1, frame));
  assert(!parse("MPPT1,M,7,1000,950,12000,18000,-50,25,2400,0,0*0000\r",
                strlen(good) - 1, frame));
  assert(!parsesBody("MPPT1,M,7,1000,800,12000,18000,-50,25,2400,0,0"));
  assert(!parsesBody("MPPT1,M,7,1000,950,12000,18000,-50,25,2400,0"));
  assert(!parsesBody("MPPT1,M,7,1000,950,-1,18000,-50,25,2400,0,0"));
  assert(!parsesBody("MPPT1,M,7,1000,950,12000,18000,-50,25,2400,0,2"));
  assert(!parsesBody("MPPT1,I,4294967296,1100,0,0"));
  Receiver receiver;
  assert(send(receiver, good, 2000));
  assert(receiver.linkFresh(2000) && receiver.measurementFresh(2000));
  assert(!send(receiver, good, 2100)); /* Duplicate sequence. */
  assert(!receiver.linkFresh(5001));
  const char *invalid = "MPPT1,I,8,2100,0,0*D0FA\r\n";
  /* Independently computed golden CRC is checked by parse(). */
  assert(send(receiver, invalid, 5100));
  assert(receiver.linkFresh(5100) && !receiver.measurementFresh(5100));
  for (unsigned i = 0; i < MAX_LINE + 2; ++i) receiver.feed('X', 5200);
  assert(!receiver.feed('\n', 5200));
  assert(!receiver.measurementFresh(5200));
  std::cout << "STM32 UART parser passed\n";
}
