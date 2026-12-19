#include "Gt911Touch.h"

bool Gt911Touch::begin(TwoWire &wire, uint8_t i2cAddress, int8_t interruptPin)
{
  bus = &wire;
  address = i2cAddress;
  intPin = interruptPin;
  bus->beginTransmission(address);
  return bus->endTransmission() == 0;
}

bool Gt911Touch::configureGesture()
{
  if (gestureConfigFailed)
  {
    return false;
  }

  // Section 4.4: registers in the configuration area (0x8047-0x80FE) only take effect once Config_Chksum
  // is updated and Config_Fresh is set, so the area is read whole, patched, and written back in one pass.
  static const size_t CONFIG_LENGTH = CONFIG_LAST_REGISTER - CONFIG_FIRST_REGISTER + 1;
  uint8_t config[CONFIG_LENGTH];
  // A failed read is not evidence the controller refuses configuration - it is usually a bus glitch - so it
  // stays retryable. Only a rejected write is cached, because that is what a write-protected config area
  // produces, and retrying it every idle window would just repeat the same four transfers forever.
  if (!readBlock(CONFIG_FIRST_REGISTER, config, CONFIG_LENGTH))
  {
    return false;
  }

  // The bit positions are the column order of the Gesture_Switch tables in the programming guide.
  static const uint16_t REFRESH_RATE_REGISTER = 0x8056;
  uint8_t *switch1 = &config[GESTURE_SWITCH1_REGISTER - CONFIG_FIRST_REGISTER];
  uint8_t *switch2 = &config[GESTURE_SWITCH2_REGISTER - CONFIG_FIRST_REGISTER];
  uint8_t *distance = &config[GESTURE_DISTANCE_REGISTER - CONFIG_FIRST_REGISTER];
  uint8_t *refresh = &config[REFRESH_RATE_REGISTER - CONFIG_FIRST_REGISTER];

  // Gesture_Switch1 bit7..bit5 are swipe left/up/right; Gesture_Switch2 bit1 and bit0 are double-tap and
  // swipe down. The remaining bits are the letter gestures and "swipe only at the bottom", left off.
  *switch1 |= 0xE0;
  *switch2 |= 0x03;
  // GESTURE_DIS is the minimum swipe distance that counts, in sixteenths of the panel, high nibble for
  // up/down and low nibble for left/right. 4/16 is a quarter of the panel: deliberate, not a brush.
  *distance = 0x44;
  // Refresh_Rate bit7..bit4 set the width of the wake pulse in 250us units; 8 gives 2ms, comfortably above
  // the 250us the guide guarantees and long enough for a level-triggered EXT0 to catch it.
  *refresh = (uint8_t)((*refresh & 0x0F) | 0x80);

  uint8_t checksum = 0;
  for (size_t i = 0; i < CONFIG_LENGTH; i++)
  {
    checksum = (uint8_t)(checksum + config[i]);
  }

  bool ok = writeBlock(CONFIG_FIRST_REGISTER, config, CONFIG_LENGTH) &&
            writeRegister(CONFIG_CHECKSUM_REGISTER, (uint8_t)(0 - checksum)) &&
            writeRegister(CONFIG_FRESH_REGISTER, 0x01);
  if (!ok)
  {
    gestureConfigFailed = true;
  }
  return ok;
}

bool Gt911Touch::enterGestureMode()
{
  // Section 7.1: commands above 0x07 have to be mirrored into Command_Check first, for anti-ESD.
  return writeRegister(COMMAND_CHECK_REGISTER, 0x08) && writeRegister(POWER_MODE_REGISTER, 0x08);
}

bool Gt911Touch::readGesture(uint8_t &gesture)
{
  uint8_t value = 0;
  if (!readRegister(GESTURE_REGISTER, &value, 1))
  {
    return false;
  }
  gesture = value;
  if (value == 0)
  {
    return false;
  }
  // The controller keeps the gesture latched until it is cleared, so a stale one would look like a fresh
  // wake on the next window.
  writeRegister(GESTURE_REGISTER, 0x00);
  return true;
}

bool Gt911Touch::read(int16_t &x, int16_t &y)
{
  uint8_t status = 0;
  if (!readRegister(STATUS_REGISTER, &status, 1))
  {
    if (pressed)
    {
      x = lastX;
      y = lastY;
    }
    return pressed;
  }

  // Bit 7 = a new frame is buffered; without it, the previous state still stands.
  if ((status & 0x80) == 0)
  {
    if (pressed)
    {
      x = lastX;
      y = lastY;
    }
    return pressed;
  }

  uint8_t touchCount = status & 0x0F;
  pressed = touchCount > 0;
  if (pressed)
  {
    uint8_t point[6];
    if (readRegister(FIRST_POINT_REGISTER, point, sizeof(point)))
    {
      lastX = point[1] | (point[2] << 8);
      lastY = point[3] | (point[4] << 8);
    }
  }

  writeRegister(STATUS_REGISTER, 0); // required to let the controller buffer the next frame

  if (pressed)
  {
    x = lastX;
    y = lastY;
  }
  return pressed;
}

bool Gt911Touch::readInterruptLevel(bool &activeHigh)
{
  uint8_t configuration = 0;
  if (!readRegister(0x804D, &configuration, 1))
  {
    return false;
  }

  uint8_t trigger = configuration & 0x03;
  activeHigh = trigger == 0 || trigger == 3;
  return true;
}

bool Gt911Touch::readRegister(uint16_t reg, uint8_t *buffer, size_t length)
{
  bus->beginTransmission(address);
  bus->write(reg >> 8);
  bus->write(reg & 0xFF);
  if (bus->endTransmission(false) != 0)
  {
    return false;
  }
  if (bus->requestFrom(address, length) != length)
  {
    return false;
  }
  for (size_t i = 0; i < length; i++)
  {
    buffer[i] = bus->read();
  }
  return true;
}

bool Gt911Touch::writeRegister(uint16_t reg, uint8_t value)
{
  bus->beginTransmission(address);
  bus->write(reg >> 8);
  bus->write(reg & 0xFF);
  bus->write(value);
  return bus->endTransmission() == 0;
}

// The GT911 auto-increments through the config area, but Wire's buffers are 128 bytes by default and the
// area is 184, so both directions go in chunks.
bool Gt911Touch::readBlock(uint16_t start, uint8_t *buffer, size_t length)
{
  static const size_t CHUNK = 64;
  for (size_t offset = 0; offset < length; offset += CHUNK)
  {
    size_t count = (length - offset < CHUNK) ? (length - offset) : CHUNK;
    if (!readRegister((uint16_t)(start + offset), buffer + offset, count))
    {
      return false;
    }
  }
  return true;
}

bool Gt911Touch::writeBlock(uint16_t start, const uint8_t *buffer, size_t length)
{
  static const size_t CHUNK = 64;
  for (size_t offset = 0; offset < length; offset += CHUNK)
  {
    size_t count = (length - offset < CHUNK) ? (length - offset) : CHUNK;
    bus->beginTransmission(address);
    bus->write((uint16_t)((start + offset) >> 8));
    bus->write((uint16_t)((start + offset) & 0xFF));
    for (size_t i = 0; i < count; i++)
    {
      bus->write(buffer[offset + i]);
    }
    if (bus->endTransmission() != 0)
    {
      return false;
    }
  }
  return true;
}
