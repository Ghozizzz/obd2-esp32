#include "touch.h"

#include <TAMC_GT911.h>
#include <Wire.h>
#include <lvgl.h>

#include "display.h"

namespace {

constexpr int8_t kPinSda = 8;
constexpr int8_t kPinScl = 4;
constexpr int8_t kPinInt = 3;
constexpr int8_t kPinRst = 38;

TAMC_GT911 g_touch(kPinSda, kPinScl, kPinInt, kPinRst, Display::kWidth, Display::kHeight);

// LV_USE_LOG is off (lv_conf.h) and TAMC_GT911 doesn't log at all, so
// without this there's no way to tell -- from a button that just doesn't
// respond -- whether the GT911 isn't answering on I2C at all, is answering
// but never reports isTouched, or is reporting coordinates that just don't
// land where expected. DEBUG until touch is confirmed working end-to-end,
// then this can come back out.
constexpr bool kDebugLog = true;

void touchpadRead(lv_indev_drv_t* indev_drv, lv_indev_data_t* data) {
  static bool wasTouched = false;
  g_touch.read();
  if (g_touch.isTouched) {
    data->state = LV_INDEV_STATE_PR;
    data->point.x = g_touch.points[0].x;
    data->point.y = g_touch.points[0].y;
    // A 180-degree panel rotation reverses both physical axes while LVGL
    // continues drawing in its fixed 480x272 coordinate space.
    if (Display::rotated180()) {
      data->point.x = Display::kWidth - 1 - data->point.x;
      data->point.y = Display::kHeight - 1 - data->point.y;
    }
    // Mirror mode flips the image on its way out to the panel (see
    // Display::setMirror), so a widget LVGL thinks is at x is physically
    // painted at kWidth-1-x. Undo that on the way in, or every tap lands on
    // whatever is the same distance from the *other* edge -- e.g. the SET
    // button would answer taps on the mirror button.
    if (Display::mirrored()) {
      data->point.x = Display::kWidth - 1 - data->point.x;
    }
    if (kDebugLog && !wasTouched) {
      Serial.printf("Touch DOWN raw=(%d,%d) size=%d\n", g_touch.points[0].x,
                    g_touch.points[0].y, g_touch.points[0].size);
    }
  } else {
    data->state = LV_INDEV_STATE_REL;
    if (kDebugLog && wasTouched) {
      Serial.println("Touch UP");
    }
  }
  wasTouched = g_touch.isTouched;
}

}  // namespace

namespace Touch {

void init() {
  g_touch.begin();
  // Confirmed by physical testing (tapping the SET button and reading back
  // raw coordinates over Serial): despite the name, this library's
  // ROTATION_INVERTED is the one that applies *no* transform
  // (TAMC_GT911.cpp's readPoint(): ROTATION_NORMAL does `x = width - x; y =
  // height - y`, ROTATION_INVERTED does neither). Taps on the physical
  // top-right SET button (screen ~x:414-474, y:6-38) came back as
  // ROTATION_NORMAL's x~20-49/y~245-252 -- exactly that box mirrored
  // through the center -- so this panel's touch digitizer's native
  // coordinate frame already matches the display's, unrotated.
  g_touch.setRotation(ROTATION_INVERTED);

  // Diagnostic I2C scan, after begin() so the GT911's reset/address-select
  // sequence has already run -- confirms in the Serial log whether the chip
  // is actually answering (and at which address) before anything else here
  // is trusted.
  if (kDebugLog) {
    Serial.println("Touch I2C scan (post GT911 reset):");
    bool found = false;
    for (uint8_t addr = 1; addr < 127; addr++) {
      Wire.beginTransmission(addr);
      if (Wire.endTransmission() == 0) {
        Serial.printf("  found device at 0x%02X\n", addr);
        found = true;
      }
    }
    if (!found) Serial.println("  (nothing found -- check wiring/pins)");
  }

  static lv_indev_drv_t indev_drv;
  lv_indev_drv_init(&indev_drv);
  indev_drv.type = LV_INDEV_TYPE_POINTER;
  indev_drv.read_cb = touchpadRead;
  lv_indev_drv_register(&indev_drv);
}

}  // namespace Touch
