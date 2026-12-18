#include <Arduino.h>
#include <Logger.h>
#include "Config.h"
#include "BatteryMonitor.h"

static_assert(BATTERY_PACK_APA >= 0 && BATTERY_PACK_APA <= 0xFF, "Battery APA must fit in one byte");
static_assert(BATTERY_PROFILE == 0x0000 || BATTERY_PROFILE == 0x0001, "Battery profile register only accepts 0x0000 or 0x0001");
static_assert(BATTERY_TEMPERATURE_C >= -20.0f && BATTERY_TEMPERATURE_C <= 60.0f, "Battery temperature must be between -20 and 60 C");
static_assert(BATTERY_CHARGE_DETECT_TENTHS > 0, "Charging detection needs a positive threshold");

void BatteryMonitor::begin(TwoWire &wire)
{
  bus = &wire;
  const bool present = gauge.attach(&wire);
  // Probe before configuring anything: a gauge that kept power across an ESP32 restart already holds a
  // better estimate than anything a forced re-initialization could produce.
  const bool alreadyInitialized = present && gaugeAlreadyInitialized();

  initialized = present && configureGauge(alreadyInitialized);

  if (!initialized)
  {
    LOG_PRINTLN("LC709203F initialization failed; battery level unavailable.");
  }
}

bool BatteryMonitor::configureGauge(bool alreadyInitialized)
{
  // Plain settings, safe and necessary to reassert on every boot: a gauge that lost power comes back in
  // sleep mode with a default APA and thermistor temperature mode, and none of these writes disturbs an
  // in-progress estimate. Order follows the datasheet starting flow: power mode, APA, profile, Initial
  // RSOC, then the temperature settings.
  if (!gauge.setPowerMode(LC709203F_POWER_OPERATE) ||
      !gauge.setPackAPA(BATTERY_PACK_APA))
  {
    return false;
  }

  // Two writes belong only to a gauge that actually lost power. Writing the profile register (0x12)
  // "will execute LSI initialization like battery insertion", discarding the estimate; Initial RSOC
  // re-derives RSOC from the single cell voltage sampled at that instant, and the datasheet requires
  // that sample at under 0.025C load - boot is the worst moment to take it, because the panel's own
  // inrush is on the cell. A gauge that kept power across the ESP32 restart holds a better estimate
  // than anything a re-sample could produce, and the datasheet's starting flow marks the command
  // unnecessary when the gauge already initialized itself at power-on.
  if (!alreadyInitialized &&
      (!gauge.setBattProfile(BATTERY_PROFILE) || !gauge.initRSOC()))
  {
    return false;
  }

  return gauge.setTemperatureMode(LC709203F_TEMPERATURE_I2C) &&
         gauge.writeWord(LC709203F_CMD_CELLTEMPERATURE, (uint16_t)((BATTERY_TEMPERATURE_C + 273.15f) * 10.0f + 0.5f));
}

// A gauge that answers with a plausible voltage and indicator-to-empty has already been initialized, by
// its own power-on reset or by an earlier configuration. The LC709203F exposes no initialization or
// power-on-reset flag, so plausibility of the readings is the available substitute - but plausibility says
// nothing about which profile the gauge is using, so the profile register is read back and compared too.
// Without that, changing BATTERY_PROFILE and reflashing while the gauge kept power would leave the new
// value silently ignored forever. The library's getBattProfile() is not used because a failed read returns
// 0, which is indistinguishable from the valid 0x0000 profile.
bool BatteryMonitor::gaugeAlreadyInitialized()
{
  uint16_t voltageMillivolts = 0;
  uint16_t percentageTenths = 0;
  uint16_t profile = 0xFFFF;
  return gauge.readWord(LC709203F_CMD_CELLVOLTAGE, &voltageMillivolts) &&
         gauge.readWord(LC709203F_CMD_CELLITE, &percentageTenths) &&
         gauge.readWord(LC709203F_CMD_BATTPROF, &profile) &&
         voltageMillivolts >= 2500 && voltageMillivolts <= 4500 && percentageTenths <= 1000 &&
         profile == BATTERY_PROFILE;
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
