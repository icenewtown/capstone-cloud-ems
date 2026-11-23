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

static bool sendBody(stm32link::Receiver &receiver, const char *body,
                     uint32_t ms) {
  char line[180];
  const int n = std::snprintf(line, sizeof(line), "%s*%04X\r\n", body,
                              unsigned(stm32link::crc16(body, std::strlen(body))));
  assert(n > 0 && size_t(n) < sizeof(line));
  return send(receiver, line, ms);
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
  assert(receiver.frameAgeMs(2050) == 50);
  assert(!send(receiver, good, 2100)); /* Duplicate sequence. */
  assert(!sendBody(receiver, "MPPT1,I,6,900,0,0", 2200));
  assert(receiver.frame().sequence == 7); /* Lower uptime is not a boot ID. */
  assert(!receiver.linkFresh(5001));
  const char *invalid = "MPPT1,I,8,2100,0,0*D0FA\r\n";
  /* Independently computed golden CRC is checked by parse(). */
  assert(send(receiver, invalid, 5100));
  assert(receiver.linkFresh(5100) && !receiver.measurementFresh(5100));
  assert(receiver.frameAgeMs(5200) == 100);
  assert(!sendBody(receiver, "MPPT1,I,1,10,0,0", 5200));
  assert(receiver.frame().sequence == 8);
  assert(sendBody(receiver, "MPPT1,I,1,10,0,0", 8201));
  assert(receiver.frame().sequence == 1); /* Rebase after silence. */
  assert(sendBody(receiver, "MPPT1,I,2,1010,0,0", 8300));
  for (unsigned i = 0; i < MAX_LINE + 2; ++i) receiver.feed('X', 8400);
  assert(!receiver.feed('\n', 8400));
  assert(!receiver.measurementFresh(8400));
  assert(receiver.stats().frames_accepted == 4);
  assert(receiver.stats().frames_bad == 0);
  assert(receiver.stats().frames_out_of_order == 3);
  assert(receiver.stats().lines_overflow == 1);
  assert(receiver.stats().bytes_seen > MAX_LINE);
  std::cout << "STM32 UART parser passed\n";
}
