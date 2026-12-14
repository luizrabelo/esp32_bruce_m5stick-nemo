/*
 * arp_scan.h - "ARP Scan" proc: connect as STA, then dump the lwIP
 * ARP table (IP -> MAC of hosts seen on the local network).
 *
 * Ported from arp.h in pr3y/bruce_old (esp32_bruce_m5stick-nemo),
 * adapted to the n0xa process/menu system:
 *  - bruce entered this proc from its WiFi menu *after* prompting for
 *    SSID/password on the Cardputer keyboard; here the proc does that
 *    itself on CARDPUTER (via bruce_wait_input() from clients.h), and
 *    on Sticks (no keyboard) it connects to the strongest open AP.
 *  - removed the original delay(1000) per ARP entry (30 s stall);
 *    entries are read back-to-back, both IP and MAC go to DISP+Serial.
 *  - exit via check_next_press() -> WiFi menu (proc 12), WiFi is shut
 *    down (the bruce version never left STA mode).
 *
 * Note: the ARP table only contains hosts this device has talked to
 * (gateway, DHCP server, ...), exactly as in the original.
 */
#pragma once

#include <WiFi.h>
#include "lwip/etharp.h"
#include "lwip/netif.h"
#include "lwip/ip4_addr.h"

#define ARP_TABLE_SIZE 30

// Not exported in the public lwIP headers on ESP-IDF 5 / Arduino-ESP32 3.x,
// same manual declaration the original arp.h used.
int etharp_get_entry(size_t i, ip4_addr_t **ipaddr, struct netif **netif, struct eth_addr **eth_ret);

static bool arp_ready = false;

static void arp_print_table() {
  struct netif *existing_netif = netif_default;
  if (existing_netif == NULL) {
    Serial.println("No network interface available.");
    DISP.println("No network interface available.");
    return;
  }

  ip4_addr_t *printed_addresses[ARP_TABLE_SIZE];
  memset(printed_addresses, 0, sizeof(printed_addresses));

  for (int i = 0; i < ARP_TABLE_SIZE; i++) {
    ip4_addr_t *ipaddr;
    struct netif *netif_entry;
    struct eth_addr *eth_ret;

    int result = etharp_get_entry(i, &ipaddr, &netif_entry, &eth_ret);
    if (result == 0 && ipaddr != NULL) {
      int is_duplicate = 0;
      for (int j = 0; j < ARP_TABLE_SIZE; j++) {
        if (printed_addresses[j] != NULL && ip4_addr_cmp(ipaddr, printed_addresses[j])) {
          is_duplicate = 1;
          break;
        }
      }

      if (!is_duplicate) {
        char mac_str[18];
        snprintf(mac_str, sizeof(mac_str), "%02X:%02X:%02X:%02X:%02X:%02X",
                 eth_ret->addr[0], eth_ret->addr[1], eth_ret->addr[2],
                 eth_ret->addr[3], eth_ret->addr[4], eth_ret->addr[5]);

        Serial.print("IP: ");
        Serial.print(ip4addr_ntoa(ipaddr));
        Serial.print("\tMAC: ");
        Serial.println(mac_str);

        DISP.print(ip4addr_ntoa(ipaddr));
        DISP.print(" ");
        DISP.println(mac_str);

        for (int j = 0; j < ARP_TABLE_SIZE; j++) {
          if (printed_addresses[j] == NULL) {
            printed_addresses[j] = ipaddr;
            break;
          }
        }
      }
    }
  }
}

static bool arp_wait_connected(uint32_t timeout_ms) {
  uint32_t start = millis();
  while (WiFi.status() != WL_CONNECTED) {
    if (millis() - start > timeout_ms)
      return false;
    delay(250);
  }
  return true;
}

void arp_scan_setup() {
  rstOverride = true;
  arp_ready = false;

  DISP.fillScreen(BGCOLOR);
  DISP.setTextSize(SMALL_TEXT);
  DISP.setCursor(0, 0);
  DISP.println("ARP Scan");
  DISP.setTextColor(FGCOLOR, BGCOLOR);

  WiFi.mode(WIFI_STA);

  if (WiFi.status() != WL_CONNECTED) {
#if defined(CARDPUTER)
    // Same credential prompt as the bruce original (Cardputer keyboard).
    String arp_ssid = "", arp_pass = "";
    DISP.print("WIFI SSID:\n");
    if (!bruce_wait_input(arp_ssid))
      return;
    DISP.print("WIFI Password: \n");
    if (!bruce_wait_input(arp_pass))
      return;
    WiFi.begin(arp_ssid.c_str(), arp_pass.c_str());
#else
    // Sticks have no keyboard: join the strongest open AP instead.
    DISP.println("Scanning open APs...");
    int n = WiFi.scanNetworks();
    int best = -1, bestRssi = -1000;
    for (int i = 0; i < n; i++) {
      if (WiFi.encryptionType(i) == WIFI_AUTH_OPEN && WiFi.RSSI(i) > bestRssi) {
        bestRssi = WiFi.RSSI(i);
        best = i;
      }
    }
    if (best < 0) {
      DISP.println("No open AP found.\nNext: Exit");
      return;
    }
    DISP.println(WiFi.SSID(best));
    WiFi.begin(WiFi.SSID(best).c_str(), "");
#endif
    if (!arp_wait_connected(10000)) {
      DISP.setTextColor(RED, BGCOLOR);
      DISP.println("FAILED TO CONNECT!");
      DISP.setTextColor(FGCOLOR, BGCOLOR);
      DISP.println("Next: Exit");
      return;
    }
  }

  DISP.setTextColor(GREEN, BGCOLOR);
  DISP.println("WiFi Connected");
  DISP.setTextColor(FGCOLOR, BGCOLOR);
  DISP.println(WiFi.localIP().toString());
  DISP.println("IP / MAC:");
  arp_print_table();
  DISP.println("\nNext: Exit");
  arp_ready = true;
}

void arp_scan_loop() {
  if (check_next_press()) {
    WiFi.disconnect();
    WiFi.mode(WIFI_OFF);
    rstOverride = false;
    isSwitching = true;
    current_proc = 12; // WiFi menu
    delay(100);
  }
}
