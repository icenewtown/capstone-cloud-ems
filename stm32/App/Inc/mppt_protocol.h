#ifndef MPPT_PROTOCOL_H
#define MPPT_PROTOCOL_H

#include "mppt_core.h"
#include <stddef.h>

#define MPPT_PROTOCOL_MAX_LINE 96U

typedef enum {
    MPPT_CMD_BAD = 0, MPPT_CMD_STATUS, MPPT_CMD_CONFIG,
    MPPT_CMD_SET_TYPE, MPPT_CMD_SET_CELLS,
    MPPT_CMD_SET_CAPACITY, MPPT_CMD_SET_LIMIT,
    MPPT_CMD_ENABLE_POWER, MPPT_CMD_DISABLE_POWER,
    MPPT_CMD_ENABLE_LOAD, MPPT_CMD_DISABLE_LOAD,
    MPPT_CMD_ENABLE_USB, MPPT_CMD_DISABLE_USB, MPPT_CMD_SAVE
} MpptCommandType;

typedef struct { MpptCommandType type; uint32_t value; } MpptCommand;

typedef enum { MPPT_PROTO_BAD = 0, MPPT_PROTO_OK = 1,
               MPPT_PROTO_LOCKED = 2 } MpptProtocolResult;

uint8_t Mppt_ParseCommand(const char *line, size_t length, MpptCommand *command);
MpptProtocolResult Mppt_ApplyCommand(MpptConfig *config,
                                     const MpptCommand *command,
                                     uint8_t hardware_armed,
                                     uint8_t outputs_off);

#endif
