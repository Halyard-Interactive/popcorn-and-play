# SoftTube

YouTube for the New 3DS, the first of the Soft apps. A small server on your
PC does the heavy work (finding streams, transcoding, baking thumbnails); the
3DS only draws the UI and hardware-decodes a 400x240 stream. (Inside the code
and on the SD card it is still called `ctrtube`, so updates and pairing carry
over from the earlier name.)

Status: **0.6.0**: playback (hardware H.264), search, your YouTube account
(subscriptions, history both ways, Watch Later, likes, subscribe), resume where
you left off, audio language, SponsorBlock skipping, chapters, themes, battery
saver, and a Windows tray app with a dashboard and one-click remote access.
Hardware video decoding is only proven on a console (emulators don't have the
decoder).

## For players: the Windows app

Run **SoftTube Server.exe** (built into `dist/`). It sits in the taskbar tray;
double-click the icon for the dashboard:

- **Set up your 3DS** (shown until one is paired, then under **Add a 3DS**): a
  QR code for FBI (Remote Install > Scan QR Code), the address to type on the
  3DS, and a pairing code.
- **Your 3DS:** click one to see what it played and its watch time, and to
  change its settings from the PC (it picks them up within a couple of minutes).
- **YouTube account:** sign in with a code at google.com/device. No Google
  Cloud project, no Takeout, no browser cookies.
- **Watch away from home:** one click. Uses Tailscale Funnel if Tailscale is
  signed in on the PC, otherwise sets up a free Cloudflare quick tunnel. The
  3DS learns the address at home and switches to it by itself when away.
- **This PC:** start with Windows, video cache size, data folder.
- **Helpers:** gets ffmpeg and Deno if the PC doesn't have them, and keeps
  yt-dlp current (checked at every start).

Windows asks once whether to let the app on the network: allow it, including
*Public* networks (home Wi-Fi often counts as Public). Data lives in a `data`
folder next to the app.

On the 3DS, a legend along the bottom of the top screen always says what the
buttons do. Home: A plays, X saves to Watch Later (removes, in Later/History),
Y searches, L/R switch tabs, SELECT opens Settings. Player: A pause, ZL/ZR and
Left/Right skip 10 s, L/R skip 30 s (both set in Settings), Up/Down jump
between chapters, X debug overlay, Y Watch Later, SELECT quality, B back.

```
server/   Python 3.12 + FastAPI: pairing, feed, thumbnails, debug logs
client/   3DS app in C (devkitPro: libctru, citro2d, libcurl)
tools/    build script, theme/font/atlas generators, host unit tests
design/   Refract tokens and Host Grotesk, the source of the app's styling
```

## One-time setup (Windows)

1. **Python 3.12** and **git** (already installed).
2. **ffmpeg** and **Deno** (yt-dlp needs Deno for YouTube):
   ```powershell
   winget install --id Gyan.FFmpeg
   winget install --id DenoLand.Deno
   ```
3. **Server environment.** Keep the venv on a short path; Windows refuses to
   load some Python modules from very long folders.
   ```powershell
   python -m venv $env:LOCALAPPDATA\ctrtube-venv
   & $env:LOCALAPPDATA\ctrtube-venv\Scripts\python.exe -m pip install -e "server[dev]" "qrcode[pil]"
   ```
4. **devkitPro** (only to build the 3DS app): run `devkitProUpdater-3.0.3.exe`
   from github.com/devkitPro/installer/releases, tick *3DS Development*, then
   in a devkitPro MSYS2 shell:
   `pacman -S --needed 3ds-dev 3ds-curl 3ds-mbedtls 3ds-zlib 3ds-mpg123 3ds-libpng`.
   For the `.cia`, put `makerom` (3DSGuy/Project_CTR releases) and
   `bannertool` (carstene1ns/3ds-bannertool releases) under `tools/bin/`.
5. **Firewall:** allow Python on *Public* networks when Windows asks (home
   Wi-Fi often shows up as Public). Check from your phone's browser:
   `http://<laptop-ip>:8787/health` should show some JSON.

## Running the server (development)

```powershell
cd server
& $env:LOCALAPPDATA\ctrtube-venv\Scripts\python.exe -m ctrtube serve   # in this window
& $env:LOCALAPPDATA\ctrtube-venv\Scripts\python.exe -m ctrtube tray    # the tray app, from source
```

Build the Windows app (after `tools\build.ps1 cia`, since it carries the
3DS build): `tools\build_server.ps1` -> `dist\CTRTube Server.exe`.

It updates yt-dlp, then prints the address to enter on the 3DS, an install
URL, and a 6-digit pairing code (valid 30 minutes). New code any time:
`python -m ctrtube pair`.

## Installing on the 3DS

- **FBI over Wi-Fi:** FBI > Remote Install > Scan QR Code (or Enter URL) with
  `http://<laptop-ip>:8787/dl/ctrtube.cia`. SoftTube then appears on the HOME Menu.
- **Quick test builds:** Homebrew Launcher, press Y, then `3dslink -s client/ctrtube.3dsx`
  (from devkitPro's tools). `-s` shows the app's log in the terminal.

First launch asks for the server address and the pairing code.

**Updates install themselves.** Every `.\tools\build.ps1 cia` stamps a build
number and the server offers that build. The installed app checks at start-up
and every 30 minutes, downloads the `.cia` in the background, checks its
SHA-256, installs it, and shows *Update ready - START*. Press START to restart
into it (or Settings > Check for updates). Automatic updates can be turned off
in Settings. Builds run from the Homebrew Launcher (`.3dsx`) never update
themselves.

Controls: D-pad / Circle Pad to move, A open, L/R switch tabs, Y search,
X Watch Later, SELECT Settings, touch to scroll, tap and pull down to
refresh. START+SELECT quits (development builds).

**Settings** (SELECT): sound effects and volume, accent colour (Refract's
spectrum), frame-rate meter, hide Shorts, server address and pairing,
automatic updates, clearing the thumbnail cache, version info. The top screen
explains whatever is highlighted.

The system's "Homebrew" splash is off (`Logo: None` in `client/ctrtube.rsf`);
the app opens on its own start screen instead.

## Development

After cloning, install the privacy check once. It refuses any commit that holds an email address,
a home network address, a Windows user folder or a token, and any commit made under a real email
(use your GitHub noreply address). Private words of your own go in `.git/info/private-patterns`,
which stays on your PC.

```powershell
python tools\install_hooks.py
python tools\privacy_check.py --all   # check everything, any time
```

```powershell
.\tools\build.ps1          # theme + atlas + fonts, then ctrtube.3dsx
.\tools\build.ps1 cia      # also ctrtube.cia
& $env:LOCALAPPDATA\ctrtube-venv\Scripts\python.exe tools\host_test.py   # C unit tests on the laptop
cd server; & $env:LOCALAPPDATA\ctrtube-venv\Scripts\python.exe -m pytest # server tests
```

- `tools/gen_theme.py` turns Refract's `tokens.json` into `client/source/ui/theme.h`.
- `tools/make_font.py` builds Host Grotesk at the exact pixel sizes used.
- `tools/make_atlas.py` draws corner masks, shadows and icons. Every corner
  orientation is stored because citro2d reads a vertically flipped texture
  region as a rotated sprite.
- The app sends a start-up self-report, frame-time stats and its log to the
  server (`server/data/logs/`), so problems on the console show up on the laptop.
- Screenshots of the real console: `Invoke-RestMethod -Method Post http://127.0.0.1:8787/debug/want-shot`
  (only accepted from the laptop itself). The next stats post asks the 3DS for
  one; it lands in `server/data/logs/shots/` as PNG, both screens.
- Fonts are built by `tools/make_font.py`, not devkitPro's mkbcfnt: glyphs are
  rendered 4x and box-filtered down with 256 grey levels, so text is smooth
  instead of pixel-snapped, and each font is 65-130 KB instead of 513 KB.
- Thumbnails come in batches (`/thumbs`), are pre-baked by the server as soon
  as a feed page is requested, dithered to RGB565 so gradients don't band, and
  sent without the texture's empty padding.
- Sound effects are real recordings from Kenney's public-domain (CC0) packs
  "Interface Sounds" and "UI Audio" (kenney.nl), kept in `tools/sfx/kenney/`
  with their licenses. `tools/import_sounds.py` trims and levels them to
  quiet 32 kHz clips, played through the DSP on channels 16-19; they need
  the DSP firmware dump, like all 3DS homebrew audio.
- Two network workers: `net` (JSON, list thumbnails) and `hero` (the
  top-screen picture and its neighbours), so the picture you are looking at
  never waits behind a list batch. Until it arrives, the list thumbnail is
  shown enlarged.
- Azahar runs the UI for layout checks; it does not emulate the hardware video
  decoder, so playback is tested on the console only.

## App identity kit (icon, banner, sound)

`tools/brand/make_brand.py <app>` draws the HOME Menu icon (48x48), the
banner (256x128) and the banner chime for an app, all in one family style: a
glass bead in the app's hue holding a white glyph, light from the top, the
name in Host Grotesk Bold with a short grey line, and a two-note glassy chime.
A new app only adds an entry to `APPS` (name, tagline, Refract hue, glyph,
chime note, icon and banner style).

- The icon can't be transparent: the 3DS icon format is 16-bit colour with no
  alpha, so icons are full bleed (styles `clear`, `hue`, `dark`).
- The banner can: it keeps 4-bit alpha, so it floats over the HOME Menu
  (styles `card`, a translucent glass card, and `float`).
- `--preview out.png` renders every style over a light and a dark HOME Menu.
- The launch sound belongs to the HOME Menu and can't be changed by an app.

## Notes

- Personal use only: downloading YouTube streams is against YouTube's terms.
  Don't expose the server to the internet or share it.
- Until subscriptions are imported (Milestone 3) the feed shows a few public
  channels, marked *Sample feed*.
