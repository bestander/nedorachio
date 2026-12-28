# Weekly controls from Home Assistant, and four safety fixes

## Intent
Change the week start day, per-zone weekly goals and per-zone pressure/flow limits
from Home Assistant without reflashing, and fix four controller bugs.

## Approaches
- **A (chosen):** settings live on the controller, shown as Home Assistant entities
  and saved in flash. Works with Home Assistant down.
- **B:** Home Assistant helpers read by the controller. More syncing, and syncing is
  where the recent bugs came from.

## Settings
- `select` "Week starts on" (default Monday). Changing it never resets the current
  count; the next reset is the next occurrence of the new day.
- Zones 1-4, `number`: weekly goal, start min/max psi, running min psi, min/max flow.
  Goal 0 means the schedule skips the zone. A min that is not below its max is rejected.
- `button` "Reset settings to file defaults". `11-config-profile.yaml` is only the
  default: a value saved from Home Assistant wins, including after a reflash.
- Limits apply immediately; a new goal applies from the next run.

## Fixes
1. **Limits during a run.** Running pressure below minimum, or flow above maximum,
   sustained for 30 s after the startup grace, stops the zone and latches an alarm.
2. **Alarms stay latched** (including leak-while-idle) until "Clear alarm" is pressed.
   No scheduled or manual start while latched.
3. **Home Assistant is authoritative for weekly gallons**, so corrections downward
   are accepted. The controller adds its own measurement during a run.
4. **Missed reset.** Home Assistant stores the date the week started and resets on
   midnight, restart or reconnect if a new week has begun since.

## Behaviour change
The per-zone start limits replace the global 30-80 psi gate for scheduled runs
(zone defaults are 35-85).

## Not included
Controls for zones 5-8, watering window, blackout days, rain settings.

## Found while upgrading to ESPHome 2026.11
- libc `localtime`/`mktime` run on UTC there, so local time goes through `ESPTime`.
- The controller's gallon counters restarted from zero. Home Assistant now adds each
  increase to its own total instead of taking the larger of the two.
- The device's flash storage (NVS) was full, so saved settings were lost on restart. It
  was erased once (2026-12-28) with ESPHome's `factory_reset` button, added temporarily;
  settings then survived a restart.
