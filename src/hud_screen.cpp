#include "hud_screen.h"

#include <esp_heap_caps.h>
#include <lvgl.h>
#include <stdio.h>

#include "display.h"

namespace {

// Yellow-on-black, chosen for windshield-HUD legibility: a bright,
// saturated color reflects clearly off glass. The earlier cyan/white
// scheme was inherited from the phone app, which doesn't have this
// constraint.
constexpr uint32_t kYellow = 0xFFFF00;
constexpr uint32_t kOrange = 0xFFAB40;   // no-MAF banner
constexpr uint32_t kRed = 0xFF5252;      // error text (disconnected screen)
constexpr uint32_t kWhite54 = 0xB0B0B0;  // disconnected screen text
constexpr uint32_t kTrackBg = 0x242424;  // bar track background

lv_obj_t* g_content = nullptr;       // connected-state widgets
lv_obj_t* g_disconnected = nullptr;  // "Connection lost..." widgets
lv_obj_t* g_settings = nullptr;      // settings overlay
lv_obj_t* g_settingsBtn = nullptr;   // top-right "SET" button that opens it
lv_obj_t* g_mirrorBtn = nullptr;     // top-left mirror-mode toggle
lv_obj_t* g_rotationBtn = nullptr;   // below MIR: 180-degree rotation toggle
bool g_settingsOpen = false;
void (*g_reconfigureWifiHandler)() = nullptr;
void (*g_tripHistoryHandler)() = nullptr;

lv_obj_t* g_banner = nullptr;
lv_obj_t* g_speedCanvas = nullptr;
lv_obj_t* g_throttleBar = nullptr;
lv_obj_t* g_errorLabel = nullptr;

// LVGL's built-in fonts top out at 48pt (see lv_conf.h) -- there's no bigger
// bitmap font to switch to, so the km/h number is drawn at 48pt onto a small
// offscreen canvas and then scaled up via lv_img_set_zoom(). This -- rather
// than lv_obj's generic transform_zoom style applied directly to a label --
// is the scaling path LVGL widgets actually implement support for
// (an lv_canvas *is* an lv_img with a writable buffer, and lv_img computes
// its own extended draw area for zoom correctly; a plain lv_label does not,
// and silently failed to render at all when transform_zoom was tried on it
// directly). 256 == 100%; ~1.64x reads clearly bigger without the digits
// clipping the top of the screen or colliding with the "km/h" caption.
constexpr int16_t kSpeedZoom = 420;
constexpr lv_coord_t kSpeedCanvasW = 160;  // unzoomed px -- generous for "0".."999"
constexpr lv_coord_t kSpeedCanvasH = 60;
lv_color_t* g_speedCanvasBuf = nullptr;

// The bar's scale is 0-25, not the ECU's full 0-100% throttle range: normal
// cruising throttle position is usually well under 25%, so this gives that
// range far more resolution. The label above the bar still shows the real
// (unclamped) percentage; only the bar fill is capped at this scale.
constexpr int kThrottleBarMax = 25;

// A tick label centered under the point on the bar corresponding to value
// `v` (0..kThrottleBarMax), matching the bar's own alignment/geometry.
void makeThrottleTick(lv_obj_t* parent, lv_coord_t barLeft, lv_coord_t barWidth,
                       lv_coord_t y, int v) {
  lv_obj_t* tick = lv_label_create(parent);
  lv_obj_set_style_text_font(tick, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_color(tick, lv_color_hex(kYellow), 0);
  char buf[4];
  snprintf(buf, sizeof(buf), "%d", v);
  lv_label_set_text(tick, buf);
  lv_obj_update_layout(tick);  // so get_width below reflects the text just set
  const lv_coord_t centerX = barLeft + (barWidth * v) / kThrottleBarMax;
  lv_obj_set_pos(tick, centerX - lv_obj_get_width(tick) / 2, y);
}

// Redraws the km/h canvas: solid black fill (matches the screen behind it,
// since LV_IMG_CF_TRUE_COLOR has no per-pixel alpha to blend a transparent
// one) then the value centered on top in yellow.
//
// The built-in Montserrat fonts compiled in (lv_conf.h) are regular weight
// only -- no bold cut -- so bold is faked by drawing the same text several
// times at 1px offsets ("faux bold"), thickening every stroke. Offsets are
// in these unzoomed canvas pixels, so they end up ~kSpeedZoom/256 px thick
// once lv_img_set_zoom scales the whole canvas up.
void drawSpeedCanvas(lv_obj_t* canvas, int speed) {
  lv_canvas_fill_bg(canvas, lv_color_black(), LV_OPA_COVER);

  lv_draw_label_dsc_t dsc;
  lv_draw_label_dsc_init(&dsc);
  dsc.color = lv_color_hex(kYellow);
  dsc.font = &lv_font_montserrat_48;
  dsc.align = LV_TEXT_ALIGN_CENTER;

  char buf[16];
  snprintf(buf, sizeof(buf), "%d", speed);
  const lv_coord_t y = (kSpeedCanvasH - dsc.font->line_height) / 2;
  static const lv_coord_t kOffsets[][2] = {{0, 0}, {-1, 0}, {1, 0}, {0, -1}, {0, 1}};
  for (const auto& o : kOffsets) {
    lv_canvas_draw_text(canvas, o[0], y + o[1], kSpeedCanvasW, &dsc, buf);
  }
}

// A bordered, yellow-on-black button with a centered text label -- the one
// look used for both settings-screen buttons.
lv_obj_t* makeSettingsButton(lv_obj_t* parent, lv_coord_t w, lv_coord_t h, const char* text) {
  lv_obj_t* btn = lv_btn_create(parent);
  lv_obj_set_size(btn, w, h);
  lv_obj_set_style_bg_color(btn, lv_color_black(), 0);
  lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
  lv_obj_set_style_border_color(btn, lv_color_hex(kYellow), 0);
  lv_obj_set_style_border_width(btn, 2, 0);
  lv_obj_set_style_radius(btn, 8, 0);

  lv_obj_t* label = lv_label_create(btn);
  lv_obj_set_style_text_font(label, &lv_font_montserrat_24, 0);
  lv_obj_set_style_text_color(label, lv_color_hex(kYellow), 0);
  lv_label_set_text(label, text);
  lv_obj_center(label);
  return btn;
}

// The mirror button reads as an ordinary outlined button when mirroring is
// off and as a filled (inverted) one when it is on -- the same "MIR" caption
// either way, since at 60x32 there is no room for a longer state word and the
// fill is the clearer signal at a glance from the driver's seat.
void styleMirrorButton(bool on) {
  lv_obj_set_style_bg_color(
      g_mirrorBtn, on ? lv_color_hex(kYellow) : lv_color_black(), 0);
  lv_obj_t* label = lv_obj_get_child(g_mirrorBtn, 0);
  lv_obj_set_style_text_color(
      label, on ? lv_color_black() : lv_color_hex(kYellow), 0);
}

void mirrorTapped(lv_event_t*) {
  const bool on = !Display::mirrored();
  Display::setMirror(on);
  styleMirrorButton(on);
}

void styleRotationButton(bool on) {
  lv_obj_set_style_bg_color(
      g_rotationBtn, on ? lv_color_hex(kYellow) : lv_color_black(), 0);
  lv_obj_t* label = lv_obj_get_child(g_rotationBtn, 0);
  lv_obj_set_style_text_color(
      label, on ? lv_color_black() : lv_color_hex(kYellow), 0);
}

void rotationTapped(lv_event_t*) {
  const bool on = !Display::rotated180();
  Display::setRotation180(on);
  styleRotationButton(on);
}

void openSettings(lv_event_t*) {
  g_settingsOpen = true;
  lv_obj_add_flag(g_content, LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_flag(g_disconnected, LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_flag(g_settingsBtn, LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_flag(g_mirrorBtn, LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_flag(g_rotationBtn, LV_OBJ_FLAG_HIDDEN);
  lv_obj_clear_flag(g_settings, LV_OBJ_FLAG_HIDDEN);
}

void doCloseOverlay() {
  g_settingsOpen = false;
  lv_obj_add_flag(g_settings, LV_OBJ_FLAG_HIDDEN);
  lv_obj_clear_flag(g_settingsBtn, LV_OBJ_FLAG_HIDDEN);
  lv_obj_clear_flag(g_mirrorBtn, LV_OBJ_FLAG_HIDDEN);
  lv_obj_clear_flag(g_rotationBtn, LV_OBJ_FLAG_HIDDEN);
  // Leaves g_content/g_disconnected both hidden -- the next update() call
  // (every ~5ms from main.cpp's loop()) picks the right one again.
}

void backButtonTapped(lv_event_t*) { doCloseOverlay(); }

void tripHistoryTapped(lv_event_t*) {
  // Leaves g_settingsOpen true on purpose: it is what keeps update() from
  // repainting the HUD over the screen we are about to open.
  if (g_tripHistoryHandler) g_tripHistoryHandler();
}

void reconfigureWifiTapped(lv_event_t*) {
  if (g_reconfigureWifiHandler) g_reconfigureWifiHandler();
}

}  // namespace

namespace HudScreen {

void init() {
  lv_obj_t* screen = lv_scr_act();
  lv_obj_set_style_bg_color(screen, lv_color_black(), 0);
  lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);

  // --- Settings entry point: small top-right button, on `screen` directly
  // (not g_content/g_disconnected) so it's visible in both connected and
  // disconnected states ---
  g_settingsBtn = makeSettingsButton(screen, 60, 32, "SET");
  lv_obj_set_style_text_font(lv_obj_get_child(g_settingsBtn, 0), &lv_font_montserrat_14, 0);
  lv_obj_align(g_settingsBtn, LV_ALIGN_TOP_RIGHT, -6, 6);
  lv_obj_add_event_cb(g_settingsBtn, openSettings, LV_EVENT_CLICKED, nullptr);

  // --- Mirror toggle: the matching top-left button. Lives on `screen` for the
  // same reason SET does (visible connected or not), and is deliberately one
  // tap away rather than buried in settings -- it is the control you reach for
  // when moving the board between "reading it directly" and "reading it
  // reflected in the windshield".
  //
  // Mirroring flips the whole panel image, this button included: with it on,
  // MIR is physically painted at the top *right* and SET at the top left, both
  // with reversed lettering -- which is what makes them read correctly in the
  // reflection. Touch is remapped to match (touch.cpp), so tapping what you
  // see still works from either side.
  g_mirrorBtn = makeSettingsButton(screen, 60, 32, "MIR");
  lv_obj_set_style_text_font(lv_obj_get_child(g_mirrorBtn, 0), &lv_font_montserrat_14, 0);
  lv_obj_align(g_mirrorBtn, LV_ALIGN_TOP_LEFT, 6, 6);
  lv_obj_add_event_cb(g_mirrorBtn, mirrorTapped, LV_EVENT_CLICKED, nullptr);
  styleMirrorButton(Display::mirrored());  // restored from NVS by Display::init()

  // Upside-down installation toggle, directly below MIR. Like mirror mode,
  // its filled state means enabled and the setting survives power cycles.
  g_rotationBtn = makeSettingsButton(screen, 60, 32, "ROT");
  lv_obj_set_style_text_font(lv_obj_get_child(g_rotationBtn, 0),
                             &lv_font_montserrat_14, 0);
  lv_obj_align_to(g_rotationBtn, g_mirrorBtn, LV_ALIGN_OUT_BOTTOM_MID, 0, 6);
  lv_obj_add_event_cb(g_rotationBtn, rotationTapped, LV_EVENT_CLICKED, nullptr);
  styleRotationButton(Display::rotated180());

  // --- Connected content ---
  g_content = lv_obj_create(screen);
  lv_obj_remove_style_all(g_content);
  lv_obj_set_size(g_content, LV_PCT(100), LV_PCT(100));
  lv_obj_set_style_bg_opa(g_content, LV_OPA_TRANSP, 0);
  lv_obj_clear_flag(g_content, LV_OBJ_FLAG_SCROLLABLE);
  // Objects are clickable by default (lv_obj_remove_style_all only strips
  // styles, not flags) -- left on, this full-screen, later-created (so
  // topmost-in-z-order) container would silently swallow every tap meant
  // for g_settingsBtn underneath it, transparent background or not.
  lv_obj_clear_flag(g_content, LV_OBJ_FLAG_CLICKABLE);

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

  // --- km/h: the only headline number now, drawn onto a canvas and scaled
  // up via lv_img_set_zoom (see kSpeedZoom/kSpeedCanvasW/H above). Zoom is a
  // pure render-time transform -- the object's logical box stays at the
  // unzoomed canvas size -- so the caption below is placed at a fixed pixel
  // position rather than via lv_obj_align_to(), which would align to that
  // small unzoomed box and end up overlapping the visually bigger number.
  g_speedCanvasBuf = (lv_color_t*)heap_caps_malloc(
      kSpeedCanvasW * kSpeedCanvasH * sizeof(lv_color_t), MALLOC_CAP_SPIRAM);
  g_speedCanvas = lv_canvas_create(g_content);
  lv_canvas_set_buffer(g_speedCanvas, g_speedCanvasBuf, kSpeedCanvasW, kSpeedCanvasH,
                        LV_IMG_CF_TRUE_COLOR);
  lv_img_set_zoom(g_speedCanvas, kSpeedZoom);
  lv_obj_align(g_speedCanvas, LV_ALIGN_TOP_MID, 0, 26);
  drawSpeedCanvas(g_speedCanvas, 0);

  lv_obj_t* speedCaption = lv_label_create(g_content);
  lv_obj_set_style_text_font(speedCaption, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_color(speedCaption, lv_color_hex(kYellow), 0);
  lv_obj_align(speedCaption, LV_ALIGN_TOP_MID, 0, 100);
  lv_label_set_text(speedCaption, "km/h");

  // --- Throttle: just the (enlarged) bar, no percentage label -- with tick
  // labels marking the 0-25 scale (see kThrottleBarMax) ---
  constexpr lv_coord_t kBarWidth = 440;
  constexpr lv_coord_t kBarLeft = (480 - kBarWidth) / 2;
  constexpr lv_coord_t kBarY = 150;
  g_throttleBar = lv_bar_create(g_content);
  lv_obj_set_size(g_throttleBar, kBarWidth, 60);
  lv_obj_set_pos(g_throttleBar, kBarLeft, kBarY);
  lv_obj_set_style_bg_color(g_throttleBar, lv_color_hex(kTrackBg), 0);
  lv_obj_set_style_bg_opa(g_throttleBar, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(g_throttleBar, lv_color_hex(kYellow), LV_PART_INDICATOR);
  lv_obj_set_style_bg_opa(g_throttleBar, LV_OPA_COVER, LV_PART_INDICATOR);
  lv_bar_set_range(g_throttleBar, 0, kThrottleBarMax);
  lv_bar_set_value(g_throttleBar, 0, LV_ANIM_OFF);

  for (int v = 0; v <= kThrottleBarMax; v += 5) {
    makeThrottleTick(g_content, kBarLeft, kBarWidth, kBarY + 64, v);
  }

  // --- Disconnected content ---
  g_disconnected = lv_obj_create(screen);
  lv_obj_remove_style_all(g_disconnected);
  lv_obj_set_size(g_disconnected, LV_PCT(100), LV_PCT(100));
  lv_obj_set_style_bg_opa(g_disconnected, LV_OPA_TRANSP, 0);
  lv_obj_clear_flag(g_disconnected, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_clear_flag(g_disconnected, LV_OBJ_FLAG_CLICKABLE);  // see g_content's comment above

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

  // --- Settings overlay ---
  g_settings = lv_obj_create(screen);
  lv_obj_remove_style_all(g_settings);
  lv_obj_set_size(g_settings, LV_PCT(100), LV_PCT(100));
  lv_obj_set_style_bg_color(g_settings, lv_color_black(), 0);
  lv_obj_set_style_bg_opa(g_settings, LV_OPA_COVER, 0);
  lv_obj_clear_flag(g_settings, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t* title = lv_label_create(g_settings);
  lv_obj_set_style_text_font(title, &lv_font_montserrat_24, 0);
  lv_obj_set_style_text_color(title, lv_color_hex(kYellow), 0);
  lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 20);
  lv_label_set_text(title, "Settings");

  // Two stacked buttons plus a Back at the bottom -- tight on a 272px-tall
  // panel, so the heights below are sized to fit without overlapping.
  lv_obj_t* wifiBtn = makeSettingsButton(g_settings, 320, 52, "Reconfigure WiFi");
  lv_obj_align(wifiBtn, LV_ALIGN_CENTER, 0, -46);
  lv_obj_add_event_cb(wifiBtn, reconfigureWifiTapped, LV_EVENT_CLICKED, nullptr);

  lv_obj_t* wifiNote = lv_label_create(g_settings);
  lv_obj_set_style_text_font(wifiNote, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_color(wifiNote, lv_color_hex(kWhite54), 0);
  lv_obj_set_width(wifiNote, 360);
  lv_label_set_long_mode(wifiNote, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_align(wifiNote, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align_to(wifiNote, wifiBtn, LV_ALIGN_OUT_BOTTOM_MID, 0, 6);
  lv_label_set_text(wifiNote, "Scan for and connect to a network right here");

  lv_obj_t* tripsBtn = makeSettingsButton(g_settings, 320, 52, "Trip History");
  lv_obj_align(tripsBtn, LV_ALIGN_CENTER, 0, 42);
  lv_obj_add_event_cb(tripsBtn, tripHistoryTapped, LV_EVENT_CLICKED, nullptr);

  lv_obj_t* backBtn = makeSettingsButton(g_settings, 200, 44, "Back");
  lv_obj_align(backBtn, LV_ALIGN_BOTTOM_MID, 0, -12);
  lv_obj_add_event_cb(backBtn, backButtonTapped, LV_EVENT_CLICKED, nullptr);

  lv_obj_add_flag(g_settings, LV_OBJ_FLAG_HIDDEN);
}

void update(const ObdData& d) {
  if (g_settingsOpen) return;  // don't fight the settings overlay for visibility

  // Keep the main HUD visible at all times. If the adapters/WiFi are still
  // trying to connect, show a brief "connecting..." overlay without hiding the
  // actual dash layout, and keep the MIR/SET buttons accessible.
  lv_obj_clear_flag(g_content, LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_flag(g_disconnected, LV_OBJ_FLAG_HIDDEN);

  const bool connected = d.connected;
  const bool connecting = d.isConnecting;
  const int speed = connected ? d.speed : 0;
  const double throttle = connected ? d.throttle : 0.0;
  const bool mafSupported = connected ? d.mafSupported : false;

  if (connecting) {
    lv_label_set_text(g_errorLabel,
                      d.error.empty() ? "Connecting..." : d.error.c_str());
    lv_obj_clear_flag(g_disconnected, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(g_content, LV_OBJ_FLAG_HIDDEN);
  } else if (!connected) {
    lv_label_set_text(g_errorLabel, d.hasError ? d.error.c_str() : "Offline");
    lv_obj_clear_flag(g_disconnected, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_label_set_text(g_errorLabel, "");
    lv_obj_add_flag(g_disconnected, LV_OBJ_FLAG_HIDDEN);
  }

  if (mafSupported) {
    lv_obj_add_flag(g_banner, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_clear_flag(g_banner, LV_OBJ_FLAG_HIDDEN);
  }

  drawSpeedCanvas(g_speedCanvas, speed);

  double barValue = throttle;
  if (barValue < 0) barValue = 0;
  if (barValue > kThrottleBarMax) barValue = kThrottleBarMax;
  lv_bar_set_value(g_throttleBar, (int)barValue, LV_ANIM_OFF);
}

void setReconfigureWifiHandler(void (*handler)()) { g_reconfigureWifiHandler = handler; }

void setTripHistoryHandler(void (*handler)()) { g_tripHistoryHandler = handler; }

void closeOverlay() { doCloseOverlay(); }

}  // namespace HudScreen
