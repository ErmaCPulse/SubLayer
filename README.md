# SubLayer

![SubLayer logo](logo.png)

by ErmaC

External subtitles (.srt, .ass, .sub) over the native Blu-ray / 4K UHD
player on a jailbroken PS5.

SubLayer is a single `.elf` payload. It reads the player's position from
memory, picks the right subtitle line for that moment, and draws it over
the picture — nothing else. It does not decode video, read the disc, or
replace the player.

## Status

Pre-release, for testing.

- Drawing, position reading and sync validated on firmware 11.00 with
  video files from USB: subtitles are read from the pen and drawn over
  the video. Subtitle choice, SubDL download, subtitle brightness and
  manual file upload from the phone also validated on 11.00
  (30 December 2026). The home-screen shortcut with the 4K background
  and QR card also validated on 11.00 (30 December 2026). Versions 0.7,
  0.7c and 0.7d also tested on 11.00 (31 December 2026 to 1 January
  2027), with no failures reported.
- Updating from the menu (download and install) is experimental: the
  download has not been tested on the console yet.
- Real Blu-ray / 4K disc playback is not yet validated on any firmware
  (no disc-drive console was available during development). The
  brightness effect on an HDR disc is also unvalidated.
- Position detection also tries other jailbroken firmwares on a
  best-effort basis; only 11.00 is confirmed working.
- Target compatibility: firmware 1.00–14.42, USB, 4K UHD and Blu-ray discs.

## Features

- Subtitle formats: SRT, ASS and SUB (text).
- Automatic sync with the playback position, with delay adjustable in
  real time (+/- buttons in the browser menu) and fps correction
  (e.g. 25 fps subtitles for a 23.976 fps film). One-touch sync: tap
  the line you are hearing in the browser menu to sync instantly.
- Per-subtitle profiles: delay, fps and appearance are saved on the
  console and applied automatically when the same subtitle is used
  again.
- On-screen confirmation when a setting is changed in the browser menu
  (except colour), and a live style preview in the menu.
- Manual update check in the menu, with download and install from the
  GitHub releases on request, with certificate and SHA-256 verification
  (experimental).
- Search for subtitles on the internet via SubDL (with your own free
  API key), or upload a subtitle file (or .zip) from your phone or PC.
- Appearance: text size, colour, outline, shadow, normal/extra-bold,
  position (top/bottom), max 2 lines, bottom margin, optional
  background box, subtitle brightness (10–100%, useful for HDR films).
- Pick the subtitle from USB in the browser menu, with search by name.
- The menu follows the console's language (7 languages: pt-PT, pt-BR,
  en, es, fr, de, it), with manual choice in the menu.
- QR card on screen (up to 10 seconds when the video starts) to open
  the settings menu from your phone.
- Home-screen shortcut with the logo and a 4K background with a QR code
  to open the settings menu.

## Requirements

- A jailbroken PS5 (preferably with a disc drive).
- Payload Manager to send the payload.
- Kstuff or similar.
- A USB stick or external drive with subtitle file(s).

## Install

1. Send `SubLayer-0.7d.elf` to the console with the Payload Manager, before starting the video and after running Kstuff.
2. On startup, the app shows its name and a QR code in the top-right
   corner for 10 seconds. Point your phone at it, or open
   `http://<PS5-IP>:8081` in a browser on the same network.
3. In the web menu, pick the active subtitle file.
4. Start the disc in the native player. After startup, only the
   subtitle is shown — no app name, no position, no footer.

## Payload Manager source

To install and update SubLayer from Payload Manager, add this
repository as a source: in Payload Manager, go to Settings → Manage
Sources → Add Source and paste

`https://raw.githubusercontent.com/ErmaCPulse/SubLayer/main/payloads.json`

The file is updated with every release.

## Settings (web menu, port 8081)

- **Status** — player detected, playing/paused, current time, active file.
- **Subtitles** — subtitle files found on USB, active file.
- **Sync** — manual delay in ms, and fps correction.
- **Appearance** — text size, colour, outline, shadow, weight, background box.
- **System** — overlay on/off, log, payload version.

## Testing & feedback

SubLayer 0.7d is a pre-release. Drawing, position reading and sync are
validated on firmware 11.00 with USB video files. Real Blu-ray / 4K disc
playback is not yet validated on any firmware — please try it and report
back.

If something goes wrong, open an issue and attach the log:
- in your browser, open `http://<PS5-IP>:8081/log` (the "Log" link in the
  web menu), or
- copy `/data/SubLayer/sublayer.log` from the console.

Please also say which firmware, which disc type (Blu-ray / 4K UHD / USB
video) and what happened.

## Licence

GPL-3.0 — see `LICENSE`. The overlay technique is based on onionHEN
0.9.0, with additional reference to AniketosHEN and fps-monitor-panel;
SubDL is used for internet subtitle search; the home-screen shortcut
technique follows websrv and ps5-payload-manager; update downloads use
mbedTLS and the Mozilla CA list. Full credits in
`THIRD_PARTY_LICENSES.md`.

## Disclaimer

Use at your own risk. This is homebrew software, not affiliated with
Sony or PlayStation. It is provided as-is, without warranty.
