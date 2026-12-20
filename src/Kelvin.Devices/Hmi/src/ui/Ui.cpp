#include <stdio.h>
#include "Ui.h"
#include "UiTheme.h"
#include "UiWidgets.h"
#include "TemperatureFormat.h"
#include "../protocol/HmiCommandEncoder.h"
#include <Logger.h>
#include "Config.h"
#include <esp_sleep.h>
#include <driver/rtc_io.h>

namespace
{
  // One Ui per device, so a single file-scope pointer is simpler than threading a `Ui*` through every
  // LVGL callback's user_data - set once in Ui::begin(), read by flushCallback/touchReadCallback.
  Ui *uiInstance = nullptr;

  // A small bounce buffer is enough for LV_DISPLAY_RENDER_MODE_PARTIAL - the real pixels live in the
  // panel driver's own frame buffer (in PSRAM), this is just LVGL's staging area for one render pass.
  // LVGL asserts (and halts forever) if the buffer isn't LV_DRAW_BUF_ALIGN-aligned; lv_color_t is 3 bytes in
  // v9 regardless of color depth, so size it in RGB565 bytes (2 per pixel) instead.
  alignas(64) uint8_t drawBuffer[DISPLAY_HORIZONTAL_RESOLUTION * 10 * 2];

  // Briefly driven as an output during the touch-reset dance below (mirrors the official
  // ESP32-S3-Touch-LCD-7B demo's gt911.cpp) to select the GT911's 0x5D address, then released to an input.
  const int TOUCH_INT_PIN = 4;

  void formatTemperature(float celsius, char *buffer, size_t bufferSize)
  {
    snprintf(buffer, bufferSize, "%.1f%s", TemperatureFormat::presentAsPreferredUnit(celsius), TemperatureFormat::unitSymbol());
  }

  void formatWholeTemperature(int32_t value, char *buffer, size_t bufferSize)
  {
    snprintf(buffer, bufferSize, "%d%s", (int)value, TemperatureFormat::unitSymbol());
  }

  const int CONTENT_PADDING = 28;
  const int KNOB_RADIUS = 32;             // slider knob is 2 * this wide
  const int KNOB_INSET = KNOB_RADIUS + 8; // the track is inset by this so the knob and its border never clip
  const int SLIDER_TRACK_HEIGHT = 20;
  const int SLIDER_Y = 64;
  const int SLIDER_AREA_HEIGHT = 150;
  // Slider bounds are designed in Fahrenheit and converted to the preferred unit.
  const int SLIDER_MIN_F = 50;
  const int SLIDER_MAX_F = 90;

  int32_t sliderMin()
  {
    return TemperatureFormat::preferredFromFahrenheit(SLIDER_MIN_F);
  }

  int32_t sliderMax()
  {
    return TemperatureFormat::preferredFromFahrenheit(SLIDER_MAX_F);
  }

  int32_t clampSliderValue(int32_t value)
  {
    return value < sliderMin() ? sliderMin() : (value > sliderMax() ? sliderMax() : value);
  }

  // Single-knob mode only uses `high`.
  void formatReadout(char *buffer, size_t bufferSize, bool range, int32_t low, int32_t high)
  {
    if (range)
    {
      snprintf(buffer, bufferSize, "%d\u00B0 - %d%s", (int)low, (int)high, TemperatureFormat::unitSymbol());
    }
    else
    {
      formatWholeTemperature(high, buffer, bufferSize);
    }
  }

  void createStat(lv_obj_t *parent, const char *title, lv_obj_t **valueOut)
  {
    lv_obj_t *column = lv_obj_create(parent);
    lv_obj_remove_style_all(column);
    lv_obj_set_size(column, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(column, LV_FLEX_FLOW_COLUMN);

    lv_obj_t *titleLabel = lv_label_create(column);
    lv_label_set_text(titleLabel, title);
    lv_obj_set_style_text_font(titleLabel, UiTheme::fontBody(), 0);
    lv_obj_set_style_text_color(titleLabel, UiTheme::textMuted(), 0);

    *valueOut = lv_label_create(column);
    lv_obj_set_style_text_font(*valueOut, UiTheme::fontValue(), 0);
    lv_obj_set_style_text_color(*valueOut, UiTheme::textMain(), 0);
  }
}

void Ui::flushCallback(lv_display_t *display, const lv_area_t *area, uint8_t *pixelMap)
{
  if (uiInstance != nullptr)
  {
    uiInstance->panel.draw(area->x1, area->y1, area->x2 + 1, area->y2 + 1, pixelMap);
  }
  lv_display_flush_ready(display);
}

void Ui::touchReadCallback(lv_indev_t *indev, lv_indev_data_t *data)
{
  data->state = LV_INDEV_STATE_RELEASED;

  if (uiInstance == nullptr)
  {
    return;
  }

  int16_t x, y;
  if (uiInstance->touch.read(x, y))
  {
    uiInstance->lastTouchTime = millis();
    if (!uiInstance->backlightOn)
    {
      uiInstance->wakeScreen();
    }

    if (uiInstance->suppressTouchUntilRelease)
    {
      return;
    }

    data->point.x = x;
    data->point.y = y;
    data->state = LV_INDEV_STATE_PRESSED;
  }
  else
  {
    uiInstance->suppressTouchUntilRelease = false;
  }
}

void Ui::resetTouch()
{
  // Matches the official 7B demo's gt911.cpp init dance (IO_EXTENSION_IO_1 low -> INT pin low -> IO_1
  // high). The INT line is driven low only during the first half of the reset pulse, which is when the
  // controller samples it for its I2C address and mode latch.
  ioExtension.setOutput(IoExtensionPin::TOUCH_RESET, false);
  pinMode(TOUCH_INT_PIN, OUTPUT);
  delay(100);
  digitalWrite(TOUCH_INT_PIN, LOW);
  delay(100);
  ioExtension.setOutput(IoExtensionPin::TOUCH_RESET, true);
  delay(50);
  pinMode(TOUCH_INT_PIN, INPUT);
  delay(150);
}

void Ui::beginTouchOnly()
{
  uiInstance = this;

  // Same reset dance as begin(), but with the backlight pin held low the whole time so a timer wake
  // never flashes the panel.
  ioExtension.begin(Wire);
  ioExtension.initialize((uint8_t)~(1u << IoExtensionPin::BACKLIGHT));
  resetTouch();

  if (!touch.begin(Wire, 0x5D, TOUCH_INT_PIN))
  {
    LOG_PRINTLN("GT911 touch controller did not respond at 0x5D.");
  }

  backlightOn = false;
  panelStopped = true;
}

void Ui::begin(Communicator &communicatorRef)
{
  communicator = &communicatorRef;
  uiInstance = this;

  // Wire.begin() has already run in Hmi.ino's setup() by this point - safe to talk to the IO extension
  // chip now. Reset GT911 touch via the IO extension's TOUCH_RESET pin before bringing up the panel; the
  // reset also leaves the controller in Normal mode, which is where gesture configuration is accepted.
  ioExtension.begin(Wire);
  ioExtension.initialize();
  LOG_PRINTLN("IO extension initialized.");
  resetTouch();

  if (!touch.begin(Wire, 0x5D, TOUCH_INT_PIN))
    LOG_PRINTLN("GT911 touch controller did not respond at 0x5D.");

  LOG_PRINTLN("Starting RGB panel...");
  if (!panel.begin())
  {
    LOG_PRINTLN("Failed to initialize the RGB display panel.");
  }
  LOG_PRINTLN("RGB panel started, enabling backlight.");
  panelStopped = false;

  // Backlight is switched on only after the panel is up, to avoid a brief flash of garbage pixels.
  ioExtension.setOutput(IoExtensionPin::BACKLIGHT, true);
  backlightOn = true;

  lv_init();
  lv_tick_set_cb([]() -> uint32_t
                 { return millis(); });
  LOG_PRINTLN("LVGL core initialized.");

  lv_display_t *display = lv_display_create(DISPLAY_HORIZONTAL_RESOLUTION, DISPLAY_VERTICAL_RESOLUTION);
  lv_display_set_flush_cb(display, flushCallback);
  lv_display_set_buffers(display, drawBuffer, nullptr, sizeof(drawBuffer), LV_DISPLAY_RENDER_MODE_PARTIAL);

  lv_indev_t *touchIndev = lv_indev_create();
  lv_indev_set_type(touchIndev, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(touchIndev, touchReadCallback);

  lv_obj_t *screen = lv_screen_active();
  mainScreen = screen;
  lv_obj_set_style_bg_color(screen, UiTheme::bgDark(), 0);
  lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
  lv_obj_set_style_pad_all(screen, 0, 0);
  lv_obj_set_style_pad_gap(screen, 0, 0);
  lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_flex_flow(screen, LV_FLEX_FLOW_COLUMN);

  buildHeader(screen);

  lv_obj_t *content = lv_obj_create(screen);
  lv_obj_remove_style_all(content);
  lv_obj_set_width(content, LV_PCT(100));
  lv_obj_set_flex_grow(content, 1);
  lv_obj_set_style_pad_hor(content, CONTENT_PADDING, 0);
  lv_obj_set_style_pad_top(content, 14, 0);
  lv_obj_set_style_pad_bottom(content, 20, 0);
  lv_obj_set_flex_flow(content, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(content, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

  buildReadings(content);
  LOG_PRINTLN("Readings built.");
  buildSetPointSlider(content);
  LOG_PRINTLN("Slider built.");
  buildControls(content);
  LOG_PRINTLN("Controls built.");

  settings.begin(*this);
  settings.applyState(thermostatState);
  LOG_PRINTLN("Settings built.");
  notifications.begin(communicatorRef);

  refreshDial();
  refreshModeButtons();
  refreshFanButton();
  refreshSensorCard();

  lastTouchTime = millis();
  lvglReady = true;
  LOG_PRINTLN("LVGL initialized.");
}

void Ui::tick()
{
  if (!backlightOn)
  {
    return;
  }

  lv_timer_handler();
  if (backlightOn && millis() - lastTouchTime >= DISPLAY_IDLE_TIMEOUT_MS)
  {
    ioExtension.setOutput(IoExtensionPin::BACKLIGHT, false);
    backlightOn = false;
    // Nothing left needs the fast clock until the next touch.
    setCpuFrequencyMhz(CPU_FREQUENCY_MHZ_IDLE);
  }
}

bool Ui::prepareForDeepSleep()
{
  ioExtension.setOutput(IoExtensionPin::BACKLIGHT, false);
  backlightOn = false;

  // The wake level can only be read while the controller is still awake.
  bool activeHigh;
  if (!touch.readInterruptLevel(activeHigh))
  {
    LOG_PRINTLN("Cannot read touch wake polarity; not entering deep sleep.");
    restoreAfterSleepPrep();
    return false;
  }

  if (!panel.end())
  {
    restoreAfterSleepPrep();
    return false;
  }
  panelStopped = true;

#if HMI_TOUCH_SLEEP_WHILE_IDLE
  // Deep sleep reboots the ESP32 but leaves the touch controller powered, so it has to be put into its
  // low-power mode explicitly or its running current is paid for the entire sleep window. The guide
  // requires a reset before switching modes, and the reset is also what reloads the config area that the
  // gesture setup is written into.
  resetTouch();
  if (!touch.configureGesture() || !touch.enterGestureMode())
  {
    LOG_PRINTLN("GT911 would not enter gesture mode; staying awake instead of burning its idle current.");
    restoreAfterSleepPrep();
    return false;
  }
  // The polarity read above belongs to Normal-mode touch reporting. A gesture wake pulse is documented as
  // INT going high, so once Gesture mode is entered that is the level EXT0 has to watch; keeping an
  // active-low configuration here would arm EXT0 on the idle level and wake instantly.
  activeHigh = true;
#endif

  if (esp_sleep_enable_ext0_wakeup(GPIO_NUM_4, activeHigh ? 1 : 0) != ESP_OK)
  {
    restoreAfterSleepPrep();
    return false;
  }

  // The pad has to be biased against the idle level or the ESP32 can't see the transition while asleep.
  if (activeHigh)
  {
    rtc_gpio_pullup_dis(GPIO_NUM_4);
    rtc_gpio_pulldown_en(GPIO_NUM_4);
  }
  else
  {
    rtc_gpio_pullup_en(GPIO_NUM_4);
    rtc_gpio_pulldown_dis(GPIO_NUM_4);
  }
  return true;
}

void Ui::restoreAfterSleepPrep()
{
  // Hand the wake pad back to the touch controller before anything tries to use the INT line again.
  esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_EXT0);
  rtc_gpio_deinit(GPIO_NUM_4);
  pinMode(TOUCH_INT_PIN, INPUT);

  // Gesture mode can only be left by resetting the chip, and the reset is what restores the config area
  // the gesture setup was written into.
  resetTouch();

  // The panel restart inside wakeScreen() only makes sense once there is a frame buffer to restart with;
  // with LVGL absent the fallback is to leave the display dark and let the caller bring the whole UI up.
  if (lvglReady)
  {
    wakeScreen();
  }
}

void Ui::wakeScreen()
{
  setCpuFrequencyMhz(CPU_FREQUENCY_MHZ_ACTIVE);

  if (panelStopped)
  {
    if (!panel.begin())
    {
      LOG_PRINTLN("Failed to restart RGB panel after sleep.");
      return;
    }
    panelStopped = false;
    if (lvglReady)
    {
      lv_obj_invalidate(lv_screen_active());
      lv_refr_now(nullptr);
    }
    if (!panel.synchronize())
    {
      return;
    }
  }

  ioExtension.setOutput(IoExtensionPin::BACKLIGHT, true);
  backlightOn = true;
  suppressTouchUntilRelease = true;
  lastTouchTime = millis();
}

SleepResult Ui::sleepFor(uint64_t microseconds)
{
  int16_t touchX, touchY;
  if (touch.read(touchX, touchY))
  {
    return SleepResult::WokeByTouch;
  }

  bool activeHigh;
  if (!touch.readInterruptLevel(activeHigh))
  {
    LOG_PRINTLN("Cannot read touch wake polarity; skipping sleep.");
    return SleepResult::NotAttempted;
  }

  if (!panel.end())
  {
    restoreAfterSleepPrep();
    return SleepResult::NotAttempted;
  }
  panelStopped = true;

#if HMI_TOUCH_SLEEP_WHILE_IDLE
  resetTouch();
  if (!touch.configureGesture() || !touch.enterGestureMode())
  {
    LOG_PRINTLN("GT911 would not enter gesture mode; staying awake instead of burning its idle current.");
    restoreAfterSleepPrep();
    return SleepResult::NotAttempted;
  }
  // A gesture wake pulse is INT going high, whatever the Normal-mode polarity configured above.
  activeHigh = true;
#endif

  esp_err_t error = esp_sleep_enable_ext0_wakeup(GPIO_NUM_4, activeHigh ? 1 : 0);
  if (error == ESP_OK)
  {
    if (activeHigh)
    {
      rtc_gpio_pullup_dis(GPIO_NUM_4);
      rtc_gpio_pulldown_en(GPIO_NUM_4);
    }
    else
    {
      rtc_gpio_pullup_en(GPIO_NUM_4);
      rtc_gpio_pulldown_dis(GPIO_NUM_4);
    }
    error = esp_sleep_enable_timer_wakeup(microseconds);
  }

  if (error == ESP_OK)
  {
    LOG_PRINTLN("Hmi entering light sleep.");
    error = esp_light_sleep_start();
  }

  esp_sleep_wakeup_cause_t cause = esp_sleep_get_wakeup_cause();
  esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_EXT0);
  esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_TIMER);
  rtc_gpio_deinit(GPIO_NUM_4);
  pinMode(TOUCH_INT_PIN, INPUT);

#if HMI_TOUCH_SLEEP_WHILE_IDLE
  // The controller is still in Gesture mode, where it reports no coordinates, so it has to be reset before
  // touch works again. Its gesture register is read first, because that is the only evidence of what the
  // INT pulse actually was.
  uint8_t gesture = 0;
  if (cause == ESP_SLEEP_WAKEUP_EXT0)
  {
    touch.readGesture(gesture);
  }
#endif

  if (error != ESP_OK)
  {
    LOG_PRINTF("Hmi light sleep failed: %s\n", esp_err_to_name(error));
    restoreAfterSleepPrep();
    return SleepResult::NotAttempted;
  }

#if HMI_TOUCH_SLEEP_WHILE_IDLE
  resetTouch();

  if (cause == ESP_SLEEP_WAKEUP_EXT0)
  {
    // A pulse with no gesture behind it is noise, not a wake request; leaving it as a timer wake keeps the
    // screen dark instead of relighting on every spurious edge.
    return gesture != 0 ? SleepResult::WokeByTouch : SleepResult::WokeByTimer;
  }
#else
  // Without Gesture mode the controller kept reporting coordinates, so an EXT0 edge is an ordinary touch
  // and the pending point must survive - resetting the chip here would discard it.
  if (cause == ESP_SLEEP_WAKEUP_EXT0)
  {
    return SleepResult::WokeByTouch;
  }
#endif

  return SleepResult::WokeByTimer;
}

void Ui::buildHeader(lv_obj_t *parent)
{
  lv_obj_t *bar = lv_obj_create(parent);
  lv_obj_remove_style_all(bar);
  lv_obj_set_size(bar, LV_PCT(100), 52);
  lv_obj_set_style_pad_hor(bar, 20, 0);
  lv_obj_set_style_pad_gap(bar, 16, 0);
  lv_obj_set_style_border_side(bar, LV_BORDER_SIDE_BOTTOM, 0);
  lv_obj_set_style_border_width(bar, 1, 0);
  lv_obj_set_style_border_color(bar, UiTheme::borderSubtle(), 0);
  lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(bar, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

  lv_obj_t *title = lv_label_create(bar);
  lv_label_set_text(title, "Kelvin");
  lv_obj_set_style_text_font(title, UiTheme::fontLabel(), 0);
  lv_obj_set_style_text_color(title, UiTheme::textMain(), 0);

  lv_obj_t *spacer = lv_obj_create(bar);
  lv_obj_remove_style_all(spacer);
  lv_obj_set_size(spacer, 0, 1);
  lv_obj_set_flex_grow(spacer, 1);

  statusBadge = lv_label_create(bar);
  lv_obj_set_style_text_font(statusBadge, UiTheme::fontBody(), 0);
  lv_obj_set_style_pad_hor(statusBadge, 14, 0);
  lv_obj_set_style_pad_ver(statusBadge, 4, 0);
  lv_obj_set_style_radius(statusBadge, 20, 0);
  lv_obj_set_style_border_width(statusBadge, 1, 0);

  batteryLabel = lv_label_create(bar);
  lv_obj_set_style_text_font(batteryLabel, UiTheme::fontBody(), 0);
  lv_obj_set_style_text_color(batteryLabel, UiTheme::textMuted(), 0);
  lv_label_set_text(batteryLabel, "");
}

void Ui::buildReadings(lv_obj_t *parent)
{
  lv_obj_t *row = lv_obj_create(parent);
  lv_obj_remove_style_all(row);
  lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);

  currentTempLabel = lv_label_create(row);
  lv_obj_set_style_text_font(currentTempLabel, UiTheme::fontHuge(), 0);
  lv_obj_set_style_text_color(currentTempLabel, UiTheme::textMain(), 0);

  lv_obj_t *stats = lv_obj_create(row);
  lv_obj_remove_style_all(stats);
  lv_obj_set_size(stats, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_style_pad_bottom(stats, 12, 0);
  lv_obj_set_style_pad_gap(stats, 36, 0);
  lv_obj_set_flex_flow(stats, LV_FLEX_FLOW_ROW);

  createStat(stats, "Humidity", &humidityLabel);
  createStat(stats, "CO2", &co2Label);
  createStat(stats, "Sensor", &onboardLabel);
}

void Ui::buildSetPointSlider(lv_obj_t *parent)
{
  const int sliderWidth = DISPLAY_HORIZONTAL_RESOLUTION - 2 * CONTENT_PADDING - 2 * KNOB_INSET;

  lv_obj_t *area = lv_obj_create(parent);
  lv_obj_remove_style_all(area);
  lv_obj_set_size(area, LV_PCT(100), SLIDER_AREA_HEIGHT);
  lv_obj_remove_flag(area, LV_OBJ_FLAG_SCROLLABLE);

  // Where the current temperature sits on the same scale as the set point(s) - positioned in refreshSetPointSlider().
  currentMarker = lv_obj_create(area);
  lv_obj_remove_style_all(currentMarker);
  lv_obj_set_size(currentMarker, 2, 26);
  lv_obj_set_y(currentMarker, SLIDER_Y - 24);
  lv_obj_set_style_bg_color(currentMarker, UiTheme::textMuted(), 0);
  lv_obj_set_style_bg_opa(currentMarker, LV_OPA_COVER, 0);

  currentMarkerLabel = lv_label_create(area);
  lv_obj_set_style_text_font(currentMarkerLabel, UiTheme::fontBody(), 0);
  lv_obj_set_style_text_color(currentMarkerLabel, UiTheme::textMuted(), 0);

  setPointSlider = lv_slider_create(area);
  lv_obj_set_size(setPointSlider, sliderWidth, SLIDER_TRACK_HEIGHT);
  lv_obj_set_pos(setPointSlider, KNOB_INSET, SLIDER_Y);
  lv_slider_set_range(setPointSlider, sliderMin(), sliderMax());
  lv_obj_set_ext_click_area(setPointSlider, 24);
  lv_obj_set_style_bg_color(setPointSlider, UiTheme::bgPanel(), LV_PART_MAIN);
  lv_obj_set_style_bg_opa(setPointSlider, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_set_style_bg_opa(setPointSlider, LV_OPA_COVER, LV_PART_INDICATOR);
  lv_obj_set_style_bg_color(setPointSlider, UiTheme::textMain(), LV_PART_KNOB);
  lv_obj_set_style_bg_opa(setPointSlider, LV_OPA_COVER, LV_PART_KNOB);
  lv_obj_set_style_border_width(setPointSlider, 6, LV_PART_KNOB);
  lv_obj_set_style_pad_all(setPointSlider, KNOB_RADIUS - SLIDER_TRACK_HEIGHT / 2, LV_PART_KNOB);
  lv_obj_add_flag(setPointSlider, LV_OBJ_FLAG_SEND_DRAW_TASK_EVENTS);
  lv_obj_add_event_cb(setPointSlider, handleSliderEvent, LV_EVENT_ALL, this);

  lv_obj_t *ends = lv_obj_create(area);
  lv_obj_remove_style_all(ends);
  lv_obj_set_size(ends, LV_PCT(100), LV_SIZE_CONTENT);
  lv_obj_set_y(ends, SLIDER_Y + KNOB_RADIUS + 14);
  lv_obj_set_style_pad_hor(ends, KNOB_INSET, 0);
  lv_obj_set_flex_flow(ends, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(ends, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

  char endText[16];
  sliderMinLabel = lv_label_create(ends);
  formatWholeTemperature(sliderMin(), endText, sizeof(endText));
  lv_label_set_text(sliderMinLabel, endText);
  lv_obj_set_style_text_font(sliderMinLabel, UiTheme::fontBody(), 0);
  lv_obj_set_style_text_color(sliderMinLabel, UiTheme::textMuted(), 0);

  setPointReadout = lv_label_create(ends);
  lv_obj_set_style_text_font(setPointReadout, UiTheme::fontLabel(), 0);

  sliderMaxLabel = lv_label_create(ends);
  formatWholeTemperature(sliderMax(), endText, sizeof(endText));
  lv_label_set_text(sliderMaxLabel, endText);
  lv_obj_set_style_text_font(sliderMaxLabel, UiTheme::fontBody(), 0);
  lv_obj_set_style_text_color(sliderMaxLabel, UiTheme::textMuted(), 0);
}

void Ui::buildControls(lv_obj_t *parent)
{
  lv_obj_t *bar = lv_obj_create(parent);
  lv_obj_remove_style_all(bar);
  lv_obj_set_size(bar, LV_PCT(100), 96);
  lv_obj_set_style_pad_gap(bar, 16, 0);
  lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW);

  // Modes are one segmented control: a shared rounded track with the selected segment filled in.
  lv_obj_t *segments = lv_obj_create(bar);
  lv_obj_remove_style_all(segments);
  lv_obj_set_size(segments, 0, LV_PCT(100));
  lv_obj_set_flex_grow(segments, 4);
  lv_obj_set_style_pad_all(segments, 6, 0);
  lv_obj_set_style_pad_gap(segments, 6, 0);
  lv_obj_set_style_radius(segments, 8, 0);
  lv_obj_set_style_bg_color(segments, UiTheme::bgPanel(), 0);
  lv_obj_set_style_bg_opa(segments, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(segments, 1, 0);
  lv_obj_set_style_border_color(segments, UiTheme::borderSubtle(), 0);
  lv_obj_set_flex_flow(segments, LV_FLEX_FLOW_ROW);

  static const char *labels[MODE_BUTTON_COUNT] = {"Auto", "Heat", "Cool", "Off"};
  static const RunMode modes[MODE_BUTTON_COUNT] = {RunMode::Automatic, RunMode::Heating, RunMode::Cooling, RunMode::Off};

  for (size_t i = 0; i < MODE_BUTTON_COUNT; i++)
  {
    modeButtons[i] = UiWidgets::createFlatButton(segments, labels[i], 6);
    lv_obj_set_flex_grow(modeButtons[i], 1);
    modeButtonBindings[i] = {this, modes[i]};
    lv_obj_add_event_cb(modeButtons[i], handleModeButtonClicked, LV_EVENT_CLICKED, &modeButtonBindings[i]);
  }

  fanButton = UiWidgets::createFlatButton(bar, "", 8, &fanButtonLabel);
  lv_obj_set_flex_grow(fanButton, 1);
  lv_obj_set_style_bg_opa(fanButton, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(fanButton, 1, 0);
  lv_obj_add_event_cb(fanButton, handleFanButtonClicked, LV_EVENT_CLICKED, this);

  lv_obj_t *gearLabel = nullptr;
  gearButton = UiWidgets::createFlatButton(bar, LV_SYMBOL_EDIT, 8, &gearLabel);
  lv_obj_add_state(gearButton, LV_STATE_DISABLED);
  lv_obj_set_style_opa(gearButton, LV_OPA_40, LV_STATE_DISABLED);
  lv_obj_set_size(gearButton, 96, LV_PCT(100));
  lv_obj_set_style_bg_color(gearButton, UiTheme::bgPanel(), 0);
  lv_obj_set_style_bg_opa(gearButton, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(gearButton, 1, 0);
  lv_obj_set_style_border_color(gearButton, UiTheme::borderSubtle(), 0);
  lv_obj_set_style_text_font(gearLabel, UiTheme::fontValue(), 0);
  lv_obj_set_style_text_color(gearLabel, UiTheme::textMain(), 0);
  lv_obj_add_event_cb(gearButton, handleSettingsButtonClicked, LV_EVENT_CLICKED, this);
}

void Ui::refreshDial()
{
  lv_color_t accent = UiTheme::accentIdle();
  bool showBadge = false;
  const char *badgeText = "";

  if (controlState.state == ControlState::Heating)
  {
    accent = UiTheme::accentHeat();
    showBadge = true;
    badgeText = "HEATING";
  }
  else if (controlState.state == ControlState::Cooling)
  {
    accent = UiTheme::accentCool();
    showBadge = true;
    badgeText = "COOLING";
  }

  lv_obj_set_style_text_color(statusBadge, accent, 0);

  if (showBadge)
  {
    lv_label_set_text(statusBadge, badgeText);
    lv_obj_set_style_text_color(statusBadge, UiTheme::textMain(), 0);
    lv_obj_set_style_bg_color(statusBadge, accent, 0);
    lv_obj_set_style_bg_opa(statusBadge, LV_OPA_30, 0);
    lv_obj_set_style_border_color(statusBadge, accent, 0);
    lv_obj_remove_flag(statusBadge, LV_OBJ_FLAG_HIDDEN);
  }
  else
  {
    lv_obj_add_flag(statusBadge, LV_OBJ_FLAG_HIDDEN);
  }

  // The dial shows the system-wide average environment (every sensor, including this panel's own), not just
  // this device's local reading - that only ever appears in the "Onboard Sensor" card below.
  char buffer[32];
  if (controlState.hasEnvironmentTemperature)
  {
    formatTemperature(controlState.environmentTemperatureC, buffer, sizeof(buffer));
    lv_label_set_text(currentTempLabel, buffer);
  }
  else if (hasEnvironmentReading)
  {
    formatTemperature(environmentTemperatureC, buffer, sizeof(buffer));
    lv_label_set_text(currentTempLabel, buffer);
  }
  else
  {
    lv_label_set_text(currentTempLabel, "--");
  }

  // The hero temperature and these stats are the system-wide average (every sensor, including this panel's
  // own); only the "Onboard" stat is this device's local reading.
  if (controlState.hasHumidity)
  {
    snprintf(buffer, sizeof(buffer), "%.0f%%", controlState.humidityPercentage);
    lv_label_set_text(humidityLabel, buffer);
  }
  else
  {
    lv_label_set_text(humidityLabel, "--");
  }

  if (controlState.hasCO2)
  {
    snprintf(buffer, sizeof(buffer), "%.0f ppm", controlState.co2LevelPpm);
    lv_label_set_text(co2Label, buffer);
  }
  else
  {
    lv_label_set_text(co2Label, "--");
  }

  refreshSetPointSlider();
}

void Ui::refreshSetPointSlider()
{
  RunMode mode = thermostatState.mode;
  const SetPointState *heating = thermostatState.findSetPoint(RunType::Heating);
  const SetPointState *cooling = thermostatState.findSetPoint(RunType::Cooling);

  bool range = mode == RunMode::Automatic;
  const SetPointState *single = mode == RunMode::Cooling ? cooling : heating;
  bool usable = range ? (heating != nullptr && cooling != nullptr)
                      : ((mode == RunMode::Heating || mode == RunMode::Cooling) && single != nullptr);

  lv_color_t color = UiTheme::accentIdle();
  if (usable)
  {
    color = range ? UiTheme::sliderRange() : (mode == RunMode::Cooling ? UiTheme::sliderCool() : UiTheme::sliderHeat());
  }
  lv_obj_set_style_bg_color(setPointSlider, color, LV_PART_INDICATOR);
  lv_obj_set_style_border_color(setPointSlider, color, LV_PART_KNOB);
  lv_obj_set_style_text_color(setPointReadout, lv_color_eq(color, UiTheme::accentIdle()) ? UiTheme::textMuted() : color, 0);
  lv_obj_set_style_opa(setPointSlider, usable ? LV_OPA_COVER : LV_OPA_40, 0);

  if (usable)
  {
    lv_obj_remove_state(setPointSlider, LV_STATE_DISABLED);
  }
  else
  {
    lv_obj_add_state(setPointSlider, LV_STATE_DISABLED);
  }

  lv_slider_set_mode(setPointSlider, range ? LV_SLIDER_MODE_RANGE : LV_SLIDER_MODE_NORMAL);

  // A drag in progress owns the knobs and readout - incoming pushes must not snap them back mid-gesture.
  if (!sliderDragging)
  {
    char readout[32];
    if (!usable)
    {
      lv_label_set_text(setPointReadout, mode == RunMode::Off || mode == RunMode::Disabled ? "System off" : "No set point");
    }
    else if (range)
    {
      int32_t low = clampSliderValue(TemperatureFormat::convertToPreferredUnit(heating->targetTemperatureC));
      int32_t high = clampSliderValue(TemperatureFormat::convertToPreferredUnit(cooling->targetTemperatureC));
      lv_slider_set_left_value(setPointSlider, low, LV_ANIM_OFF);
      lv_slider_set_value(setPointSlider, high, LV_ANIM_OFF);
      formatReadout(readout, sizeof(readout), true, low, high);
      lv_label_set_text(setPointReadout, readout);
    }
    else
    {
      int32_t value = clampSliderValue(TemperatureFormat::convertToPreferredUnit(single->targetTemperatureC));
      lv_slider_set_value(setPointSlider, value, LV_ANIM_OFF);
      formatReadout(readout, sizeof(readout), false, value, value);
      lv_label_set_text(setPointReadout, readout);
    }
  }

  refreshSliderTrack();

  bool hasCurrent = controlState.hasEnvironmentTemperature || hasEnvironmentReading;
  if (hasCurrent)
  {
    float currentC = controlState.hasEnvironmentTemperature ? controlState.environmentTemperatureC : environmentTemperatureC;
    float current = TemperatureFormat::presentAsPreferredUnit(currentC);
    float fraction = (current - sliderMin()) / (float)(sliderMax() - sliderMin());
    fraction = fraction < 0.0f ? 0.0f : (fraction > 1.0f ? 1.0f : fraction);
    const int sliderWidth = DISPLAY_HORIZONTAL_RESOLUTION - 2 * CONTENT_PADDING - 2 * KNOB_INSET;

    char text[24];
    snprintf(text, sizeof(text), "now %.1f%s", current, TemperatureFormat::unitSymbol());
    lv_label_set_text(currentMarkerLabel, text);
    lv_obj_set_x(currentMarker, KNOB_INSET + (int)(fraction * sliderWidth) - 1);
    lv_obj_update_layout(currentMarkerLabel);
    lv_obj_align_to(currentMarkerLabel, currentMarker, LV_ALIGN_OUT_TOP_MID, 0, -2);
    lv_obj_remove_flag(currentMarker, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(currentMarkerLabel, LV_OBJ_FLAG_HIDDEN);
  }
  else
  {
    lv_obj_add_flag(currentMarker, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(currentMarkerLabel, LV_OBJ_FLAG_HIDDEN);
  }
}

void Ui::refreshSliderTrack()
{
  bool range = thermostatState.mode == RunMode::Automatic && !lv_obj_has_state(setPointSlider, LV_STATE_DISABLED);
  bool cooling = thermostatState.mode == RunMode::Cooling && !lv_obj_has_state(setPointSlider, LV_STATE_DISABLED);
  lv_obj_set_style_bg_color(setPointSlider, range ? UiTheme::sliderHeat() : (cooling ? UiTheme::sliderCool() : UiTheme::bgPanel()), LV_PART_MAIN);
  if (cooling)
    lv_obj_set_style_bg_color(setPointSlider, UiTheme::bgPanel(), LV_PART_INDICATOR);
  lv_obj_set_style_bg_grad_dir(setPointSlider, range ? LV_GRAD_DIR_HOR : LV_GRAD_DIR_NONE, LV_PART_MAIN);
  if (!range)
    return;

  int32_t minimum = lv_slider_get_min_value(setPointSlider);
  int32_t span = lv_slider_get_max_value(setPointSlider) - minimum;
  if (span <= 0)
    return;

  int32_t heatingStop = (lv_slider_get_left_value(setPointSlider) - minimum) * 255 / span;
  int32_t coolingStop = (lv_slider_get_value(setPointSlider) - minimum) * 255 / span;
  lv_obj_set_style_bg_grad_color(setPointSlider, UiTheme::sliderCool(), LV_PART_MAIN);
  lv_obj_set_style_bg_main_stop(setPointSlider, heatingStop, LV_PART_MAIN);
  lv_obj_set_style_bg_grad_stop(setPointSlider, coolingStop, LV_PART_MAIN);
}

float *Ui::findOrAddSetPoint(RunType type)
{
  for (size_t i = 0; i < thermostatState.setPointCount; i++)
  {
    if (thermostatState.setPoints[i].type == type)
    {
      return &thermostatState.setPoints[i].targetTemperatureC;
    }
  }
  if (thermostatState.setPointCount < MAX_SET_POINTS)
  {
    SetPointState &added = thermostatState.setPoints[thermostatState.setPointCount++];
    added.type = type;
    return &added.targetTemperatureC;
  }
  return nullptr;
}

void Ui::commitSliderSetPoints()
{
  auto commit = [this](RunType type, int32_t value)
  {
    float celsius = TemperatureFormat::fromPreferredUnit(value);
    float *stored = findOrAddSetPoint(type);
    if (stored != nullptr)
    {
      *stored = celsius;
    }
    onSetPointAdjusted(type, celsius);
  };

  if (thermostatState.mode == RunMode::Automatic)
  {
    commit(RunType::Heating, lv_slider_get_left_value(setPointSlider));
    commit(RunType::Cooling, lv_slider_get_value(setPointSlider));
  }
  else if (thermostatState.mode == RunMode::Heating || thermostatState.mode == RunMode::Cooling)
  {
    commit(thermostatState.mode == RunMode::Cooling ? RunType::Cooling : RunType::Heating, lv_slider_get_value(setPointSlider));
  }

  refreshDial();
}

void Ui::applyBattery(int level, bool charging)
{
  if (!lvglReady)
    return;

  if (level < 0)
  {
    lv_label_set_text(batteryLabel, "");
    return;
  }

  const char *symbol = level > 87   ? LV_SYMBOL_BATTERY_FULL
                       : level > 62 ? LV_SYMBOL_BATTERY_3
                       : level > 37 ? LV_SYMBOL_BATTERY_2
                       : level > 12 ? LV_SYMBOL_BATTERY_1
                                    : LV_SYMBOL_BATTERY_EMPTY;
  char text[32];
  snprintf(text, sizeof(text), "%s%s  %d%%", charging ? LV_SYMBOL_CHARGE "  " : "", symbol, level);
  lv_label_set_text(batteryLabel, text);
}

void Ui::refreshModeButtons()
{
  bool settingsEnabled = thermostatState.mode == RunMode::Automatic || thermostatState.mode == RunMode::Heating || thermostatState.mode == RunMode::Cooling;
  if (settingsEnabled)
    lv_obj_remove_state(gearButton, LV_STATE_DISABLED);
  else
  {
    lv_obj_add_state(gearButton, LV_STATE_DISABLED);
    if (lv_screen_active() == settings.screen())
      closeSettings();
  }
  static const RunMode modes[MODE_BUTTON_COUNT] = {RunMode::Automatic, RunMode::Heating, RunMode::Cooling, RunMode::Off};

  for (size_t i = 0; i < MODE_BUTTON_COUNT; i++)
  {
    bool selected = thermostatState.mode == modes[i];
    lv_color_t color = UiTheme::accentIdle();
    if (selected)
    {
      switch (modes[i])
      {
      case RunMode::Automatic:
        color = UiTheme::accentSuccess();
        break;
      case RunMode::Heating:
        color = UiTheme::accentHeat();
        break;
      case RunMode::Cooling:
        color = UiTheme::accentCool();
        break;
      default:
        break;
      }
    }
    lv_obj_set_style_bg_color(modeButtons[i], color, 0);
    lv_obj_set_style_bg_opa(modeButtons[i], selected ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    lv_obj_set_style_text_color(lv_obj_get_child(modeButtons[i], 0), UiTheme::textMain(), 0);
    lv_obj_set_style_opa(modeButtons[i], thermostatState.mode == RunMode::Disabled ? LV_OPA_50 : LV_OPA_COVER, 0);
  }
}

void Ui::refreshFanButton()
{
  bool on = thermostatState.fanEnabled;
  lv_label_set_text(fanButtonLabel, on ? "Fan: On" : "Fan: Auto");
  lv_obj_set_style_bg_color(fanButton, on ? UiTheme::accentPrimary() : UiTheme::bgPanel(), 0);
  lv_obj_set_style_bg_opa(fanButton, on ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_color(fanButton, on ? UiTheme::accentPrimary() : UiTheme::borderSubtle(), 0);
  lv_obj_set_style_text_color(fanButtonLabel, UiTheme::textMain(), 0);
  lv_obj_set_style_opa(fanButton, thermostatState.mode == RunMode::Disabled ? LV_OPA_50 : LV_OPA_COVER, 0);
}

void Ui::refreshSensorCard()
{
  if (hasEnvironmentReading)
  {
    char buffer[32];
    formatTemperature(environmentTemperatureC, buffer, sizeof(buffer));
    lv_label_set_text(onboardLabel, buffer);
  }
  else
  {
    lv_label_set_text(onboardLabel, "--");
  }
}

bool Ui::applyThermostatState(const uint8_t *state, size_t stateLength)
{
  ThermostatState parsed;
  if (!ThermostatStateParser::parse(state, stateLength, parsed))
  {
    LOG_PRINTLN("Failed to parse a thermostat state sync (truncated/malformed) - ignoring.");
    return false;
  }

  thermostatState = parsed;
  if (!lvglReady)
    return true;

  refreshDial();
  refreshModeButtons();
  refreshFanButton();
  settings.applyState(thermostatState);
  return true;
}

void Ui::applyControlState(const ControlCallState &state)
{
  if (!lvglReady)
    return;

  controlState = state;
  refreshDial();
}

void Ui::applyEnvironmentAverage(const EnvironmentAverageReading &reading)
{
  if (!lvglReady)
    return;

  // Only the environment/humidity/CO2 fields are refreshed here - the HVAC call state and target
  // temperature stay whatever the last ControlStateChanged push said, since this message doesn't carry them.
  controlState.hasEnvironmentTemperature = true;
  controlState.environmentTemperatureC = reading.temperatureC;
  controlState.hasHumidity = true;
  controlState.humidityPercentage = reading.humidityPercentage;
  controlState.hasCO2 = true;
  controlState.co2LevelPpm = reading.co2LevelPpm;
  refreshDial();
}

void Ui::applyEnvironmentReading(float temperatureC, float humidityPercentage)
{
  hasEnvironmentReading = true;
  environmentTemperatureC = temperatureC;
  environmentHumidityPercentage = humidityPercentage;

  if (!lvglReady)
    return;

  refreshDial();
  refreshSensorCard();
}

void Ui::applyPreferences()
{
  if (!lvglReady)
    return;

  lv_slider_set_range(setPointSlider, sliderMin(), sliderMax());

  char endText[16];
  formatWholeTemperature(sliderMin(), endText, sizeof(endText));
  lv_label_set_text(sliderMinLabel, endText);
  formatWholeTemperature(sliderMax(), endText, sizeof(endText));
  lv_label_set_text(sliderMaxLabel, endText);

  refreshDial();
  refreshSensorCard();
  settings.applyPreferences();
  if (backlightOn)
  {
    lv_refr_now(nullptr);
    panel.synchronize();
  }
}

void Ui::onModeSelected(RunMode mode)
{
  // Optimistic local update - the server will also broadcast an authoritative ThermostatStateChunk back,
  // but reflecting the tap immediately keeps the panel feeling responsive over the ESP-NOW round trip.
  thermostatState.mode = mode;
  refreshModeButtons();
  refreshFanButton();
  refreshDial();

  if (communicator == nullptr)
  {
    return;
  }

  uint8_t buffer[Communicator::MAX_FRAME_CONTENT];
  size_t length = HmiCommandEncoder::encodeSetMode(mode, buffer, sizeof(buffer));
  if (length > 0)
  {
    communicator->send(buffer, length);
  }
}

void Ui::onFanToggled(bool enabled)
{
  thermostatState.fanEnabled = enabled;
  refreshFanButton();

  if (communicator == nullptr)
  {
    return;
  }

  uint8_t buffer[Communicator::MAX_FRAME_CONTENT];
  size_t length = HmiCommandEncoder::encodeSetFanEnabled(enabled, buffer, sizeof(buffer));
  if (length > 0)
  {
    communicator->send(buffer, length);
  }
}

void Ui::onSetPointAdjusted(RunType type, float targetTemperatureC)
{
  if (communicator == nullptr)
  {
    return;
  }

  uint8_t buffer[Communicator::MAX_FRAME_CONTENT];
  size_t length = HmiCommandEncoder::encodeSetSetPoint(type, targetTemperatureC, buffer, sizeof(buffer));
  if (length > 0)
  {
    communicator->send(buffer, length);
  }
}

void Ui::onUpsertSchedule(const uint8_t *scheduleId, RunType type, uint16_t startMinutes, uint16_t endMinutes, float targetTemperatureC)
{
  if (communicator == nullptr)
  {
    return;
  }

  uint8_t buffer[Communicator::MAX_FRAME_CONTENT];
  size_t length =
      HmiCommandEncoder::encodeUpsertSchedule(scheduleId, type, startMinutes, endMinutes, targetTemperatureC, buffer, sizeof(buffer));
  if (length > 0)
  {
    communicator->send(buffer, length);
  }
}

void Ui::onRemoveSchedule(const uint8_t scheduleId[16])
{
  if (communicator == nullptr)
  {
    return;
  }

  uint8_t buffer[Communicator::MAX_FRAME_CONTENT];
  size_t length = HmiCommandEncoder::encodeRemoveSchedule(scheduleId, buffer, sizeof(buffer));
  if (length > 0)
  {
    communicator->send(buffer, length);
  }
}

void Ui::onSetForecastLockouts(const float *heatingLockoutC, const float *coolingLockoutC)
{
  thermostatState.hasHeatingLockout = heatingLockoutC != nullptr;
  thermostatState.heatingLockoutC = heatingLockoutC != nullptr ? *heatingLockoutC : 0.0f;
  thermostatState.hasCoolingLockout = coolingLockoutC != nullptr;
  thermostatState.coolingLockoutC = coolingLockoutC != nullptr ? *coolingLockoutC : 0.0f;

  if (communicator == nullptr)
  {
    return;
  }

  uint8_t buffer[Communicator::MAX_FRAME_CONTENT];
  size_t length = HmiCommandEncoder::encodeSetForecastLockouts(heatingLockoutC, coolingLockoutC, buffer, sizeof(buffer));
  if (length > 0)
  {
    communicator->send(buffer, length);
  }
}

void Ui::openSettings()
{
  if (lv_obj_has_state(gearButton, LV_STATE_DISABLED))
    return;
  settings.applyState(thermostatState);
  settings.reset();
  lv_screen_load(settings.screen());
}

void Ui::closeSettings()
{
  lv_screen_load(mainScreen);
}

void Ui::handleModeButtonClicked(lv_event_t *e)
{
  auto *binding = (ModeButtonBinding *)lv_event_get_user_data(e);
  binding->ui->onModeSelected(binding->mode);
}

void Ui::handleFanButtonClicked(lv_event_t *e)
{
  auto *ui = (Ui *)lv_event_get_user_data(e);
  ui->onFanToggled(!ui->thermostatState.fanEnabled);
}

void Ui::handleSettingsButtonClicked(lv_event_t *e)
{
  ((Ui *)lv_event_get_user_data(e))->openSettings();
}

void Ui::handleSliderEvent(lv_event_t *e)
{
  auto *ui = (Ui *)lv_event_get_user_data(e);
  lv_event_code_t code = lv_event_get_code(e);

  if (code == LV_EVENT_DRAW_TASK_ADDED)
  {
    if (ui->thermostatState.mode != RunMode::Automatic)
      return;
    lv_draw_task_t *task = lv_event_get_draw_task(e);
    auto *descriptor = (lv_draw_dsc_base_t *)lv_draw_task_get_draw_dsc(task);
    if (descriptor->part != LV_PART_KNOB)
      return;

    int32_t minimum = lv_slider_get_min_value(ui->setPointSlider);
    int32_t span = lv_slider_get_max_value(ui->setPointSlider) - minimum;
    if (span <= 0)
      return;
    lv_area_t track;
    lv_area_t thumb;
    lv_obj_get_content_coords(ui->setPointSlider, &track);
    lv_draw_task_get_area(task, &thumb);
    int32_t midpoint = 2 * track.x1 + lv_area_get_width(&track) *
                                          (lv_slider_get_left_value(ui->setPointSlider) + lv_slider_get_value(ui->setPointSlider) - 2 * minimum) / span;
    lv_color_t color = thumb.x1 + thumb.x2 <= midpoint ? UiTheme::sliderHeat() : UiTheme::sliderCool();
    if (lv_draw_task_get_type(task) == LV_DRAW_TASK_TYPE_BORDER)
      ((lv_draw_border_dsc_t *)descriptor)->color = color;
  }
  else if (code == LV_EVENT_PRESSED)
  {
    ui->sliderDragging = true;
  }
  else if (code == LV_EVENT_VALUE_CHANGED)
  {
    char readout[32];
    bool range = ui->thermostatState.mode == RunMode::Automatic;
    formatReadout(readout, sizeof(readout), range, range ? lv_slider_get_left_value(ui->setPointSlider) : 0,
                  lv_slider_get_value(ui->setPointSlider));
    lv_label_set_text(ui->setPointReadout, readout);
    ui->refreshSliderTrack();
  }
  else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST)
  {
    // Send once on release rather than on every step of the drag, to avoid flooding the ESP-NOW link.
    ui->sliderDragging = false;
    ui->commitSliderSetPoints();
  }
}
