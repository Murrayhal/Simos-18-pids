// sps_sniffer: receive-only CAN logger for a LilyGO T-2CAN.
//
// Uses the ESP32-S3's built-in CAN controller (TWAI), which LilyGO labels CAN2.
// The board never sends frames of its own. In the car it runs listen-only, so
// it doesn't even acknowledge frames and cannot affect anything.
//
// Output over USB serial, one line per frame:  <ms> <id> <dlc> <data bytes>
//   e.g.  123456 7E0 8 03 22 F1 90 55 55 55 55
// Lines starting with '#' are status messages.

#include <Arduino.h>
#include "driver/twai.h"

// TWAI pins as given by LilyGO: TX = GPIO7, RX = GPIO6. LilyGO's wiki once had
// these the other way round; if nothing ever shows up, swap them.
static const gpio_num_t CAN_TX_PIN = GPIO_NUM_7;
static const gpio_num_t CAN_RX_PIN = GPIO_NUM_6;

// false: listen-only, for the car, where the car's own modules acknowledge frames.
// true: for a bench test with only the SPS connected. A CAN sender keeps
// resending a frame until something acknowledges it, so on the bench this board
// has to. It still never sends frames of its own. Don't use true in the car.
static const bool BENCH_MODE = false;

void setup() {
  Serial.begin(115200);
  delay(2000);  // time for the PC to open the serial port

  twai_general_config_t general =
      TWAI_GENERAL_CONFIG_DEFAULT(CAN_TX_PIN, CAN_RX_PIN,
                                  BENCH_MODE ? TWAI_MODE_NORMAL : TWAI_MODE_LISTEN_ONLY);
  general.rx_queue_len = 256;
  twai_timing_config_t timing = TWAI_TIMING_CONFIG_500KBITS();  // VW/Audi diagnostic CAN
  twai_filter_config_t filter = TWAI_FILTER_CONFIG_ACCEPT_ALL();

  if (twai_driver_install(&general, &timing, &filter) != ESP_OK || twai_start() != ESP_OK) {
    Serial.println("# ERROR: could not start the CAN driver");
    for (;;) delay(1000);
  }
  Serial.println(BENCH_MODE ? "# sps_sniffer ready: 500 kbit/s, BENCH MODE (acknowledges frames)"
                            : "# sps_sniffer ready: 500 kbit/s, listen-only");
}

static void printFrame(const twai_message_t &m) {
  char line[80];
  int n = snprintf(line, sizeof line, "%lu %0*lX %u", (unsigned long)millis(),
                   m.extd ? 8 : 3, (unsigned long)m.identifier, (unsigned)m.data_length_code);
  if (m.rtr) {
    snprintf(line + n, sizeof line - n, " R");
  } else {
    for (int i = 0; i < m.data_length_code && i < 8; i++)
      n += snprintf(line + n, sizeof line - n, " %02X", m.data[i]);
  }
  Serial.println(line);
}

// Bus errors that keep climbing mean the wiring, the pins or the bit rate is wrong.
static void printStatusIfChanged() {
  static uint32_t lastCheck = 0, lastErrors = 0, lastMissed = 0;
  if (millis() - lastCheck < 1000) return;
  lastCheck = millis();
  twai_status_info_t s;
  if (twai_get_status_info(&s) != ESP_OK) return;
  if (s.bus_error_count != lastErrors || s.rx_missed_count != lastMissed) {
    Serial.printf("# bus_errors=%lu missed=%lu\n",
                  (unsigned long)s.bus_error_count, (unsigned long)s.rx_missed_count);
    lastErrors = s.bus_error_count;
    lastMissed = s.rx_missed_count;
  }
}

void loop() {
  twai_message_t m;
  if (twai_receive(&m, pdMS_TO_TICKS(50)) == ESP_OK) printFrame(m);
  printStatusIfChanged();
}
