# POOM Party Lab — simulation only

This branch is based on the menu-hide baseline. It adds a cooperative ESP-NOW
simulation. The lab never creates an access point, scans networks, sends raw
Wi-Fi frames, forwards or captures traffic, or reads real client identifiers.

On both POOMs open THE BEAST > POOM PARTY LAB and press A. Use UP/DOWN
to choose opposite roles (SIM SOURCE and SIM MONITOR). Once both see a
partner, press A on the source to generate a numbered synthetic event; press
A on the monitor to acknowledge it. The acknowledgement appears on the
source. B exits. If a partner goes offline the link times out.

If an SD card is available, synthetic event/ack counters are appended to
`/sdcard/poom_party_lab/events.csv`: device uptime, random session token,
event type and counter. No MAC addresses, DNS, HTTP, or real traffic are saved.
The UI reports SD errors independently of the link. The ESP-NOW module
is shared with existing game applications. The lab uses a distinct protocol
magic and does not change the original POOM Party branch.

Hardware test checklist: launch and exit; opposite-role discovery; role
conflict indicator; generate three events; acknowledge them; disconnect a
partner; reconnect; verify synthetic log; exit back to menu.
