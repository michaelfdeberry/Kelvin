#pragma once

struct battery_status
{
  int level = -1; // percent, -1 when the charge could not be read
  bool externalPower = false;
};

class BatteryMonitor
{
public:
  void begin();
  battery_status getStatus();
  void enterShutdownMode();

private:
  // Decides whether the charger should be on, given a fresh supply and charge reading.
  // Pass a level below 0 when the charge could not be read.
  void updateCharging(bool externalPower, int level);
  void applyCharging(bool enable);
};
