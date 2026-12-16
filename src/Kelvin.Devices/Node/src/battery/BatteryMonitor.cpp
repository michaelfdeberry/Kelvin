#include <Arduino.h>
#include <PowerFeather.h>
#include "Config.h"
#include <Logger.h>
#include "./BatteryMonitor.h"

using namespace PowerFeather;

bool initialized = false;

// Once the pack reaches the charge limit, charging stays off until it has been drained by
// BATTERY_CHARGE_RESUME_DROP_PERCENT or the supply is unplugged and plugged back in. Kept in RTC
// memory so a wake cycle cannot re-enable charging on a battery that is already at the limit.
RTC_DATA_ATTR static bool chargingSuspended = false;
RTC_DATA_ATTR static bool pluggedIn = false;
RTC_DATA_ATTR static int peakChargeWhilePlugged = -1;

// Deliberately plain RAM: each wake cycle re-asserts the charger register once instead of
// trusting the chip to have kept the previous setting.
static int chargingApplied = -1;

void BatteryMonitor::begin()
{
  Result res = Board.setBatteryChargingMaxCurrent(BATTERY_CHARGING_CURRENT_MA);
  if (res != Result::Ok)
  {
    LOG_PRINTLN("Failed to set battery charging max current.");
  }

  // The fuel gauge starts disabled, and without it there is no charge reading to gate charging on.
  if (Board.enableBatteryFuelGauge(true) != Result::Ok)
  {
    LOG_PRINTLN("Failed to enable battery fuel gauge.");
  }

  initialized = true;

  // Charging stays off until getStatus() has a fresh supply and charge reading to decide with.
  applyCharging(false);
}

void BatteryMonitor::applyCharging(bool enable)
{
  int desired = enable ? 1 : 0;
  if (chargingApplied == desired)
  {
    return;
  }

  Result res = Board.enableBatteryCharging(enable);
  if (res != Result::Ok)
  {
    LOG_PRINTF("Failed to %s battery charging.\n", enable ? "enable" : "disable");
    return;
  }

  chargingApplied = desired;
  LOG_PRINTF("Battery charging %s.\n", enable ? "enabled" : "disabled");
}

void BatteryMonitor::updateCharging(bool externalPower, int level)
{
  if (!externalPower)
  {
    chargingSuspended = false;
    pluggedIn = false;
    peakChargeWhilePlugged = -1;
    applyCharging(false);
    return;
  }

  if (!pluggedIn)
  {
    // A fresh plug-in starts a new charge session and clears any earlier stop at the limit.
    pluggedIn = true;
    chargingSuspended = false;
    peakChargeWhilePlugged = -1;
  }

  if (level >= 0)
  {
    if (level > peakChargeWhilePlugged)
    {
      peakChargeWhilePlugged = level;
    }

    if (chargingSuspended && level <= peakChargeWhilePlugged - BATTERY_CHARGE_RESUME_DROP_PERCENT)
    {
      LOG_PRINTF("Battery fell to %d%% while plugged in, resuming charging.\n", level);
      chargingSuspended = false;
    }
    else if (!chargingSuspended && level >= BATTERY_CHARGE_STOP_PERCENT)
    {
      LOG_PRINTF("Battery reached the %d%% charge limit, disabling charging.\n", BATTERY_CHARGE_STOP_PERCENT);
      chargingSuspended = true;
    }
  }

  applyCharging(!chargingSuspended);
}

battery_status BatteryMonitor::getStatus()
{
  battery_status status;

  if (!initialized)
  {
    LOG_PRINTLN("Board not initialized. Call begin() first.");
    return status;
  }

  uint8_t batteryCharge = 0;
  Result res = Board.getBatteryCharge(batteryCharge);
  bool chargeRead = res == Result::Ok;

  if (chargeRead)
  {
    LOG_PRINTF("Charge: %d %%\n", batteryCharge);
    status.level = batteryCharge;
  }
  else if (res == Result::InvalidState)
  {
    LOG_PRINTLN("Charge: <no battery configured>");
  }
  else
  {
    LOG_PRINTLN("Charge: <battery not detected>");
  }

  bool supplyGood = false;
  res = Board.checkSupplyGood(supplyGood);
  if (res == Result::Ok)
  {
    status.externalPower = supplyGood;
    updateCharging(supplyGood, chargeRead ? batteryCharge : -1);
  }
  else
  {
    LOG_PRINTLN("Unable to determine whether external power is connected.");
  }

  return status;
}

void BatteryMonitor::enterShutdownMode()
{
  if (!initialized)
  {
    LOG_PRINTLN("Board not initialized. Call begin() first.");
    return;
  }

  bool supplyGood = false;
  Result res = Board.checkSupplyGood(supplyGood);
  if (res != Result::Ok)
  {
    LOG_PRINTLN("Unable to determine whether external power is connected.");
    return;
  }

  if (supplyGood)
  {
    LOG_PRINTLN("Shutdown rejected while external power is connected.");
    return;
  }

  LOG_PRINTLN("Entering shutdown mode.");
  res = Board.enterShutdownMode();
  if (res != Result::Ok)
  {
    LOG_PRINTLN("Failed to enter shutdown mode.");
  }
}
