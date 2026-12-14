/*
 * openhaystack.h - OpenHaystack (Apple Offline Finding) advertiser
 *
 * From pr3y/bruce_old, adapted to the n0xa process/menu system:
 *  - reads the 28-byte public key from /pub.key on SD (unchanged),
 *    SD is expected mounted by nemo's setupSdCard() at boot;
 *  - GAP callback is now registered ONCE in setup (the original
 *    re-registered it on every loop() iteration and stopped/restarted
 *    advertising each pass); loop() only rotates address/payload
 *    every 4 s, as moving devices should;
 *  - DISP.clear() -> fillScreen(BGCOLOR); the original delay(60000)
 *    when /pub.key was missing is replaced by an error screen that
 *    exits on Next (check_next_press);
 *  - globals prefixed hay_; exit stops advertising -> Bluetooth menu.
 *
 * Uses the raw ESP-IDF GAP APIs (esp_ble_gap_*), as the original.
 * Only offered on SDCARD boards (menu entry is #if defined(SDCARD)).
 */
#pragma once

#include <stdint.h>
#include <string.h>
#include <stdbool.h>
#include <stdio.h>

#include "esp_bt.h"
#include "esp_gap_ble_api.h"
#include "esp_gattc_api.h"
#include "esp_gatt_defs.h"
#include "esp_bt_main.h"
#include "esp_bt_defs.h"
#include "freertos/FreeRTOS.h"
#include <SD.h> // nemo sd.h only includes SD.h under SDCARD; be explicit

/** Random device address (rewritten from the public key) */
static esp_bd_addr_t hay_rnd_addr = {0xFF, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF};

/** Public key decoded from /pub.key on SD */
static uint8_t hay_public_key[28] = {0};
static bool hay_ready = false;
static uint32_t hay_last_adv_ms = 0;

/** Advertisement payload */
static uint8_t hay_adv_data[31] = {
    0x1e, /* Length (30) */
    0xff, /* Manufacturer Specific Data (type 0xff) */
    0x4c, 0x00, /* Company ID (Apple) */
    0x12, 0x19, /* Offline Finding type and length */
    0x00, /* State */
    // 22 bytes of public key follow at offset 7 (see hay_set_payload_from_key)
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, /* First two bits (offset 29) */
    0x00, /* Hint (offset 30) */
};

static esp_ble_adv_params_t hay_ble_adv_params = {
    // Advertising min interval: 1s (0x0640 * 0.625 ms)
    .adv_int_min = 0x0640,
    // Advertising max interval: 2s (0x0C80 * 0.625 ms)
    .adv_int_max = 0x0C80,
    .adv_type = ADV_TYPE_NONCONN_IND,
    .own_addr_type = BLE_ADDR_TYPE_RANDOM,
    .channel_map = ADV_CHNL_ALL,
    .adv_filter_policy = ADV_FILTER_ALLOW_SCAN_ANY_CON_ANY, // IDF 5 name (was ADV_FILTER_ALLOW_SCAN_ANY_ANY)
};

static void hay_gap_cb(esp_gap_ble_cb_event_t event, esp_ble_gap_cb_param_t *param) {
  esp_err_t err;
  switch (event) {
    case ESP_GAP_BLE_ADV_DATA_RAW_SET_COMPLETE_EVT:
      esp_ble_gap_start_advertising(&hay_ble_adv_params);
      break;
    case ESP_GAP_BLE_ADV_START_COMPLETE_EVT:
      if ((err = param->adv_start_cmpl.status) != ESP_BT_STATUS_SUCCESS) {
        Serial.printf("advertising start failed: %s\n", esp_err_to_name(err));
      } else {
        Serial.print("advertising has started\n");
      }
      break;
    case ESP_GAP_BLE_ADV_STOP_COMPLETE_EVT:
      if ((err = param->adv_stop_cmpl.status) != ESP_BT_STATUS_SUCCESS) {
        Serial.printf("adv stop failed: %s\n", esp_err_to_name(err));
      } else {
        Serial.println("stop adv successfully\n");
      }
      break;
    default:
      break;
  }
}

static void hay_set_addr_from_key(esp_bd_addr_t addr, uint8_t *public_key_decoded) {
  addr[0] = public_key_decoded[0] | 0b11000000;
  addr[1] = public_key_decoded[1];
  addr[2] = public_key_decoded[2];
  addr[3] = public_key_decoded[3];
  addr[4] = public_key_decoded[4];
  addr[5] = public_key_decoded[5];
}

static void hay_set_payload_from_key(uint8_t *payload, uint8_t *public_key_decoded) {
  memcpy(&payload[7], &public_key_decoded[6], 22);
  payload[29] = public_key_decoded[0] >> 6;
}

static void hay_config_adv() {
  hay_set_addr_from_key(hay_rnd_addr, hay_public_key);
  hay_set_payload_from_key(hay_adv_data, hay_public_key);

  Serial.printf("using device address: %02x %02x %02x %02x %02x %02x\n",
                hay_rnd_addr[0], hay_rnd_addr[1], hay_rnd_addr[2],
                hay_rnd_addr[3], hay_rnd_addr[4], hay_rnd_addr[5]);
  DISP.setCursor(0, 20);
  DISP.println("using device:");
  DISP.printf("%02x %02x %02x %02x %02x %02x\n",
              hay_rnd_addr[0], hay_rnd_addr[1], hay_rnd_addr[2],
              hay_rnd_addr[3], hay_rnd_addr[4], hay_rnd_addr[5]);

  esp_ble_gap_stop_advertising();

  esp_err_t status;
  if ((status = esp_ble_gap_set_rand_addr(hay_rnd_addr)) != ESP_OK) {
    Serial.printf("couldn't set random address: %s\n", esp_err_to_name(status));
    return;
  }
  if (esp_ble_gap_config_adv_data_raw((uint8_t *)&hay_adv_data, sizeof(hay_adv_data)) != ESP_OK) {
    Serial.printf("couldn't configure BLE adv: %s\n", esp_err_to_name(status));
    return;
  }
  // advertising starts in hay_gap_cb on ADV_DATA_RAW_SET_COMPLETE
}

static void hay_exit_to_bt_menu() {
  esp_ble_gap_stop_advertising();
  hay_ready = false;
  rstOverride = false;
  isSwitching = true;
  current_proc = 16; // Bluetooth menu
  delay(100);
}

void openhaystack_setup() {
  rstOverride = true;
  hay_ready = false;

  DISP.fillScreen(BGCOLOR);
  DISP.setCursor(0, 0);
  DISP.setTextColor(GREEN, BGCOLOR);
  DISP.println("Running openhaystack");
  DISP.setTextColor(FGCOLOR, BGCOLOR);

  if (!sdcardMounted) {
    DISP.setTextColor(RED, BGCOLOR);
    DISP.println("No SD card mounted\nNext: Exit");
    DISP.setTextColor(FGCOLOR, BGCOLOR);
    return;
  }

  File hay_file = SD.open("/pub.key");
  if (!hay_file) {
    DISP.setTextColor(RED, BGCOLOR);
    Serial.println("Failed to open file");
    DISP.println("No pub.key file\nfound on\nthe SD");
    DISP.println("Next: Exit");
    DISP.setTextColor(FGCOLOR, BGCOLOR);
    return;
  }
  size_t bytes_read = hay_file.read(hay_public_key, 28);
  hay_file.close();

  if (bytes_read != 28) {
    Serial.println("Error: Public key isnt a valid format!");
    DISP.setTextColor(RED, BGCOLOR);
    DISP.println("Invalid pub.key (28 bytes)");
    DISP.println("Next: Exit");
    DISP.setTextColor(FGCOLOR, BGCOLOR);
    return;
  }
  Serial.println("Got public key from file");

  esp_bt_controller_enable(ESP_BT_MODE_BLE);

  esp_err_t status;
  if ((status = esp_ble_gap_register_callback(hay_gap_cb)) != ESP_OK) {
    Serial.printf("gap register error: %s\n", esp_err_to_name(status));
    DISP.println("BLE gap register error");
    DISP.println("Next: Exit");
    return;
  }

  hay_ready = true;
  hay_config_adv();
  hay_last_adv_ms = millis();
  DISP.println("Next: Exit");
}

void openhaystack_loop() {
  if (check_next_press()) {
    hay_exit_to_bt_menu();
    return;
  }
  if (!hay_ready)
    return;

  // Rotate address/payload periodically (device "movement").
  if (millis() - hay_last_adv_ms > 4000) {
    hay_last_adv_ms = millis();
    hay_config_adv();
  }
}
