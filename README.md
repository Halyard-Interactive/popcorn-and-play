<p align="center"><img src="docs/hero.jpg" alt="Popcorn &amp; Play: a retro TV, a lamp and a bucket of popcorn" width="100%"></p>

Popcorn & Play is a YouTube app for the New Nintendo 3DS. A small program on your Windows PC fetches each video and converts it for the 3DS, which decodes it in hardware. You get your own subscriptions, history and Watch Later, at up to 60 frames a second on the top screen.

<p align="center"><img src="docs/screens.webp" alt="The title screen, the list of new videos, and a video playing as audio only" width="100%"></p>

## Install

<img src="docs/install-qr.png" alt="QR code that installs the latest version" width="210" align="right">

You need a New 3DS, New 3DS XL or New 2DS XL with [custom firmware](https://3ds.hacks.guide) and FBI, and a PC with Windows 10 or 11. The older 3DS and 2DS don't have the video decoder this uses.

1. On the 3DS, open FBI, choose Remote Install, then Scan QR Code, and point the camera at the code on the right. It always installs the latest release.
2. On the PC, download [PopcornPlayServer.exe](https://github.com/ShadowsDistant/popcorn-and-play/releases/latest/download/PopcornPlayServer.exe) and run it. The dashboard opens in your browser. Later you can reach it by double-clicking the icon by the clock.
3. Open Popcorn & Play on the 3DS and press Get started. Type the address the dashboard shows, then the pairing code.
4. To see your own channels, sign in under YouTube account on the dashboard, or in Settings on the 3DS. You enter a short code at google.com/device, so your password never goes near the app.

The program isn't signed, so Windows may say it doesn't recognize it. Choose More info, then Run anyway. When Windows asks about the network, allow it, including on public networks, because home Wi-Fi is often listed as public.

Updates come from this page. Both the 3DS and the PC look at the latest release now and then and install it themselves. On the 3DS you choose when to restart.

## What it does

<img src="docs/browse.webp" alt="Browsing: the highlighted video is shown on a TV" width="300" align="right">

- Shows new videos from your channels, your history, Watch Later and search. Likes, subscriptions and what you watch go back to your YouTube account.
- Picks a video up where you stopped.
- Saves videos to the SD card, so they play with no internet at all.
- Plays only the sound if you like, at about 60 MB an hour.
- Skips sponsor reads and other parts people have marked on [SponsorBlock](https://sponsor.ajay.app). It can also ask first, or just show them on the seek bar.
- Jumps between chapters, plays the next suggestion when a video ends, and picks a soundtrack in your language when there is one.
- Keeps a video playing in the corner while you look for the next one.
- Works away from home. Turn it on in the dashboard and leave the PC running. The 3DS switches over by itself on any Wi-Fi.
- Loads up to a minute ahead, so short Wi-Fi dropouts pass unnoticed. On a slow connection the quality goes down for a while and comes back, without stopping the video.
- Lights the lower screen with the colors of the video, dims it when you aren't touching anything, or turns it off to save the battery.

<br clear="right">

<p align="center"><img src="docs/screens2.webp" alt="Settings, the details of a video with its chapters, and saving a video to the SD card" width="100%"></p>

| Quality | Frames a second | Made from | Data an hour, at most |
|---|---|---|---|
| Audio only | | | 60 MB |
| Data saver | 24 | 360p | 215 MB |
| Standard | 30 | 360p | 375 MB |
| High | 30 | 720p | 700 MB |
| Ultra | 60 | 720p | 1.1 GB |
| Ultra+ | 60 | 1080p | 1.2 GB |

The picture is always 400 pixels wide, because the screen is. The higher settings start from a better copy and use more data for it, which shows most in fast and dark scenes. Auto goes up to High, as far as your Wi-Fi allows.

## Buttons

The bottom line of the top screen always says what the buttons do.

| | In the lists | While a video plays |
|---|---|---|
| A | Play | Pause |
| B | Title screen | Back, and it keeps playing |
| X | Save to Watch Later, or remove | Playback numbers |
| Y | Search | Save to Watch Later |
| L and R | Switch lists | Skip 30 seconds |
| ZL and ZR, or left and right | | Skip 10 seconds |
| Up and down | Move | Chapters |
| SELECT | Settings | Quality |
| START | Open what's playing | Skip a marked part, when it asks |

Everything works by touch too. Both skip times can be changed in Settings.

## If something doesn't work

**The 3DS can't find the PC.** Check that the icon is by the clock and that both are on the same Wi-Fi. Then open `http://<the PC's address>:8787/health` in your phone's browser. If that shows nothing, the Windows firewall or the router is in the way. Guest networks often keep devices apart.

**There's no sound.** The 3DS needs its DSP firmware dumped once. In Luma3DS, press L + Down + SELECT, then choose Miscellaneous options and Dump DSP firmware.

**Videos stopped loading.** YouTube changes often. The PC program looks for a newer yt-dlp a few times a day and starts using it when no 3DS is on. The dashboard has a button for it under Helpers.

**Something else.** [Open an issue](https://github.com/ShadowsDistant/popcorn-and-play/issues) with your console model and the version shown on the title screen. So far this has been tested on one New 3DS XL, so reports from other models help.

## Building it

The 3DS app is C with libctru and citro2d (`client/`). The PC program is Python with FastAPI, yt-dlp and ffmpeg (`server/`).

```powershell
python -m venv $env:LOCALAPPDATA\popcornplay-venv
& $env:LOCALAPPDATA\popcornplay-venv\Scripts\python.exe -m pip install -e "server[dev]"
.\tools\build.ps1            # the 3DS app, client\popcornplay.3dsx
.\tools\build.ps1 cia        # and client\popcornplay.cia
.\tools\build_server.ps1     # dist\PopcornPlayServer.exe
```

For the 3DS app you need [devkitPro](https://devkitpro.org/wiki/Getting_Started) with `3ds-dev 3ds-curl 3ds-mbedtls 3ds-zlib 3ds-mpg123 3ds-libpng`. The `.cia` also needs [makerom](https://github.com/3DSGuy/Project_CTR/releases) and [bannertool](https://github.com/carstene1ns/3ds-bannertool/releases) in `tools\bin`. [docs/development.md](docs/development.md) covers running from source, testing in an emulator, and making a release.

## Credits

[yt-dlp](https://github.com/yt-dlp/yt-dlp) and [ffmpeg](https://ffmpeg.org) do the hard part on the PC. Skipped parts come from [SponsorBlock](https://sponsor.ajay.app). The sounds are public-domain recordings of real things, [listed here](tools/sfx/recordings/SOURCES.md), and the lettering is [Fredoka](https://github.com/hafontia/Fredoka-One) (SIL Open Font License). The living room was modeled in [Blender](https://www.blender.org) for this app.

Popcorn & Play is a fan project. It has nothing to do with YouTube, Google or Nintendo. Fetching videos this way is against YouTube's terms of service, so keep it to yourself and don't offer your PC to strangers.
