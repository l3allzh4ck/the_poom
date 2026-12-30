// SPDX-License-Identifier: MIT
/*
 * THE MAKER > RADAR
 *
 * Live 2D view for an RD-03D radar node over ESP-NOW (rd03d_link component).
 *
 *   LIST view   nodes heard on channel 1 ("RD03D-xxxxxx" hellos), by
 *               name, with signal strength.  UP/DOWN pick, A connects,
 *               B returns to the menu.
 *   RADAR view  100-degree cone, sensor at the bottom centre, four range
 *               rings, up to three targets.  UP/DOWN zoom (2/4/8 m),
 *               LEFT picks which target the readout shows, RIGHT mirrors
 *               left/right, A re-sends START, B stops the node and goes
 *               back to the list.
 *
 * The node streams to whichever host last sent RADAR_START, so connecting
 * from the POOM takes the stream from any other receiver (a Banshee).
 */
#include "menu_radar.h"

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "Arduboy2.h"
#include "button_driver.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "input_events.h"
#include "poom_sbus.h"
#include "rd03d_link.h"

#define POOM_MENU_RESUME_TOPIC "poom/menu/resume"

#ifndef BTN_A
#define BTN_A (0U)
#endif
#ifndef BTN_B
#define BTN_B (1U)
#endif
#ifndef BTN_LEFT
#define BTN_LEFT (2U)
#endif
#ifndef BTN_RIGHT
#define BTN_RIGHT (3U)
#endif
#ifndef BTN_UP
#define BTN_UP (4U)
#endif
#ifndef BTN_DOWN
#define BTN_DOWN (5U)
#endif
#ifndef BUTTON_SINGLE_CLICK
#define BUTTON_SINGLE_CLICK (4U)
#endif

#define RDR_UI_STACK        (4096U)
#define RDR_UI_PRIO         (4U)
#define RDR_TICK_MS         (50U)
#define RDR_MAX_NODES       (8U)
#define RDR_NODE_TIMEOUT_MS (10000U) /* drop a node not heard for 10 s */
#define RDR_DATA_TIMEOUT_MS (1200U)  /* node-level: no telemetry for this long = stale */
#define RDR_RESTART_MS      (2500U)  /* no telemetry: send START again */
#define RDR_LIST_ROWS       (4U)

/* Target filtering - hides RD-03D ghosts (fixed wall/metal reflections, or a
 * phantom that only ever micro-jitters in place) without dropping a real person
 * sitting still. The key test is motion ENERGY, not instantaneous speed: the
 * sensor quantises speed to +/-8 and wobbles a still return by a few cm, so a
 * slot is trusted only once it shows a genuine displacement, then kept with a
 * long grace so a quietly-seated person is not culled.
 *  - DEBOUNCE_FRAMES : a slot must be detected this many frames in a row before
 *    it is drawn, so one-frame blips never show.
 *  - SPEED_NOISE     : |speed| at or below this is the RD-03D quantum, not motion.
 *  - JUMP_MM         : a single-frame move (|dx|+|dy|) above this is a real move
 *    event - catches a quick gesture a ghost's jitter never reaches.
 *  - NET_MOVE_MM     : net move from the slot's anchor (|dx|+|dy|) above this is a
 *    real move event - catches slow walking a per-frame test would miss. A ghost
 *    wanders only a few cm about a fixed point, so its net stays well under this.
 *  - MOVER_GRACE_MS  : once a slot has shown a real move it is a confirmed mover;
 *    it stays drawable this long after its last real move, so a seated person who
 *    only shifts occasionally is not dropped between shifts. A slot that has NEVER
 *    made a real move (move_ms == 0) is clutter and never drawn, whatever its age.
 *  - MOVING/STILL_HOLD_MS: how long a slot lingers after its last detection -
 *    confirmed movers linger to smooth frame gaps, unconfirmed slots clear fast. */
#define RDR_DEBOUNCE_FRAMES  (3U)
#define RDR_SPEED_NOISE      (8)
#define RDR_JUMP_MM          (60)
#define RDR_NET_MOVE_MM      (250)
#define RDR_MOVER_GRACE_MS   (8000U)
#define RDR_MOVING_HOLD_MS   (1200U)
#define RDR_STILL_HOLD_MS    (250U)

/* Cone geometry on the 128x64 OLED. */
#define RDR_APEX_X          (64)
#define RDR_APEX_Y          (63)
#define RDR_RADIUS_PX       (56)
#define RDR_HALF_ANGLE_DEG  (50)
#define RDR_ARC_STEP_DEG    (5)
#define RDR_ARC_POINTS      ((2 * RDR_HALF_ANGLE_DEG / RDR_ARC_STEP_DEG) + 1)
#define RDR_RINGS           (4)

static const char *TAG = "menu_radar";
static const char s_rdr_user[] = "menu_radar";
static const int32_t s_rdr_ranges_mm[] = {2000, 4000, 8000};
#define RDR_RANGE_COUNT ((uint8_t)(sizeof(s_rdr_ranges_mm) / sizeof(s_rdr_ranges_mm[0])))

typedef enum {
    RDR_VIEW_LIST = 0,
    RDR_VIEW_RADAR,
} rdr_view_t;

typedef struct {
    bool used;
    uint8_t mac[6];
    char name[RD03D_NAME_MAX];
    int8_t rssi_dbm;
    uint32_t last_seen_ms;
    bool acked;                       /* node confirmed RADAR_START */
    int16_t battery_mv;               /* -1 unknown */
    int8_t battery_percent;           /* -1 unknown */
    uint32_t battery_ms;
    rd03d_target_t targets[RD03D_MAX_TARGETS];
    uint32_t target_ms[RD03D_MAX_TARGETS];
    /* Per-slot filter state (see RDR_* above); zeroed in rdr_add_. */
    uint8_t  tgt_hits[RD03D_MAX_TARGETS];       /* consecutive detected frames */
    bool     tgt_have_pos[RD03D_MAX_TARGETS];   /* anchor / last below are valid */
    int32_t  tgt_anchor_x[RD03D_MAX_TARGETS];   /* reference for the net-move test */
    int32_t  tgt_anchor_y[RD03D_MAX_TARGETS];
    int32_t  tgt_last_x[RD03D_MAX_TARGETS];     /* previous frame, for the jump test */
    int32_t  tgt_last_y[RD03D_MAX_TARGETS];
    uint32_t tgt_move_ms[RD03D_MAX_TARGETS];    /* last real move; 0 = never moved */
    uint32_t tgt_show_until[RD03D_MAX_TARGETS]; /* draw while now <= this */
    uint32_t last_data_ms;
    uint32_t sequence;
    uint32_t frames;                  /* telemetry records this session */
} rdr_node_t;

typedef struct { uint8_t button; } rdr_button_t;

typedef struct {
    QueueHandle_t buttons;
    TaskHandle_t ui_task;
    bool subscribed;
    bool radio_ok;
    rdr_view_t view;
    rdr_node_t nodes[RDR_MAX_NODES];
    uint8_t cursor;                   /* list row */
    int8_t active;                    /* node shown in RADAR view, -1 none */
    uint32_t last_start_ms;
    uint8_t range_idx;
    uint8_t focus;                    /* target the readout shows */
    bool mirror;
    int16_t arc_dx[RDR_ARC_POINTS];   /* unit-circle points, x1000 */
    int16_t arc_dy[RDR_ARC_POINTS];
} rdr_session_t;

static rdr_session_t *s_rdr = NULL;

static inline uint32_t rdr_now_ms_(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000LL);
}

static bool rdr_blink_(void)
{
    return ((esp_timer_get_time() / 400000LL) & 1LL) == 0LL;
}

/* ======================================================================
 * Node table
 * ====================================================================== */

static int rdr_find_(const rdr_session_t *s, const uint8_t mac[6])
{
    for(int i = 0; i < (int)RDR_MAX_NODES; ++i) {
        if(s->nodes[i].used && memcmp(s->nodes[i].mac, mac, 6U) == 0) return i;
    }
    return -1;
}

static int rdr_add_(rdr_session_t *s, const uint8_t mac[6], const char *name)
{
    int slot = -1;
    uint32_t oldest = UINT32_MAX;
    for(int i = 0; i < (int)RDR_MAX_NODES; ++i) {
        if(!s->nodes[i].used) { slot = i; break; }
        if(i != s->active && s->nodes[i].last_seen_ms < oldest) {
            oldest = s->nodes[i].last_seen_ms;
            slot = i;
        }
    }
    if(slot < 0) return -1;
    memset(&s->nodes[slot], 0, sizeof(s->nodes[slot]));
    s->nodes[slot].used = true;
    memcpy(s->nodes[slot].mac, mac, 6U);
    (void)snprintf(s->nodes[slot].name, sizeof(s->nodes[slot].name), "%s", name);
    s->nodes[slot].battery_mv = -1;
    s->nodes[slot].battery_percent = -1;
    return slot;
}

/* Number of listed nodes; fills `order` sorted by name so rows stay put. */
static uint8_t rdr_list_(const rdr_session_t *s, uint8_t order[RDR_MAX_NODES])
{
    uint8_t n = 0U;
    for(uint8_t i = 0U; i < RDR_MAX_NODES; ++i) {
        if(s->nodes[i].used) order[n++] = i;
    }
    for(uint8_t i = 1U; i < n; ++i) {
        const uint8_t v = order[i];
        uint8_t j = i;
        while(j > 0U && strcmp(s->nodes[order[j - 1U]].name, s->nodes[v].name) > 0) {
            order[j] = order[j - 1U];
            --j;
        }
        order[j] = v;
    }
    return n;
}

static void rdr_expire_(rdr_session_t *s, uint32_t now)
{
    for(int i = 0; i < (int)RDR_MAX_NODES; ++i) {
        if(!s->nodes[i].used || i == s->active) continue;
        if((uint32_t)(now - s->nodes[i].last_seen_ms) > RDR_NODE_TIMEOUT_MS) s->nodes[i].used = false;
    }
}

static bool rdr_target_live_(const rdr_node_t *node, uint8_t id, uint32_t now); /* DEBUG fwd decl */

/* Updates one slot's debounce / motion-energy / linger state from its latest
 * frame. A slot becomes a "confirmed mover" only on a genuine displacement event
 * - a frame jump over RDR_JUMP_MM, net travel from its anchor over RDR_NET_MOVE_MM,
 * or real speed over RDR_SPEED_NOISE - so the +/-8 speed quantum and a few-cm
 * wobble never qualify and a jitter-only ghost stays unconfirmed. Called once per
 * received TARGET message (UI task context). */
static void rdr_update_target_filter_(rdr_node_t *node, uint8_t id, uint32_t now)
{
    const rd03d_target_t *t = &node->targets[id];
    bool genuine_move = false;

    if(!t->detected) {
        node->tgt_hits[id] = 0U;   /* re-arm the debounce after any miss */
        return;
    }
    if(!node->tgt_have_pos[id] || node->tgt_hits[id] == 0U) {
        /* First sighting, or re-acquired after a miss (tgt_hits was reset to 0 on
         * the gap): seed anchor + last frame and do NOT count this as motion. This
         * keeps the jump test strictly between consecutive detected frames, so a
         * flickery blip that vanishes and reappears elsewhere is never mistaken for
         * a big move and promoted. move_ms is left untouched, so an already-
         * confirmed mover keeps its status across brief dropouts via the grace. */
        node->tgt_anchor_x[id] = t->x_mm;
        node->tgt_anchor_y[id] = t->y_mm;
        node->tgt_last_x[id]   = t->x_mm;
        node->tgt_last_y[id]   = t->y_mm;
        node->tgt_have_pos[id] = true;
    } else {
        int32_t spd = t->speed;
        if(spd < 0) spd = -spd;
        const int32_t jx = t->x_mm - node->tgt_last_x[id];
        const int32_t jy = t->y_mm - node->tgt_last_y[id];
        const int32_t jump = ((jx < 0) ? -jx : jx) + ((jy < 0) ? -jy : jy);
        const int32_t nx = t->x_mm - node->tgt_anchor_x[id];
        const int32_t ny = t->y_mm - node->tgt_anchor_y[id];
        const int32_t net = ((nx < 0) ? -nx : nx) + ((ny < 0) ? -ny : ny);
        genuine_move = (jump > RDR_JUMP_MM) || (net > RDR_NET_MOVE_MM) ||
                       (spd > RDR_SPEED_NOISE);
        if(genuine_move) {         /* re-anchor so net travel accumulates afresh */
            node->tgt_anchor_x[id] = t->x_mm;
            node->tgt_anchor_y[id] = t->y_mm;
        }
        node->tgt_last_x[id] = t->x_mm;
        node->tgt_last_y[id] = t->y_mm;
    }
    if(genuine_move) node->tgt_move_ms[id] = now; /* stays 0 until first real move */
    if(node->tgt_hits[id] < 0xFFU) node->tgt_hits[id]++;
    if(node->tgt_hits[id] >= RDR_DEBOUNCE_FRAMES) {
        /* Slot 0 (the primary track) always gets the long linger so brief
         * detection gaps never drop the person in front; secondary slots linger
         * long only while they are a recently-confirmed mover. */
        const bool mover = (id == 0U) ||
            ((node->tgt_move_ms[id] != 0U) &&
             ((uint32_t)(now - node->tgt_move_ms[id]) <= RDR_MOVER_GRACE_MS));
        node->tgt_show_until[id] = now +
            (mover ? RDR_MOVING_HOLD_MS : RDR_STILL_HOLD_MS);
    }
}

static void rdr_handle_rx_(rdr_session_t *s, const rd03d_rx_t *rx, uint32_t now)
{
    int idx = rdr_find_(s, rx->mac);
    rdr_node_t *node;
    if(idx < 0) {
        /* Hellos always carry the name; data from an unknown MAC only counts
         * when its envelope names a radar node. */
        if(!rd03d_proto_is_radar_name(rx->msg.name)) return;
        idx = rdr_add_(s, rx->mac, rx->msg.name);
        if(idx < 0) return;
    }
    node = &s->nodes[idx];
    node->last_seen_ms = now;
    if(rx->rssi_dbm != 0) node->rssi_dbm = rx->rssi_dbm;
    if(rx->msg.name[0] != '\0' && strcmp(node->name, rx->msg.name) != 0) {
        (void)snprintf(node->name, sizeof(node->name), "%s", rx->msg.name);
    }

    switch(rx->msg.kind) {
        case RD03D_MSG_ACK_START:
            node->acked = true;
            break;
        case RD03D_MSG_ACK_STOP:
            node->acked = false;
            break;
        case RD03D_MSG_BATTERY:
            node->battery_mv = rx->msg.battery_mv;
            node->battery_percent = rx->msg.battery_percent;
            node->battery_ms = now;
            break;
        case RD03D_MSG_TARGET:
            if(rx->msg.target_id < RD03D_MAX_TARGETS) {
                const uint8_t tid = rx->msg.target_id;
                node->targets[tid] = rx->msg.target;
                node->target_ms[tid] = now;
                node->sequence = rx->msg.sequence;
                node->last_data_ms = now;
                node->acked = true; /* streaming to us, even if the ACK was lost */
                ++node->frames;
                rdr_update_target_filter_(node, tid, now);
                /* TEMP DEBUG (local verify branch only, do not ship): dump each
                 * received TARGET to USB with the app's draw verdict, so the
                 * laptop can compare raw frames vs what is actually shown.
                 * ts,seq,id,detected,x,y,dist,ang,spd,shown */
                printf("DBGRADAR,%lu,%lu,%u,%d,%ld,%ld,%ld,%ld,%ld,%d\n",
                       (unsigned long)now,
                       (unsigned long)rx->msg.sequence,
                       (unsigned)tid,
                       (int)rx->msg.target.detected,
                       (long)rx->msg.target.x_mm,
                       (long)rx->msg.target.y_mm,
                       (long)rx->msg.target.distance_mm,
                       (long)rx->msg.target.angle_deg,
                       (long)rx->msg.target.speed,
                       (int)rdr_target_live_(node, tid, now));
                fflush(stdout);
            }
            break;
        default:
            break;
    }
}

/* ======================================================================
 * Drawing
 * ====================================================================== */

static void rdr_build_arc_(rdr_session_t *s)
{
    for(int i = 0; i < RDR_ARC_POINTS; ++i) {
        const float deg = (float)(-RDR_HALF_ANGLE_DEG + (i * RDR_ARC_STEP_DEG));
        const float rad = deg * (float)M_PI / 180.0f;
        s->arc_dx[i] = (int16_t)lroundf(sinf(rad) * 1000.0f);
        s->arc_dy[i] = (int16_t)lroundf(cosf(rad) * 1000.0f);
    }
}

static void rdr_center_text_(int16_t y, const char *text)
{
    const int16_t w = (int16_t)(strlen(text) * 6U);
    poom_arduboy_set_cursor((int16_t)((ARDUBOY_WIDTH - w) / 2), y);
    (void)poom_arduboy_print(text);
}

static void rdr_center_tiny_(int16_t y, const char *text)
{
    const int16_t w = poom_arduboy_tiny_text_width(text);
    poom_arduboy_draw_tiny_text((int16_t)((ARDUBOY_WIDTH - w) / 2), y, text, WHITE);
}

static void rdr_draw_list_(rdr_session_t *s)
{
    uint8_t order[RDR_MAX_NODES];
    const uint8_t n = rdr_list_(s, order);
    char line[32];
    uint8_t first;

    poom_arduboy_clear();
    rdr_center_tiny_(1, "RD-03D RADAR");
    poom_arduboy_draw_fast_hline(0, 8, ARDUBOY_WIDTH, WHITE);

    if(!s->radio_ok) {
        rdr_center_text_(22, "RADIO ERROR");
        rdr_center_tiny_(36, "WI-FI OR ESP-NOW DID NOT START");
        rdr_center_tiny_(58, "B:BACK");
        poom_arduboy_display();
        return;
    }
    if(n == 0U) {
        rdr_center_text_(18, rdr_blink_() ? "SEARCHING.." : "SEARCHING");
        rdr_center_tiny_(32, "ESP-NOW CHANNEL 1");
        rdr_center_tiny_(40, "SWITCH THE RADAR ON");
        rdr_center_tiny_(58, "B:BACK");
        poom_arduboy_display();
        return;
    }

    if(s->cursor >= n) s->cursor = (uint8_t)(n - 1U);
    first = (s->cursor >= RDR_LIST_ROWS) ? (uint8_t)(s->cursor - RDR_LIST_ROWS + 1U) : 0U;
    for(uint8_t row = 0U; row < RDR_LIST_ROWS && (uint8_t)(first + row) < n; ++row) {
        const uint8_t pos = (uint8_t)(first + row);
        const rdr_node_t *node = &s->nodes[order[pos]];
        const int16_t y = (int16_t)(11 + row * 11);
        (void)snprintf(line, sizeof(line), "%.13s", node->name);
        poom_arduboy_set_cursor(2, y);
        (void)poom_arduboy_print(line);
        (void)snprintf(line, sizeof(line), "%d", (int)node->rssi_dbm);
        poom_arduboy_set_cursor((int16_t)(ARDUBOY_WIDTH - 2 - (int16_t)(strlen(line) * 6U)), y);
        (void)poom_arduboy_print(line);
        /* Selected row: invert the bar so its text reads black on white. */
        if(pos == s->cursor) poom_arduboy_fill_rect(0, (int16_t)(y - 1), ARDUBOY_WIDTH, 10, INVERT);
    }
    rdr_center_tiny_(58, "A:CONNECT B:BACK");
    poom_arduboy_display();
}

/* Converts sensor millimetres to screen pixels; returns false when the
 * point is past the current range (then clamped onto the outer ring). */
static bool rdr_project_(const rdr_session_t *s, int32_t x_mm, int32_t y_mm, int16_t *px, int16_t *py)
{
    const int32_t range = s_rdr_ranges_mm[s->range_idx];
    const int64_t d2 = (int64_t)x_mm * x_mm + (int64_t)y_mm * y_mm;
    const int32_t sx = s->mirror ? -x_mm : x_mm;
    bool inside = d2 <= (int64_t)range * range;
    int32_t x = sx;
    int32_t y = y_mm;
    if(!inside) {
        const float d = sqrtf((float)d2);
        if(d > 0.0f) {
            x = (int32_t)((float)sx * (float)range / d);
            y = (int32_t)((float)y_mm * (float)range / d);
        }
    }
    *px = (int16_t)(RDR_APEX_X + (x * RDR_RADIUS_PX) / range);
    *py = (int16_t)(RDR_APEX_Y - (y * RDR_RADIUS_PX) / range);
    if(*px < 2) *px = 2;
    if(*px > ARDUBOY_WIDTH - 3) *px = ARDUBOY_WIDTH - 3;
    if(*py < 10) *py = 10;
    if(*py > RDR_APEX_Y - 1) *py = RDR_APEX_Y - 1;
    return inside;
}

static void rdr_draw_cone_(const rdr_session_t *s)
{
    const int16_t ex = (int16_t)((RDR_RADIUS_PX * s->arc_dx[0]) / 1000);
    const int16_t ey = (int16_t)((RDR_RADIUS_PX * s->arc_dy[0]) / 1000);
    /* Cone edges and centre line. */
    poom_arduboy_draw_line(RDR_APEX_X, RDR_APEX_Y, (int16_t)(RDR_APEX_X + ex), (int16_t)(RDR_APEX_Y - ey), WHITE);
    poom_arduboy_draw_line(RDR_APEX_X, RDR_APEX_Y, (int16_t)(RDR_APEX_X - ex), (int16_t)(RDR_APEX_Y - ey), WHITE);
    for(int16_t y = (int16_t)(RDR_APEX_Y - RDR_RADIUS_PX); y < RDR_APEX_Y; y = (int16_t)(y + 3)) {
        poom_arduboy_draw_pixel(RDR_APEX_X, y, WHITE);
    }
    /* Range rings: outer ring solid, inner rings dotted. */
    for(int ring = 1; ring <= RDR_RINGS; ++ring) {
        const int32_t r = (RDR_RADIUS_PX * ring) / RDR_RINGS;
        int16_t lx = 0, ly = 0;
        for(int i = 0; i < RDR_ARC_POINTS; ++i) {
            const int16_t x = (int16_t)(RDR_APEX_X + (r * s->arc_dx[i]) / 1000);
            const int16_t y = (int16_t)(RDR_APEX_Y - (r * s->arc_dy[i]) / 1000);
            if(ring == RDR_RINGS) {
                if(i > 0) poom_arduboy_draw_line(lx, ly, x, y, WHITE);
            } else {
                poom_arduboy_draw_pixel(x, y, WHITE);
            }
            lx = x;
            ly = y;
        }
    }
    /* Sensor marker. */
    poom_arduboy_fill_rect((int16_t)(RDR_APEX_X - 2), (int16_t)(RDR_APEX_Y - 2), 5, 3, WHITE);
}

/* Whether slot `id` should be drawn now. Slot 0 is the RD-03D's primary track -
 * the nearest/strongest return, which in front-facing use is the person holding
 * or seated at the POOM - so it is drawn as soon as it debounces in, with no
 * motion gate: no registration lag, and a dead-still person never drops. Phantoms
 * consistently appear as secondary tracks (slots 1-2, farther out), which keep the
 * strict motion-energy gate: shown only once they have genuinely moved and while
 * that remains recent. State is maintained by rdr_update_target_filter_(); this is
 * a pure read. */
static bool rdr_target_live_(const rdr_node_t *node, uint8_t id, uint32_t now)
{
    if(node->tgt_show_until[id] == 0U) return false;                 /* not yet debounced in */
    if((int32_t)(now - node->tgt_show_until[id]) > 0) return false;  /* linger expired */
    if(id == 0U) return true;                                        /* primary track: no motion gate */
    if(node->tgt_move_ms[id] == 0U) return false;                    /* secondary, never moved: clutter */
    if((uint32_t)(now - node->tgt_move_ms[id]) > RDR_MOVER_GRACE_MS) return false; /* mover status lapsed */
    return true;
}

static void rdr_draw_radar_(rdr_session_t *s)
{
    const uint32_t now = rdr_now_ms_();
    const rdr_node_t *node = (s->active >= 0) ? &s->nodes[s->active] : NULL;
    const bool fresh = node != NULL && node->last_data_ms != 0U &&
                       (uint32_t)(now - node->last_data_ms) <= RDR_DATA_TIMEOUT_MS;
    char line[40];
    uint8_t live = 0U;

    poom_arduboy_clear();
    rdr_draw_cone_(s);

    /* Range label at the bottom-left, outside the cone. */
    (void)snprintf(line, sizeof(line), "%dM", (int)(s_rdr_ranges_mm[s->range_idx] / 1000));
    poom_arduboy_draw_tiny_text(1, 58, line, WHITE);
    if(s->mirror) poom_arduboy_draw_tiny_text(1, 51, "FLIP", WHITE);

    if(node != NULL) {
        for(uint8_t id = 0U; id < RD03D_MAX_TARGETS; ++id) {
            int16_t px, py;
            bool inside;
            char tag[4];
            if(!rdr_target_live_(node, id, now)) continue;
            ++live;
            inside = rdr_project_(s, node->targets[id].x_mm, node->targets[id].y_mm, &px, &py);
            if(inside) {
                poom_arduboy_fill_rect((int16_t)(px - 1), (int16_t)(py - 2), 3, 5, WHITE);
                poom_arduboy_fill_rect((int16_t)(px - 2), (int16_t)(py - 1), 5, 3, WHITE);
            } else {
                poom_arduboy_draw_rect((int16_t)(px - 2), (int16_t)(py - 2), 5, 5, WHITE);
            }
            if(id == s->focus) poom_arduboy_draw_circle(px, py, 5, WHITE);
            (void)snprintf(tag, sizeof(tag), "%u", (unsigned)(id + 1U));
            poom_arduboy_draw_tiny_text((int16_t)(px + 4), (int16_t)(py - 7), tag, WHITE);
        }
    }

    /* Top line: readout for the focused target, battery on the right. */
    if(node != NULL && rdr_target_live_(node, s->focus, now)) {
        const rd03d_target_t *t = &node->targets[s->focus];
        const int32_t d = (t->distance_mm > 0) ? t->distance_mm : 0;
        (void)snprintf(line, sizeof(line), "T%u %ld.%02ldM %ldDEG %ld",
                       (unsigned)(s->focus + 1U), (long)(d / 1000), (long)((d % 1000) / 10),
                       (long)(s->mirror ? -t->angle_deg : t->angle_deg), (long)t->speed);
    } else if(fresh) {
        (void)snprintf(line, sizeof(line), "T%u --  %u SEEN", (unsigned)(s->focus + 1U), (unsigned)live);
    } else {
        (void)snprintf(line, sizeof(line), "%s", node ? node->name : "NO RADAR");
    }
    poom_arduboy_draw_tiny_text(0, 0, line, WHITE);

    if(node != NULL) {
        if(node->battery_percent >= 0) (void)snprintf(line, sizeof(line), "%d%%", (int)node->battery_percent);
        else (void)snprintf(line, sizeof(line), "BAT?");
        poom_arduboy_set_cursor((int16_t)(ARDUBOY_WIDTH - (int16_t)(strlen(line) * 6U)), 0);
        (void)poom_arduboy_print(line);
    }

    /* Link state at the bottom-right. */
    if(fresh) {
        if(rdr_blink_()) poom_arduboy_fill_rect(ARDUBOY_WIDTH - 4, 59, 3, 3, WHITE);
        (void)snprintf(line, sizeof(line), "%u TGT", (unsigned)live);
        poom_arduboy_draw_tiny_text((int16_t)(ARDUBOY_WIDTH - 6 - poom_arduboy_tiny_text_width(line)), 58, line, WHITE);
    } else {
        poom_arduboy_fill_rect(24, 26, 80, 22, BLACK);
        poom_arduboy_draw_rect(24, 26, 80, 22, WHITE);
        rdr_center_tiny_(30, (node != NULL && node->acked) ? "NO DATA" : (rdr_blink_() ? "CONNECTING.." : "CONNECTING"));
        rdr_center_tiny_(39, "A:RETRY B:LIST");
    }
    poom_arduboy_display();
}

/* ======================================================================
 * Lifecycle
 * ====================================================================== */

static void rdr_connect_(rdr_session_t *s, int idx)
{
    if(idx < 0 || idx >= (int)RDR_MAX_NODES || !s->nodes[idx].used) return;
    s->active = (int8_t)idx;
    s->view = RDR_VIEW_RADAR;
    s->focus = 0U;
    s->nodes[idx].acked = false;
    s->nodes[idx].last_data_ms = 0U;
    memset(s->nodes[idx].target_ms, 0, sizeof(s->nodes[idx].target_ms));
    s->last_start_ms = rdr_now_ms_();
    if(!rd03d_link_send_start(s->nodes[idx].mac)) ESP_LOGW(TAG, "RADAR_START send failed");
}

static void rdr_disconnect_(rdr_session_t *s)
{
    if(s->active >= 0 && s->nodes[s->active].used) {
        (void)rd03d_link_send_stop(s->nodes[s->active].mac);
        s->nodes[s->active].acked = false;
    }
    s->active = -1;
    s->view = RDR_VIEW_LIST;
}

static void rdr_buttons_(const poom_sbus_msg_t *msg, void *user)
{
    button_event_msg_t event;
    rdr_button_t button;
    (void)user;
    if(s_rdr == NULL || msg == NULL || msg->len < sizeof(event) || s_rdr->buttons == NULL) return;
    memcpy(&event, msg->data, sizeof(event));
    if(event.event != BUTTON_SINGLE_CLICK) return;
    button.button = event.button;
    (void)xQueueSend(s_rdr->buttons, &button, 0U);
}

static void rdr_exit_(void)
{
    rdr_session_t *s = s_rdr;
    if(s == NULL) return;
    if(s->radio_ok) {
        rdr_disconnect_(s);
        vTaskDelay(pdMS_TO_TICKS(30U)); /* let the STOP frame leave */
        rd03d_link_stop();
    }
    if(s->subscribed) (void)poom_sbus_unsubscribe_cb("input/button", rdr_buttons_, (void *)s_rdr_user);
    s_rdr = NULL;
    vTaskDelay(pdMS_TO_TICKS(20U));
    if(s->buttons != NULL) vQueueDelete(s->buttons);
    free(s);
    { const uint8_t token = 1U; (void)poom_sbus_publish(POOM_MENU_RESUME_TOPIC, &token, sizeof(token), 0U); }
}

/* Returns false when the app should exit. */
static bool rdr_handle_button_(rdr_session_t *s, uint8_t btn)
{
    if(s->view == RDR_VIEW_LIST) {
        uint8_t order[RDR_MAX_NODES];
        const uint8_t n = rdr_list_(s, order);
        if(btn == BTN_B) return false;
        if(n == 0U) return true;
        if(btn == BTN_DOWN) s->cursor = (uint8_t)((s->cursor + 1U) % n);
        else if(btn == BTN_UP) s->cursor = (uint8_t)((s->cursor + n - 1U) % n);
        else if(btn == BTN_A && s->cursor < n) rdr_connect_(s, order[s->cursor]);
        return true;
    }
    switch(btn) {
        case BTN_B:
            rdr_disconnect_(s);
            break;
        case BTN_UP:
            if(s->range_idx > 0U) --s->range_idx;
            break;
        case BTN_DOWN:
            if(s->range_idx + 1U < RDR_RANGE_COUNT) ++s->range_idx;
            break;
        case BTN_LEFT:
            s->focus = (uint8_t)((s->focus + 1U) % RD03D_MAX_TARGETS);
            break;
        case BTN_RIGHT:
            s->mirror = !s->mirror;
            break;
        case BTN_A:
            if(s->active >= 0) {
                s->last_start_ms = rdr_now_ms_();
                (void)rd03d_link_send_start(s->nodes[s->active].mac);
            }
            break;
        default:
            break;
    }
    return true;
}

static void rdr_ui_task_(void *arg)
{
    (void)arg;
    while(s_rdr != NULL) {
        rdr_session_t *s = s_rdr;
        rdr_button_t button;
        rd03d_rx_t rx;
        uint32_t now;

        if(xQueueReceive(s->buttons, &button, pdMS_TO_TICKS(RDR_TICK_MS)) == pdTRUE) {
            if(!rdr_handle_button_(s, button.button)) {
                rdr_exit_();
                break;
            }
        }
        now = rdr_now_ms_();
        if(s->radio_ok) {
            for(uint8_t i = 0U; i < 40U && rd03d_link_receive(&rx, 0U); ++i) rdr_handle_rx_(s, &rx, now);
            rdr_expire_(s, now);
            /* Node rebooted or missed START: ask again. */
            if(s->view == RDR_VIEW_RADAR && s->active >= 0) {
                const rdr_node_t *node = &s->nodes[s->active];
                const bool stale = node->last_data_ms == 0U ||
                                   (uint32_t)(now - node->last_data_ms) > RDR_RESTART_MS;
                if(stale && (uint32_t)(now - s->last_start_ms) > RDR_RESTART_MS) {
                    s->last_start_ms = now;
                    (void)rd03d_link_send_start(node->mac);
                }
            }
        }
        if(s->view == RDR_VIEW_LIST) rdr_draw_list_(s);
        else rdr_draw_radar_(s);
    }
    vTaskDelete(NULL);
}

void menu_radar_show(void)
{
    rdr_session_t *s;
    rdr_exit_();
    s = calloc(1U, sizeof(*s));
    if(s == NULL) { const uint8_t token = 1U; (void)poom_sbus_publish(POOM_MENU_RESUME_TOPIC, &token, sizeof(token), 0U); return; }
    s->active = -1;
    s->range_idx = (uint8_t)(RDR_RANGE_COUNT - 1U); /* 8 m, the sensor's reach */
    rdr_build_arc_(s);
    s->buttons = xQueueCreate(8U, sizeof(rdr_button_t));
    s_rdr = s;
    if(s->buttons == NULL || !poom_sbus_subscribe_cb("input/button", rdr_buttons_, (void *)s_rdr_user)) {
        rdr_exit_();
        return;
    }
    s->subscribed = true;
    s->radio_ok = rd03d_link_start();
    if(!s->radio_ok) ESP_LOGE(TAG, "radio start failed");
    rdr_draw_list_(s);
    if(xTaskCreate(rdr_ui_task_, "menu_radar", RDR_UI_STACK, NULL, RDR_UI_PRIO, &s->ui_task) != pdPASS) {
        rdr_exit_();
    }
}
