#pragma once

#include "obd_service.h"

// LVGL HUD screen, adapted from ../obd2/lib/hud_view.dart's default
// "big number" template (HudTemplate.number) for the 480x272 landscape
// panel. Differences from the Dart version, deliberate:
//   - Layout is redesigned for 480x272 landscape (the phone version is a
//     tall portrait stack with a 180pt number -- doesn't fit here).
//   - Only the big-number template is ported; the bar-graph template
//     (HudTemplate.bar) is not (no settings screen to switch templates yet).
//   - The mirror-for-windshield-reflection transform is not ported.
//   - The "No MAF" banner text drops the em dash for a plain hyphen -- the
//     built-in LVGL font glyph set doesn't include it.
//   - No settings/back button (no navigation stack on this firmware).
namespace HudScreen {

// Build the screen's widgets once. Call after Display::init().
void init();

// Push a new snapshot to the widgets. Cheap to call every tick -- LVGL only
// repaints labels whose text actually changed.
void update(const ObdData& d);

}  // namespace HudScreen
