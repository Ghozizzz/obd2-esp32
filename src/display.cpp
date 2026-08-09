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
  // rotation=0 came up mirrored 180° on the physical unit (confirmed via
  // first flash) -- 2 flips it right-side up while keeping the 480x272
  // landscape aspect (1/3 would instead swap to portrait 272x480).
  //
  // ips=false (confirmed via first flash too): Arduino_NV3041A::tftInit()
  // always ends with invertDisplay(false), which sends NV3041A_INVON
  // whenever ips ^ false == true -- i.e. whenever ips is true. This panel
  // isn't the inverted-polarity type, so ips=true made every color render
  // as its exact complement (black<->white, yellow<->blue). ips=false makes
  // that same call send NV3041A_INVOFF instead.
  g_panel = new Arduino_NV3041A(g_bus, GFX_NOT_DEFINED /* RST */,
                                 2 /* rotation */, false /* IPS */);
  g_panel->begin();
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

}  // namespace Display
