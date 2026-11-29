#include "mppt_protocol.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>

static uint8_t parse_number(const char *text, uint32_t *number)
{
    char *end;
    unsigned long parsed;
    if (text == 0 || *text < '0' || *text > '9') return 0U;
    errno = 0;
    parsed = strtoul(text, &end, 10);
    if (errno == ERANGE || *end != '\0' || parsed > UINT32_MAX) return 0U;
    *number = (uint32_t)parsed;
    return 1U;
}

uint8_t Mppt_ParseCommand(const char *line, size_t length, MpptCommand *command)
{
    char text[MPPT_PROTOCOL_MAX_LINE + 1U];
    const char *body;
    if (command == 0) return 0U;
    command->type = MPPT_CMD_BAD;
    command->value = 0U;
    if (line == 0 || length < 4U || length > MPPT_PROTOCOL_MAX_LINE) return 0U;
    memcpy(text, line, length);
    while (length > 0U && (text[length - 1U] == '\r' || text[length - 1U] == '\n'))
        length--;
    text[length] = '\0';
    if (strncmp(text, "V1 ", 3U) != 0) return 0U;
    body = text + 3U;
    if (strcmp(body, "GET STATUS") == 0) command->type = MPPT_CMD_STATUS;
    else if (strcmp(body, "GET CONFIG") == 0) command->type = MPPT_CMD_CONFIG;
    else if (strcmp(body, "SAVE") == 0) command->type = MPPT_CMD_SAVE;
    else if (strcmp(body, "ENABLE POWER") == 0) command->type = MPPT_CMD_ENABLE_POWER;
    else if (strcmp(body, "DISABLE POWER") == 0) command->type = MPPT_CMD_DISABLE_POWER;
    else if (strcmp(body, "ENABLE LOAD") == 0) command->type = MPPT_CMD_ENABLE_LOAD;
    else if (strcmp(body, "DISABLE LOAD") == 0) command->type = MPPT_CMD_DISABLE_LOAD;
    else if (strcmp(body, "ENABLE USB") == 0) command->type = MPPT_CMD_ENABLE_USB;
    else if (strcmp(body, "DISABLE USB") == 0) command->type = MPPT_CMD_DISABLE_USB;
    else if (strncmp(body, "SET TYPE ", 9U) == 0 &&
             parse_number(body + 9U, &command->value)) command->type = MPPT_CMD_SET_TYPE;
    else if (strncmp(body, "SET CELLS ", 10U) == 0 &&
             parse_number(body + 10U, &command->value)) command->type = MPPT_CMD_SET_CELLS;
    else if (strncmp(body, "SET CAPACITY ", 13U) == 0 &&
             parse_number(body + 13U, &command->value)) command->type = MPPT_CMD_SET_CAPACITY;
    else if (strncmp(body, "SET LIMIT ", 10U) == 0 &&
             parse_number(body + 10U, &command->value)) command->type = MPPT_CMD_SET_LIMIT;
    return command->type != MPPT_CMD_BAD;
}

MpptProtocolResult Mppt_ApplyCommand(MpptConfig *config,
                                     const MpptCommand *command,
                                     uint8_t hardware_armed,
                                     uint8_t outputs_off)
{
    MpptConfig candidate;
    if (config == 0 || command == 0) return MPPT_PROTO_BAD;
    candidate = *config;
    switch (command->type) {
    case MPPT_CMD_STATUS:
    case MPPT_CMD_CONFIG:
        return MPPT_PROTO_OK;
    case MPPT_CMD_SET_TYPE:
        if (!outputs_off || command->value < MPPT_BAT_FLOODED ||
            command->value > MPPT_BAT_NMC_HV) return MPPT_PROTO_BAD;
        candidate.battery_type = (MpptBatteryType)command->value;
        break;
    case MPPT_CMD_SET_CELLS:
        if (!outputs_off || command->value > UINT8_MAX) return MPPT_PROTO_BAD;
        candidate.cells = (uint8_t)command->value;
        break;
    case MPPT_CMD_SET_CAPACITY:
        if (!outputs_off || command->value > UINT16_MAX) return MPPT_PROTO_BAD;
        candidate.capacity_ah = (uint16_t)command->value;
        break;
    case MPPT_CMD_SET_LIMIT:
        if (!outputs_off || command->value > UINT16_MAX) return MPPT_PROTO_BAD;
        candidate.current_limit_ma = (uint16_t)command->value;
        break;
    case MPPT_CMD_DISABLE_POWER:
        candidate.request_power = 0U;
        break;
    case MPPT_CMD_DISABLE_LOAD:
        candidate.request_load = 0U;
        break;
    case MPPT_CMD_DISABLE_USB:
        candidate.request_usb = 0U;
        break;
    case MPPT_CMD_ENABLE_POWER:
    case MPPT_CMD_ENABLE_LOAD:
    case MPPT_CMD_ENABLE_USB:
        if (!hardware_armed || !Mppt_ConfigValid(config)) return MPPT_PROTO_LOCKED;
        if (command->type == MPPT_CMD_ENABLE_POWER) candidate.request_power = 1U;
        if (command->type == MPPT_CMD_ENABLE_LOAD) candidate.request_load = 1U;
        if (command->type == MPPT_CMD_ENABLE_USB) candidate.request_usb = 1U;
        break;
    case MPPT_CMD_SAVE:
        return outputs_off ? MPPT_PROTO_OK : MPPT_PROTO_LOCKED;
    default:
        return MPPT_PROTO_BAD;
    }
    if (!Mppt_ConfigValid(&candidate)) return MPPT_PROTO_BAD;
    *config = candidate;
    return MPPT_PROTO_OK;
}
