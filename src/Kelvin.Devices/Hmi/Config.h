#pragma once

// EspNow Configuration
#define GATEWAY_MAC_ADDRESS_BYTES {0x00, 0x00, 0x00, 0x00, 0x00, 0x00} // replace with your gateway MAC address

// EnvironmentMonitor's shouldSendUpdate() is shared with Node, so it reuses the same knobs even though this
// panel uses light sleep: TIMER_WAKE_INTERVAL_S is really "how often we poll the sensor in
// loop()", HEARTBEAT_INTERVAL_S is "send a reading even if nothing changed" - must stay a whole multiple.
#define TIMER_WAKE_INTERVAL_S 30ULL
#define HEARTBEAT_INTERVAL_S 300ULL

#define DISPLAY_IDLE_TIMEOUT_MS 60000UL

// The workload while the screen is on is LVGL rendering; while it's off it's I2C and radio waits. Node
// makes the same cut and it roughly halves active current, which is the whole idle budget here because
// the panel's logic and PSRAM stay powered in every sleep mode this board supports.
#define CPU_FREQUENCY_MHZ_ACTIVE 240
#define CPU_FREQUENCY_MHZ_IDLE 80

// How the ESP32 waits out the screen-off window.
//
// LIGHT keeps RAM alive, so touch wake is instant and the UI page survives - but it also keeps the PSRAM,
// the panel's logic and the board's 3.3V rail fully powered, which is where the idle current actually is.
// DEEP powers the module down between sensor polls, so wake is a cold reboot (~1s, display and touch fully
// re-initialized) and the UI is skipped entirely on timer wakes.
//
// Both are supported so the real drain can be measured against either; see the README's battery section.
#define HMI_SLEEP_MODE_LIGHT 0
#define HMI_SLEEP_MODE_DEEP 1
#define HMI_SLEEP_MODE HMI_SLEEP_MODE_LIGHT

// Puts the GT911 into Gesture mode (0x8040 = 0x08) for the whole sleep window instead of leaving it
// running. Gesture mode is what makes touch wake work at all: the programming guide's plain Sleep mode
// (0x05) says the host "can be awakened only by pressing Power key (or Home key)", and this board has
// neither. In Gesture mode a swipe or double-tap drives INT high for at least 250us, which is the level
// change the ESP32's EXT0 wake source watches for.
//
// Turning this off leaves the controller in Normal mode for the whole window, which costs several mA -
// several times the rest of the idle budget - but is the fallback if a board revision refuses the gesture
// configuration. See the README's "Touch wake via GT911 gesture mode".
#define HMI_TOUCH_SLEEP_WHILE_IDLE 1

// This board (ESP32-S3-Touch-LCD-7B) uses an "IO EXTENSION" helper chip for backlight,
// touch reset, LCD reset, SD card CS, and battery ADC - confirmed via Waveshare's official Arduino demo
// source (github.com/waveshareteam/ESP32-S3-Touch-LCD-7B, examples/06_LCD and 08_TOUCH: io_extension.h/
// .cpp) to be a single-I2C-address, register-mapped chip (Mode=0x02, Output=0x03, Input=0x04, PWM=0x05,
// ADC=0x06 - NOT CH422G's multi-address protocol, which only applies to the plain "-7" board). This
// confirms the ORIGINAL "CH32V003-like helper MCU" identification was right; an earlier session's
// "correction" to CH422G/0x20 was based on the wrong (non-B) board's library profile - don't repeat that
// mistake. `Hmi/src/io/IoExtension.h` implements the Mode/Output registers (backlight, touch reset);
// BatteryMonitor uses an external LC709203F instead of the helper chip's battery ADC.
#define IO_EXPANDER_SDA_PIN 8
#define IO_EXPANDER_SCL_PIN 9
#define IO_EXPANDER_I2C_ADDRESS 0x24

// LC709203F APA (register 0x0B): the gauge's adjustment for the impedance around the battery. 0x36 is the
// largest typical value in the datasheet's table, which ends at 3000mAh per cell. It is not a capacity in
// mAh and cannot be set to 10000. The gauge has no current sense, so its percentage is a model output
// rather than a charge measurement - see the README's "Fuel gauge accuracy" section before changing this.
#define BATTERY_PACK_APA 0x36
#define BATTERY_TEMPERATURE_C 25.0f

// LC709203F battery profile register (0x12): 0x0000 = 3.8V nominal/4.35V charge, 0x0001 = 3.7V
// nominal/4.2V charge. 0x0001 matches this 3.7V LiPo pack and Adafruit's library default. Writing this
// register re-initializes the gauge, so BatteryMonitor only writes it after a gauge power loss.
#define BATTERY_PROFILE 0x0001

// The gauge has no current sense, so charging is inferred from the percentage it reports. A single
// reading can move a few tenths just from display load sagging the cell, so the charging indicator
// only follows a sustained move of at least this much, in units of 0.1%. On a 10000mAh pack, 1% is
// roughly 10-20 minutes of charge or discharge - the bolt lags a plug change by that much.
#define BATTERY_CHARGE_DETECT_TENTHS 10

// The SHT40 is wired to the board's I2C port, so it shares the IO_EXPANDER_SDA_PIN/SCL_PIN bus above
// (address 0x44, set by EnvironmentMonitor::begin) - Hmi.ino passes that same Wire to the monitor.

// Confirmed via Waveshare's official ESP32-S3-Touch-LCD-7B Arduino demo (rgb_lcd_port.h: EXAMPLE_LCD_H_RES/
// V_RES) - 1024x600. `src/display/RgbPanel.cpp` carries the matching RGB timing/pin configuration - these
// two values MUST keep matching what's configured there.
#define DISPLAY_HORIZONTAL_RESOLUTION 1024
#define DISPLAY_VERTICAL_RESOLUTION 600

// uncomment to print debug messages to serial
// #define DEBUG 1
