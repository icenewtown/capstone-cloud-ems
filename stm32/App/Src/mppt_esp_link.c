#include "mppt_esp_link.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MPPT_ESP_MAX_SAMPLE_AGE_MS 100U

static uint16_t frame_crc(const char *data, size_t length)
{
    uint16_t crc = 0xFFFFU;
    size_t i;
    for (i = 0U; i < length; ++i) {
        unsigned int bit;
        crc ^= (uint16_t)((uint16_t)(uint8_t)data[i] << 8U);
        for (bit = 0U; bit < 8U; ++bit) {
            if ((crc & 0x8000U) != 0U)
                crc = (uint16_t)(((uint32_t)crc << 1U) ^ 0x1021U);
            else
                crc = (uint16_t)((uint32_t)crc << 1U);
        }
    }
    return crc;
}

size_t MpptEsp_FormatFrame(const MpptEspSnapshot *s, char *buffer,
                           size_t capacity)
{
    int written;
    int tail;
    uint8_t valid;
    if (s == 0 || buffer == 0 || capacity == 0U) return 0U;
    valid = (uint8_t)(s->sample_valid != 0U &&
                      (uint32_t)(s->uptime_ms - s->sample_ms) <=
                          MPPT_ESP_MAX_SAMPLE_AGE_MS);
    if (valid) {
        written = snprintf(buffer, capacity,
            "MPPT1,M,%lu,%lu,%lu,%lu,%lu,%ld,%ld,%ld,%lu,%u",
            (unsigned long)s->sequence, (unsigned long)s->uptime_ms,
            (unsigned long)s->sample_ms, (unsigned long)s->lv_mv,
            (unsigned long)s->hv_mv, (long)s->inductor_ma,
            (long)s->load_ma, (long)s->battery_temp_cC,
            (unsigned long)s->fault_mask, (unsigned int)s->power_armed);
    } else {
        written = snprintf(buffer, capacity, "MPPT1,I,%lu,%lu,%lu,%u",
            (unsigned long)s->sequence, (unsigned long)s->uptime_ms,
            (unsigned long)s->fault_mask, (unsigned int)s->power_armed);
    }
    if (written < 0 || (size_t)written >= capacity ||
        capacity - (size_t)written < 8U) return 0U;
    tail = snprintf(buffer + written, capacity - (size_t)written,
                    "*%04X\r\n", (unsigned int)frame_crc(buffer,
                                                          (size_t)written));
    if (tail != 7) return 0U;
    return (size_t)written + (size_t)tail;
}

static uint8_t decimal_field(const char *text, uint32_t *value)
{
    unsigned long parsed;
    char *end;
    if (text == 0 || *text < '0' || *text > '9') return 0U;
    errno = 0;
    parsed = strtoul(text, &end, 10);
    if (errno != 0 || *end != '\0' || parsed > UINT32_MAX) return 0U;
    *value = (uint32_t)parsed;
    return 1U;
}

static uint8_t valid_id(const char *id)
{
    size_t count = 0U;
    while (id[count] != '\0') {
        char ch = id[count];
        if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
              (ch >= '0' && ch <= '9') || ch == '-' || ch == '_' ||
              ch == '.' || ch == ':')) return 0U;
        if (++count > 64U) return 0U;
    }
    return count != 0U;
}

uint8_t MpptEsp_ParseCommand(const char *line, size_t length,
                             MpptEspCommand *command)
{
    char text[160];
    char *fields[7];
    char *star;
    size_t count = 0U;
    unsigned int expected = 0U;
    size_t i;
    MpptEspCommand next = {0};
    if (line == 0 || command == 0 || length < 25U || length >= sizeof(text))
        return 0U;
    if (line[length - 1U] == '\r') length--;
    memcpy(text, line, length);
    text[length] = '\0';
    star = strrchr(text, '*');
    if (star == 0 || (size_t)(text + length - star) != 5U) return 0U;
    for (i = 1U; i <= 4U; ++i) {
        char ch = star[i];
        if (!((ch >= '0' && ch <= '9') || (ch >= 'A' && ch <= 'F')))
            return 0U;
        expected = expected * 16U + (unsigned int)
            ((ch <= '9') ? (ch - '0') : (ch - 'A' + 10));
    }
    if (frame_crc(text, (size_t)(star - text)) != expected) return 0U;
    *star = '\0';
    fields[count++] = text;
    for (i = 0U; i < (size_t)(star - text); ++i) {
        if (text[i] == ',') {
            if (count >= 7U || text[i + 1U] == '\0') return 0U;
            text[i] = '\0';
            fields[count++] = text + i + 1U;
        }
    }
    if (count != 7U || strcmp(fields[0], "MPPT1") != 0 ||
        strcmp(fields[1], "C") != 0 || !valid_id(fields[2])) return 0U;
    memcpy(next.id, fields[2], strlen(fields[2]) + 1U);
    if (!decimal_field(fields[3], &next.frame_sequence) ||
        !decimal_field(fields[4], &next.ttl_ms) ||
        !decimal_field(fields[6], &next.target_mw) ||
        next.ttl_ms == 0U || next.ttl_ms > 5000U ||
        next.target_mw > 300000U) return 0U;
    if (strcmp(fields[5], "CHARGE") == 0) next.charge = 1U;
    else if (strcmp(fields[5], "DISCHARGE") == 0) next.charge = 0U;
    else return 0U;
    *command = next;
    return 1U;
}

MpptEspReject MpptEsp_RejectCommand(const MpptEspCommand *command,
                                    uint32_t current_sequence,
                                    uint32_t frame_age_ms,
                                    uint32_t receive_age_ms,
                                    uint32_t fault_mask,
                                    uint8_t measurement_fresh,
                                    uint8_t hardware_armed,
                                    uint8_t duplicate)
{
    if (command == 0 || command->frame_sequence != current_sequence ||
        frame_age_ms > 1500U) return MPPT_ESP_REJECT_STALE_FRAME;
    if (receive_age_ms >= command->ttl_ms) return MPPT_ESP_REJECT_EXPIRED;
    if (duplicate) return MPPT_ESP_REJECT_DUPLICATE;
    if (!hardware_armed) return MPPT_ESP_REJECT_LOCKED;
    if (fault_mask != 0U) return MPPT_ESP_REJECT_FAULT;
    if (!measurement_fresh) return MPPT_ESP_REJECT_STALE_MEASUREMENT;
    /* No calibrated power-setpoint actuator exists in this firmware. */
    return MPPT_ESP_REJECT_UNSUPPORTED;
}

size_t MpptEsp_FormatAck(const MpptEspCommand *command, MpptEspReject reason,
                         uint32_t uptime_ms, uint32_t fault_mask,
                         uint8_t hardware_armed, char *buffer, size_t capacity)
{
    static const char *const reasons[] = {
        "hardware_locked", "stale_frame", "expired", "duplicate",
        "fault_latched", "measurement_stale", "power_control_unavailable"
    };
    int written, tail;
    if (command == 0 || buffer == 0 || capacity == 0U ||
        !valid_id(command->id) ||
        (unsigned int)reason >= sizeof(reasons) / sizeof(reasons[0])) return 0U;
    written = snprintf(buffer, capacity, "MPPT1,A,%s,REJECTED,%s,%lu,%lu,%u",
        command->id, reasons[reason], (unsigned long)uptime_ms,
        (unsigned long)fault_mask, (unsigned int)(hardware_armed != 0U));
    if (written < 0 || (size_t)written >= capacity ||
        capacity - (size_t)written < 8U) return 0U;
    tail = snprintf(buffer + written, capacity - (size_t)written,
                    "*%04X\r\n", (unsigned int)frame_crc(buffer,
                                                   (size_t)written));
    return tail == 7 ? (size_t)written + (size_t)tail : 0U;
}
