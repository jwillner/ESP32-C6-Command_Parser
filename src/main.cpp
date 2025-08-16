#include <Arduino.h>
#include "cmd_parser.h"

void setup() {
  Serial.begin(115200);
  delay(200);

  cmd_init(Serial);            // IO anbinden
  cmd_print_banner();          // Starttext
  cmd_print_prompt();          // "> "
}

void loop() {
  while (Serial.available() > 0) {
    char c = (char)Serial.read();
    cmd_rx(c);                 // gesamte Parser-/Echo-/OK-/Dispatch-Logik
  }
}
