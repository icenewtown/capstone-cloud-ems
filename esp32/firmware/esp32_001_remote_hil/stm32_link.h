#ifndef CAPSTONE_STM32_LINK_H
#define CAPSTONE_STM32_LINK_H

#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <limits.h>

/* Read-only MPPT1 candidate contract. This never authorizes a cloud command. */
namespace stm32link {
constexpr size_t MAX_LINE = 159;
constexpr uint32_t MAX_BOARD_SAMPLE_AGE_MS = 100;
constexpr uint32_t HOST_SILENCE_MS = 3000;

struct Frame {
  uint32_t sequence = 0, uptime_ms = 0, sample_ms = 0, fault_mask = 0;
  uint32_t lv_mv = 0, hv_mv = 0;
  int32_t inductor_ma = 0, load_ma = 0, battery_temp_cC = 0;
  bool measurement_valid = false;
  bool power_armed = false;
};

inline uint16_t crc16(const char *data, size_t length) {
  uint16_t crc = 0xffff;
  for (size_t i = 0; i < length; ++i) {
    crc ^= uint16_t(uint8_t(data[i])) << 8;
    for (unsigned bit = 0; bit < 8; ++bit)
      crc = (crc & 0x8000) ? uint16_t((uint32_t(crc) << 1) ^ 0x1021)
                           : uint16_t(uint32_t(crc) << 1);
  }
  return crc;
}

inline bool unsignedField(const char *s, uint32_t &out) {
  if (!s || !*s || *s < '0' || *s > '9') return false;
  errno = 0;
  char *end = nullptr;
  unsigned long value = strtoul(s, &end, 10);
  if (errno || *end || value > UINT32_MAX) return false;
  out = uint32_t(value);
  return true;
}

inline bool signedField(const char *s, int32_t &out) {
  if (!s || !*s) return false;
  if (*s != '-' && (*s < '0' || *s > '9')) return false;
  errno = 0;
  char *end = nullptr;
  long value = strtol(s, &end, 10);
  if (errno || *end || value < INT32_MIN || value > INT32_MAX) return false;
  out = int32_t(value);
  return true;
}

inline bool parse(const char *line, size_t length, Frame &out) {
  if (!line || length == 0 || length > MAX_LINE) return false;
  if (line[length - 1] == '\r') --length;
  if (length < 17) return false;
  char text[MAX_LINE + 1];
  memcpy(text, line, length);
  text[length] = '\0';
  char *star = strrchr(text, '*');
  if (!star || size_t(text + length - star) != 5) return false;
  unsigned crc = 0;
  for (int i = 1; i <= 4; ++i) {
    const char ch = star[i];
    const unsigned digit = ch >= '0' && ch <= '9' ? unsigned(ch - '0') :
        ch >= 'A' && ch <= 'F' ? unsigned(ch - 'A' + 10) : 16;
    if (digit > 15) return false;
    crc = (crc << 4) | digit;
  }
  if (crc16(text, size_t(star - text)) != crc) return false;
  *star = '\0';
  const char *fields[12] = {};
  size_t count = 0;
  char *field = text;
  for (char *p = text; ; ++p) {
    if (*p == ',' || *p == '\0') {
      if (count >= 12 || p == field) return false;
      fields[count++] = field;
      if (*p == '\0') break;
      *p = '\0';
      field = p + 1;
    }
  }
  if (strcmp(fields[0], "MPPT1") != 0) return false;
  const bool measurement = count == 12 && strcmp(fields[1], "M") == 0;
  const bool invalid = count == 6 && strcmp(fields[1], "I") == 0;
  if (!measurement && !invalid) return false;
  Frame next;
  uint32_t armed = 0;
  if (!unsignedField(fields[2], next.sequence) ||
      !unsignedField(fields[3], next.uptime_ms)) return false;
  if (measurement) {
    if (!unsignedField(fields[4], next.sample_ms) ||
        !unsignedField(fields[5], next.lv_mv) ||
        !unsignedField(fields[6], next.hv_mv) ||
        !signedField(fields[7], next.inductor_ma) ||
        !signedField(fields[8], next.load_ma) ||
        !signedField(fields[9], next.battery_temp_cC) ||
        !unsignedField(fields[10], next.fault_mask) ||
        !unsignedField(fields[11], armed) || armed > 1 ||
        uint32_t(next.uptime_ms - next.sample_ms) > MAX_BOARD_SAMPLE_AGE_MS)
      return false;
    next.measurement_valid = true;
  } else {
    if (!unsignedField(fields[4], next.fault_mask) ||
        !unsignedField(fields[5], armed) || armed > 1) return false;
  }
  next.power_armed = armed == 1;
  out = next;
  return true;
}

class Receiver {
 public:
  struct Stats {
    uint32_t bytes_seen = 0;
    uint32_t frames_accepted = 0;
    uint32_t frames_bad = 0;
    uint32_t frames_out_of_order = 0;
    uint32_t lines_overflow = 0;
  };

  bool feed(char byte, uint32_t now_ms) {
    ++stats_.bytes_seen;
    if (byte == '\n') {
      if (overflow_) {
        length_ = 0;
        overflow_ = false;
        ++stats_.lines_overflow;
        return false;
      }
      // Board command feedback shares USART2 with measurement frames.
      // The dedicated ACK parser handles these lines.
      if (length_ >= 8 && memcmp(line_, "MPPT1,A,", 8) == 0) {
        length_ = 0;
        return false;
      }
      Frame next;
      const bool valid = parse(line_, length_, next);
      length_ = 0;
      if (!valid) {
        ++stats_.frames_bad;
        return false;
      }
      // No board boot ID exists yet. While the link is live, a lower uptime
      // alone must not make an old frame look like a new boot. Rebase the
      // sequence only after the link has gone silent for HOST_SILENCE_MS.
      if (linkFresh(now_ms)) {
        const uint32_t advance = uint32_t(next.sequence - frame_.sequence);
        if (advance == 0 || advance >= 0x80000000U) {
          ++stats_.frames_out_of_order;
          return false;
        }
      }
      frame_ = next;
      last_ms_ = now_ms;
      seen_ = true;
      ++stats_.frames_accepted;
      return true;
    }
    if (overflow_) return false;
    if (length_ >= MAX_LINE) { overflow_ = true; return false; }
    line_[length_++] = byte;
    return false;
  }
  bool linkFresh(uint32_t now_ms) const {
    return seen_ && uint32_t(now_ms - last_ms_) <= HOST_SILENCE_MS;
  }
  bool measurementFresh(uint32_t now_ms) const {
    return linkFresh(now_ms) && frame_.measurement_valid;
  }
  // Use only when linkFresh(now_ms) is true. Both clocks are ESP32 millis().
  uint32_t frameAgeMs(uint32_t now_ms) const {
    return uint32_t(now_ms - last_ms_);
  }
  const Frame &frame() const { return frame_; }
  const Stats &stats() const { return stats_; }
 private:
  char line_[MAX_LINE + 1] = {};
  size_t length_ = 0;
  bool overflow_ = false, seen_ = false;
  uint32_t last_ms_ = 0;
  Frame frame_;
  Stats stats_;
};
}
#endif
