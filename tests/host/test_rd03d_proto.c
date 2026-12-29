// SPDX-License-Identifier: MIT
/*
 * Host check for components/rd03d_link/rd03d_proto.c.
 * Frames are built the way the RD-03D Radar Node firmware builds them
 * (main.c send_packet: full packed envelope, snprintf'd name and text).
 */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "rd03d_link.h"

static int s_fail = 0;
#define CHECK(c) do { if(!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++s_fail; } } while(0)

static size_t node_frame(uint8_t *buf, uint8_t type, const char *name, const char *text)
{
    rd03d_packet_t p;
    memset(&p, 0, sizeof(p));
    p.magic = 0x47455350u;
    p.version = 1;
    p.type = type;
    p.channel = 1;
    snprintf(p.name, sizeof(p.name), "%s", name);
    p.name_len = (uint8_t)strnlen(p.name, sizeof(p.name));
    if(text) snprintf(p.text, sizeof(p.text), "%s", text);
    p.text_len = (uint8_t)strnlen(p.text, sizeof(p.text));
    memcpy(buf, &p, sizeof(p));
    return sizeof(p);
}

int main(void)
{
    uint8_t buf[256];
    rd03d_msg_t m;
    size_t n;

    CHECK(RD03D_PACKET_LEN == 193U);
    CHECK(memcmp((const uint8_t[]){0x50, 0x53, 0x45, 0x47}, &(uint32_t){RD03D_MAGIC}, 4) == 0); /* "PSEG" bytes LE */

    n = node_frame(buf, 1, "RD03D-A1B2C3", NULL);
    CHECK(rd03d_proto_decode(buf, n, &m) && m.kind == RD03D_MSG_HELLO && strcmp(m.name, "RD03D-A1B2C3") == 0);

    n = node_frame(buf, 1, "Banshee", NULL);              /* hello from a non-radar */
    CHECK(!rd03d_proto_decode(buf, n, &m) && m.kind == RD03D_MSG_NONE);

    n = node_frame(buf, 2, "RD03D-A1B2C3", "RADAR_ACK,START");
    CHECK(rd03d_proto_decode(buf, n, &m) && m.kind == RD03D_MSG_ACK_START);
    n = node_frame(buf, 2, "RD03D-A1B2C3", "RADAR_ACK,STOP");
    CHECK(rd03d_proto_decode(buf, n, &m) && m.kind == RD03D_MSG_ACK_STOP);

    n = node_frame(buf, 2, "RD03D-A1B2C3", "RADAR,42,1,1,-350,1820,-16,1853,-11");
    CHECK(rd03d_proto_decode(buf, n, &m) && m.kind == RD03D_MSG_TARGET);
    CHECK(m.sequence == 42 && m.target_id == 1 && m.target.detected);
    CHECK(m.target.x_mm == -350 && m.target.y_mm == 1820 && m.target.speed == -16);
    CHECK(m.target.distance_mm == 1853 && m.target.angle_deg == -11);

    n = node_frame(buf, 2, "RD03D-A1B2C3", "RADAR,43,2,0,0,0,0,0,0");
    CHECK(rd03d_proto_decode(buf, n, &m) && m.kind == RD03D_MSG_TARGET && !m.target.detected && m.target_id == 2);

    n = node_frame(buf, 2, "RD03D-A1B2C3", "RADAR_BATTERY,3912,76");
    CHECK(rd03d_proto_decode(buf, n, &m) && m.kind == RD03D_MSG_BATTERY && m.battery_mv == 3912 && m.battery_percent == 76);
    n = node_frame(buf, 2, "RD03D-A1B2C3", "RADAR_BATTERY,-1,-1");
    CHECK(rd03d_proto_decode(buf, n, &m) && m.kind == RD03D_MSG_BATTERY && m.battery_mv == -1 && m.battery_percent == -1);

    /* Rejects */
    n = node_frame(buf, 2, "RD03D-A1B2C3", "RADAR,1,3,1,0,0,0,0,0");     /* slot 3 */
    CHECK(!rd03d_proto_decode(buf, n, &m));
    n = node_frame(buf, 2, "RD03D-A1B2C3", "RADAR,1,0,1,0,0,0,0");       /* 7 fields */
    CHECK(!rd03d_proto_decode(buf, n, &m));
    n = node_frame(buf, 2, "RD03D-A1B2C3", "RADAR,1,0,1,0,0,0,0,0,9");   /* 9 fields */
    CHECK(!rd03d_proto_decode(buf, n, &m));
    n = node_frame(buf, 2, "RD03D-A1B2C3", "RADAR,1,0,1,x,0,0,0,0");
    CHECK(!rd03d_proto_decode(buf, n, &m));
    n = node_frame(buf, 2, "RD03D-A1B2C3", "RADAR_BATTERY,9000,50");     /* implausible */
    CHECK(!rd03d_proto_decode(buf, n, &m));
    n = node_frame(buf, 2, "RD03D-A1B2C3", "RADAR_START");               /* a command, not for us */
    CHECK(!rd03d_proto_decode(buf, n, &m));
    n = node_frame(buf, 2, "RD03D-A1B2C3", "RADAR,1,0,1,1,1,1,1,1");
    buf[0] ^= 1;                                                          /* bad magic */
    CHECK(!rd03d_proto_decode(buf, n, &m));
    n = node_frame(buf, 2, "RD03D-A1B2C3", "RADAR,1,0,1,1,1,1,1,1");
    CHECK(!rd03d_proto_decode(buf, 40, &m));                              /* truncated */
    buf[7] = 30;                                                          /* name_len too big */
    CHECK(!rd03d_proto_decode(buf, n, &m));
    CHECK(!rd03d_proto_decode(NULL, 0, &m));

    /* What we send must pass the node's own receive checks. */
    {
        rd03d_packet_t p;
        CHECK(rd03d_proto_build_message(&p, "POOM-123456", "RADAR_START"));
        CHECK(sizeof(p) == 193U && p.magic == 0x47455350u && p.version == 1 && p.type == 2);
        CHECK(p.text_len == 11 && p.text_len < sizeof(p.text) && p.name_len < sizeof(p.name));
        CHECK(memcmp(p.text, "RADAR_START", 11) == 0 && p.text[11] == '\0');
    }

    CHECK(rd03d_proto_is_radar_name("RD03D-00AA11") && rd03d_proto_is_radar_name("RD-03D node"));
    CHECK(!rd03d_proto_is_radar_name("POOM") && !rd03d_proto_is_radar_name(NULL));

    if(s_fail == 0) printf("rd03d_proto: all checks passed\n");
    return s_fail ? 1 : 0;
}
