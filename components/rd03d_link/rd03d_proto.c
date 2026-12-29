// SPDX-License-Identifier: MIT
/*
 * RD-03D radar node protocol: envelope build/decode and text-line parsing.
 * No ESP-IDF includes here so the file also builds on a PC for tests.
 */
#include "rd03d_link.h"

#include <errno.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RD03D_HEADER_LEN (offsetof(rd03d_packet_t, text))

bool rd03d_proto_is_radar_name(const char *name)
{
    if(name == NULL) return false;
    return strncmp(name, RD03D_NAME_PREFIX, 6U) == 0 || strncmp(name, "RD-03D", 6U) == 0;
}

bool rd03d_proto_build_message(rd03d_packet_t *out, const char *sender_name, const char *text)
{
    if(out == NULL || text == NULL) return false;
    memset(out, 0, sizeof(*out));
    out->magic = (uint32_t)RD03D_MAGIC;
    out->version = (uint8_t)RD03D_VERSION;
    out->type = (uint8_t)RD03D_TYPE_MESSAGE;
    out->channel = (uint8_t)RD03D_CHANNEL;
    (void)snprintf(out->name, sizeof(out->name), "%s", sender_name ? sender_name : "POOM");
    out->name_len = (uint8_t)strnlen(out->name, sizeof(out->name));
    (void)snprintf(out->text, sizeof(out->text), "%s", text);
    out->text_len = (uint8_t)strnlen(out->text, sizeof(out->text));
    return true;
}

/* Reads one signed decimal field ending at ',' or end of string. */
static bool rd03d_field_(const char **cursor, long *out, bool last)
{
    const char *p = *cursor;
    char *end = NULL;
    long v;
    if(p == NULL || *p == '\0' || *p == ',') return false;
    errno = 0;
    v = strtol(p, &end, 10);
    if(end == p || errno == ERANGE) return false;
    if(last) {
        if(*end != '\0') return false;
    } else {
        if(*end != ',') return false;
        ++end;
    }
    *out = v;
    *cursor = end;
    return true;
}

bool rd03d_proto_parse_target(const char *text, uint32_t *sequence, uint8_t *target_id,
                              rd03d_target_t *target)
{
    long v[8];
    const char *p;
    if(text == NULL || sequence == NULL || target_id == NULL || target == NULL) return false;
    if(strncmp(text, "RADAR,", 6U) != 0) return false;
    p = text + 6;
    for(int i = 0; i < 8; ++i) {
        if(!rd03d_field_(&p, &v[i], i == 7)) return false;
    }
    if(v[0] < 0 || v[1] < 0 || v[1] >= (long)RD03D_MAX_TARGETS) return false;
    *sequence = (uint32_t)v[0];
    *target_id = (uint8_t)v[1];
    target->detected = v[2] != 0;
    target->x_mm = (int32_t)v[3];
    target->y_mm = (int32_t)v[4];
    target->speed = (int32_t)v[5];
    target->distance_mm = (int32_t)v[6];
    target->angle_deg = (int32_t)v[7];
    if(!target->detected) {
        target->x_mm = target->y_mm = target->speed = 0;
        target->distance_mm = target->angle_deg = 0;
    }
    return true;
}

bool rd03d_proto_parse_battery(const char *text, int *millivolts, int *percent)
{
    static const char prefix[] = "RADAR_BATTERY,";
    long mv, pc;
    const char *p;
    if(text == NULL || millivolts == NULL || percent == NULL) return false;
    if(strncmp(text, prefix, sizeof(prefix) - 1U) != 0) return false;
    p = text + sizeof(prefix) - 1U;
    if(!rd03d_field_(&p, &mv, false) || !rd03d_field_(&p, &pc, true)) return false;
    /* Same plausibility window the node and the GhostESP app use. */
    if(!((mv == -1 && pc == -1) || (mv >= 2500 && mv <= 4500 && pc >= 0 && pc <= 100))) return false;
    *millivolts = (int)mv;
    *percent = (int)pc;
    return true;
}

bool rd03d_proto_decode(const uint8_t *data, size_t len, rd03d_msg_t *out)
{
    rd03d_packet_t pkt;
    char text[RD03D_TEXT_MAX];
    size_t name_len;
    size_t text_len;

    if(out == NULL) return false;
    memset(out, 0, sizeof(*out));
    out->kind = RD03D_MSG_NONE;
    if(data == NULL || len < RD03D_HEADER_LEN) return false;

    memset(&pkt, 0, sizeof(pkt));
    memcpy(&pkt, data, len < sizeof(pkt) ? len : sizeof(pkt));
    if(pkt.magic != (uint32_t)RD03D_MAGIC || pkt.version != RD03D_VERSION) return false;
    if(pkt.name_len >= RD03D_NAME_MAX || pkt.text_len >= RD03D_TEXT_MAX) return false;
    if(RD03D_HEADER_LEN + (size_t)pkt.text_len > len) return false;

    name_len = pkt.name_len;
    memcpy(out->name, pkt.name, name_len);
    out->name[name_len] = '\0';

    if(pkt.type == RD03D_TYPE_HELLO) {
        if(!rd03d_proto_is_radar_name(out->name)) return false;
        out->kind = RD03D_MSG_HELLO;
        return true;
    }
    if(pkt.type != RD03D_TYPE_MESSAGE) return false;

    text_len = pkt.text_len;
    memcpy(text, pkt.text, text_len);
    text[text_len] = '\0';

    if(strcmp(text, "RADAR_ACK,START") == 0) {
        out->kind = RD03D_MSG_ACK_START;
        return true;
    }
    if(strcmp(text, "RADAR_ACK,STOP") == 0) {
        out->kind = RD03D_MSG_ACK_STOP;
        return true;
    }
    {
        int mv, pc;
        if(rd03d_proto_parse_battery(text, &mv, &pc)) {
            out->kind = RD03D_MSG_BATTERY;
            out->battery_mv = (int16_t)mv;
            out->battery_percent = (int8_t)pc;
            return true;
        }
    }
    if(rd03d_proto_parse_target(text, &out->sequence, &out->target_id, &out->target)) {
        out->kind = RD03D_MSG_TARGET;
        return true;
    }
    return false;
}
