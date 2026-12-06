# Changelog

## 0.21.0

- A short author credit is shown once at startup (about 4 seconds), then the game continues as before (intro video
  or menu).
- New [PUBLIC_MEDIA.md](PUBLIC_MEDIA.md): videos and streams with the fix are welcome; how to credit it and what to keep
  when sharing the fix itself.

## 0.20.0

- In-game videos fill the screen: scaled with the game and centred on black instead of a small picture in the top-left
  corner (`[video] scale`).
- The game continues right after a video ends instead of waiting for a key (modern Windows reports the end of a video
  differently), and Esc skips videos as well as Space (`[video] end_fix`, `esc_skip`).
- Videos started from menus and results screens are no longer hidden behind the game picture (only their sound played).
- The game process no longer stays in memory after exit when a video was played: the game's sound cleanup at exit,
  which could deadlock in DirectSound, is skipped (`[exit] skip_sound_release`).
- Exit watchdog: if exiting still takes longer than 5 seconds, the process is closed (`[exit] watchdog_ms`).
- Videos need the full game (non-empty `.avi` files from the CDs) and a 32-bit DirectShow decoder for Indeo Video 5,
  see the README.

## 0.19.0

- The minimap scrolls smoothly: terrain, ships and ports move between game steps instead of jumping, also at full sail
  (`[smooth_radar]`).
- Heading and wind pointers on the minimap turn smoothly (`[smooth_radar] pointers`).
- If the minimap cannot be captured exactly, the original image is shown.
- Night missions: your own ship leaves a wake too (the original draws none at night), and wakes no longer flicker
  with small bright rectangles on dark water. Daytime wakes are unchanged.

## 0.18.0

- Small boats (launches and canoes) move smoothly with the scene and are drawn sharp like ships.
- Boats row: animated oars along both sides, stroke rate follows the boat's speed, oars rest when it stops
  (`[boat_oars]`).
- No wake, bubbles or ripples around boats by default (`[wake] boats=0`; `1` brings them back).
- Cannonballs fly smoothly between game steps instead of jumping (`[smooth_balls]`); hits and ballistics are unchanged.
- Fire and damage smoke on a burning ship move smoothly together with the ship (`[smooth_fire]`).
- No backward jump of the scene after unpausing while ships move.
- Ships stay sharp while the game is paused; the PAUSED banner and menus stay on top.

## 0.17.0

- Sharp high-resolution ships drawn from the game's own 3D models.
- Choose ship detail with `[hd_ships]` render_scale: 0 turns it off, 1 keeps the original look,
  2/3 use coarser pixels, and N (the output scale) gives full sharpness.
- Optional one-step ship dump for developers: `[hd_ships]` dump_step selects the mission step to capture;
  0 disables it. The offline ship_replay tool can render the captured geometry.
- Moving the mouse over the Cargo window no longer makes the scene jump.
- Cargo and its tabs hide while the game is paused and return on resume (`[cargo_pause]`).
- Gun smoke on every successful shot (`[gun_smoke]` every_shot); the in-game smoke option must be enabled.
- Ship rendering fixes, with the original ship image used when model data or GPU rendering is unavailable.

## 0.16.0

- Wake behind every ship: the game's own ripple algorithm plus bubbles, drawn in the smooth scene on the sea under
  hulls and clouds, kept off the land (`[wake]`, `enabled=0` turns it off).
- No more frozen world after fast clicks on ships: the game created a new draw timer on every selection without
  stopping the old one, ran out of system timers and lost its step timer. Only one draw timer is kept now, and a lost
  step is restarted in single-player games (`[timer_guard]`).
- The screen keeps updating if the game stops stepping for a moment.
- Ships near other ships no longer carry a shifted piece of a neighbour's sails: each ship's image is captured
  separately.
- No cursor jump when grabbing the sail or crew controls (`[scaling] soft_cursor_clip`); restoring a saved cursor
  clip no longer enlarges it twice.
- No main-menu flash behind the panels on fast clicks (`[d3d11] gdi_refresh_ms`).
- Optional diagnostics for bug reports (`[diag]`, all off by default).
- The render code is now C++17 (no exceptions, no RTTI) split into classes.

## 0.15.0

- Direct3D 11 output in a child window with vsync, with GDI fallback.
- Smooth mission scenes at the monitor refresh rate: sea, coasts, hulls, masts and sails, effects, and clouds are
  interpolated between game steps.
- Clouds are drawn from the game's own art; masts and booms keep their colour.
- `[d3d11] enabled`, `smooth`, and `warp` settings can switch the path off or control its fallback.

## 0.14.0

- No more 100% load of one CPU core: the game's own message loop busy-polled an empty queue;
  it now sleeps until the next message or timer (`[idle_wait]`, at most `max_wait_ms` = 10 ms per wait).

## 0.13.2 — first public version

- Patcher `tow_patch.exe`: version check by SHA-256, backup `TOW.exe.bak`, import of `tow_fix.dll`,
  restore; message boxes when started by double-click.
- Start from the game folder without a `SUBST` drive.
- Saves and settings in `saves\` next to the game; no registry writes; one-time copy of old saves and settings.
- "Designed for Windows 95" warning skipped.
- Game pace (`[game_speed] percent`, default 80) and drawing right after each game step (no ship stutter).
- Textured ships: Direct3D RGB device instead of Ramp, white vertex diffuse.
- Integer scaling ×2..×4 (`auto` by default) with mouse, child windows, dialogs, Anibtn32 buttons, fonts and cursor.
- Borderless fullscreen for the in-game fullscreen option; display mode changes are temporary (restored on exit).
