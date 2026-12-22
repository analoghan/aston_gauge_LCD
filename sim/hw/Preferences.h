// Gauge preview (sim/): NVS (Preferences) kept in memory. The page saves and restores it across restarts of
// the preview (sim_prefs_dump / sim_prefs_load in sim.cpp), so the odometer, screen and settings survive.
#pragma once
#include <stdint.h>
#include <stddef.h>

class Preferences {
public:
  bool begin(const char *ns, bool readOnly = false);
  void end(void) {}
  uint32_t getUInt(const char *key, uint32_t def = 0);
  size_t putUInt(const char *key, uint32_t v);
  uint8_t getUChar(const char *key, uint8_t def = 0);
  size_t putUChar(const char *key, uint8_t v);
  float getFloat(const char *key, float def = 0);
  size_t putFloat(const char *key, float v);
  size_t getString(const char *key, char *buf, size_t maxLen);
  size_t putString(const char *key, const char *v);
  bool remove(const char *key);
private:
  char ns_[16] = "";
};
