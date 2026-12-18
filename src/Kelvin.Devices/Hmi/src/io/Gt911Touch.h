#pragma once

#include <Wire.h>

// Minimal GT911 capacitive touch reader over Arduino's Wire (ESP32_Display_Panel's touch path uses the legacy
// ESP-IDF I2C driver, which can't coexist with Wire on arduino-esp32 3.3.x).
class Gt911Touch
{
public:
  // Returns false if the controller doesn't ACK (wrong address, not out of reset, bus problem).
  // `interruptPin` is recorded for callers that already know the line; this driver never drives it, because
  // entering and leaving Gesture mode goes through the reset line instead of an INT stroke.
  bool begin(TwoWire &wire, uint8_t address = 0x5D, int8_t interruptPin = -1);

  // Returns true while a finger is down; x/y are only written when it is.
  bool read(int16_t &x, int16_t &y);
  bool readInterruptLevel(bool &activeHigh);

  // Low-power idle for the window while the ESP32 sleeps, using Gesture mode (0x8040 = 0x08) rather than
  // Sleep mode (0x05). In Sleep mode the programming guide states the chip "can be awakened only by pressing
  // Power key (or Home key)", and this board has neither, so a finger could not wake the panel. In Gesture
  // mode a swipe or double-tap drives INT high for at least 250us, which is what an EXT0 wake needs.
  //
  // The guide requires a hardware reset before switching modes ("reset is required before sending command"),
  // so the caller resets the chip first - it owns the reset line through the panel's IO expander - and then
  // configures and enters.
  bool configureGesture();
  bool enterGestureMode();

  // Reads and clears the gesture register (0x814B). Returns false if the read failed or nothing is recorded,
  // which is how the caller tells a real swipe from a spurious INT.
  bool readGesture(uint8_t &gesture);

private:
  static const uint16_t STATUS_REGISTER = 0x814E;
  static const uint16_t FIRST_POINT_REGISTER = 0x814F;
  static const uint16_t GESTURE_REGISTER = 0x814B;
  static const uint16_t POWER_MODE_REGISTER = 0x8040;
  static const uint16_t COMMAND_CHECK_REGISTER = 0x8046;
  static const uint16_t CONFIG_FIRST_REGISTER = 0x8047;
  static const uint16_t CONFIG_LAST_REGISTER = 0x80FE;
  static const uint16_t CONFIG_CHECKSUM_REGISTER = 0x80FF;
  static const uint16_t CONFIG_FRESH_REGISTER = 0x8100;
  static const uint16_t GESTURE_DISTANCE_REGISTER = 0x8071;
  static const uint16_t GESTURE_SWITCH1_REGISTER = 0x8075;
  static const uint16_t GESTURE_SWITCH2_REGISTER = 0x8076;

  TwoWire *bus = nullptr;
  uint8_t address = 0x5D;
  int8_t intPin = -1;
  bool pressed = false;
  int16_t lastX = 0;
  int16_t lastY = 0;
  // Set when a gesture config write was rejected, so the config-area read/patch/write is not retried on
  // every idle window. A failure here means this controller will not accept host-side gesture configuration.
  bool gestureConfigFailed = false;

  bool readRegister(uint16_t reg, uint8_t *buffer, size_t length);
  bool writeRegister(uint16_t reg, uint8_t value);
  bool readBlock(uint16_t start, uint8_t *buffer, size_t length);
  bool writeBlock(uint16_t start, const uint8_t *buffer, size_t length);
};
