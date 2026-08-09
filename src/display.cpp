#include "display.h"

#include <Arduino.h>
#include <Arduino_GFX_Library.h>
#include <esp_heap_caps.h>
#include <lvgl.h>

namespace {

// QSPI pins (confirmed on this unit -- narrow FPC to the panel).
constexpr int8_t kPinCs = 45;
constexpr int8_t kPinSck = 47;
constexpr int8_t kPinD0 = 21;
constexpr int8_t kPinD1 = 48;
constexpr int8_t kPinD2 = 40;
constexpr int8_t kPinD3 = 39;
constexpr int8_t kPinBacklight = 1;

Arduino_DataBus* g_bus = nullptr;
Arduino_NV3041A* g_panel = nullptr;

lv_disp_draw_buf_t g_drawBuf;
lv_disp_drv_t g_dispDrv;
lv_color_t* g_buf1 = nullptr;
lv_color_t* g_buf2 = nullptr;
bool g_beginOk = false;

// Push LVGL's rendered rectangle straight to the panel over QSPI. Matches
// the working flush routine documented for this board (profi-max's
// JC4827W543_4.3inch_ESP32S3_board repo) -- writes directly against the
// NV3041A panel object, bypassing an intermediate canvas.
void IRAM_ATTR dispFlush(lv_disp_drv_t* disp, const lv_area_t* area,
                          lv_color_t* color_p) {
  const uint32_t w = area->x2 - area->x1 + 1;
  const uint32_t h = area->y2 - area->y1 + 1;

  g_panel->startWrite();
  g_panel->setAddrWindow(area->x1, area->y1, w, h);
  g_panel->writePixels((uint16_t*)&color_p->full, w * h);
  g_panel->endWrite();

  lv_disp_flush_ready(disp);
}

}  // namespace

namespace Display {

void init() {
  pinMode(kPinBacklight, OUTPUT);
  digitalWrite(kPinBacklight, HIGH);  // full brightness; PWM dimming TODO

  g_bus = new Arduino_ESP32QSPI(kPinCs, kPinSck, kPinD0, kPinD1, kPinD2,
                                 kPinD3);
  // VERIFIED ON THE PHYSICAL UNIT (2026-08-09), by toggling both settings at
  // runtime over Serial and looking at the screen -- see the rot0/rot2 and
  // inv0/inv1 commands in main.cpp. Do not "correct" these from the datasheet.
  //
  // A previous revision of this file claimed the opposite pair (rotation 2,
  // ips false) and said it was "confirmed via first flash". It was not: those
  // values render the HUD upside down with every color as its complement
  // (black<->white, yellow<->blue), and flashing them cost a long debugging
  // session chasing imagined panel-reset and power-supply faults.
  //
  // ips=true does not mean "this is an IPS panel" -- it means the panel's
  // natural polarity is inverted. Arduino_NV3041A::tftInit() ends with
  // invertDisplay(false), which sends INVON when (_ips ^ false) is true, so
  // ips=true is what yields correct colors here. rotation 0 is upright on this
  // unit, and touch.cpp's mapping is already calibrated to it. Rotations 1/3
  // would swap the panel to portrait 272x480 and no longer match the
  // resolution registered with LVGL below.
  constexpr uint8_t kRotation = 0;
  constexpr bool kIps = true;

  g_panel = new Arduino_NV3041A(g_bus, GFX_NOT_DEFINED /* RST */, kRotation,
                                 kIps);

  // Check the return value -- it used to be dropped on the floor.
  // Arduino_TFT::begin() bails out with false the moment _bus->begin() fails,
  // and on that path never calls tftInit() or setRotation(), leaving the panel
  // at its power-on defaults while pixel writes still work. That presents as a
  // configuration bug rather than a bus failure, so it is worth logging.
  g_beginOk = g_panel->begin();
  Serial.printf("Display: panel begin() -> %s\n", g_beginOk ? "ok" : "FAILED");

  g_panel->fillScreen(BLACK);

  lv_init();

  // Partial draw buffers in PSRAM -- plenty of headroom at 8MB, and keeps
  // internal SRAM free for WiFi/lwIP. 40 rows is the common starting point
  // for this resolution; revisit if flush is visibly tearing/slow.
  const size_t bufPixels = kWidth * 40;
  g_buf1 = (lv_color_t*)heap_caps_malloc(bufPixels * sizeof(lv_color_t),
                                          MALLOC_CAP_SPIRAM);
  g_buf2 = (lv_color_t*)heap_caps_malloc(bufPixels * sizeof(lv_color_t),
                                          MALLOC_CAP_SPIRAM);
  lv_disp_draw_buf_init(&g_drawBuf, g_buf1, g_buf2, bufPixels);

  lv_disp_drv_init(&g_dispDrv);
  g_dispDrv.hor_res = kWidth;
  g_dispDrv.ver_res = kHeight;
  g_dispDrv.flush_cb = dispFlush;
  g_dispDrv.draw_buf = &g_drawBuf;
  lv_disp_drv_register(&g_dispDrv);
}

void tick() { lv_timer_handler(); }

bool beginOk() { return g_beginOk; }

void setRotation180(bool flipped) {
  g_panel->setRotation(flipped ? 2 : 0);
  // setRotation only changes how future writes are mapped; nothing repaints on
  // its own, so force LVGL to redraw the whole screen or the change is
  // invisible until something else happens to invalidate it.
  lv_obj_invalidate(lv_scr_act());
}

void setInverted(bool inverted) { g_panel->invertDisplay(inverted); }

}  // namespace Display
