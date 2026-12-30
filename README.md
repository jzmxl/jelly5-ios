# Jelly5 for iPhone

[Jelly5](https://github.com/02dnot/Jelly5), the Jellyfin and Emby app for the PS5, on an iPhone. It is
Jelly5's own code (version 0.9.1) with the PS5 underneath it replaced, so it looks and works the
same: held sideways it is the TV screen, held upright the same screens are laid out for a phone.

## Install

1. Download `Jelly5.ipa` from the newest entry under [Releases](../../releases).
2. Sign it with your own certificate and install it. It needs iOS 16 or later.
3. Open it and allow it to use your local network, which is how it finds the server.

## Using it

| | |
|---|---|
| Open something | tap it |
| Its menu (watched, my list, go to series) | hold it |
| Back | the arrow, or swipe from the left edge |
| Player buttons | tap the picture |
| Ten seconds back or on | double-tap the left or right side |
| Jump in a film | drag along the bar |
| Settings | tap your initial on Home; tap a setting for its next value, hold it for the one before |

A paired PS5 or other controller works as it does on the console.

## Different from the PS5

Left out, as an iPhone has nothing to do them with: PS VR2, 4K upscaling, Dolby and DTS passed on over
HDMI, the TV's refresh rate, subtitle timing by listening to the film. Trailers from Seerr open in the browser or YouTube.

A certificate the server signed itself is accepted at a home address only. The video player does not
check certificates, as on the PS5.

## Building

`.github/workflows/build.yml` makes the unsigned app on every push. By hand, on a Mac with Xcode and
[XcodeGen](https://github.com/yonaskolb/XcodeGen): `cd ios && xcodegen generate`, then open `Jelly5.xcodeproj`.

- `app/` is Jelly5, with touch and upright layouts added
- `port/` stands in for the PS5: drawing, fingers and controller, and the player on [mpv](https://mpv.io)
- `ios/` is the iPhone around it
- `port/host/` runs the app on Linux without a window, against a pretend server (`build.sh`, `run.sh SCRIPT`)

## Licence

GPL-3.0-or-later, as Jelly5. Jelly5 is by its authors at [02dnot/Jelly5](https://github.com/02dnot/Jelly5)
and builds on EVO Player and Nuvio PS5; see `THIRD_PARTY_NOTICES.md`.
