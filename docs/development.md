# Development

## Running from source

```powershell
cd server
& $env:LOCALAPPDATA\popcornplay-venv\Scripts\python.exe -m popcornplay serve   # in this window
& $env:LOCALAPPDATA\popcornplay-venv\Scripts\python.exe -m popcornplay tray    # with the icon by the clock
```

`serve` prints the address to type on the 3DS, the dashboard's address and a pairing code. `python -m popcornplay pair` prints a new code. ffmpeg and Deno have to be on the PATH (`winget install Gyan.FFmpeg DenoLand.Deno`); the packaged program fetches its own.

For quick tries on a console, open the Homebrew Launcher, press Y, and run `3dslink -s client\popcornplay.3dsx`. `-s` shows the app's log in the terminal.

## Trying it without YouTube

`tools/demo_server.py` is the real server with a handful of made-up videos. The README's screenshots come from it.

```powershell
python tools\demo_server.py C:\some\empty\folder
```

In an emulator, put this in `sdmc/3ds/popcornplay/config.json`:

```json
{"host": "127.0.0.1", "port": 8797, "token": "demo", "autopilot": true}
```

Add `"open_rooms": true` to see every room without earning it. With `autopilot` on, the app presses its own buttons from `autopilot.txt` in the same folder (the format is in `client/source/main.c`). A `SHOT` line sends both screens to the server's `logs/shots`. Emulators don't have the hardware video decoder, the HOME Menu or sleep, so those need a console.

## Tests

```powershell
python tools\host_test.py            # the 3DS app's plain C modules, on the PC
cd server; python -m pytest
```

## How a video gets to the screen

yt-dlp finds the streams and the server downloads them. ffmpeg converts them in four-second pieces as they arrive. `repack.py` turns each piece into a small framed file, so the 3DS has almost nothing to parse. The 3DS decodes H.264 with its MVD hardware into a GPU texture, and MP3 with mpg123. Frames are locked to the screen's refresh, and the sound is stretched by a fraction of a percent to stay with them.

The 3DS asks for each piece in a quality that suits the connection (`client/source/player/steps.c`). The server makes the lower ones from the source it already has, and every piece starts on a keyframe at the same moment, so they play one after the other without a break. A download that goes quiet is carried on from the same byte over a new connection.

Thumbnails are resized and laid out for the GPU on the PC, and come several to a request.

## Pictures and sounds

The rooms are Blender scenes: `rooms_kit.py` has the furniture and snacks, `rooms_places.py` puts the rooms together, and `make_rooms.py --render <blender.exe>` renders and grades them, all in `tools/brand`. Each view is rendered twice, once by the room's own lights and once by the light of its screen. The app draws the first and adds the second, in the colors of the picture on the screen. They're kept as JPEGs in `client/romfs/rooms`.

`tools/brand/make_brand.py` puts the icon, the banner and the small pictures together from the renders in `tools/brand/art`, so a normal build needs no Blender. `tools/import_sounds.py` cuts and levels the recordings in `tools/sfx/recordings`, `tools/make_font.py` the lettering, and `tools/make_atlas.py` draws the icons.

## Secure connections

The app carries two lists of certificate authorities. `tools/make_ca.py` picks the short one, which is tried first because reading the full list takes the 3DS a while. An address it doesn't cover gets the full list.

## Making a release

1. Set the version in `client/Makefile` and `server/popcornplay/__init__.py`, and write `docs/whatsnew.md`.
2. Run `.\tools\release.ps1`. It builds everything into `dist\release`, writes `latest.json` and checks that nothing in the files tells about your PC.
3. Run `.\tools\release.ps1 -SkipBuild -Publish`.

Installed copies read `latest.json` from the latest release. The 3DS compares build numbers and the PC compares versions. Both check the SHA-256 of what they download.

## Before you commit

```powershell
python tools\install_hooks.py
```

This adds a check that refuses commits with an email address, a home network address, a Windows user folder or a token in them. Words of your own go in `.git/info/private-patterns`, which stays on your PC.

## Things the hardware taught us

- The HOME Menu uses the backlight service `gsp::Lcd`, which takes very few users at once. An app that keeps it open can leave the HOME Menu waiting. Open it for one call and close it again.
- Working out a secure connection can take the 3DS seconds, and the HOME Menu waits until the app lets go. So the long sums look up now and then whether HOME was pressed, and stop.
- The memory given to `socInit` belongs to the console's socket service, perhaps for a moment longer than `socExit`. Freeing it can crash the console, and emulators don't show it.
- `Logo: Homebrew` in the `.rsf` has to stay. Without a logo the HOME Menu refuses to start the app and says the SD card was removed.
- `ReleaseKernelMinor` has to be 46 or higher. Below that the linear heap sits where the video decoder can't read.
- The CIA installer wants large blocks, so updates are saved to the SD card first.
