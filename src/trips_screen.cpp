#include "trips_screen.h"

#include <lvgl.h>
#include <stdio.h>

#include <vector>

#include "hud_screen.h"
#include "trip_log.h"

namespace {

// Matches hud_screen.cpp / wifi_setup.cpp's palette.
constexpr uint32_t kYellow = 0xFFFF00;
constexpr uint32_t kOrange = 0xFFAB40;   // the trip currently being driven
constexpr uint32_t kWhite54 = 0xB0B0B0;  // totals line

// Display cap. Rows are LVGL objects, and flash holds far more trips than are
// worth scrolling through on a 272px screen; the full set is still available
// over serial with `trips`.
constexpr int kMaxRows = 50;

lv_obj_t* g_root = nullptr;
lv_obj_t* g_list = nullptr;
lv_obj_t* g_totals = nullptr;

// Non-interactive row. lv_list_add_text() items are themed objects in their
// own right, so they need the same black/yellow overrides the list itself got
// -- otherwise they render with the default light theme background.
void addRow(const char* text, uint32_t color) {
  lv_obj_t* row = lv_list_add_text(g_list, text);
  lv_obj_set_style_bg_color(row, lv_color_black(), 0);
  lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
  lv_obj_set_style_text_color(row, lv_color_hex(color), 0);
  lv_obj_set_style_pad_ver(row, 3, 0);
}

void backTapped(lv_event_t*) {
  lv_obj_add_flag(g_root, LV_OBJ_FLAG_HIDDEN);
  HudScreen::closeOverlay();
}

lv_obj_t* makeButton(lv_obj_t* parent, lv_coord_t w, lv_coord_t h,
                     const char* text) {
  lv_obj_t* btn = lv_btn_create(parent);
  lv_obj_set_size(btn, w, h);
  lv_obj_set_style_bg_color(btn, lv_color_black(), 0);
  lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
  lv_obj_set_style_border_color(btn, lv_color_hex(kYellow), 0);
  lv_obj_set_style_border_width(btn, 2, 0);
  lv_obj_set_style_radius(btn, 8, 0);

  lv_obj_t* label = lv_label_create(btn);
  lv_obj_set_style_text_font(label, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_color(label, lv_color_hex(kYellow), 0);
  lv_label_set_text(label, text);
  lv_obj_center(label);
  return btn;
}

}  // namespace

namespace TripsScreen {

void init() {
  lv_obj_t* screen = lv_scr_act();

  g_root = lv_obj_create(screen);
  lv_obj_remove_style_all(g_root);
  lv_obj_set_size(g_root, LV_PCT(100), LV_PCT(100));
  lv_obj_set_style_bg_color(g_root, lv_color_black(), 0);
  lv_obj_set_style_bg_opa(g_root, LV_OPA_COVER, 0);
  lv_obj_clear_flag(g_root, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t* title = lv_label_create(g_root);
  lv_obj_set_style_text_font(title, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_color(title, lv_color_hex(kYellow), 0);
  lv_obj_align(title, LV_ALIGN_TOP_LEFT, 10, 6);
  lv_label_set_text(title, "Trip History");

  g_totals = lv_label_create(g_root);
  lv_obj_set_style_text_font(g_totals, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_color(g_totals, lv_color_hex(kWhite54), 0);
  lv_obj_align(g_totals, LV_ALIGN_TOP_RIGHT, -10, 6);
  lv_label_set_text(g_totals, "");

  g_list = lv_list_create(g_root);
  lv_obj_set_size(g_list, 460, 186);
  lv_obj_align(g_list, LV_ALIGN_TOP_MID, 0, 26);
  lv_obj_set_style_bg_color(g_list, lv_color_black(), 0);
  lv_obj_set_style_bg_opa(g_list, LV_OPA_COVER, 0);
  lv_obj_set_style_border_color(g_list, lv_color_hex(kYellow), 0);
  lv_obj_set_style_border_width(g_list, 1, 0);
  lv_obj_set_style_pad_all(g_list, 4, 0);

  lv_obj_t* backBtn = makeButton(g_root, 140, 40, "Back");
  lv_obj_align(backBtn, LV_ALIGN_BOTTOM_MID, 0, -8);
  lv_obj_add_event_cb(backBtn, backTapped, LV_EVENT_CLICKED, nullptr);

  lv_obj_add_flag(g_root, LV_OBJ_FLAG_HIDDEN);
}

void open() {
  lv_obj_clean(g_list);

  // The drive in progress first, in orange -- it is not in history yet and
  // will not be until the next boot recovers it (see trip_log.h).
  char buf[64];
  Trip live;
  if (TripLog::current(live)) {
    snprintf(buf, sizeof(buf), "NOW   %3lum  %6.1f km  %5.1f km/L",
             static_cast<unsigned long>(live.durationSec / 60), live.distanceKm,
             live.avgKmPerLiter());
    addRow(buf, kOrange);
  }

  const std::vector<Trip> trips = TripLog::history();  // newest first
  if (trips.empty()) {
    addRow("No finished trips yet", kWhite54);
  }

  double totalKm = 0, totalL = 0;
  int shown = 0;
  for (const Trip& t : trips) {
    totalKm += t.distanceKm;
    totalL += t.fuelLiters;
    if (shown++ >= kMaxRows) continue;  // keep totalling, stop adding widgets
    snprintf(buf, sizeof(buf), "#%-4lu %3lum  %6.1f km  %5.1f km/L",
             static_cast<unsigned long>(t.id),
             static_cast<unsigned long>(t.durationSec / 60), t.distanceKm,
             t.avgKmPerLiter());
    addRow(buf, kYellow);
  }

  // snprintf, not lv_label_set_text_fmt: LVGL's built-in formatter is built
  // with LV_SPRINTF_USE_FLOAT 0 (see lv_conf.h), so %f there prints garbage.
  if (trips.empty()) {
    lv_label_set_text(g_totals, "");
  } else {
    snprintf(buf, sizeof(buf), "%d trips  %.0f km  %.1f km/L",
             static_cast<int>(trips.size()), totalKm,
             totalL > 0 ? totalKm / totalL : 0.0);
    lv_label_set_text(g_totals, buf);
  }

  lv_obj_clear_flag(g_root, LV_OBJ_FLAG_HIDDEN);
}

}  // namespace TripsScreen
