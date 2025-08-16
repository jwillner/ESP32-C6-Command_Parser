#include "cmd_parser.h"
#include <ctype.h>
#include <string.h>

// =================== Konfiguration ===================
#ifndef PARSER_MAX_LINE
#define PARSER_MAX_LINE 256
#endif

// =================== IO-Backend ======================
static Stream* g_io = nullptr;

static void io_print(const __FlashStringHelper* s) { if (g_io) g_io->print(s); }
static void io_print(const char* s)                 { if (g_io) g_io->print(s); }
static void io_write(char c)                        { if (g_io) g_io->write(c); }
static void io_println(const __FlashStringHelper* s){ if (g_io) g_io->println(s); }
static void io_println(const char* s)               { if (g_io) g_io->println(s); }

// =================== Utils ===========================
static void trim(char *s){
  char *p = s;
  while (*p && isspace((unsigned char)*p)) p++;
  if (p != s) memmove(s, p, strlen(p) + 1);
  size_t n = strlen(s);
  while (n > 0 && isspace((unsigned char)s[n - 1])) s[--n] = '\0';
}
static void to_lower_inplace(char *s){ for (; *s; ++s) *s = (char)tolower((unsigned char)*s); }
static bool is_dec_str(const char* s){ if (*s=='\0') return false; while(*s){ if(!isdigit((unsigned char)*s)) return false; ++s; } return true; }
static bool is_hex_digit(char c){ return (c>='0'&&c<='9')||(c>='a'&&c<='f')||(c>='A'&&c<='F'); }
static bool is_hex_like(const char* s){
  if (*s=='\0') return false;
  if (s[0]=='0' && (s[1]=='x'||s[1]=='X')) s+=2;
  if (*s=='\0') return false;
  while(*s){ if(!is_hex_digit(*s)) return false; ++s; }
  return true;
}

// =================== 32‑Bit Dataparser ===================
// akzeptiert dezimal 0..4294967295 oder hex 0x.. / .. bis 8 Hex-Zeichen
// Ergebnis: Big‑Endian, Länge 1..4 Byte passend zum Wert
static bool parse_u32(const char* s, uint8_t* out, size_t* plen){
  if (!s || *s=='\0'){ *plen = 0; return true; }

  uint64_t v = 0;
  if (is_dec_str(s)) {
    v = strtoull(s, nullptr, 10);
  } else if (is_hex_like(s)) {
    const char* p = s;
    if (p[0]=='0' && (p[1]=='x'||p[1]=='X')) p += 2;
    char buf[10]; size_t k=0;
    while (*p && k<sizeof(buf)-1) buf[k++] = *p++;
    buf[k] = '\0';
    if (k % 2) { memmove(buf+1, buf, k+1); buf[0]='0'; k++; }  // odd -> left pad
    if (k > 8) return false;
    v = strtoull(buf, nullptr, 16);
  } else {
    return false;
  }

  if (v > 0xFFFFFFFFULL) return false;

  if (v <= 0xFF) {
    out[0] = (uint8_t)v; *plen = 1;
  } else if (v <= 0xFFFF) {
    out[0] = (uint8_t)(v >> 8);
    out[1] = (uint8_t)v; *plen = 2;
  } else if (v <= 0xFFFFFF) {
    out[0] = (uint8_t)(v >> 16);
    out[1] = (uint8_t)(v >> 8);
    out[2] = (uint8_t)v; *plen = 3;
  } else {
    out[0] = (uint8_t)(v >> 24);
    out[1] = (uint8_t)(v >> 16);
    out[2] = (uint8_t)(v >> 8);
    out[3] = (uint8_t)v; *plen = 4;
  }
  return true;
}

// =================== Devices & Dispatch =================
typedef void (*device_handler_fn)(const char *function, const uint8_t *data, size_t len);

// Beispiel-Devices
static void device_led(const char *function, const uint8_t *data, size_t len){
  if (strcmp(function,"on")==0){
    io_println(F("[LED] -> ON"));
  } else if (strcmp(function,"off")==0){
    io_println(F("[LED] -> OFF"));
  } else if (strcmp(function,"set")==0){
    if (len < 1) { io_println(F("[LED] set: min 1 Byte erwartet")); return; }
    uint32_t val = 0;
    for (size_t i=0;i<len;i++) val = (val<<8) | data[i];
    io_print(F("[LED] -> set brightness = ")); io_println(String(val).c_str());
  } else {
    io_print(F("[LED] Unbekannte Funktion: ")); io_println(function);
  }
}

static void device_motor(const char *function, const uint8_t *data, size_t len){
  if (strcmp(function,"speed")==0){
    if (len < 2) { io_println(F("[MOTOR] speed: min 2 Bytes erwartet")); return; }
    uint32_t rpm = 0;
    for (size_t i=0;i<len;i++) rpm = (rpm<<8) | data[i];
    io_print(F("[MOTOR] -> set speed = ")); io_print(String(rpm).c_str()); io_println(F(" rpm"));
  } else if (strcmp(function,"stop")==0){
    io_println(F("[MOTOR] -> STOP"));
  } else {
    io_print(F("[MOTOR] Unbekannte Funktion: ")); io_println(function);
  }
}

typedef struct { const char* name; device_handler_fn handler; } device_entry_t;
static const device_entry_t DEVICE_TABLE[] = {
  { "led",   device_led   },
  { "motor", device_motor },
};
static const size_t DEVICE_COUNT = sizeof(DEVICE_TABLE)/sizeof(DEVICE_TABLE[0]);

static device_handler_fn lookup_ci(const char* n){
  for (size_t i=0;i<DEVICE_COUNT;i++)
    if (strcmp(DEVICE_TABLE[i].name,n)==0) return DEVICE_TABLE[i].handler;
  return nullptr;
}

// =================== Parser ============================
struct ParsedCmd { bool valid; device_handler_fn h; const char* fn; uint8_t payload[4]; size_t plen; };

static void split3(char* s, char** dev, char** fn, char** data){
  *dev=s; while(**dev && isspace((unsigned char)**dev))(*dev)++;
  char* p=*dev; while(*p && !isspace((unsigned char)*p)) p++; if(*p){ *p='\0'; p++; }
  while(*p && isspace((unsigned char)*p)) p++; *fn=p;
  while(*p && !isspace((unsigned char)*p)) p++; if(*p){ *p='\0'; p++; }
  while(*p && isspace((unsigned char)*p)) p++; *data=p;
}

static ParsedCmd parse_validate(char* line){
  ParsedCmd pc{false,nullptr,nullptr,{0},0};
  trim(line); if (line[0]=='\0') return pc;
  if (strcasecmp(line,"help")==0) return pc; // handled separat

  char *dev,*fn,*data; split3(line,&dev,&fn,&data);
  if (dev[0]=='\0' || fn[0]=='\0'){
    io_println(F("[PARSE] Fehler. Erwartet: device function [data]"));
    return pc;
  }

  to_lower_inplace(dev); to_lower_inplace(fn);
  device_handler_fn h = lookup_ci(dev);
  if (!h){ io_print(F("[DISPATCH] Unbekanntes device: ")); io_println(dev); return pc; }

  size_t plen = sizeof(pc.payload);
  if (!parse_u32(data, pc.payload, &plen)){
    io_println(F("[PARSE] Ungültige Daten (dez 0..4294967295 / hex 0..FFFFFFFF)"));
    return pc;
  }

  pc.valid = true; pc.h = h; pc.fn = fn; pc.plen = plen;
  return pc;
}

// =================== Line-Editor =======================
static char lineBuf[PARSER_MAX_LINE]; static size_t lineIdx = 0;
static void reset_line(){ lineIdx=0; lineBuf[0]='\0'; }

// =================== Öffentliche API ===================
void cmd_init(Stream& io) { g_io = &io; }

void cmd_print_banner() {
  io_println(F("Serial Command Parser ready (32-bit Data)"));
  io_println(F("Format: device function [data] (Leerzeichen)"));
  io_println(F("Data: dez 0..4294967295  |  hex 0x00000000..0xFFFFFFFF (auch z.B. 8f)"));
  io_println(F("help -> Befehlübersicht"));
}

void cmd_print_prompt() { io_print(F("> ")); }

void cmd_rx(char c){
  if (!g_io) return;
  uint8_t uc = (uint8_t)c;

  // Backspace/Delete
  if (uc == 0x08 || uc == 0x7F) {
    if (lineIdx > 0) {
      lineIdx--;
      // falls Terminal BS/DEL nicht selbst handled:
      io_write('\b'); io_write(' '); io_write('\b');
    }
    return;
  }

  if (c == '\r') return;

  if (c == '\n') {
    lineBuf[lineIdx] = '\0';
    if (lineIdx > 0) {
      if (strcasecmp(lineBuf,"help")==0) {
        // Help ausgeben (kein ok)
        io_println("");
        io_println(F("Befehle:"));
        io_println(F("  led on"));
        io_println(F("  led off"));
        io_println(F("  led set <0..255|0x00..0xFF>"));
        io_println(F("  motor speed <0..4294967295|0x00000000..0xFFFFFFFF>"));
        io_println(F("  motor stop"));
      } else {
        ParsedCmd pc = parse_validate(lineBuf);
        if (pc.valid) {
          io_print("\r\nok\r\n");  // nur einmal, vor Ausführung
          pc.h(pc.fn, pc.payload, pc.plen);
        }
      }
    }
    reset_line();
    cmd_print_prompt();
    return;
  }

  // Steuerzeichen nicht echoen
  if (uc < 0x20 || uc == 0x7F) return;

  // Normale Zeichen in Puffer + echo
  if (lineIdx < sizeof(lineBuf) - 1) {
    lineBuf[lineIdx++] = c;
    io_write(c);
  } else {
    reset_line();
    io_println(F("\n[PARSE] Zeile zu lang, verworfen."));
    cmd_print_prompt();
  }
}