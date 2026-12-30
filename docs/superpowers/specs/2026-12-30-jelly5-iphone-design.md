# Jelly5 for iPhone: design (approved 2026-12-30)

**Intent.** The exact Jelly5 PS5 app on an iPhone, for the owner's Jellyfin server. Sideloaded as an unsigned .ipa.

**Decided by the owner.** Both layouts in one app, by how the phone is held: sideways = Jelly5's TV screen as it is; upright = same look, refitted for one hand.

**Goals.** Jelly5's own screens, look, languages, Jellyfin/Emby/Seerr clients. Tap, swipe, iPhone keyboard; a paired controller also works. Direct play of common files with tracks, subtitles, skip intro, trickplay, speed, next episode. Music in the background.

**Order.** 1: sign-in, browsing, playback, both layouts. 2: Live TV, watch together, music lock-screen, Seerr polish.

**Not in it.** PS VR2, HDMI bitstream, HDMI-CEC, PS5 upscaling and 120 Hz switches: PS5/TV hardware.

**Licence.** GPL-3.0-or-later, public source, upstream notices kept.

## Approaches
1. **Port the C++ and replace the PS5 layer (chosen).** Screens stay Jelly5's own code; one code base for both layouts.
2. Rewrite in SwiftUI: more native feel, but a look-alike, and every screen, 27 languages and three clients again.
3. A web page in a shell: cannot play most files directly.

## Shape
- `app/`: Jelly5's source (upstream `eae6182`), changed where a phone needs it.
- `port/`: what replaces the PS5. `gfx_port.cpp` (drawing) over `device.h` with `device_metal.mm` (iPhone) and `device_gl.cpp` (tests); `touch.*`; `player_port.cpp` (libmpv behind `nuvio_player.h`); `platform_*` (keyboard, HTTP, web socket, notices, files).
- `ios/`: UIKit host. Jelly5's main loop runs on its own thread, as on the PS5.
- `port/host/`: Linux harness: a pretend Jellyfin server, scripted touches, screenshots.
- Canvas: sideways 1080 units high, wider than 1920 (`gfx::margin_x`); upright `gfx::W` = 780 wide, height by the phone.
