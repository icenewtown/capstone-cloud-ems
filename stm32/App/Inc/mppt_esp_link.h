#ifndef MPPT_ESP_LINK_H
#define MPPT_ESP_LINK_H

#include <stddef.h>
#include <stdint.h>

/* Versioned, CRC-protected board link. Power control remains compile-time
 * locked; command feedback is for transport and rejection testing. */
typedef struct {
    uint32_t sequence;
    uint32_t uptime_ms;
    uint32_t sample_ms;
    uint32_t fault_mask;
    uint32_t lv_mv;
    uint32_t hv_mv;
    int32_t inductor_ma;
    int32_t load_ma;
    int32_t battery_temp_cC;
    uint8_t sample_valid;
    uint8_t power_armed;
} MpptEspSnapshot;

/* Returns the complete frame length, or zero if the buffer is too small.
 * A stale/invalid snapshot contains no measurement numbers. */
size_t MpptEsp_FormatFrame(const MpptEspSnapshot *snapshot,
                           char *buffer, size_t capacity);

typedef struct {
    char id[65];
    uint32_t frame_sequence;
    uint32_t ttl_ms;
    uint32_t target_mw;
    uint8_t charge;
} MpptEspCommand;

typedef enum {
    MPPT_ESP_REJECT_LOCKED = 0,
    MPPT_ESP_REJECT_STALE_FRAME,
    MPPT_ESP_REJECT_EXPIRED,
    MPPT_ESP_REJECT_DUPLICATE,
    MPPT_ESP_REJECT_FAULT,
    MPPT_ESP_REJECT_STALE_MEASUREMENT,
    MPPT_ESP_REJECT_UNSUPPORTED
} MpptEspReject;

/* C frames: MPPT1,C,id,frame_sequence,ttl_ms,CHARGE|DISCHARGE,target_mw*CRC. */
uint8_t MpptEsp_ParseCommand(const char *line, size_t length,
                             MpptEspCommand *command);
MpptEspReject MpptEsp_RejectCommand(const MpptEspCommand *command,
                                    uint32_t current_sequence,
                                    uint32_t frame_age_ms,
                                    uint32_t receive_age_ms,
                                    uint32_t fault_mask,
                                    uint8_t measurement_fresh,
                                    uint8_t hardware_armed,
                                    uint8_t duplicate);
size_t MpptEsp_FormatAck(const MpptEspCommand *command, MpptEspReject reason,
                         uint32_t uptime_ms, uint32_t fault_mask,
                         uint8_t hardware_armed, char *buffer, size_t capacity);

#endif
