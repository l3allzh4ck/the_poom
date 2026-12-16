# POOM Party

**Authorised testing only.** POOM Party is a two-POOM Wi-Fi exercise for a controlled lab:
networks and client devices you own, or are explicitly authorised to assess. It is not for
use against third parties.

## What it is

Flash the same build onto two POOMs. On launch each one shows an authorised-use confirm,
then the two pair over ESP-NOW, then you pick a role on each:

- **Twin** — a karma-style "evil twin". It answers probe requests to clone whatever network
  name a nearby client is looking for, lets the client associate, and (when possible) passes
  the client's traffic through to a real upstream network so the connection works. It tracks
  which clients join and logs the session to SD.
- **Evil** — the pusher. It targets one client on a real AP and sends **targeted** deauth
  frames (just that client, not the whole network) so the client drops the real AP and roams
  onto the clone. When Twin reports (over ESP-NOW) that the client joined, Evil stops
  deauthing and switches to **Guard**: it watches and only re-nudges if the client drifts
  back.

The two POOMs coordinate over ESP-NOW so they share one operating channel and never
re-target a client that has already been caught.

## What is captured (and what is not)

When pass-through is on, Twin can see some of the client's traffic because the client's
packets go through the POOM. What that means in plain terms:

- **DNS** = the name look-ups a device does ("what is the address for example.com?"). These
  are almost always unencrypted, so Twin can log the **domains** a client visits — even
  though it cannot see the page contents.
- **Plain HTTP** = websites served over `http://` (not `https://`). That traffic is
  unencrypted, so the request line and host are visible and can be logged.
- **HTTPS is not captured.** Almost every modern site uses `https://`, which is encrypted
  end to end. Twin passes that traffic through but can only see *that* a connection happened
  (and the domain, from the DNS look-up) — never the page content, logins, or anything typed.

So the capture log is "which sites/domains a device reached", not "everything the person
did". Do not read it as the latter.

Captures are written to the SD card under `/sdcard/poom_party/`:

- `clients.txt` — which clients took the bait (MAC, the network name they sought, when).
- `dns.txt` — the domains clients looked up.
- `http.txt` — plain-HTTP request lines/hosts (HTTP only; HTTPS never appears here).

## Channels and pass-through

An ESP32 shares one radio channel between its clone AP and its upstream (STA) link, and the
two POOMs must sit on the same channel to talk over ESP-NOW. So the whole exercise runs on
one operating channel. If the upstream network you pick for pass-through is on a different
channel than the operating channel, pass-through is not possible on one radio — in that case
Twin falls back automatically to **clone-only** (the client joins the clone but has no
internet), and the Twin screen shows that state. No prompt; it is handled automatically.

The clone tracks up to 4 associated clients (`POOM_WIFI_CAPTIVE_MAX_CLIENTS`).
