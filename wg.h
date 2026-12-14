/*
 * wg.h - WireGuard tunnel proc (M5Cardputer only)
 *
 * From pr3y/bruce_old (wg.h), adapted to the n0xa process/menu system:
 *  - reads /wg.conf from SD and brings the tunnel up with the
 *    WireGuard-ESP32 library (added to the Cardputer CI matrix in
 *    compile.yml). SD is expected mounted by nemo's setupSdCard();
 *    the original's SD.begin(SS) call (SS pin not defined in nemo)
 *    was removed.
 *  - in bruce, WiFi was connected beforehand by its WiFi-menu flow
 *    (prompting SSID/password at proc entry, bruce.ino case 32);
 *    here wg_setup() prompts itself via bruce_wait_input() from
 *    clients.h when not already connected, then parses wg.conf.
 *  - DISP.clear() -> fillScreen(BGCOLOR); the original printed the
 *    private key to Serial - removed.
 *  - exit via check_next_press() -> WiFi menu (proc 12). The tunnel
 *    object is simply abandoned (no end() call: the WireGuard-ESP32
 *    API used by bruce_old does not guarantee one across versions).
 *
 * Whole module is #if defined(CARDPUTER): it needs the keyboard for
 * WiFi credentials and the SD slot for wg.conf, same constraints as
 * the original Cardputer-only bruce build.
 *
 * DISABLED by default (BRUCEx_ENABLE_WIREGUARD undefined): the
 * WireGuard-ESP32 Arduino library (0.1.5, the newest available)
 * does not compile on Arduino-ESP32 3.x / ESP-IDF 5 - its
 * wireguardif.c includes tcpip_adapter.h, removed in IDF 5
 * (verified locally with core 3.2.5: "fatal error:
 * tcpip_adapter.h: No such file or directory"). bruce_old built
 * against core 2.x, where it still worked. To re-enable: port or
 * fork the library to esp_netif, add it back to the Cardputer CI
 * libraries, and define BRUCEx_ENABLE_WIREGUARD (see ino wiring).
 */
#pragma once

#if defined(CARDPUTER) && defined(BRUCEx_ENABLE_WIREGUARD)

#include <WireGuard-ESP32.h>

static char wg_private_key[45] = "";
static char wg_public_key[45] = "";
static char wg_endpoint_address[64] = "";
static int wg_endpoint_port = 31337;
static IPAddress wg_local_ip;
static bool wg_ready = false;

static constexpr const uint32_t WG_UPDATE_INTERVAL_MS = 5000;

static WireGuard wg_tunnel;

static void wg_parse_config_file(File configFile) {
  String line;
  while (configFile.available()) {
    line = configFile.readStringUntil('\n');
    line.trim();

    if (line.startsWith("[Interface]") || line.isEmpty()) {
      continue;
    } else if (line.startsWith("PrivateKey")) {
      line.remove(0, line.indexOf('=') + 1);
      line.trim();
      strncpy(wg_private_key, line.c_str(), sizeof(wg_private_key) - 1);
      wg_private_key[sizeof(wg_private_key) - 1] = '\0';
    } else if (line.startsWith("Address")) {
      line.remove(0, line.indexOf('=') + 1);
      line.trim();
      int slashIndex = line.indexOf('/');
      if (slashIndex != -1) {
        wg_local_ip.fromString(line.substring(0, slashIndex));
      }
    } else if (line.startsWith("[Peer]")) {
      // handled by the PublicKey/Endpoint branches below
    } else if (line.startsWith("PublicKey")) {
      line.remove(0, line.indexOf('=') + 1);
      line.trim();
      strncpy(wg_public_key, line.c_str(), sizeof(wg_public_key) - 1);
      wg_public_key[sizeof(wg_public_key) - 1] = '\0';
    } else if (line.startsWith("Endpoint")) {
      line.remove(0, line.indexOf('=') + 1);
      line.trim();
      int colonIndex = line.indexOf(':');
      if (colonIndex != -1) {
        strncpy(wg_endpoint_address, line.substring(0, colonIndex).c_str(),
                sizeof(wg_endpoint_address) - 1);
        wg_endpoint_address[sizeof(wg_endpoint_address) - 1] = '\0';
        wg_endpoint_port = line.substring(colonIndex + 1).toInt();
      }
    }
  }
  configFile.close();
}

static void wg_exit_to_wifi_menu() {
  WiFi.disconnect();
  WiFi.mode(WIFI_OFF);
  wg_ready = false;
  rstOverride = false;
  isSwitching = true;
  current_proc = 12; // WiFi menu
  delay(100);
}

void wg_setup() {
  rstOverride = true;
  wg_ready = false;

  DISP.fillScreen(BGCOLOR);
  DISP.setCursor(0, 0);
  DISP.setTextSize(SMALL_TEXT);
  DISP.setTextColor(FGCOLOR, BGCOLOR);

  if (!sdcardMounted) {
    DISP.setTextColor(RED, BGCOLOR);
    DISP.println("No SD card mounted");
    DISP.println("Next: Exit");
    DISP.setTextColor(FGCOLOR, BGCOLOR);
    return;
  }

  // WiFi first (bruce prompted at proc entry, case 32 in bruce.ino).
  if (WiFi.status() != WL_CONNECTED) {
    String wg_ssid = "", wg_pass = "";
    DISP.print("WIFI SSID:\n");
    if (!bruce_wait_input(wg_ssid)) { DISP.println("Next: Exit"); return; }
    DISP.print("WIFI Password: \n");
    if (!bruce_wait_input(wg_pass)) { DISP.println("Next: Exit"); return; }
    WiFi.mode(WIFI_STA);
    WiFi.begin(wg_ssid.c_str(), wg_pass.c_str());
    uint32_t start = millis();
    while (WiFi.status() != WL_CONNECTED) {
      if (millis() - start > 10000) {
        DISP.setTextColor(RED, BGCOLOR);
        DISP.println("FAILED TO CONNECT!");
        DISP.setTextColor(FGCOLOR, BGCOLOR);
        DISP.println("Next: Exit");
        return;
      }
      delay(250);
    }
  }
  DISP.setTextColor(GREEN, BGCOLOR);
  DISP.println("WiFi Connected");
  DISP.setTextColor(FGCOLOR, BGCOLOR);

  File wg_file = SD.open("/wg.conf");
  if (!wg_file) {
    DISP.setTextColor(RED, BGCOLOR);
    DISP.println("No wg.conf file\nfound on\nthe SD");
    DISP.println("Next: Exit");
    DISP.setTextColor(FGCOLOR, BGCOLOR);
    return;
  }
  wg_parse_config_file(wg_file);
  Serial.println("Read config file!");

  Serial.println("Adjusting system time...");
  configTime(9 * 60 * 60, 0, "ntp.jst.mfeed.ad.jp", "ntp.nict.jp");
  DISP.fillScreen(BGCOLOR);
  DISP.setCursor(0, 0);

  Serial.println("Connected. Initializing WireGuard...");
  DISP.println("Connecting to\nwireguard...");
  wg_tunnel.begin(
      wg_local_ip,
      wg_private_key,
      wg_endpoint_address,
      wg_public_key,
      wg_endpoint_port);

  DISP.fillScreen(BGCOLOR);
  DISP.setCursor(0, 0);
  DISP.setTextColor(GREEN, BGCOLOR);
  DISP.println("Connected!");
  DISP.setTextColor(FGCOLOR, BGCOLOR);
  DISP.println("IP on tunnel:");
  DISP.setTextColor(WHITE, BGCOLOR);
  DISP.println(wg_local_ip);
  DISP.setTextColor(FGCOLOR, BGCOLOR);
  DISP.println("Next: Exit");
  wg_ready = true;
}

void wg_loop() {
  if (check_next_press()) {
    wg_exit_to_wifi_menu();
  }
}

#endif // CARDPUTER
