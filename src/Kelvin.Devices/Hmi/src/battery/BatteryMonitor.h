#pragma once

#include <Wire.h>
#include <Adafruit_LC709203F.h>

struct battery_status
{
  int level = -1; // percent, -1 when the reading could not be obtained
  bool charging = false;
};

// Reads the external LC709203F at 0x0B on the panel's shared I2C bus. The gauge has no current sense
// and no charger-status register, so charging is inferred from a sustained rise in the percentage.
class BatteryMonitor
{
public:
  void begin(TwoWire &wire = Wire);
  battery_status getStatus();

private:
  class FuelGauge : public Adafruit_LC709203F
  {
  public:
    using Adafruit_LC709203F::readWord;
    using Adafruit_LC709203F::writeWord;

    // Attaches to the bus without running the library's begin(). begin() writes the battery profile
    // register, and the datasheet states that writing it "will execute LSI initialization like battery
    // insertion" - so calling it on a gauge that kept power would discard its estimate before this class
    // ever got a chance to check whether it needed re-initializing.
    bool attach(TwoWire *wire)
    {
      if (!i2c_dev)
      {
        i2c_dev = new Adafruit_I2CDevice(LC709203F_I2CADDR_DEFAULT, wire);
      }
      return i2c_dev->begin();
    }
  };

  bool configureGauge(bool alreadyInitialized);
  bool gaugeAlreadyInitialized();

  FuelGauge gauge;
  TwoWire *bus = &Wire;
  bool initialized = false;
  // Set once a configured gauge has produced a valid reading, which is what makes it safe to assume
  // on later failures that the profile writes landed and only the read glitched.
  bool profileVerified = false;
  bool hasBaseline = false;
  int32_t baselineTenths = 0;
  bool charging = false;
};
