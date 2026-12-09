#ifndef CAPSTONE_BOARD_COMMAND_H
#define CAPSTONE_BOARD_COMMAND_H

#include "stm32_link.h"
#include <cstdio>
#include <cstring>

namespace boardcmd {
constexpr size_t MAX_LINE = 159;

inline bool identifier(const char *id) {
  if (!id || !*id) return false;
  size_t length = 0;
  for (; *id; ++id) {
    const char c = *id;
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
          (c >= '0' && c <= '9') || c == '-' || c == '_' ||
          c == '.' || c == ':') || ++length > 64) return false;
  }
  return true;
}

inline size_t format(char *out, size_t capacity, const char *id,
                     uint32_t frame_sequence, uint32_t ttl_ms,
                     bool charge, uint32_t target_mw) {
  if (!out || !identifier(id) || ttl_ms == 0 || ttl_ms > 5000 ||
      target_mw > 300000) return 0;
  const int body = std::snprintf(out, capacity, "MPPT1,C,%s,%lu,%lu,%s,%lu",
      id, static_cast<unsigned long>(frame_sequence),
      static_cast<unsigned long>(ttl_ms), charge ? "CHARGE" : "DISCHARGE",
      static_cast<unsigned long>(target_mw));
  if (body < 0 || size_t(body) >= capacity || capacity - size_t(body) < 8)
    return 0;
  const int tail = std::snprintf(out + body, capacity - size_t(body),
      "*%04X\r\n", unsigned(stm32link::crc16(out, size_t(body))));
  return tail == 7 ? size_t(body + tail) : 0;
}

struct Ack {
  char id[65] = {};
  char reason[32] = {};
  uint32_t uptime_ms = 0;
  uint32_t fault_mask = 0;
  bool power_armed = false;
};

inline bool parseAck(const char *line, size_t length, Ack &out) {
  if (!line || length == 0 || length > MAX_LINE) return false;
  if (line[length - 1] == '\r') --length;
  char text[MAX_LINE + 1];
  std::memcpy(text, line, length);
  text[length] = '\0';
  char *star = std::strrchr(text, '*');
  if (!star || size_t(text + length - star) != 5) return false;
  unsigned expected = 0;
  for (unsigned i = 1; i <= 4; ++i) {
    const char c = star[i];
    if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F'))) return false;
    expected = expected * 16 + unsigned(c <= '9' ? c - '0' : c - 'A' + 10);
  }
  if (stm32link::crc16(text, size_t(star - text)) != expected) return false;
  *star = '\0';
  char *fields[8] = {};
  size_t count = 0;
  fields[count++] = text;
  for (char *p = text; p < star; ++p) {
    if (*p == ',') {
      if (count >= 8 || p + 1 == star) return false;
      *p = '\0';
      fields[count++] = p + 1;
    }
  }
  if (count != 8 || std::strcmp(fields[0], "MPPT1") ||
      std::strcmp(fields[1], "A") || !identifier(fields[2]) ||
      std::strcmp(fields[3], "REJECTED")) return false;
  const char *allowed[] = {"hardware_locked", "stale_frame", "expired",
      "duplicate", "fault_latched", "measurement_stale",
      "power_control_unavailable"};
  bool reason_ok = false;
  for (const char *reason : allowed)
    if (std::strcmp(fields[4], reason) == 0) reason_ok = true;
  if (!reason_ok) return false;
  Ack next;
  uint32_t armed = 0;
  if (!stm32link::unsignedField(fields[5], next.uptime_ms) ||
      !stm32link::unsignedField(fields[6], next.fault_mask) ||
      !stm32link::unsignedField(fields[7], armed) || armed > 1) return false;
  std::strcpy(next.id, fields[2]);
  std::strcpy(next.reason, fields[4]);
  next.power_armed = armed == 1;
  out = next;
  return true;
}

class Receiver {
 public:
  bool feed(char byte) {
    if (byte == '\n') {
      if (!overflow_) {
        Ack next;
        if (parseAck(line_, length_, next)) {
          ack_ = next;
          ready_ = true;
        }
      }
      length_ = 0;
      overflow_ = false;
      return ready_;
    }
    if (overflow_) return false;
    if (length_ >= MAX_LINE) { overflow_ = true; return false; }
    line_[length_++] = byte;
    return false;
  }
  bool take(Ack &out) {
    if (!ready_) return false;
    out = ack_;
    ready_ = false;
    return true;
  }
 private:
  char line_[MAX_LINE + 1] = {};
  size_t length_ = 0;
  bool overflow_ = false, ready_ = false;
  Ack ack_;
};
}
#endif
