/*
 * sniffer.h - promiscuous WiFi sniffer writing .pcap files to SD
 *
 * From pr3y/bruce_old (originally spacehuhn's sniffer, 2017),
 * modernized for Arduino-ESP32 3.x / ESP-IDF 5 (nemo's CI core) and
 * adapted to the n0xa process/menu system:
 *  - REMOVED ESP-IDF 3.x APIs that no longer exist: tcpip_adapter_init(),
 *    esp_event_loop_init()/system_event_t, SD.cardType() pre-checks and
 *    the TimeLib dependency (now()).
 *  - WiFi is started via WiFi.mode(WIFI_AP) (Arduino stack), capture via
 *    esp_wifi_set_promiscuous() as before; timestamps use time(nullptr)
 *    with a millis() fallback before NTP sync.
 *  - SD is expected mounted already by nemo's setupSdCard() at boot
 *    (sdcardMounted, sd.h); the proc is only offered on SDCARD boards.
 *  - globals prefixed snif_; fixed the original openFile2() loop that
 *    leaked an SD File handle per probed filename (now SD.exists()).
 *  - channel range follows nemo's locale rule: EN_US (FCC) 1-11,
 *    other locales 1-13.
 *  - exit via check_next_press(): promiscuous mode off, file closed,
 *    WiFi off, back to WiFi menu (proc 12). The original had no exit.
 *
 * KNOWN LIMITATION (kept from the original design): packets are written
 * to the SD file from the promiscuous RX callback while sniffer_loop()
 * flushes/rotates the same file. This needs on-hardware testing; if
 * corruption shows up, move packets through a queue freed in loop
 * context.
 */
#pragma once

#include <Arduino.h>
#include <WiFi.h>
#include "esp_wifi.h"
#include <time.h>
#include "PCAP.h"

#define SNIF_SAVE_INTERVAL 10 // rotate capture file every ~10 s of flushes

static unsigned long snif_last_time = 0;
static unsigned long snif_last_change = 0;
static int snif_counter = 0;
static int snif_ch = 1;
static bool snif_file_open = false;
static String snif_filename = "/raw.pcap";

#if defined(LANGUAGE_EN_US)
  #define SNIF_MAX_CHANNEL 11
#else
  #define SNIF_MAX_CHANNEL 13
#endif

static bool snif_open_file_header() {
  uint32_t magic_number = 0xa1b2c3d4;
  uint16_t version_major = 2;
  uint16_t version_minor = 4;
  uint32_t thiszone = 0;
  uint32_t sigfigs = 0;
  uint32_t snaplen = 2500;
  uint32_t network = 105;

  pcapFile = SD.open(snif_filename, FILE_WRITE);
  if (pcapFile) {
    filewrite_32(magic_number);
    filewrite_16(version_major);
    filewrite_16(version_minor);
    filewrite_32(thiszone);
    filewrite_32(sigfigs);
    filewrite_32(snaplen);
    filewrite_32(network);
    return true;
  }
  return false;
}

/* will be executed on every packet the ESP32 gets while in promiscuous mode */
static void snif_cb(void *buf, wifi_promiscuous_pkt_type_t type) {
  if (!snif_file_open)
    return;
  wifi_promiscuous_pkt_t *pkt = (wifi_promiscuous_pkt_t *)buf;

  uint32_t ts_sec = (uint32_t)time(nullptr);
  if (ts_sec < 1577836800UL) // before 2020-01-01: unsynced clock
    ts_sec = (uint32_t)(millis() / 1000);
  uint32_t ts_usec = (uint32_t)(micros() % 1000000);

  newPacketSD(ts_sec, ts_usec, pkt->rx_ctrl.sig_len, pkt->payload);
}

/* opens a new file, searching for the next non-existent file name */
static void snif_open_next_file() {
  int c = 0;
  snif_filename = "/raw.pcap";
  while (SD.exists(snif_filename.c_str())) {
    snif_filename = "/raw_" + (String)c + ".pcap";
    c++;
  }
  snif_file_open = snif_open_file_header();
  Serial.println("opened: " + snif_filename);
  snif_counter = 0;
}

static void snif_exit_to_wifi_menu() {
  esp_wifi_set_promiscuous(false);
  esp_wifi_set_promiscuous_rx_cb(NULL);
  if (snif_file_open) {
    pcapFile.close();
    snif_file_open = false;
  }
  WiFi.mode(WIFI_OFF);
  rstOverride = false;
  isSwitching = true;
  current_proc = 12; // WiFi menu
  delay(100);
}

void sniffer_setup() {
  rstOverride = true;
  snif_ch = 1;

  DISP.fillScreen(BGCOLOR);
  DISP.setTextSize(SMALL_TEXT);
  DISP.setCursor(0, 0);
  DISP.setTextColor(GREEN, BGCOLOR);
  DISP.printf("Sniffing...\n");
  DISP.setTextColor(FGCOLOR, BGCOLOR);

  if (!sdcardMounted) {
    Serial.println("No SD card attached/mounted");
    DISP.println("NO SD CARD ATTACHED");
    DISP.println("Next: Exit");
    return;
  }

  snif_open_next_file();
  if (!snif_file_open) {
    DISP.println("Failed to open pcap file");
    DISP.println("Next: Exit");
    return;
  }

  WiFi.mode(WIFI_AP);
  esp_wifi_set_promiscuous(true);
  esp_wifi_set_promiscuous_rx_cb(snif_cb);
  esp_wifi_set_channel(snif_ch, WIFI_SECOND_CHAN_NONE);

  Serial.println("Sniffer started!");
  DISP.print("File: ");
  DISP.println(snif_filename);
  DISP.println("Next: Exit");
}

void sniffer_loop() {
  if (check_next_press()) {
    snif_exit_to_wifi_menu();
    return;
  }
  if (!snif_file_open)
    return;

  unsigned long current_time = millis();

  /* Channel hopping */
  if (current_time - snif_last_change >= 214) {
    snif_last_change = current_time;
    snif_ch++;
    if (snif_ch > SNIF_MAX_CHANNEL) snif_ch = 1;
    esp_wifi_set_channel(snif_ch, WIFI_SECOND_CHAN_NONE);
  }

  if (current_time - snif_last_time > 1000) {
    pcapFile.flush(); // save file
    snif_last_time = current_time;
    snif_counter++; // add 1 to counter
  }

  /* when counter > SAVE_INTERVAL */
  if (snif_counter > SNIF_SAVE_INTERVAL) {
    pcapFile.close();
    snif_file_open = false;
    Serial.println("==================");
    Serial.println(snif_filename + " saved!");
    Serial.println("==================");
    DISP.setCursor(0, 40);
    DISP.setTextColor(WHITE, BGCOLOR);
    DISP.setTextSize(TINY_TEXT);
    DISP.println("Saved to file in SD card, filename:");
    DISP.setTextSize(SMALL_TEXT);
    DISP.println(snif_filename);
    DISP.setTextColor(FGCOLOR, BGCOLOR);
    snif_open_next_file();
  }
}
