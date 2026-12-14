# Porting notes: bruce_old exclusives onto the n0xa base

Branch `sync-n0xa` of `luizrabelo/esp32_bruce_m5stick-nemo`:
base tree = `n0xa/m5stick-nemo:main` (the active upstream),
with the features that only existed in `pr3y/bruce_old`
(the archived parent of this fork) ported into the n0xa
menu/process structure. The fork's `main` branch is untouched;
it remains identical to `pr3y/bruce_old`.

## Disposition of every file that only existed in bruce_old

| bruce_old file | Disposition |
|---|---|
| `MFRC522_I2C.h` / `.cpp` | Copied verbatim (public-domain I2C RFID driver); new reader/writer glue in `rfid_bruce.h` |
| `arp.h` | Ported as `arp_scan.h` (proc 36, WiFi menu) |
| `clients.h` | Ported (procs 39 SSH / 40 Telnet, WiFi menu, CARDPUTER only) |
| `dpwo.h` | Ported (proc 37, WiFi menu) |
| `openhaystack.h` | Ported (proc 38, Bluetooth menu, SDCARD boards) |
| `PCAP.h` + `sniffer.h` | Ported & modernized for ESP-IDF 5 (proc 35, WiFi menu, SDCARD boards) |
| `usb.h` | Ported as `usbduck.h` (procs 42 BadUSB Ducky / 43 USB Keyboard, main menu, CARDPUTER only) |
| `wg.h` | Ported but **disabled** (proc 41, reserved): WireGuard-ESP32 0.1.5 does not build on ESP-IDF 5 (`tcpip_adapter.h` removed). Code kept behind `BRUCEx_ENABLE_WIREGUARD`; re-enable after porting/forking the lib to esp_netif |
| `bruce.ino` | Not copied (replaced by `m5stick-nemo.ino` as the sketch). Its glue code was re-implemented per module: proc table entries, menu entries, the RFID section (in `rfid_bruce.h`) and the SSID/password prompt flow for ARP/WireGuard (`bruce_wait_input()` in `clients.h`) |
| `BRUCEMatrix.h`, `media/pic*.png`, `media/nfc.gif` | Not ported: boot-screen bitmap assets. n0xa has the equivalent `NEMOMatrix` boot image |
| `templates/facebook.html`, `templates/google.html` | Not ported: n0xa's `portal.h` (kept, see below) embeds its own credential pages |
| `deauth.h` | Not ported: superseded by n0xa's `deauth_hunter.h`. The bruce version also needed a `platform.txt` hack (`-zmuldefs`) to override `ieee80211_raw_frame_sanity_check`, which we deliberately do not reintroduce |
| `.github/workflows/dev-compile.yml` | Not ported: superseded by n0xa's `compile.yml`; only its Cardputer library list was merged in (see Dependencies) |

Files present on both sides but diverged (`README.md`,
`applejuice.h`, `localization.h`, `portal.h`, `sd.h`, `tvbg.h`)
keep the **n0xa versions**, except `localization.h`, which gained
the seven `TXT_RFID_*` strings (EN/PT from bruce_old, IT/FR
translated) that the RFID proc needs.

## New procs

| ID | Name | Menu | Boards |
|---|---|---|---|
| 34 | NFC / RFID | Main | all |
| 35 | Sniffer PCAP | WiFi | SDCARD |
| 36 | ARP Scan | WiFi | all |
| 37 | DPWO | WiFi | all |
| 38 | OpenHaystack | Bluetooth | SDCARD |
| 39 | SSH Client | WiFi | CARDPUTER |
| 40 | Telnet | WiFi | CARDPUTER |
| 41 | WireGuard | WiFi | CARDPUTER — **disabled** (see above) |
| 42 | BadUSB Ducky | Main | CARDPUTER |
| 43 | USB Keyboard | Main | CARDPUTER |

Each proc exits with the Next/menu button and cleans up after
itself (promiscuous mode off, advertising stopped, WiFi off,
sockets/session closed) — the bruce originals mostly looped
forever or never released their hardware.

## Dependencies added

Cardputer matrix in `.github/workflows/compile.yml` only:
`LibSSH-ESP32` (SSH client). (`WireGuard-ESP32` was tried and
removed: it does not build on ESP-IDF 5, see wg.h.)
Everything else uses libraries already in the n0xa build
(core ESP32 USBHIDKeyboard, lwIP sockets). DPWO drops the
original's std::regex for substring checks: libstdc++ regex
overflowed the classic-ESP32 IRAM segment on StickCPlus2
(link error, 852 bytes over) and the patterns were only
"SSID contains NET_/CLARO_" anyway.

## Known limitations / needs hardware testing

- **Sniffer**: packets are written to SD from the promiscuous RX
  callback while `sniffer_loop()` flushes/rotates the same file
  (original spacehuhn design). Watch for corruption on hardware;
  the fix would be a packet queue drained in loop context.
- **ARP Scan**: shows only hosts already in the lwIP ARP table
  (gateway/DHCP etc.), as the original did. On Sticks (no
  keyboard) it joins the strongest *open* AP; on Cardputer it
  prompts for SSID/password.
- **OpenHaystack**: raw GAP advertising; address/payload rotate
  every 4 s. Needs `/pub.key` (28 bytes) on SD.
- **WireGuard**: disabled (see disposition table). When
  re-enabled: leaving the proc abandons the tunnel object
  (no `end()` call — not guaranteed across WireGuard-ESP32
  versions); WiFi is disconnected.
- **SSH/Telnet**: Cardputer keyboard input only; sessions block
  in `setup()` while prompting (`,`/`` ` `` aborts, 3 min timeout).
- **BadUSB Ducky**: `duck_setup()` is blocking (file browser +
  payload run), as the original; exit is via the menu/power
  switcher once the payload finishes.

## Compile status

Verified locally with Docker (ubuntu + arduino-cli +
`m5stack:esp32@3.2.5`, replicating `.github/workflows/compile.yml`
flags/libraries; GitHub `workflow_dispatch` cannot target this
branch because the workflow file is not on the fork's default
branch — it will run normally on PRs/pushes once merged):

| Board | Locale | Result | Flash | Globals |
|---|---|---|---|---|
| M5Cardputer | en-us | OK | 2,292,274 (72%) | 113,332 (34%) |
| M5Cardputer | pt-br | OK | 2,292,306 (72%) | 113,332 (34%) |
| M5StickCPlus2 | pt-br | OK | 2,161,418 (68%) | 75,880 (23%) |
| M5StickS3 | en-us | OK | 2,014,326 (64%) | 83,080 (25%) |

Fixes that were needed for core 3.2.5: forward declarations of
`check_next_press/check_select_press` for the ported headers;
OpenHaystack array size (31) and IDF 5 BLE filter name
(`ADV_FILTER_ALLOW_SCAN_ANY_CON_ANY`); DPWO without std::regex
(IRAM overflow on StickCPlus2 — see Dependencies); WireGuard
disabled (see disposition table).
