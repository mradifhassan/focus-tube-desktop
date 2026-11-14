# FocusTube — Pure C Rewrite (GTK4 + SDL2 + Cairo + Pango)

This is a ground-up rewrite of FocusTube (Electron + Vite/React + Capacitor) into
pure C using a native, event-driven architecture. It targets Linux, Windows, and
macOS desktops via GTK4, with SDL2 for media playback, Cairo/Pango for custom
graphics, libcurl for networking, json-c for JSON, and GKeyFile/SQLite-style
storage.

## Directory Layout (matches the blueprint)

```
focustube-c/
├── meson.build                 # Root build configuration
├── data/                       # Assets, icons, GTK4 UI layouts
├── include/                    # Header files
│   ├── app.h                   # Application state & lifecycle
│   ├── api.h                   # Async HTTP (libcurl + GTask) + JSON (json-c)
│   ├── catalog.h               # Static video/channel data + related-engine
│   ├── config.h                # Constants, default Invidious instances
│   ├── player.h                # SDL2 media engine (FFmpeg stubbed)
│   ├── router.h                # Hash-based deep-link routing
│   ├── storage.h               # GKeyFile persistence
│   ├── ui/widgets/             # video_card.h, seekbar.h, icon_render.h
│   └── ui/views/               # home.h, watch.h, search.h, channel.h, ...
└── src/                        # Implementation files
    ├── main.c                  # GtkApplication entry point
    ├── app.c                   # App shell + state (FreeTubeApp equivalent)
    ├── api.c                   # libcurl worker pool, instance rotation
    ├── catalog.c               # Static catalogs + related-videos engine
    ├── player.c                # SDL2 audio + FFmpeg decode (stubbed)
    ├── router.c                # Hash route parse/apply/sync
    ├── storage.c               # GKeyFile settings + history/playlists
    ├── ui/widgets/*.c          # Cairo/Pango custom widgets
    └── ui/views/*.c            # View builders
```

## Technology mapping

| FocusTube (JS/Electron) | Pure C replacement |
|-------------------------|--------------------|
| Desktop shell & UI | GTK4 (`GtkApplication`, `GtkStack`, `GtkHeaderBar`) |
| Custom graphics & charts | Cairo + Pango (`GtkDrawingArea` draw func) |
| Video/audio playback | SDL2 (audio output) + FFmpeg (libav*) — FFmpeg stubbed until dev headers available |
| Networking & API | libcurl + GTask (background threads) |
| JSON parsing | json-c |
| Local storage & config | GKeyFile (INI in `~/.config/focustube/`) |
| Build system | Meson + Ninja |

## YouTube playback (no browser / no JS engine)

Since YouTube frequently changes its web player signatures, this C app does **not**
scrape YouTube HTML/JS. Instead it follows **Option 1** from the architectural guide:

1. Spawn **yt-dlp** asynchronously as a background CLI process (`GSubprocess`/`popen`).
2. `yt-dlp -j --no-playlist <URL>` returns a clean JSON object with direct
   `.mp4`/`.webm`/`.m3u8` stream URLs.
3. Parse the JSON with json-c.
4. Pass the direct stream URL to FFmpeg (`libavformat`/`libavcodec`) for
   demuxing/decoding, and to SDL2 (`SDL_OpenAudioDevice` / `SDL_QueueAudio`) for
   audio output and A/V clock sync.
5. Decoded video frames are scaled with `libswscale` to RGB and uploaded to a
   `GdkTexture` shown inside a `GtkPicture` — no raw X11/Wayland window handles
   needed, so it works cleanly inside GTK4.

## Threading & concurrency

- **Main thread (GLib main loop):** all GTK4 UI, Cairo drawing, Pango layout,
  user input. Never blocks.
- **Network worker pool:** `api.c` runs libcurl inside `GTask` background threads.
  Results marshaled to the main thread via `g_idle_add()`.
- **Media decoding thread:** `player.c` decodes in a background thread and pushes
  frames to the GTK4 main thread.

## Build & run

Requirements (development headers):
- gtk4, sdl2, cairo, pango, pangocairo, libcurl, json-c, glib-2.0, gobject-2.0
- meson, ninja, gcc

```bash
cd focustube-c
meson setup builddir
ninja -C builddir
./builddir/focustube
```

Note: FFmpeg development headers (`libavformat-dev`, `libavcodec-dev`,
`libswscale-dev`) are **not installed** in this environment, so `player.c` is
currently a stub that opens SDL2 audio and exposes the player state machine.
Install the FFmpeg dev packages and uncomment the `libav*` blocks in
`src/player.c` to enable real stream decoding.

ytdlp and ffmpeg binaries are present at `/usr/bin/yt-dlp` and `/usr/bin/ffmpeg`
for the stream-extraction subprocess.

## Porting status (1-to-1 with renderer/src)

| JS file | C equivalent | Status |
|---------|--------------|--------|
| main.js (Electron) | src/main.c | ✅ |
| app.js (FreeTubeApp) | src/app.c | ✅ |
| api.js | src/api.c | ✅ |
| storage.js (localStorage) | src/storage.c (GKeyFile) | ✅ |
| router.js | src/router.c | ✅ |
| player.js (YouTube IFrame) | src/player.c (SDL2) | ⚠️ stub |
| engine.js (related videos) | src/catalog.c | ✅ |
| data/channels.js | src/catalog.c | ✅ |
| data/catalog-*.js | src/catalog.c | ✅ (sample entries) |
| data/instances.js | include/config.h | ✅ |
| config.js (CATALOG_VERSION) | include/config.h | ✅ |
| icons.js | src/ui/widgets/icon_render.c | ✅ |
| views/*.js | src/ui/views/*.c | ✅ stubs |
| video_card.html (JS) | src/ui/widgets/video_card.c | ✅ Cairo/Pango |
| seekbar | src/ui/widgets/seekbar.c | ✅ Cairo/Pango |

## Next steps to complete

1. Install FFmpeg dev headers and wire `src/player.c` to `libavformat`/`libavcodec`/`libswscale`.
2. Implement the yt-dlp subprocess stream extraction in `src/api.c` / `src/player.c`.
3. Expand `src/catalog.c` with the full video/playlist data from the JS catalogs.
4. Flesh out the view stubs in `src/ui/views/` into full GTK4 pages.
5. Add a `data/icons/icon.png` and wire the app icon.
