#include "wifi_setup.h"

#include <WiFi.h>
#include <lvgl.h>
#include <stdio.h>

#include "hud_screen.h"

namespace {

// Matches hud_screen.cpp's palette (kept separate rather than shared -- one
// small header just for four color constants isn't worth it yet).
constexpr uint32_t kYellow = 0xFFFF00;
constexpr uint32_t kRed = 0xFF5252;

constexpr int kMaxNetworks = 20;  // display cap; WiFi.scanNetworks() can return more

lv_obj_t* g_root = nullptr;  // everything below lives on this, hidden until open()
lv_obj_t* g_listScreen = nullptr;
lv_obj_t* g_passScreen = nullptr;
lv_obj_t* g_statusScreen = nullptr;

lv_obj_t* g_list = nullptr;
lv_obj_t* g_passTitle = nullptr;
lv_obj_t* g_passInput = nullptr;
lv_obj_t* g_statusLabel = nullptr;
lv_obj_t* g_spinner = nullptr;
lv_obj_t* g_retryBtn = nullptr;

String g_scanSsid[kMaxNetworks];
bool g_scanSecure[kMaxNetworks];
String g_selectedSsid;

lv_timer_t* g_connectTimer = nullptr;
int g_connectAttempts = 0;
constexpr int kConnectTimeoutAttempts = 60;  // * 250ms poll = 15s

void showScreen(lv_obj_t* screen) {
  lv_obj_add_flag(g_listScreen, LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_flag(g_passScreen, LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_flag(g_statusScreen, LV_OBJ_FLAG_HIDDEN);
  lv_obj_clear_flag(screen, LV_OBJ_FLAG_HIDDEN);
}

lv_obj_t* makeButton(lv_obj_t* parent, lv_coord_t w, lv_coord_t h, const char* text) {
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

void startConnecting(const char* ssid, const char* pass) {
  showScreen(g_statusScreen);
  lv_label_set_text_fmt(g_statusLabel, "Connecting to %s...", ssid);
  lv_obj_clear_flag(g_spinner, LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_flag(g_retryBtn, LV_OBJ_FLAG_HIDDEN);
  lv_obj_set_style_text_color(g_statusLabel, lv_color_hex(kYellow), 0);

  WiFi.disconnect();
  WiFi.begin(ssid, pass);

  g_connectAttempts = 0;
  if (g_connectTimer) {
    lv_timer_del(g_connectTimer);
    g_connectTimer = nullptr;
  }
  g_connectTimer = lv_timer_create(
      [](lv_timer_t*) {
        g_connectAttempts++;
        if (WiFi.status() == WL_CONNECTED) {
          lv_timer_del(g_connectTimer);
          g_connectTimer = nullptr;
          lv_obj_add_flag(g_spinner, LV_OBJ_FLAG_HIDDEN);
          lv_label_set_text(g_statusLabel, "Connected! Restarting...");
          // Reuses main.cpp's already-tested boot-time connect path instead
          // of trying to live-swap WiFi/ObdService state -- WiFi.begin()
          // just persisted these credentials the same way WiFiManager's own
          // connect does, so the next boot picks them up automatically.
          lv_timer_create([](lv_timer_t* t) { lv_timer_del(t); ESP.restart(); }, 1200, nullptr);
          return;
        }
        if (g_connectAttempts > kConnectTimeoutAttempts) {
          lv_timer_del(g_connectTimer);
          g_connectTimer = nullptr;
          lv_obj_add_flag(g_spinner, LV_OBJ_FLAG_HIDDEN);
          lv_obj_set_style_text_color(g_statusLabel, lv_color_hex(kRed), 0);
          lv_label_set_text(g_statusLabel, "Couldn't connect -- wrong password?");
          lv_obj_clear_flag(g_retryBtn, LV_OBJ_FLAG_HIDDEN);
        }
      },
      250, nullptr);
}

void networkTapped(lv_event_t* e) {
  lv_obj_t* btn = lv_event_get_target(e);
  int i = (int)(intptr_t)lv_obj_get_user_data(btn);
  g_selectedSsid = g_scanSsid[i];
  if (g_scanSecure[i]) {
    lv_label_set_text_fmt(g_passTitle, "Password for %s", g_selectedSsid.c_str());
    lv_textarea_set_text(g_passInput, "");
    showScreen(g_passScreen);
  } else {
    startConnecting(g_selectedSsid.c_str(), "");
  }
}

void doScan() {
  lv_obj_clean(g_list);
  lv_list_add_text(g_list, "Scanning...");
  lv_refr_now(nullptr);  // WiFi.scanNetworks() blocks for a couple seconds --
                          // force a repaint now so "Scanning..." isn't just
                          // a frozen-looking screen for that whole time.

  int n = WiFi.scanNetworks();
  lv_obj_clean(g_list);
  if (n <= 0) {
    lv_list_add_text(g_list, "No networks found");
    return;
  }
  int shown = n < kMaxNetworks ? n : kMaxNetworks;
  for (int i = 0; i < shown; i++) {
    g_scanSsid[i] = WiFi.SSID(i);
    g_scanSecure[i] = WiFi.encryptionType(i) != WIFI_AUTH_OPEN;

    char buf[64];
    snprintf(buf, sizeof(buf), "%s  %ddBm%s", g_scanSsid[i].c_str(), WiFi.RSSI(i),
              g_scanSecure[i] ? "  *" : "");
    lv_obj_t* btn = lv_list_add_btn(g_list, nullptr, buf);
    // Each row is its own themed object with the default (light) theme
    // background, independent of g_list's own bg_color override above --
    // needs its own override too, plus a pressed-state color so taps still
    // give visible feedback against black.
    lv_obj_set_style_bg_color(btn, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(btn, lv_color_hex(0x3A3A00), LV_STATE_PRESSED);
    lv_obj_set_style_text_color(btn, lv_color_hex(kYellow), 0);
    lv_obj_set_user_data(btn, (void*)(intptr_t)i);
    lv_obj_add_event_cb(btn, networkTapped, LV_EVENT_CLICKED, nullptr);
  }
}

void rescanTapped(lv_event_t*) { doScan(); }

void cancelTapped(lv_event_t*) {
  lv_obj_add_flag(g_root, LV_OBJ_FLAG_HIDDEN);
  HudScreen::closeOverlay();
}

void retryTapped(lv_event_t*) { showScreen(g_listScreen); }

void keyboardEvent(lv_event_t* e) {
  lv_event_code_t code = lv_event_get_code(e);
  if (code == LV_EVENT_READY) {
    startConnecting(g_selectedSsid.c_str(), lv_textarea_get_text(g_passInput));
  } else if (code == LV_EVENT_CANCEL) {
    showScreen(g_listScreen);
  }
}

}  // namespace

namespace WifiSetup {

void init() {
  lv_obj_t* screen = lv_scr_act();

  g_root = lv_obj_create(screen);
  lv_obj_remove_style_all(g_root);
  lv_obj_set_size(g_root, LV_PCT(100), LV_PCT(100));
  lv_obj_set_style_bg_color(g_root, lv_color_black(), 0);
  lv_obj_set_style_bg_opa(g_root, LV_OPA_COVER, 0);
  lv_obj_clear_flag(g_root, LV_OBJ_FLAG_SCROLLABLE);

  // --- Network list screen ---
  g_listScreen = lv_obj_create(g_root);
  lv_obj_remove_style_all(g_listScreen);
  lv_obj_set_size(g_listScreen, LV_PCT(100), LV_PCT(100));
  lv_obj_clear_flag(g_listScreen, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t* listTitle = lv_label_create(g_listScreen);
  lv_obj_set_style_text_font(listTitle, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_color(listTitle, lv_color_hex(kYellow), 0);
  lv_obj_align(listTitle, LV_ALIGN_TOP_MID, 0, 4);
  lv_label_set_text(listTitle, "Select WiFi network  (* = password needed)");

  g_list = lv_list_create(g_listScreen);
  lv_obj_set_size(g_list, 460, 190);
  lv_obj_align(g_list, LV_ALIGN_TOP_MID, 0, 24);
  lv_obj_set_style_bg_color(g_list, lv_color_black(), 0);
  lv_obj_set_style_bg_opa(g_list, LV_OPA_COVER, 0);
  lv_obj_set_style_border_color(g_list, lv_color_hex(kYellow), 0);
  lv_obj_set_style_border_width(g_list, 1, 0);

  lv_obj_t* rescanBtn = makeButton(g_listScreen, 140, 40, "Rescan");
  lv_obj_align(rescanBtn, LV_ALIGN_BOTTOM_LEFT, 10, -10);
  lv_obj_add_event_cb(rescanBtn, rescanTapped, LV_EVENT_CLICKED, nullptr);

  lv_obj_t* cancelBtn = makeButton(g_listScreen, 140, 40, "Cancel");
  lv_obj_align(cancelBtn, LV_ALIGN_BOTTOM_RIGHT, -10, -10);
  lv_obj_add_event_cb(cancelBtn, cancelTapped, LV_EVENT_CLICKED, nullptr);

  // --- Password entry screen: textarea + on-screen keyboard. The keyboard's
  // own built-in OK/Close keys drive LV_EVENT_READY/_CANCEL -- no separate
  // Connect/Cancel buttons needed, which also saves scarce vertical space
  // at 480x272. ---
  g_passScreen = lv_obj_create(g_root);
  lv_obj_remove_style_all(g_passScreen);
  lv_obj_set_size(g_passScreen, LV_PCT(100), LV_PCT(100));
  lv_obj_clear_flag(g_passScreen, LV_OBJ_FLAG_SCROLLABLE);

  g_passTitle = lv_label_create(g_passScreen);
  lv_obj_set_style_text_font(g_passTitle, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_color(g_passTitle, lv_color_hex(kYellow), 0);
  lv_obj_align(g_passTitle, LV_ALIGN_TOP_MID, 0, 4);
  lv_label_set_text(g_passTitle, "Password");

  g_passInput = lv_textarea_create(g_passScreen);
  lv_obj_set_size(g_passInput, 440, 40);
  lv_obj_align(g_passInput, LV_ALIGN_TOP_MID, 0, 26);
  lv_textarea_set_one_line(g_passInput, true);
  lv_textarea_set_password_mode(g_passInput, true);
  lv_textarea_set_placeholder_text(g_passInput, "Password");

  lv_obj_t* keyboard = lv_keyboard_create(g_passScreen);
  lv_obj_set_size(keyboard, 480, 196);
  lv_obj_align(keyboard, LV_ALIGN_BOTTOM_MID, 0, 0);
  lv_keyboard_set_textarea(keyboard, g_passInput);
  lv_obj_add_event_cb(keyboard, keyboardEvent, LV_EVENT_READY, nullptr);
  lv_obj_add_event_cb(keyboard, keyboardEvent, LV_EVENT_CANCEL, nullptr);

  // --- Status screen: connecting spinner -> success (auto-restarts) or
  // failure (Retry back to the list) ---
  g_statusScreen = lv_obj_create(g_root);
  lv_obj_remove_style_all(g_statusScreen);
  lv_obj_set_size(g_statusScreen, LV_PCT(100), LV_PCT(100));
  lv_obj_clear_flag(g_statusScreen, LV_OBJ_FLAG_SCROLLABLE);

  g_statusLabel = lv_label_create(g_statusScreen);
  lv_obj_set_style_text_font(g_statusLabel, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_color(g_statusLabel, lv_color_hex(kYellow), 0);
  lv_obj_set_width(g_statusLabel, 400);
  lv_label_set_long_mode(g_statusLabel, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_align(g_statusLabel, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(g_statusLabel, LV_ALIGN_CENTER, 0, -40);
  lv_label_set_text(g_statusLabel, "");

  g_spinner = lv_spinner_create(g_statusScreen, 1000, 60);
  lv_obj_set_size(g_spinner, 50, 50);
  lv_obj_align(g_spinner, LV_ALIGN_CENTER, 0, 30);
  lv_obj_set_style_arc_color(g_spinner, lv_color_hex(kYellow), LV_PART_INDICATOR);

  g_retryBtn = makeButton(g_statusScreen, 160, 44, "Try Again");
  lv_obj_align(g_retryBtn, LV_ALIGN_CENTER, 0, 30);
  lv_obj_add_event_cb(g_retryBtn, retryTapped, LV_EVENT_CLICKED, nullptr);
  lv_obj_add_flag(g_retryBtn, LV_OBJ_FLAG_HIDDEN);

  lv_obj_add_flag(g_passScreen, LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_flag(g_statusScreen, LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_flag(g_root, LV_OBJ_FLAG_HIDDEN);
}

void open() {
  lv_obj_clear_flag(g_root, LV_OBJ_FLAG_HIDDEN);
  showScreen(g_listScreen);
  doScan();
}

}  // namespace WifiSetup
