/*
 * PCAP.h - minimal .pcap writer (SD + Serial)
 *
 * From pr3y/bruce_old (originally spacehuhn's sniffer, 2017), adapted:
 *  - the global capture file handle `file` is renamed `pcapFile`
 *    (nemo's TUs already use `file` as a local name in several modules);
 *  - the unused PCAP class declaration from the original (its methods
 *    were never defined; sniffer.h always used the free functions
 *    below) was dropped.
 *
 * Only included on boards with SDCARD (see sniffer.h usage).
 */
#ifndef PCAP_WRITER_H
#define PCAP_WRITER_H

#include <Arduino.h>
#include <FS.h>
#include <SD.h>

File pcapFile;

/* converts a 32 bit integer into 4 bytes */
static void escape32(uint32_t n, uint8_t *buf) {
  buf[0] = n;
  buf[1] = n >> 8;
  buf[2] = n >> 16;
  buf[3] = n >> 24;
}

/* converts a 16 bit integer into 2 bytes */
static void escape16(uint16_t n, uint8_t *buf) {
  buf[0] = n;
  buf[1] = n >> 8;
}

/* writes a 32 bit integer onto the SD card */
static void filewrite_32(uint32_t n) {
  uint8_t _buf[4];
  escape32(n, _buf);
  pcapFile.write(_buf, 4);
}

/* writes a 16 bit integer onto the SD card */
static void filewrite_16(uint16_t n) {
  uint8_t _buf[2];
  escape16(n, _buf);
  pcapFile.write(_buf, 2);
}

/* writes a 32 bit integer to Serial */
static void serialwrite_32(uint32_t n) {
  uint8_t _buf[4];
  escape32(n, _buf);
  Serial.write(_buf, 4);
}

/* writes a 16 bit integer to Serial */
static void serialwrite_16(uint16_t n) {
  uint8_t _buf[2];
  escape16(n, _buf);
  Serial.write(_buf, 2);
}

/* write packet to file */
static void newPacketSD(uint32_t ts_sec, uint32_t ts_usec, uint32_t len, uint8_t *buf) {
  if (pcapFile) {
    uint32_t orig_len = len;
    uint32_t incl_len = len;
    filewrite_32(ts_sec);
    filewrite_32(ts_usec);
    filewrite_32(incl_len);
    filewrite_32(orig_len);
    pcapFile.write(buf, incl_len);
  }
}

/* write packet to Serial */
static void newPacketSerial(uint32_t ts_sec, uint32_t ts_usec, uint32_t len, uint8_t *buf) {
  uint32_t orig_len = len;
  uint32_t incl_len = len;
  uint32_t snaplen = 2500;
  if (incl_len > snaplen) incl_len = snaplen;
  serialwrite_32(ts_sec);
  serialwrite_32(ts_usec);
  serialwrite_32(incl_len);
  serialwrite_32(orig_len);
  Serial.write(buf, incl_len);
}

#endif // PCAP_WRITER_H
