#include <Arduino.h>
#include <WiFi.h>
#include <Wire.h>
#include <SensorPayload.h>
#include <HmiProtocol.h>
#include <Communication/Communicator.h>
#include <Environment/EnvironmentMonitor.h>
#include <Logger.h>
#include <Preferences.h>
#include <esp_sleep.h>
#include "Config.h"
#include "./src/battery/BatteryMonitor.h"
#include "./src/protocol/HmiCommandEncoder.h"
#include "./src/protocol/HmiFrameReassembler.h"
#include "./src/protocol/ControlStateParser.h"
#include "./src/protocol/EnvironmentReadingParser.h"
#include "./src/protocol/PreferencesParser.h"
#include "./src/protocol/NotificationParser.h"
#include "./src/ui/Ui.h"

Communicator communicator;
EnvironmentMonitor environmentMonitor;
BatteryMonitor batteryMonitor;
HmiFrameReassembler frameReassembler;
Ui ui;
Preferences prefs;

unsigned long lastReadTime = 0;
unsigned long lastStateRequestTime = 0;
bool controlStateReceived = false;
bool preferencesReceived = false;
bool thermostatStateReceived = false;
const unsigned long STATE_REQUEST_RETRY_MS = 5000;

// Restores the full interactive session after a sleep wake: the UI's retained page (light sleep) or a
// fresh one (deep sleep reboots), plus a fresh snapshot of everything the server pushes.
void wakeFromSleep()
{
  ui.clearPersistentNotifications();
  ui.wakeScreen();
  controlStateReceived = false;
  preferencesReceived = false;
  thermostatStateReceived = false;
  lastStateRequestTime = 0;
  lastReadTime = 0;
  requestStateIfNeeded();
}

#if HMI_SLEEP_MODE == HMI_SLEEP_MODE_DEEP
// Arms EXT0 on the touch interrupt plus an optional timer, then sleeps. Returns false if arming failed -
// deep sleep itself never returns, because the ESP32 reboots.
bool deepSleepFor(uint64_t microseconds)
{
  if (!ui.prepareForDeepSleep())
  {
    return false;
  }

  if (microseconds > 0 && esp_sleep_enable_timer_wakeup(microseconds) != ESP_OK)
  {
    // prepareForDeepSleep already tore the panel down, so it has to be put back or the device is left dark
    // with no way to recover.
    ui.restoreAfterSleepPrep();
    return false;
  }

  LOG_PRINTLN("Hmi entering deep sleep.");
  esp_deep_sleep_start();
  return true;
}
#endif

// Drains any downlink message that arrived since the last loop() iteration and routes it by type.
void handleDownlinkMessages()
{
  uint8_t buffer[Communicator::MAX_FRAME_CONTENT];
  size_t length = 0;
  if (!communicator.tryReceive(buffer, sizeof(buffer), length) || length == 0)
  {
    return;
  }

  if (!frameReassembler.addFrame(buffer, length))
  {
    return; // either a non-final chunk, or a malformed/truncated frame - nothing to dispatch yet
  }

  auto messageType = frameReassembler.getType();
  const uint8_t *message = frameReassembler.getMessage();
  size_t messageLength = frameReassembler.getMessageLength();

  if (messageType == HmiMessageType::Notify)
  {
    HmiNotification notification;
    if (NotificationParser::parse(message, messageLength, notification))
      ui.notify(notification);
    else
      LOG_PRINTLN("Invalid notification payload - ignoring.");
  }
  else if (messageType == HmiMessageType::DismissNotification)
  {
    uint8_t id[16];
    if (NotificationParser::parseDismiss(message, messageLength, id))
      ui.dismissNotification(id);
    else
      LOG_PRINTLN("Invalid notification dismissal - ignoring.");
  }

  else if (messageType == HmiMessageType::ThermostatStateChunk)
  {
    if (ui.applyThermostatState(message, messageLength))
    {
      thermostatStateReceived = true;
    }
  }
  else if (messageType == HmiMessageType::ControlStateChanged)
  {
    ControlCallState controlState;
    if (ControlStateParser::parse(message, messageLength, controlState))
    {
      ui.applyControlState(controlState);
      controlStateReceived = true;
    }
    else
    {
      LOG_PRINTLN("Failed to parse a ControlStateChanged message (truncated/malformed) - ignoring.");
    }
  }
  else if (messageType == HmiMessageType::EnvironmentReadingChanged)
  {
    EnvironmentAverageReading reading;
    if (EnvironmentReadingParser::parse(message, messageLength, reading))
    {
      ui.applyEnvironmentAverage(reading);
    }
    else
    {
      LOG_PRINTLN("Failed to parse an EnvironmentReadingChanged message (truncated/malformed) - ignoring.");
    }
  }
  else if (messageType == HmiMessageType::PreferencesChanged)
  {
    SystemPreferences preferences;
    if (PreferencesParser::parse(message, messageLength, preferences))
    {
      bool temperatureFahrenheit = preferences.temperatureUnit == TemperatureUnit::Fahrenheit;
      bool hour12 = preferences.timeFormat == TimeFormat::Hour12;
      prefs.begin("system", false);
      bool temperatureChanged = prefs.getBool("tempF", !temperatureFahrenheit) != temperatureFahrenheit;
      bool timeFormatChanged = prefs.getBool("hour12", !hour12) != hour12;
      if (temperatureChanged)
      {
        prefs.putBool("tempF", temperatureFahrenheit);
      }
      if (timeFormatChanged)
      {
        prefs.putBool("hour12", hour12);
      }
      prefs.end();
      if (temperatureChanged || timeFormatChanged)
      {
        ui.applyPreferences();
      }
      preferencesReceived = true;
    }
    else
    {
      LOG_PRINTLN("Failed to parse a PreferencesChanged message (truncated/malformed) - ignoring.");
    }
  }
}

// Reads the onboard sensor and sends a reading when it's changed enough or the heartbeat interval elapsed.
void sendReadingIfNeeded()
{
  sensor_payload payload;
  if (!environmentMonitor.read(payload))
  {
    LOG_PRINTLN("Failed to read sensor data.");
    return;
  }

  battery_status battery = batteryMonitor.getStatus();
  payload.batteryLevel = battery.level;
  ui.applyBattery(battery.level, battery.charging);

  // The UI reflects every fresh reading immediately, independent of the send-throttling below.
  ui.applyEnvironmentReading(payload.temperature, payload.humidity);

  if (!environmentMonitor.shouldSendUpdate(payload))
  {
    return;
  }

  uint8_t buffer[Communicator::MAX_FRAME_CONTENT];
  size_t length = HmiCommandEncoder::encodeSensorReading(payload.temperature, payload.humidity, payload.batteryLevel, buffer, sizeof(buffer));

  if (length > 0 && communicator.send(buffer, length))
  {
    LOG_PRINTLN("Sensor data sent successfully.");
  }
}

// The server's reply is lost if the gateway isn't connected yet, so keep asking until a state arrives.
void requestStateIfNeeded()
{
  if ((controlStateReceived && preferencesReceived && thermostatStateReceived) ||
      (lastStateRequestTime != 0 && millis() - lastStateRequestTime < STATE_REQUEST_RETRY_MS))
  {
    return;
  }

  lastStateRequestTime = millis();
  uint8_t buffer[Communicator::MAX_FRAME_CONTENT];
  size_t length = HmiCommandEncoder::encodeRequestState(buffer, sizeof(buffer));
  if (length > 0)
  {
    communicator.send(buffer, length);
  }
}

void setup()
{
  LOG_BEGIN(115200, false);
  LOG_PRINTLN("Hmi booting");

  Wire.begin(IO_EXPANDER_SDA_PIN, IO_EXPANDER_SCL_PIN, 400000);

  environmentMonitor.begin(Wire);
  batteryMonitor.begin(Wire);

#if HMI_SLEEP_MODE == HMI_SLEEP_MODE_DEEP
  // A deep-sleep timer wake is a cold reboot, so it has to decide immediately whether the user actually
  // wants the panel. If nobody touched it, bring up only what a sensor poll needs and go straight back to
  // sleep - initializing LVGL and the RGB panel here would cost a second of boot time for nothing.
  if (esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_TIMER)
  {
    static const uint8_t gatewayMacTimer[] = GATEWAY_MAC_ADDRESS_BYTES;
    communicator.begin(gatewayMacTimer, hmiFrameTag);
    ui.beginTouchOnly();
    lastReadTime = millis();
    sendReadingIfNeeded();
    communicator.end();
    if (deepSleepFor(TIMER_WAKE_INTERVAL_S * 1000000ULL))
    {
      return;
    }
    // Arming failed with the panel already torn down, so the only safe way to stay responsive is to bring
    // the whole UI up and let the normal loop take over.
    communicator.begin(gatewayMacTimer, hmiFrameTag);
    ui.begin(communicator);
    setCpuFrequencyMhz(CPU_FREQUENCY_MHZ_ACTIVE);
    LOG_PRINTLN("Hmi ready (deep sleep unavailable after timer wake)");
    return;
  }
  setCpuFrequencyMhz(CPU_FREQUENCY_MHZ_IDLE);
#endif

  static const uint8_t gatewayMac[] = GATEWAY_MAC_ADDRESS_BYTES;
  communicator.begin(gatewayMac, hmiFrameTag);

  ui.begin(communicator);
  setCpuFrequencyMhz(CPU_FREQUENCY_MHZ_ACTIVE);

  LOG_PRINTLN("Hmi ready");
}

void loop()
{
  ui.tick();
  handleDownlinkMessages();
  if (!ui.isScreenOff())
  {
    requestStateIfNeeded();
  }

  if (lastReadTime == 0 || millis() - lastReadTime >= (unsigned long)(TIMER_WAKE_INTERVAL_S * 1000ULL))
  {
    lastReadTime = millis();
    sendReadingIfNeeded();
  }

  if (ui.isScreenOff())
  {
    unsigned long interval = (unsigned long)(TIMER_WAKE_INTERVAL_S * 1000ULL);
    unsigned long elapsed = millis() - lastReadTime;
    if (elapsed < interval)
    {
      communicator.end();
#if HMI_SLEEP_MODE == HMI_SLEEP_MODE_DEEP
      // Deep sleep reboots and never returns; getting a false back means arming failed and the panel was
      // already restored, so put the radio back and keep polling normally instead of spinning here.
      if (!deepSleepFor((uint64_t)(interval - elapsed) * 1000ULL))
      {
        static const uint8_t gatewayMacDeep[] = GATEWAY_MAC_ADDRESS_BYTES;
        communicator.begin(gatewayMacDeep, hmiFrameTag);
        delay(1000);
      }
      return;
#else
      SleepResult result = ui.sleepFor((uint64_t)(interval - elapsed) * 1000ULL);
      static const uint8_t gatewayMac[] = GATEWAY_MAC_ADDRESS_BYTES;
      communicator.begin(gatewayMac, hmiFrameTag);
      if (result == SleepResult::NotAttempted)
      {
        // Sleep could not be armed (or failed). Leaving the screen alone here is the point: treating a
        // failed sleep as a touch wake used to relight the backlight on every pass of the loop.
        return;
      }
      if (result == SleepResult::WokeByTouch)
      {
        wakeFromSleep();
      }
#endif
    }
  }

  delay(5);
}
