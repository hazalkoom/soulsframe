======================================================================
SoulsFrame v1.0.0 -- Dark Souls III Performance Mod (Quick Setup)
======================================================================

IMPORTANT -- OFFLINE ONLY:
SoulsFrame injects dinput8.dll and hooks DirectX 11 at runtime.
NEVER launch Dark Souls III online with these files installed.
Always switch Steam / Dark Souls III to Offline Mode first.


----------------------------------------------------------------------
STEP-BY-STEP INSTALLATION
----------------------------------------------------------------------

1. Open your Dark Souls III "Game" folder (the folder that contains
   DarkSoulsIII.exe).
   Example:
   C:\Program Files (x86)\Steam\steamapps\common\DARK SOULS III\Game

2. Copy ALL files and folders from this zip directly next to
   DarkSoulsIII.exe:
     - dinput8.dll
     - soulsframe.toml
     - presets\  (optional ready-made configs)

3. (Optional) Pick a ready-made config preset for your PC:
   Copy one file from the "presets" folder next to DarkSoulsIII.exe
   and rename it to soulsframe.toml (replacing the default file):
     - presets\safe-frame-pacing.toml
         Smoother 60 FPS frame pacing + FPS HUD (zero visual changes).
     - presets\low-end-gpu.toml
         60 FPS pacing + lower particle lag + FSR 1 Quality upscaling
         + FPS HUD. Best choice for weak or integrated GPUs.

4. Open soulsframe.toml in Notepad, find this line near the top:
     offline_acknowledged = false
   Change it to:
     offline_acknowledged = true
   Save and close the file.

   (Without this safety opt-in, SoulsFrame blocks all hooks.)

5. Switch Steam / Dark Souls III to Offline Mode, then start the game.
   * Linux / Steam Deck (Proton) only: set DS3 Steam Launch Options to:
     WINEDLLOVERRIDES="dinput8=n,b" %command%

6. In the game, check the top-left corner for the FPS HUD ("SF v1.0.0").
   Runtime logs are saved in soulsframe.log in the same folder.

   To UNINSTALL anytime: delete dinput8.dll (and soulsframe.toml /
   soulsframe.log) from the Game folder.


----------------------------------------------------------------------
IN-GAME HOTKEYS (NO GAME RESTART NEEDED)
----------------------------------------------------------------------

Default hotkeys work while playing (when modules.overlay = true and
[hotkeys] enabled = true in soulsframe.toml):

  F9   (or Numpad9 / Ctrl+5) -- Show or hide the FPS counter & HUD.

  F10  (or Numpad0 / Ctrl+1) -- Master ON/OFF switch (pause or resume
          ALL mod optimizations live without restarting the game;
          HUD displays PAUSED).

  F11  (or Numpad1 / Ctrl+2) -- Toggle FSR 1 upscaling & sharpening
          ON/OFF live.

  F8   (or Numpad8 / Ctrl+3) -- Toggle particle overdraw reduction
          ON/OFF live.

  F12  (or Numpad2 / Ctrl+4) -- Toggle the FPS cap (present.max_fps,
          60 FPS by default) ON/OFF live.


----------------------------------------------------------------------
CUSTOMIZING KEYS & HUD
----------------------------------------------------------------------

Open soulsframe.toml in Notepad to change:
  - [overlay] position = "top_left" | "top_right" | "bottom_left" | "bottom_right"
  - [overlay] scale = 2 (1 to 4), opacity_percent = 75
  - [hotkeys] change any key to F1-F12, Insert, Delete, Home, End,
    PageUp, PageDown, Pause, ScrollLock, Numpad0-9, or "none"
  - Disable Steam Overlay / RTSS / ReShade if you notice hook conflicts.


----------------------------------------------------------------------
MANUAL TESTING & LOG / PICTURE CAPTURE (P0)
----------------------------------------------------------------------

To record frame-time logs and screenshots while testing manually:

1. Copy presets\p0-lab-capture.toml next to DarkSoulsIII.exe and rename
   it to soulsframe.toml (replacing the default file).

2. Open soulsframe.toml in Notepad and set:
     offline_acknowledged = true
   Save and close.

3. Play Dark Souls III in Offline Mode.
   - Frame telemetry is written to soulsframe_lab.jsonl and runtime
     logs to soulsframe.log.
   - Frame 300 is automatically saved as a reference PNG in the Game
     folder. Any extra PNG or JPG screenshots you place in the Game
     folder will also be collected.

4. After closing the game, double-click collect-capture.bat in the
   Game folder and enter a short scene label (e.g. firelink, highwall).
   It bundles soulsframe.log, soulsframe_lab.jsonl, soulsframe.toml,
   your PNG/JPG pictures, and sysinfo.txt into:
     captures\<scene>_<timestamp>\

