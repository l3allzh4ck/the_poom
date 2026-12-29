# rd03d_link

ESP-NOW link to an RD-03D 24 GHz radar node: the Wired Hatters wireless radar
module, or any board running the open
[RD-03D Radar Node firmware](https://github.com/Billi-Green/Radar)
(AI-Thinker RD-03D on a Seeed XIAO ESP32-C3 or ESP32-S3).

Used by THE MAKER > RADAR (`applications/poom_app_pack/src/menu_radar.c`).

## Protocol (from the node firmware, `main/main.c`)

- Wi-Fi channel **1**, station interface, no ESP-NOW encryption.
- Every frame is the packed 193-byte envelope below. The node drops any
  frame of another length, so this component always sends all 193 bytes.

```c
typedef struct __attribute__((packed)) {
    uint32_t magic;    /* 0x47455350 "GESP" */
    uint8_t  version;  /* 1 */
    uint8_t  type;     /* 1 = HELLO, 2 = MESSAGE */
    uint8_t  channel;  /* 1 */
    uint8_t  name_len;
    uint8_t  text_len;
    char     name[24];
    char     text[160];
} rd03d_packet_t;
```

- The node broadcasts a HELLO every 2 s named `RD03D-` plus the last three
  bytes of its MAC (for example `RD03D-A1B2C3`).
- There is no pairing and no fixed receiver MAC. Whoever unicasts the MESSAGE
  `RADAR_START` becomes the node's host; the node replies `RADAR_ACK,START`
  and streams to that MAC only, until `RADAR_STOP` (`RADAR_ACK,STOP`) or
  another host sends `RADAR_START`.
- Every 100 ms while streaming, one MESSAGE per target slot (0, 1, 2), all
  three with the same sequence number:
  `RADAR,sequence,target_id,detected,x_mm,y_mm,speed,distance_mm,angle_deg`.
  Undetected slots send zeros. `speed` is the raw RD-03D value (cm/s).
- About every 5 s while streaming: `RADAR_BATTERY,millivolts,percent`
  (`-1,-1` when the node cannot measure; percent is a 3.0 to 4.2 V linear guess).

## API

`rd03d_proto_*` are pure C (no ESP-IDF) and are checked on a PC by
`tests/host/test_rd03d_proto.c` (`tests/host/run_rd03d_tests.ps1`).

`rd03d_link_start()` brings Wi-Fi up on channel 1 through `poom_wifi_ctrl`
and registers the ESP-NOW receive callback; decoded frames are queued for
`rd03d_link_receive()`. `rd03d_link_send_start()` / `rd03d_link_send_stop()`
add the node as a peer and send the commands. `rd03d_link_stop()` tears it
all down.
