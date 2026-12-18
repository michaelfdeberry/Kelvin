#pragma once

#include <lvgl.h>
#include <HmiProtocol.h>
#include <Communication/Communicator.h>
#include "../protocol/ThermostatStateParser.h"
#include "../protocol/ControlStateParser.h"
#include "../protocol/EnvironmentReadingParser.h"
#include "../io/IoExtension.h"
#include "../io/Gt911Touch.h"
#include "../display/RgbPanel.h"
#include "SettingsPage.h"
#include "NotificationToasts.h"

// Main screen: a header (status badge, battery), the current system-average temperature with humidity/CO2
// and the onboard sensor, a full-width set point slider showing where the current temperature sits relative
// to the set point(s), and a bottom bar with a segmented mode control, a fan toggle and a gear button that
// opens SettingsPage (schedules + forecast lockouts). No weather forecast (not supported on this panel).
//
// The RGB panel is driven directly via esp_lcd (RgbPanel); backlight, touch-reset and GT911 touch go through
// Wire (IoExtension/Gt911Touch).
// What Ui::sleepFor() actually achieved. Collapsing "couldn't sleep" into "touched" is what previously
// made a flaky touch read relight the backlight forever, so the caller needs to tell these apart.
enum class SleepResult
{
  WokeByTouch,
  WokeByTimer,
  NotAttempted,
};

class Ui
{
public:
  void begin(Communicator &communicatorRef);

  // Minimal bring-up for a deep-sleep timer wake, where the display and LVGL are deliberately never
  // initialized: the touch controller still has to be reachable so the next sleep can read its wake
  // polarity and put itself back to sleep.
  void beginTouchOnly();

  // False until begin() has built the widget tree. The deep-sleep timer-wake path reads the sensor and
  // battery without initializing LVGL at all, so every apply*/notify entry point has to check this.
  bool uiReady() const { return lvglReady; }

  void tick();
  bool isScreenOff() const { return !backlightOn; }
  SleepResult sleepFor(uint64_t microseconds);
  void wakeScreen();

  // Puts the panel into its fully dark, low-power hardware state (backlight off, RGB driver released,
  // touch controller in Gesture mode) and arms EXT0 on the touch interrupt, including the RTC pad biasing
  // the ESP32 needs to see a level change while asleep. The caller then arms whatever else it wants (a
  // timer) and starts deep sleep, which reboots rather than retaining RAM. Returns false if any step
  // failed - having already undone the partial teardown - so the caller can just stay awake.
  bool prepareForDeepSleep();

  // Undoes a partial or complete sleep preparation: hands the wake pad back to the touch controller,
  // resets the controller out of Gesture mode, and brings the panel and backlight back up. Called on the
  // failure paths, where leaving the panel dark would strand the device - nothing polls touch while the
  // screen is off, so a dead panel would never recover.
  void restoreAfterSleepPrep();

  // Called once a full ThermostatStateChunk set has been reassembled by HmiFrameReassembler.
  bool applyThermostatState(const uint8_t *state, size_t stateLength);

  // Called whenever a ControlStateChanged message arrives (already parsed - it's small enough to never
  // need chunking, unlike the thermostat state).
  void applyControlState(const ControlCallState &state);

  // Called whenever an EnvironmentReadingChanged message arrives - the same system-wide average pushed to
  // web clients, far more often than ControlStateChanged, so this is what keeps the dial's reading live
  // in between HVAC state transitions.
  void applyEnvironmentAverage(const EnvironmentAverageReading &reading);

  // Called after every onboard sensor read (regardless of whether it was also sent upstream), so the
  // sensor card reflects the latest reading immediately rather than only when a send is due.
  void applyEnvironmentReading(float temperatureC, float humidityPercentage);

  // level is a percentage, or -1 when unknown.
  void applyBattery(int level, bool charging);

  // Called after the preferred temperature unit changes (Hmi.ino writes it to NVS first).
  void applyPreferences();

  void onModeSelected(RunMode mode);
  void onFanToggled(bool enabled);
  void onSetPointAdjusted(RunType type, float targetTemperatureC);
  void onUpsertSchedule(const uint8_t *scheduleId, RunType type, uint16_t startMinutes, uint16_t endMinutes, float targetTemperatureC);
  void onRemoveSchedule(const uint8_t scheduleId[16]);

  // Pass nullptr for a lockout to clear it.
  void onSetForecastLockouts(const float *heatingLockoutC, const float *coolingLockoutC);

  void openSettings();
  void closeSettings();
  void notify(const HmiNotification &notification)
  {
    if (lvglReady)
      notifications.show(notification);
  }
  void dismissNotification(const uint8_t id[16])
  {
    if (lvglReady)
      notifications.dismiss(id);
  }
  void clearPersistentNotifications()
  {
    if (lvglReady)
      notifications.clearPersistent();
  }

private:
  struct ModeButtonBinding
  {
    Ui *ui;
    RunMode mode;
  };

  Communicator *communicator = nullptr;
  SettingsPage settings;
  NotificationToasts notifications;
  lv_obj_t *mainScreen = nullptr;

  RgbPanel panel;
  Gt911Touch touch;
  IoExtension ioExtension;
  bool lvglReady = false;
  unsigned long lastTouchTime = 0;
  bool backlightOn = true;
  bool suppressTouchUntilRelease = false;
  bool panelStopped = false;

  ThermostatState thermostatState;
  ControlCallState controlState;
  bool hasEnvironmentReading = false;
  float environmentTemperatureC = 0.0f;
  float environmentHumidityPercentage = 0.0f;

  // Header
  lv_obj_t *statusBadge = nullptr;
  lv_obj_t *batteryLabel = nullptr;

  // Readings
  lv_obj_t *currentTempLabel = nullptr;
  lv_obj_t *humidityLabel = nullptr;
  lv_obj_t *co2Label = nullptr;
  lv_obj_t *onboardLabel = nullptr;

  // Set point slider (single knob in Heat/Cool, two knobs - heat..cool - in Auto)
  lv_obj_t *setPointSlider = nullptr;
  lv_obj_t *setPointReadout = nullptr;
  lv_obj_t *sliderMinLabel = nullptr;
  lv_obj_t *sliderMaxLabel = nullptr;
  lv_obj_t *currentMarker = nullptr;
  lv_obj_t *currentMarkerLabel = nullptr;
  bool sliderDragging = false;

  // Mode + fan + schedules controls
  static const size_t MODE_BUTTON_COUNT = 4;
  lv_obj_t *modeButtons[MODE_BUTTON_COUNT] = {nullptr, nullptr, nullptr, nullptr};
  ModeButtonBinding modeButtonBindings[MODE_BUTTON_COUNT];
  lv_obj_t *fanButton = nullptr;
  lv_obj_t *fanButtonLabel = nullptr;
  lv_obj_t *gearButton = nullptr;

  // Hardware reset of GT911 through the IO expander's reset pin, with the INT line held low for the first
  // half of the pulse the way the controller's boot-time address/latch selection expects. Doubles as the way
  // out of Gesture mode, which the programming guide says can only be left by resetting the chip.
  void resetTouch();

  void buildHeader(lv_obj_t *parent);
  void buildReadings(lv_obj_t *parent);
  void buildSetPointSlider(lv_obj_t *parent);
  void buildControls(lv_obj_t *parent);

  void refreshDial();
  void refreshSetPointSlider();
  void refreshSliderTrack();
  void refreshModeButtons();
  void refreshFanButton();
  void refreshSensorCard();

  void commitSliderSetPoints();
  float *findOrAddSetPoint(RunType type);

  static void flushCallback(lv_display_t *display, const lv_area_t *area, uint8_t *pixelMap);
  static void touchReadCallback(lv_indev_t *indev, lv_indev_data_t *data);

  static void handleModeButtonClicked(lv_event_t *e);
  static void handleFanButtonClicked(lv_event_t *e);
  static void handleSettingsButtonClicked(lv_event_t *e);
  static void handleSliderEvent(lv_event_t *e);
};
