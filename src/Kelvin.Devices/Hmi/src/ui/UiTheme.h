#pragma once

#include <lvgl.h>

// Generated 96px JetBrains Mono digits, sign, decimal, degree, C and F - see fonts/.
LV_FONT_DECLARE(lv_font_jetbrains_mono_96_digits);
// Generated 14px Montserrat subscript two (U+2082), which LVGL's built-in Montserrat fonts leave out - see fonts/.
LV_FONT_DECLARE(lv_font_montserrat_14_subscripts);

// Mirrors Kelvin.Client's app/styles.css `:root` design tokens (see the kelvin-client repo memory note) so
// the panel's look and feel stays consistent with the web app, adjusted only where the embedded display
// needs it (e.g. no CSS custom properties, so these are plain functions instead).
namespace UiTheme
{
  inline lv_color_t bgDark() { return lv_color_hex(0x0b101d); }
  inline lv_color_t bgPanel() { return lv_color_hex(0x0f172a); }
  inline lv_color_t textMain() { return lv_color_hex(0xf8fafc); }
  inline lv_color_t textMuted() { return lv_color_hex(0x94a3b8); }
  inline lv_color_t accentHeat() { return lv_color_hex(0xf97316); }
  inline lv_color_t accentCool() { return lv_color_hex(0x3b82f6); }
  inline lv_color_t accentIdle() { return lv_color_hex(0x475569); }
  inline lv_color_t sliderHeat() { return lv_color_hex(0xb89174); }
  inline lv_color_t sliderCool() { return lv_color_hex(0x819cbb); }
  inline lv_color_t sliderRange() { return lv_color_hex(0x708f7f); }
  inline lv_color_t borderSubtle() { return lv_color_hex(0x334155); }
  inline lv_color_t accentPrimary() { return lv_color_hex(0x2563eb); }
  inline lv_color_t accentPrimaryStrong() { return lv_color_hex(0x1d4ed8); }
  inline lv_color_t accentSuccess() { return lv_color_hex(0x22c55e); }
  inline lv_color_t accentInfo() { return lv_color_hex(0x93c5fd); }
  inline lv_color_t accentDanger() { return lv_color_hex(0xef4444); }
  inline lv_color_t accentDangerStrong() { return lv_color_hex(0xb91c1c); }
  inline lv_color_t textOnPrimaryStrong() { return lv_color_hex(0xeff6ff); }

  inline lv_color_t sliderAccent(lv_color_t accent)
  {
    if (lv_color_eq(accent, accentHeat()))
      return sliderHeat();
    if (lv_color_eq(accent, accentCool()) || lv_color_eq(accent, accentPrimary()))
      return sliderCool();
    if (lv_color_eq(accent, accentSuccess()))
      return sliderRange();
    return accent;
  }

  // Only Montserrat 14/20/32/48 are enabled in lv_conf.h (see Hmi.bat) - keep to these four sizes.
  // LVGL's built-in fonts are const, so the fallback that supplies the subscript is set on a copy.
  inline const lv_font_t *fontBody()
  {
    static const lv_font_t font = []
    {
      lv_font_t copy = lv_font_montserrat_14;
      copy.fallback = &lv_font_montserrat_14_subscripts;
      return copy;
    }();
    return &font;
  }
  inline const lv_font_t *fontLabel() { return &lv_font_montserrat_20; }
  inline const lv_font_t *fontValue() { return &lv_font_montserrat_32; }
  inline const lv_font_t *fontHero() { return &lv_font_montserrat_48; }
  inline const lv_font_t *fontHuge() { return &lv_font_jetbrains_mono_96_digits; }
}
