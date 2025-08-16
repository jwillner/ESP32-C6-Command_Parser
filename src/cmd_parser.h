#pragma once
#include <Arduino.h>

// Initialisiert den Parser und bindet den IO-Stream (meist Serial) an.
void cmd_init(Stream& io);

// Optionaler Start-Banner/Help-Hinweis
void cmd_print_banner();

// Gibt den Eingabe-Prompt aus ("> ")
void cmd_print_prompt();

// Ein einzelnes empfangenes Zeichen verarbeiten (Echo, Backspace, Zeilenende, OK, Dispatch)
void cmd_rx(char c);