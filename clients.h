/*
 * clients.h - SSH client + Telnet client procs (M5Cardputer only)
 *
 * Borrowed from the M5Cardputer examples, as shipped in
 * pr3y/bruce_old (clients.h), adapted to the n0xa process/menu system:
 *  - whole module is #if defined(CARDPUTER): text input needs the
 *    physical keyboard, Sticks have no way to type host/credentials;
 *  - bruce_wait_input() replaces waitForInput(): returns bool instead
 *    of ESP.restart() on the 3-minute timeout, and aborts on ','/'`'
 *    (the Cardputer "exit menu" keys nemo already uses);
 *  - stringTochar()'s single shared 14-byte static buffer (which made
 *    host and port overwrite each other) replaced by sshc_copy_str()
 *    writing into caller-provided buffers;
 *  - removed M5Cardputer.begin()/Serial.begin()/DISP.setRotation()
 *    re-init (nemo already booted the device) and DISP.clear();
 *  - WiFi connect now polls up to 10 s (original checked once after
 *    a fixed delay(2000) and reported failure mid-connection);
 *  - telnet_loop() rewritten from a blocking while(1) interactive
 *    loop to the nemo proc model: non-blocking recv via select(),
 *    line input echoed like the SSH proc, Next exits and closes.
 *
 * Dependencies (Cardputer CI matrix only, see compile.yml):
 * LibSSH-ESP32 (SSH) - telnet uses lwIP sockets from the core.
 * Original sequence kept: WiFi SSID/password -> (SSH host/port/user/
 * password | Telnet host/port) prompts on the Cardputer keyboard.
 */
#pragma once

#if defined(CARDPUTER)

#include "libssh_esp32.h"
#include <libssh/libssh.h>
#include <string.h>
#include <esp_wifi.h>
#include <esp_event.h>
#include <esp_system.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <lwip/sockets.h>
#include <arpa/inet.h>
#include <sys/time.h>
#include <sys/select.h>

// ---------- shared line input (Cardputer keyboard) ----------
static bool bruce_wait_input(String &input) {
  uint32_t startTime = millis();
  String currentInput = input;
  DISP.print(currentInput);

  while (true) {
    M5Cardputer.update();
    if (M5Cardputer.Keyboard.isChange()) {
      Keyboard_Class::KeysState status = M5Cardputer.Keyboard.keysState();

      // Abort with the same keys nemo uses for "exit to menu".
      if (M5Cardputer.Keyboard.isKeyPressed(',') ||
          M5Cardputer.Keyboard.isKeyPressed('`')) {
        input = currentInput;
        return false;
      }

      if (status.del && currentInput.length() > 0) {
        currentInput.remove(currentInput.length() - 1);
        DISP.setCursor(DISP.getCursorX() - 6, DISP.getCursorY());
        DISP.print(" ");
        DISP.setCursor(DISP.getCursorX() - 6, DISP.getCursorY());
      }

      for (auto i : status.word) {
        currentInput += i;
        DISP.print(i);
      }

      if (status.enter) {
        DISP.println();
        input = currentInput;
        return true;
      }
    }

    if (millis() - startTime > 180000) { // 3 minutes, as the original
      DISP.println("\nInput timeout.");
      input = currentInput;
      return false;
    }
  }
}

static bool sshc_copy_str(const String &s, char *out, size_t outsz) {
  if (outsz == 0) return false;
  strncpy(out, s.c_str(), outsz - 1);
  out[outsz - 1] = '\0';
  return true;
}

static bool sshc_wait_wifi(uint32_t timeout_ms) {
  uint32_t start = millis();
  while (WiFi.status() != WL_CONNECTED) {
    if (millis() - start > timeout_ms)
      return false;
    delay(250);
  }
  return true;
}

static bool sshc_prompt_wifi() {
  static String sshc_ssid = "";
  static String sshc_password = "";
  if (WiFi.status() == WL_CONNECTED)
    return true;
  DISP.print("WIFI SSID:\n");
  if (!bruce_wait_input(sshc_ssid)) return false;
  DISP.print("WIFI Password: \n");
  if (!bruce_wait_input(sshc_password)) return false;
  WiFi.mode(WIFI_STA);
  WiFi.begin(sshc_ssid.c_str(), sshc_password.c_str());
  if (!sshc_wait_wifi(10000)) {
    DISP.setTextColor(RED, BGCOLOR);
    DISP.print("FAILED TO CONNECT!");
    DISP.setTextColor(FGCOLOR, BGCOLOR);
    return false;
  }
  DISP.setTextColor(GREEN, BGCOLOR);
  DISP.println("WiFi Connected");
  DISP.setTextColor(FGCOLOR, BGCOLOR);
  return true;
}

// ---------- SSH client ----------
static String sshc_host = "";
static String sshc_user = "";
static String sshc_portstr = "";
static String sshc_ssh_password = "";
static ssh_session sshc_session = NULL;
static ssh_channel sshc_channel = NULL;
static bool sshc_ok = false;
static String sshc_commandBuffer = "> ";
static int sshc_cursorY = 0;

static void sshc_cleanup() {
  if (sshc_channel != NULL) {
    ssh_channel_close(sshc_channel);
    ssh_channel_free(sshc_channel);
    sshc_channel = NULL;
  }
  if (sshc_session != NULL) {
    ssh_disconnect(sshc_session);
    ssh_free(sshc_session);
    sshc_session = NULL;
  }
  sshc_ok = false;
}

static void sshc_exit_to_wifi_menu() {
  sshc_cleanup();
  rstOverride = false;
  isSwitching = true;
  current_proc = 12; // WiFi menu
  delay(100);
}

void ssh_setup() {
  rstOverride = true;
  sshc_ok = false;
  sshc_commandBuffer = "> ";

  DISP.fillScreen(BGCOLOR);
  DISP.setCursor(0, 0);
  DISP.setTextSize(TINY_TEXT);
  Serial.println("Starting SSH Setup");

  if (!sshc_prompt_wifi()) {
    DISP.println("\nNext: Exit");
    return;
  }
  delay(500);

  DISP.fillScreen(BGCOLOR);
  DISP.setCursor(0, 0);
  DISP.print("SSH Host: \n");
  if (!bruce_wait_input(sshc_host)) { DISP.println("Next: Exit"); return; }
  DISP.print("SSH Port: \n");
  if (!bruce_wait_input(sshc_portstr)) { DISP.println("Next: Exit"); return; }
  uint16_t sshc_port = (uint16_t)atoi(sshc_portstr.c_str());
  DISP.print("\nSSH Username: ");
  if (!bruce_wait_input(sshc_user)) { DISP.println("Next: Exit"); return; }
  DISP.print("\nSSH Password: ");
  if (!bruce_wait_input(sshc_ssh_password)) { DISP.println("Next: Exit"); return; }

  sshc_session = ssh_new();
  if (sshc_session == NULL) {
    DISP.setTextColor(RED, BGCOLOR);
    DISP.println("SSH Session creation failed.");
    DISP.setTextColor(FGCOLOR, BGCOLOR);
    DISP.println("Next: Exit");
    return;
  }

  ssh_options_set(sshc_session, SSH_OPTIONS_HOST, sshc_host.c_str());
  ssh_options_set(sshc_session, SSH_OPTIONS_PORT, &sshc_port);
  ssh_options_set(sshc_session, SSH_OPTIONS_USER, sshc_user.c_str());

  if (ssh_connect(sshc_session) != SSH_OK) {
    DISP.setTextColor(RED, BGCOLOR);
    DISP.println("SSH Connect error.");
    DISP.setTextColor(FGCOLOR, BGCOLOR);
    ssh_free(sshc_session);
    sshc_session = NULL;
    DISP.println("Next: Exit");
    return;
  }

  if (ssh_userauth_password(sshc_session, NULL, sshc_ssh_password.c_str()) != SSH_AUTH_SUCCESS) {
    DISP.setTextColor(RED, BGCOLOR);
    DISP.println("SSH Authentication error.");
    DISP.setTextColor(FGCOLOR, BGCOLOR);
    ssh_disconnect(sshc_session);
    ssh_free(sshc_session);
    sshc_session = NULL;
    DISP.println("Next: Exit");
    return;
  }

  sshc_channel = ssh_channel_new(sshc_session);
  if (sshc_channel == NULL || ssh_channel_open_session(sshc_channel) != SSH_OK) {
    DISP.setTextColor(RED, BGCOLOR);
    DISP.println("SSH Channel open error.");
    DISP.setTextColor(FGCOLOR, BGCOLOR);
    sshc_cleanup();
    DISP.println("Next: Exit");
    return;
  }

  if (ssh_channel_request_pty(sshc_channel) != SSH_OK) {
    DISP.setTextColor(RED, BGCOLOR);
    DISP.println("SSH PTY request error.");
    DISP.setTextColor(FGCOLOR, BGCOLOR);
    sshc_cleanup();
    DISP.println("Next: Exit");
    return;
  }

  if (ssh_channel_request_shell(sshc_channel) != SSH_OK) {
    DISP.setTextColor(RED, BGCOLOR);
    DISP.println("SSH Shell request error.");
    DISP.setTextColor(FGCOLOR, BGCOLOR);
    sshc_cleanup();
    DISP.println("Next: Exit");
    return;
  }

  Serial.println("SSH setup completed.");
  DISP.setTextColor(GREEN, BGCOLOR);
  DISP.println("SSH Connected!");
  DISP.setTextColor(FGCOLOR, BGCOLOR);
  delay(1000);

  DISP.fillScreen(BGCOLOR);
  DISP.setCursor(0, 0);
  sshc_cursorY = DISP.getCursorY();
  sshc_ok = true;
}

void ssh_loop() {
  if (check_next_press()) {
    sshc_exit_to_wifi_menu();
    return;
  }
  if (!sshc_ok)
    return;

  if (M5Cardputer.Keyboard.isChange() && M5Cardputer.Keyboard.isPressed()) {
    Keyboard_Class::KeysState status = M5Cardputer.Keyboard.keysState();

    for (auto i : status.word) {
      sshc_commandBuffer += i;
      DISP.print(i);
      sshc_cursorY = DISP.getCursorY();
    }

    if (status.del && sshc_commandBuffer.length() > 2) {
      sshc_commandBuffer.remove(sshc_commandBuffer.length() - 1);
      DISP.setCursor(DISP.getCursorX() - 6, DISP.getCursorY());
      DISP.print(" ");
      DISP.setCursor(DISP.getCursorX() - 6, DISP.getCursorY());
      sshc_cursorY = DISP.getCursorY();
    }

    if (status.enter) {
      sshc_commandBuffer.trim();
      String message = sshc_commandBuffer.substring(2);
      ssh_channel_write(sshc_channel, message.c_str(), message.length());
      ssh_channel_write(sshc_channel, "\r", 1);
      sshc_commandBuffer = "> ";
      DISP.print('\n');
      sshc_cursorY = DISP.getCursorY();
    }
  }

  if (sshc_cursorY > DISP.height() - 32) {
    DISP.scroll(0, -32);
    sshc_cursorY -= 32;
    DISP.setCursor(DISP.getCursorX(), sshc_cursorY);
  }

  char buffer[128];
  int nbytes = ssh_channel_read_nonblocking(sshc_channel, buffer, sizeof(buffer), 0);
  bool isAnsiSequence = false;

  if (nbytes > 0) {
    for (int i = 0; i < nbytes; ++i) {
      char c = buffer[i];
      if (c == '\033') {
        isAnsiSequence = true;
      } else if (isAnsiSequence) {
        if (isalpha((unsigned char)c)) {
          isAnsiSequence = false;
        }
      } else if (c != '\r') {
        DISP.write(c);
        sshc_cursorY = DISP.getCursorY();
      }
    }
  }

  if (nbytes < 0 || ssh_channel_is_closed(sshc_channel)) {
    sshc_cleanup();
    DISP.println("\nSSH session closed.\nNext: Exit");
    DISP.setTextColor(FGCOLOR, BGCOLOR);
  }
}

// ---------- Telnet client ----------
static char telc_host_ip[64] = "";
static int telc_port = 23;
static int telc_sock = -1;
static String telc_line = "";
static uint32_t telc_last_try = 0;

static void telc_close_sock() {
  if (telc_sock >= 0) {
    close(telc_sock);
    telc_sock = -1;
  }
}

static void telc_exit_to_wifi_menu() {
  telc_close_sock();
  rstOverride = false;
  isSwitching = true;
  current_proc = 12; // WiFi menu
  delay(100);
}

void telnet_setup() {
  rstOverride = true;
  telc_close_sock();
  telc_line = "";

  DISP.fillScreen(BGCOLOR);
  DISP.setCursor(0, 0);
  DISP.setTextSize(SMALL_TEXT);
  Serial.println("Starting Telnet Setup");

  if (!sshc_prompt_wifi()) {
    DISP.println("\nNext: Exit");
    return;
  }

  DISP.fillScreen(BGCOLOR);
  DISP.setCursor(0, 0);
  String telc_host_str = "", telc_port_str = "";
  DISP.print("TELNET Host: \n");
  if (!bruce_wait_input(telc_host_str)) { DISP.println("Next: Exit"); return; }
  sshc_copy_str(telc_host_str, telc_host_ip, sizeof(telc_host_ip));

  DISP.print("TELNET Port: \n");
  if (!bruce_wait_input(telc_port_str)) { DISP.println("Next: Exit"); return; }
  telc_port = atoi(telc_port_str.c_str());
  if (telc_port <= 0) telc_port = 23;

  DISP.setTextColor(GREEN, BGCOLOR);
  DISP.println("Ready. Next: Exit");
  DISP.setTextColor(FGCOLOR, BGCOLOR);
  telc_last_try = 0;
}

void telnet_loop() {
  if (check_next_press()) {
    telc_exit_to_wifi_menu();
    return;
  }

  if (telc_sock < 0) {
    if (millis() - telc_last_try < 2000)
      return;
    telc_last_try = millis();

    struct sockaddr_in dest_addr;
    dest_addr.sin_addr.s_addr = inet_addr(telc_host_ip);
    dest_addr.sin_family = AF_INET;
    dest_addr.sin_port = htons(telc_port);

    telc_sock = socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
    if (telc_sock < 0) {
      Serial.println("Unable to create socket");
      DISP.setTextColor(RED, BGCOLOR);
      DISP.println("Unable to create socket");
      DISP.setTextColor(FGCOLOR, BGCOLOR);
      return;
    }
    if (connect(telc_sock, (struct sockaddr *)&dest_addr, sizeof(dest_addr)) != 0) {
      Serial.println("Socket connection failed");
      DISP.setTextColor(RED, BGCOLOR);
      DISP.println("Socket connection failed");
      DISP.setTextColor(FGCOLOR, BGCOLOR);
      telc_close_sock();
      return;
    }

    Serial.println("Connected to TELNET server");
    DISP.fillScreen(BGCOLOR);
    DISP.setCursor(0, 0);
    DISP.setTextColor(GREEN, BGCOLOR);
    DISP.println("Connected to TELNET server");
    DISP.setTextColor(FGCOLOR, BGCOLOR);
    DISP.print("> ");
    telc_line = "";
    return;
  }

  // keyboard -> line buffer with echo (same pattern as the SSH proc)
  M5Cardputer.update();
  if (M5Cardputer.Keyboard.isChange() && M5Cardputer.Keyboard.isPressed()) {
    Keyboard_Class::KeysState status = M5Cardputer.Keyboard.keysState();

    for (auto i : status.word) {
      telc_line += i;
      DISP.print(i);
    }
    if (status.del && telc_line.length() > 0) {
      telc_line.remove(telc_line.length() - 1);
      DISP.setCursor(DISP.getCursorX() - 6, DISP.getCursorY());
      DISP.print(" ");
      DISP.setCursor(DISP.getCursorX() - 6, DISP.getCursorY());
    }
    if (status.enter) {
      String out = telc_line + "\r\n";
      send(telc_sock, out.c_str(), out.length(), 0);
      DISP.println();
      DISP.print("> ");
      telc_line = "";
    }
  }

  // server -> screen, without blocking the proc loop
  fd_set rfds;
  FD_ZERO(&rfds);
  FD_SET(telc_sock, &rfds);
  struct timeval tv;
  tv.tv_sec = 0;
  tv.tv_usec = 100000; // 100 ms
  int ready = select(telc_sock + 1, &rfds, NULL, NULL, &tv);
  if (ready > 0) {
    char buffer[128];
    int len = recv(telc_sock, buffer, sizeof(buffer) - 1, 0);
    if (len > 0) {
      buffer[len] = '\0';
      DISP.setTextColor(WHITE, BGCOLOR);
      Serial.printf("Received from server %s\n", buffer);
      DISP.printf("%s\n", buffer);
      DISP.print("> ");
      DISP.print(telc_line.c_str());
      DISP.setTextColor(FGCOLOR, BGCOLOR);
    } else {
      DISP.println("\nServer closed connection.\nNext: Exit");
      telc_close_sock();
    }
  }
}

#endif // CARDPUTER
