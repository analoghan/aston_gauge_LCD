// Gauge preview (sim/): the parts of the Arduino-ESP32 core the sketch uses.
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <math.h>
#include "freertos/FreeRTOS.h"
#include "esp_heap_caps.h"

uint32_t millis(void);
uint32_t micros(void);
void delay(uint32_t ms);

class Print {
public:
  virtual ~Print() {}
  virtual size_t write(uint8_t c) = 0;
  virtual size_t write(const uint8_t *b, size_t n) { for (size_t i = 0; i < n; i++) write(b[i]); return n; }
  size_t print(const char *s) { return write((const uint8_t *)s, strlen(s)); }
  size_t print(char c) { return write((uint8_t)c); }
  size_t print(int v) { char b[16]; snprintf(b, sizeof b, "%d", v); return print(b); }
  size_t print(unsigned v) { char b[16]; snprintf(b, sizeof b, "%u", v); return print(b); }
  size_t print(long v) { char b[24]; snprintf(b, sizeof b, "%ld", v); return print(b); }
  size_t print(unsigned long v) { char b[24]; snprintf(b, sizeof b, "%lu", v); return print(b); }
  size_t print(double v, int d = 2) { char b[32]; snprintf(b, sizeof b, "%.*f", d, v); return print(b); }
  size_t println() { return print("\r\n"); }
  template <typename T> size_t println(T v) { size_t n = print(v); return n + println(); }
  size_t printf(const char *fmt, ...) __attribute__((format(printf, 2, 3))) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    if (n < 0) return 0;
    if ((size_t)n >= sizeof buf) n = sizeof buf - 1;
    return write((const uint8_t *)buf, (size_t)n);
  }
};

// USB serial: output goes to the preview's console, input comes from it (sim.cpp)
class HardwareSerial : public Print {
public:
  void begin(unsigned long) {}
  int available(void);
  int read(void);
  size_t write(uint8_t c) override;
  using Print::write;
};
extern HardwareSerial Serial;

struct EspClass { void restart(void); };
extern EspClass ESP;
void enableLoopWDT(void);

typedef int esp_reset_reason_t;
enum { ESP_RST_POWERON = 1, ESP_RST_SW = 3, ESP_RST_PANIC, ESP_RST_INT_WDT, ESP_RST_TASK_WDT, ESP_RST_WDT, ESP_RST_BROWNOUT = 9 };
#define RTC_NOINIT_ATTR                      // no memory survives the preview's restart: as after a power-off
esp_reset_reason_t esp_reset_reason(void);

typedef int esp_err_t;
#define ESP_OK          0
#define ESP_FAIL        -1
#define ESP_ERR_TIMEOUT 0x107
const char *esp_err_to_name(esp_err_t e);
