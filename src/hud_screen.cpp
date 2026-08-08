#include "hud_screen.h"

#include <lvgl.h>
#include <stdio.h>

namespace {

// Colors matched to ../obd2/lib/hud_view.dart's Material constants.
constexpr uint32_t kAccent = 0x18FFFF;     // cyanAccent (default hudColor)
constexpr uint32_t kOrange = 0xFFAB40;     // orangeAccent (no-MAF banner)
constexpr uint32_t kRed = 0xFF5252;        // redAccent (error text)
constexpr uint32_t kWhite54 = 0xB0B0B0;    // approximation, no alpha blending
constexpr uint32_t kWhite38 = 0x808080;
constexpr uint32_t kTrackBg = 0x242424;    // approximates Colors.white12 on black

lv_obj_t* g_content = nullptr;       // connected-state widgets
lv_obj_t* g_disconnected = nullptr;  // "Connection lost..." widgets

lv_obj_t* g_banner = nullptr;
lv_obj_t* g_kmlValue = nullptr;
lv_obj_t* g_throttleLabel = nullptr;
lv_obj_t* g_throttleBar = nullptr;
lv_obj_t* g_errorLabel = nullptr;

struct StatWidgets {
  lv_obj_t* value;
  lv_obj_t* caption;
};
StatWidgets g_speedStat;
StatWidgets g_lphStat;
StatWidgets g_rpmStat;

StatWidgets makeStat(lv_obj_t* parent, lv_coord_t x, lv_coord_t y,
                      const char* caption) {
  StatWidgets s;
  s.value = lv_label_create(parent);
  lv_obj_set_style_text_font(s.value, &lv_font_montserrat_24, 0);
  lv_obj_set_style_text_color(s.value, lv_color_white(), 0);
  lv_obj_align(s.value, LV_ALIGN_TOP_LEFT, x, y);
  lv_label_set_text(s.value, "0");

  s.caption = lv_label_create(parent);
  lv_obj_set_style_text_font(s.caption, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_color(s.caption, lv_color_hex(kWhite38), 0);
  lv_obj_align_to(s.caption, s.value, LV_ALIGN_OUT_BOTTOM_MID, 0, 2);
  lv_label_set_text(s.caption, caption);
  return s;
}

}  // namespace

namespace HudScreen {

void init() {
  lv_obj_t* screen = lv_scr_act();
  lv_obj_set_style_bg_color(screen, lv_color_black(), 0);
  lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);

  // --- Connected content ---
  g_content = lv_obj_create(screen);
  lv_obj_remove_style_all(g_content);
  lv_obj_set_size(g_content, LV_PCT(100), LV_PCT(100));
  lv_obj_set_style_bg_opa(g_content, LV_OPA_TRANSP, 0);
  lv_obj_clear_flag(g_content, LV_OBJ_FLAG_SCROLLABLE);

  g_banner = lv_label_create(g_content);
  lv_obj_set_style_text_font(g_banner, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_color(g_banner, lv_color_hex(kOrange), 0);
  lv_obj_set_width(g_banner, 460);
  lv_label_set_long_mode(g_banner, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_align(g_banner, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(g_banner, LV_ALIGN_TOP_MID, 0, 2);
  // "No MAF - using speed-density estimate (QR25)" -- plain hyphen, the
  // built-in LVGL font glyph set has no em dash.
  lv_label_set_text(g_banner, "No MAF - using speed-density estimate (QR25)");
  lv_obj_add_flag(g_banner, LV_OBJ_FLAG_HIDDEN);

  g_kmlValue = lv_label_create(g_content);
  lv_obj_set_style_text_font(g_kmlValue, &lv_font_montserrat_48, 0);
  lv_obj_set_style_text_color(g_kmlValue, lv_color_hex(kAccent), 0);
  lv_obj_align(g_kmlValue, LV_ALIGN_TOP_MID, 0, 20);
  lv_label_set_text(g_kmlValue, "0.0");

  lv_obj_t* kmlCaption = lv_label_create(g_content);
  lv_obj_set_style_text_font(kmlCaption, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_color(kmlCaption, lv_color_hex(kWhite54), 0);
  lv_obj_align_to(kmlCaption, g_kmlValue, LV_ALIGN_OUT_BOTTOM_MID, 0, 2);
  lv_label_set_text(kmlCaption, "km / L");

  g_throttleLabel = lv_label_create(g_content);
  lv_obj_set_style_text_font(g_throttleLabel, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_color(g_throttleLabel, lv_color_hex(kWhite54), 0);
  lv_obj_align(g_throttleLabel, LV_ALIGN_TOP_LEFT, 20, 100);
  lv_label_set_text(g_throttleLabel, "Throttle 0%");

  g_throttleBar = lv_bar_create(g_content);
  lv_obj_set_size(g_throttleBar, 440, 14);
  lv_obj_align(g_throttleBar, LV_ALIGN_TOP_LEFT, 20, 118);
  lv_obj_set_style_bg_color(g_throttleBar, lv_color_hex(kTrackBg), 0);
  lv_obj_set_style_bg_opa(g_throttleBar, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(g_throttleBar, lv_color_hex(kAccent), LV_PART_INDICATOR);
  lv_obj_set_style_bg_opa(g_throttleBar, LV_OPA_COVER, LV_PART_INDICATOR);
  lv_bar_set_range(g_throttleBar, 0, 100);
  lv_bar_set_value(g_throttleBar, 0, LV_ANIM_OFF);

  g_speedStat = makeStat(g_content, 40, 150, "km/h");
  g_lphStat = makeStat(g_content, 210, 150, "L/h");
  g_rpmStat = makeStat(g_content, 370, 150, "rpm");

  // --- Disconnected content ---
  g_disconnected = lv_obj_create(screen);
  lv_obj_remove_style_all(g_disconnected);
  lv_obj_set_size(g_disconnected, LV_PCT(100), LV_PCT(100));
  lv_obj_set_style_bg_opa(g_disconnected, LV_OPA_TRANSP, 0);
  lv_obj_clear_flag(g_disconnected, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t* lostLabel = lv_label_create(g_disconnected);
  lv_obj_set_style_text_font(lostLabel, &lv_font_montserrat_24, 0);
  lv_obj_set_style_text_color(lostLabel, lv_color_hex(kWhite54), 0);
  lv_obj_align(lostLabel, LV_ALIGN_CENTER, 0, -20);
  lv_label_set_text(lostLabel, "Connection lost...");

  g_errorLabel = lv_label_create(g_disconnected);
  lv_obj_set_style_text_font(g_errorLabel, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_color(g_errorLabel, lv_color_hex(kRed), 0);
  lv_obj_set_width(g_errorLabel, 400);
  lv_label_set_long_mode(g_errorLabel, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_align(g_errorLabel, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(g_errorLabel, LV_ALIGN_CENTER, 0, 20);
  lv_label_set_text(g_errorLabel, "");

  lv_obj_add_flag(g_disconnected, LV_OBJ_FLAG_HIDDEN);
}

void update(const ObdData& d) {
  if (!d.connected) {
    lv_obj_clear_flag(g_disconnected, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(g_content, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(g_errorLabel, d.hasError ? d.error.c_str() : "");
    return;
  }
  lv_obj_add_flag(g_disconnected, LV_OBJ_FLAG_HIDDEN);
  lv_obj_clear_flag(g_content, LV_OBJ_FLAG_HIDDEN);

  if (d.mafSupported) {
    lv_obj_add_flag(g_banner, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_clear_flag(g_banner, LV_OBJ_FLAG_HIDDEN);
  }

  char buf[32];
  snprintf(buf, sizeof(buf), "%.1f", d.kmPerLiter);
  lv_label_set_text(g_kmlValue, buf);

  snprintf(buf, sizeof(buf), "Throttle %.0f%%", d.throttle);
  lv_label_set_text(g_throttleLabel, buf);
  lv_bar_set_value(g_throttleBar, (int)(d.throttle < 0 ? 0 : d.throttle), LV_ANIM_OFF);

  snprintf(buf, sizeof(buf), "%d", d.speed);
  lv_label_set_text(g_speedStat.value, buf);

  snprintf(buf, sizeof(buf), "%.1f", d.litersPerHour);
  lv_label_set_text(g_lphStat.value, buf);

  snprintf(buf, sizeof(buf), "%d", d.rpm);
  lv_label_set_text(g_rpmStat.value, buf);
}

}  // namespace HudScreen
