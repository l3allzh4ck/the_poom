// SPDX-License-Identifier: MIT
#pragma once

/*
 * rd03d_link: talks to an RD-03D radar node over ESP-NOW.
 *
 * The node is the open-source "RD-03D Radar Node" firmware
 * (github.com/Billi-Green/Radar): an AI-Thinker RD-03D 24 GHz radar on a
 * Seeed XIAO ESP32-C3/S3, sold ready-made by Wired Hatters.  It speaks the
 * GhostESP ESP-NOW envelope:
 *
 *   - Fixed Wi-Fi channel 1, station interface, no encryption.
 *   - Every 2 s the node broadcasts a HELLO whose name starts with "RD03D-".
 *   - Any host that unicasts MESSAGE "RADAR_START" becomes the node's host;
 *     the node answers "RADAR_ACK,START" and streams to that MAC only.
 *     "RADAR_STOP" ends the stream ("RADAR_ACK,STOP").
 *   - About every 100 ms the node sends three MESSAGE records, one per
 *     target slot, sharing one sequence number:
 *       RADAR,seq,id,detected,x_mm,y_mm,speed,distance_mm,angle_deg
 *   - About every 5 s while streaming: RADAR_BATTERY,millivolts,percent
 *     (both -1 when the node cannot measure).
 *
 * The node drops any frame that is not exactly sizeof(rd03d_packet_t) bytes,
 * so every frame this module sends is the full 193-byte envelope.
 *
 * The protocol helpers (rd03d_proto_*) have no ESP-IDF dependency so they
 * can be checked on a PC (tests/host/test_rd03d_proto.c).
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RD03D_MAGIC        (0x47455350UL) /* "GESP" as a little-endian u32 */
#define RD03D_VERSION      (1U)
#define RD03D_TYPE_HELLO   (1U)
#define RD03D_TYPE_MESSAGE (2U)
#define RD03D_CHANNEL      (1U)
#define RD03D_NAME_MAX     (24U)
#define RD03D_TEXT_MAX     (160U)
#define RD03D_MAX_TARGETS  (3U)
#define RD03D_NAME_PREFIX  "RD03D-"

typedef struct __attribute__((packed)) {
    uint32_t magic;
    uint8_t version;
    uint8_t type;
    uint8_t channel;
    uint8_t name_len;
    uint8_t text_len;
    char name[RD03D_NAME_MAX];
    char text[RD03D_TEXT_MAX];
} rd03d_packet_t;

#define RD03D_PACKET_LEN (sizeof(rd03d_packet_t))

/* What one received frame turned out to be. */
typedef enum {
    RD03D_MSG_NONE = 0,  /* not ours, malformed, or a line we do not use */
    RD03D_MSG_HELLO,     /* node announce (name only) */
    RD03D_MSG_ACK_START,
    RD03D_MSG_ACK_STOP,
    RD03D_MSG_TARGET,    /* one target slot */
    RD03D_MSG_BATTERY,
} rd03d_msg_kind_t;

typedef struct {
    bool detected;
    int32_t x_mm;        /* sideways; sign as the RD-03D reports it */
    int32_t y_mm;        /* forward distance from the sensor face */
    int32_t speed;       /* raw RD-03D speed (cm/s on this sensor) */
    int32_t distance_mm;
    int32_t angle_deg;
} rd03d_target_t;

typedef struct {
    rd03d_msg_kind_t kind;
    char name[RD03D_NAME_MAX];   /* NUL-terminated sender name */
    uint32_t sequence;           /* TARGET only */
    uint8_t target_id;           /* TARGET only, 0..2 */
    rd03d_target_t target;       /* TARGET only */
    int16_t battery_mv;          /* BATTERY only, -1 when unknown */
    int8_t battery_percent;      /* BATTERY only, -1 when unknown */
} rd03d_msg_t;

/* ---- Pure protocol helpers (no ESP-IDF) ------------------------------- */

/* True when the name looks like a radar node ("RD03D-" or "RD-03D"). */
bool rd03d_proto_is_radar_name(const char *name);

/* Fills a full MESSAGE envelope carrying `text`. Returns false on bad args. */
bool rd03d_proto_build_message(rd03d_packet_t *out, const char *sender_name, const char *text);

/* Decodes one received ESP-NOW frame. Returns false (kind NONE) when the
 * frame is not a valid envelope or carries nothing this module uses. */
bool rd03d_proto_decode(const uint8_t *data, size_t len, rd03d_msg_t *out);

/* Line parsers, exposed for tests. */
bool rd03d_proto_parse_target(const char *text, uint32_t *sequence, uint8_t *target_id,
                              rd03d_target_t *target);
bool rd03d_proto_parse_battery(const char *text, int *millivolts, int *percent);

/* ---- Radio (ESP-IDF) --------------------------------------------------- */

typedef struct {
    uint8_t mac[6];
    int8_t rssi_dbm;     /* 0 if unknown */
    rd03d_msg_t msg;
} rd03d_rx_t;

/* Brings Wi-Fi up in station mode on channel 1 and starts ESP-NOW.
 * Received radar frames are decoded in the Wi-Fi task and queued;
 * read them with rd03d_link_receive(). */
bool rd03d_link_start(void);

/* Stops ESP-NOW and Wi-Fi. Safe to call when not started. */
void rd03d_link_stop(void);

bool rd03d_link_is_running(void);

/* Pops one decoded frame; waits up to `wait_ms`. */
bool rd03d_link_receive(rd03d_rx_t *out, uint32_t wait_ms);

/* Sends RADAR_START / RADAR_STOP to a node (adds it as a peer first). */
bool rd03d_link_send_start(const uint8_t mac[6]);
bool rd03d_link_send_stop(const uint8_t mac[6]);

/* Frames dropped because the queue was full (diagnostic). */
uint32_t rd03d_link_dropped(void);

#ifdef __cplusplus
}
#endif
