#include <Arduino.h>
#include <Logger.h>
#include "Config.h"
#include "BatteryMonitor.h"

static_assert(BATTERY_PACK_APA >= 0 && BATTERY_PACK_APA <= 0xFF, "Battery APA must fit in one byte");
static_assert(BATTERY_TEMPERATURE_C >= -20.0f && BATTERY_TEMPERATURE_C <= 60.0f, "Battery temperature must be between -20 and 60 C");
static_assert(BATTERY_CHARGE_DETECT_TENTHS > 0, "Charging detection needs a positive threshold");

void BatteryMonitor::begin(TwoWire &wire)
{
  bus = &wire;
  initialized = gauge.begin(bus) && configureGauge();

  if (!initialized)
  {
    LOG_PRINTLN("LC709203F initialization failed; battery level unavailable.");
  }
}

bool BatteryMonitor::configureGauge()
{
  // INITRSOC restarts the gauge's RSOC calculation, so it runs last, once everything it reads is set.
  return gauge.setPackAPA(BATTERY_PACK_APA) &&
         gauge.setTemperatureMode(LC709203F_TEMPERATURE_I2C) &&
         gauge.writeWord(LC709203F_CMD_CELLTEMPERATURE, (uint16_t)((BATTERY_TEMPERATURE_C + 273.15f) * 10.0f + 0.5f)) &&
         gauge.initRSOC();
}

battery_status BatteryMonitor::getStatus()
{
  battery_status status;
  if (!initialized)
  {
    // A gauge whose profile already proved itself and still answers on the bus only needs the read
    // retried. Reconfiguring it would rewrite APA and restart the RSOC calculation, discarding the
    // estimate it has built up since the last configuration.
    if (profileVerified && gauge.getICversion() != 0)
    {
      initialized = true;
    }
    else
    {
      begin(*bus);
      if (!initialized)
      {
        return status;
      }
    }
  }

  uint16_t voltageMillivolts = 0;
  uint16_t percentageTenths = 0;
  if (!gauge.readWord(LC709203F_CMD_CELLVOLTAGE, &voltageMillivolts) ||
      !gauge.readWord(LC709203F_CMD_CELLITE, &percentageTenths) ||
      voltageMillivolts < 2500 || voltageMillivolts > 4500 || percentageTenths > 1000)
  {
    LOG_PRINTLN("LC709203F read failed or invalid; battery level unavailable.");
    initialized = false;
    return status;
  }
  profileVerified = true;

  if (!hasBaseline)
  {
    baselineTenths = percentageTenths;
    hasBaseline = true;
  }
  else
  {
    // The gauge estimates charge from cell voltage alone, so one reading can move several tenths just
    // because display load sags the cell. Only a sustained move in one direction counts as a state
    // change, and the baseline follows it so the next move is measured from there.
    int32_t drift = (int32_t)percentageTenths - baselineTenths;
    if (drift >= BATTERY_CHARGE_DETECT_TENTHS || drift <= -BATTERY_CHARGE_DETECT_TENTHS)
    {
      charging = drift > 0;
      baselineTenths = percentageTenths;
    }
  }

  status.level = (percentageTenths + 5) / 10;
  status.charging = charging;
  return status;
}
