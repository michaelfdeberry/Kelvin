#pragma once

#include <Wire.h>

// Minimal GT911 capacitive touch reader over Arduino's Wire (ESP32_Display_Panel's touch path uses the legacy
// ESP-IDF I2C driver, which can't coexist with Wire on arduino-esp32 3.3.x).
class Gt911Touch
{
public:
  // Returns false if the controller doesn't ACK (wrong address, not out of reset, bus problem).
  // `interruptPin` is the controller's INT line, needed only to latch the wake write in exitSleep().
  bool begin(TwoWire &wire, uint8_t address = 0x5D, int8_t interruptPin = -1);

  // Returns true while a finger is down; x/y are only written when it is.
  bool read(int16_t &x, int16_t &y);
  bool readInterruptLevel(bool &activeHigh);

  // Low-power mode for the window while the ESP32 sleeps: normal running mode costs several mA, which
  // dominates this device's idle budget. The controller still produces its wake interrupt from sleep
  // mode, so touch wake keeps working. Matches ESP-IDF's gt911 driver (0x8040 = 0x05 to sleep, 0x00 to
  // wake; the INT pin must be pulsed low-then-released for the wake write to be latched).
  bool enterSleep();
  bool exitSleep();

private:
  static const uint16_t STATUS_REGISTER = 0x814E;
  static const uint16_t FIRST_POINT_REGISTER = 0x814F;
  static const uint16_t POWER_MODE_REGISTER = 0x8040;

  TwoWire *bus = nullptr;
  uint8_t address = 0x5D;
  int8_t intPin = -1;
  bool pressed = false;
  int16_t lastX = 0;
  int16_t lastY = 0;

  bool readRegister(uint16_t reg, uint8_t *buffer, size_t length);
  bool writeRegister(uint16_t reg, uint8_t value);
};
