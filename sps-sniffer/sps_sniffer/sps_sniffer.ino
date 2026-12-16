// sps_sniffer: receive-only CAN logger for a LilyGO T-2CAN.
//
// Uses the ESP32-S3's built-in CAN controller (TWAI), which LilyGO labels CAN2.
// The board never sends frames of its own. In the car it runs listen-only, so
// it doesn't even acknowledge frames and cannot affect anything.
//
// Two ways to read it:
//   Phone:  join the Wi-Fi network below and open http://192.168.4.1 for a
//           live decoded view, notes and a log download.
//   Laptop: USB serial at 115200 baud, recorded with sps_log.py capture.
//
// Log format, one line per frame:  <ms> <id> <dlc> <data bytes>
//   e.g.  123456 7E0 8 03 22 F1 90 55 55 55 55
// Lines starting with '#' are status messages and notes.

#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include "driver/twai.h"
#include "page.h"

// TWAI pins as given by LilyGO: TX = GPIO7, RX = GPIO6. LilyGO's wiki once had
// these the other way round; if nothing ever shows up, swap them.
static const gpio_num_t CAN_TX_PIN = GPIO_NUM_7;
static const gpio_num_t CAN_RX_PIN = GPIO_NUM_6;

// false: listen-only, for the car, where the car's own modules acknowledge frames.
// true: for a bench test with only the SPS connected. A CAN sender keeps
// resending a frame until something acknowledges it, so on the bench this board
// has to. It still never sends frames of its own. Don't use true in the car.
static const bool BENCH_MODE = false;

// The board's own Wi-Fi network. Change the password (at least 8 characters).
static const char *WIFI_NAME = "sps-sniffer";
static const char *WIFI_PASSWORD = "change-me-123";

// The log kept in memory for the phone, as text lines. When it is full,
// recording to it stops until "New run"; USB serial output carries on.
static char logText[96 * 1024];
static uint32_t lineStart[3000];
static uint32_t logUsed = 0, lineCount = 0, runNumber = 1;
static bool logFull = false;

static WebServer server(80);

static void addLine(const char *line) {
  Serial.println(line);
  size_t len = strlen(line);
  if (lineCount >= sizeof lineStart / sizeof lineStart[0] || logUsed + len + 1 > sizeof logText) {
    logFull = true;
    return;
  }
  lineStart[lineCount++] = logUsed;
  memcpy(logText + logUsed, line, len);
  logUsed += len;
  logText[logUsed++] = '\n';
}

static void logFrame(const twai_message_t &m) {
  char line[80];
  int n = snprintf(line, sizeof line, "%lu %0*lX %u", (unsigned long)millis(),
                   m.extd ? 8 : 3, (unsigned long)m.identifier, (unsigned)m.data_length_code);
  if (m.rtr) {
    snprintf(line + n, sizeof line - n, " R");
  } else {
    for (int i = 0; i < m.data_length_code && i < 8; i++)
      n += snprintf(line + n, sizeof line - n, " %02X", m.data[i]);
  }
  addLine(line);
}

// Bus errors that keep climbing mean the wiring, the pins or the bit rate is wrong.
static void logStatusIfChanged() {
  static uint32_t lastCheck = 0, lastErrors = 0, lastMissed = 0;
  if (millis() - lastCheck < 1000) return;
  lastCheck = millis();
  twai_status_info_t s;
  if (twai_get_status_info(&s) != ESP_OK) return;
  if (s.bus_error_count != lastErrors || s.rx_missed_count != lastMissed) {
    char line[64];
    snprintf(line, sizeof line, "# bus_errors=%lu missed=%lu",
             (unsigned long)s.bus_error_count, (unsigned long)s.rx_missed_count);
    addLine(line);
    lastErrors = s.bus_error_count;
    lastMissed = s.rx_missed_count;
  }
}

// GET /lines?run=R&from=N
// First line: "<run> <next N to ask for> <1 if memory is full>", then log lines.
// If R is not the current run, lines are sent from the start of the current run.
static void handleLines() {
  uint32_t from = server.arg("from").toInt();
  if ((uint32_t)server.arg("run").toInt() != runNumber || from > lineCount) from = 0;
  uint32_t to = min(lineCount, from + 400);
  uint32_t a = from < lineCount ? lineStart[from] : logUsed;
  uint32_t b = to < lineCount ? lineStart[to] : logUsed;
  char head[48];
  snprintf(head, sizeof head, "%lu %lu %d\n", (unsigned long)runNumber, (unsigned long)to, logFull);
  server.setContentLength(strlen(head) + (b - a));
  server.send(200, "text/plain", head);
  if (b > a) server.sendContent(logText + a, b - a);
}

// GET /log: the whole run as a file, in the format sps_log.py decodes.
static void handleLog() {
  char disposition[64];
  snprintf(disposition, sizeof disposition, "attachment; filename=\"sps-run%lu.log\"",
           (unsigned long)runNumber);
  server.sendHeader("Content-Disposition", disposition);
  server.setContentLength(logUsed);
  server.send(200, "text/plain", "");
  if (logUsed) server.sendContent(logText, logUsed);
}

// POST /note with text=...: adds "# note <ms> <text>" to the log.
static void handleNote() {
  String text = server.arg("text");
  text.replace("\r", " ");
  text.replace("\n", " ");
  if (text.length() > 60) text = text.substring(0, 60);
  char line[96];
  snprintf(line, sizeof line, "# note %lu %s", (unsigned long)millis(), text.c_str());
  addLine(line);
  server.send(200, "text/plain", "ok");
}

// POST /new-run: clears the log.
static void handleNewRun() {
  logUsed = lineCount = 0;
  logFull = false;
  runNumber++;
  char line[32];
  snprintf(line, sizeof line, "# run %lu", (unsigned long)runNumber);
  addLine(line);
  server.send(200, "text/plain", "ok");
}

void setup() {
  Serial.begin(115200);
  delay(2000);  // time for a laptop to open the serial port

  twai_general_config_t general =
      TWAI_GENERAL_CONFIG_DEFAULT(CAN_TX_PIN, CAN_RX_PIN,
                                  BENCH_MODE ? TWAI_MODE_NORMAL : TWAI_MODE_LISTEN_ONLY);
  general.rx_queue_len = 256;
  twai_timing_config_t timing = TWAI_TIMING_CONFIG_500KBITS();  // VW/Audi diagnostic CAN
  twai_filter_config_t filter = TWAI_FILTER_CONFIG_ACCEPT_ALL();
  if (twai_driver_install(&general, &timing, &filter) != ESP_OK || twai_start() != ESP_OK) {
    addLine("# ERROR: could not start the CAN driver");
  } else {
    addLine(BENCH_MODE ? "# sps_sniffer ready: 500 kbit/s, BENCH MODE (acknowledges frames)"
                       : "# sps_sniffer ready: 500 kbit/s, listen-only");
  }

  WiFi.mode(WIFI_AP);
  WiFi.softAP(WIFI_NAME, WIFI_PASSWORD);
  server.on("/", HTTP_GET, [] { server.send(200, "text/html", PAGE); });
  server.on("/lines", HTTP_GET, handleLines);
  server.on("/log", HTTP_GET, handleLog);
  server.on("/note", HTTP_POST, handleNote);
  server.on("/new-run", HTTP_POST, handleNewRun);
  server.begin();
}

void loop() {
  twai_message_t m;
  while (twai_receive(&m, 0) == ESP_OK) logFrame(m);  // the driver queues up to 256 frames
  logStatusIfChanged();
  server.handleClient();
  delay(1);
}
