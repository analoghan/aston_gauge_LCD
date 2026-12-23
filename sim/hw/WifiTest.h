// Gauge preview (sim/): stand-in for WifiTest.h (there is no radio in the preview).
#pragma once
#include <Arduino.h>

volatile bool wifi_redraw = false;
void wifi_test_sample(uint32_t, uint32_t, uint32_t, uint32_t) {}
void cmd_wifi(const char *, const char *, Print &out) { out.println("wifi: not available in the preview"); }
