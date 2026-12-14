/*
 * rfid_bruce.h - NFC/RFID reader/writer proc for M5-NEMO
 *
 * Ported from the "RFID2" (IncursioHack) section of bruce.ino in
 * pr3y/bruce_old (esp32_bruce_m5stick-nemo), adapted to the n0xa
 * process/menu system:
 *  - entry points renamed rfid_setup/rfid_loop -> kept, globals prefixed rfid_
 *  - mode toggle uses check_select_press() (ENTER on Cardputer, M5 button
 *    on Sticks) instead of the bruce-only M5Cardputer.Keyboard check
 *  - exit via check_next_press() back to the main menu (proc 1)
 *
 * Hardware: MFRC522 (I2C, addr 0x28) over the default Wire bus, as in
 * the original. UID *writing* only works on magic/UID-changeable cards.
 * Driver: MFRC522_I2C.h/.cpp (public domain, copied verbatim).
 */
#pragma once

#include <Wire.h>
#include "MFRC522_I2C.h"

static MFRC522 rfid_mfrc522(0x28);

enum RfidMode : uint8_t { RFID_READ_MODE, RFID_WRITE_MODE };
static RfidMode rfid_mode = RFID_READ_MODE;
static bool rfid_readUID = false;
static byte rfid_UID[10];
static byte rfid_UIDLength = 0;

static void rfid_cls() {
  DISP.setTextColor(FGCOLOR, BGCOLOR);
  DISP.setTextSize(SMALL_TEXT);
  DISP.fillScreen(BLACK);
  DISP.setCursor(0, 0);
}

static void rfid_displayUID() {
  DISP.setTextSize(SMALL_TEXT);
  DISP.println(F("User ID:"));
  for (byte i = 0; i < rfid_UIDLength; i++) {
    DISP.print(rfid_UID[i] < 0x10 ? " 0" : " ");
    DISP.print(rfid_UID[i], HEX);
  }
  DISP.println();
}

static void rfid_displayReadMode() {
  DISP.setTextColor(RED);
  DISP.setTextSize(SMALL_TEXT);
  DISP.println(F("  RFID2 I2C MFRC522"));
  DISP.println("");
  DISP.setTextColor(BLUE);
  DISP.setTextSize(TINY_TEXT);
  DISP.println(String(TXT_RFID_PRESSBTN_WRITE));
  DISP.println(String(TXT_RFID_READY_READ));
  DISP.println("");
  DISP.setTextColor(FGCOLOR, BGCOLOR);
}

static void rfid_displayWriteMode() {
  DISP.setTextColor(RED);
  DISP.setTextSize(SMALL_TEXT);
  DISP.println(F("  RFID2 I2C MFRC522"));
  DISP.println("");
  DISP.setTextColor(BLUE);
  DISP.setTextSize(TINY_TEXT);
  DISP.println(String(TXT_RFID_PRESSBTN_READ));
  DISP.println(String(TXT_RFID_READY_WRITE));
  DISP.println("");
  DISP.setTextColor(FGCOLOR, BGCOLOR);
  rfid_displayUID();
}

static void rfid_readCard() {
  MFRC522::PICC_Type piccType =
      (MFRC522::PICC_Type)rfid_mfrc522.PICC_GetType(rfid_mfrc522.uid.sak);
  DISP.setTextSize(SMALL_TEXT);
  DISP.print(rfid_mfrc522.PICC_GetTypeName(piccType));
  DISP.print(F(" (SAK "));
  DISP.print(rfid_mfrc522.uid.sak);
  DISP.print(F(")\r\n"));
  if (piccType != MFRC522::PICC_TYPE_MIFARE_MINI &&
      piccType != MFRC522::PICC_TYPE_MIFARE_1K &&
      piccType != MFRC522::PICC_TYPE_MIFARE_4K) {
    DISP.setTextColor(RED);
    DISP.setTextSize(SMALL_TEXT);
    DISP.setCursor(0, 80);
    DISP.println(String(TXT_RFID_NOTMIFARE));
    DISP.setCursor(0, 0);
    DISP.setTextColor(FGCOLOR, BGCOLOR);
    delay(1000);
  } else {
    DISP.println("");
    rfid_readUID = true;
    rfid_UIDLength = rfid_mfrc522.uid.size;
    for (byte i = 0; i < rfid_UIDLength && i < (byte)sizeof(rfid_UID); i++) {
      rfid_UID[i] = rfid_mfrc522.uid.uidByte[i];
    }
    Serial.println();
    rfid_displayUID();
    delay(1000);
  }
}

static void rfid_writeCard() {
  if (rfid_mfrc522.MIFARE_SetUid(rfid_UID, rfid_UIDLength, true)) {
    DISP.println();
    DISP.setTextSize(SMALL_TEXT);
    DISP.println(String(TXT_RFID_WRITE));
    DISP.println();
  } else {
    DISP.setTextColor(RED);
    DISP.setTextSize(SMALL_TEXT);
    DISP.println();
    DISP.println(String(TXT_RFID_FAIL));
    DISP.setTextColor(FGCOLOR, BGCOLOR);
  }
  rfid_mfrc522.PICC_HaltA();
  delay(1000);
}

void rfid_setup() {
  rstOverride = true;
  rfid_mode = RFID_READ_MODE;
  rfid_readUID = false;
  rfid_UIDLength = 0;
  DISP.fillScreen(BLACK);
  DISP.setTextSize(MEDIUM_TEXT);
  DISP.setCursor(5, 1);
  DISP.println("RFID");
  DISP.setTextSize(SMALL_TEXT);
  Wire.begin();
  rfid_mfrc522.PCD_Init();
  rfid_displayReadMode();
  delay(1000);
}

void rfid_loop() {
  if (check_next_press()) {
    rstOverride = false;
    isSwitching = true;
    current_proc = 1; // main menu
    delay(100);
    return;
  }

  if (check_select_press() && rfid_readUID) {
    rfid_cls();
    switch (rfid_mode) {
      case RFID_READ_MODE:
        rfid_mode = RFID_WRITE_MODE;
        rfid_displayWriteMode();
        break;
      case RFID_WRITE_MODE:
        rfid_mode = RFID_READ_MODE;
        rfid_displayReadMode();
        rfid_readUID = false;
        break;
    }
    delay(300);
  }

  if (!rfid_mfrc522.PICC_IsNewCardPresent())
    return;
  if (!rfid_mfrc522.PICC_ReadCardSerial())
    return;

  rfid_cls();

  switch (rfid_mode) {
    case RFID_READ_MODE:
      rfid_displayReadMode();
      rfid_readCard();
      break;
    case RFID_WRITE_MODE:
      rfid_displayWriteMode();
      rfid_writeCard();
      break;
  }

  rfid_mfrc522.PICC_HaltA();
}
