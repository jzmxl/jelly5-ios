# Jelly5 for iPhone Implementation Plan

> Executed natively in one session. Spec: `docs/superpowers/specs/2026-12-30-jelly5-iphone-design.md`

**Goal:** Jelly5's own code running on iPhone in both orientations.
**Architecture:** keep `app/src`, replace the PS5 layer in `port/`, host it from `ios/`.
**Tech:** C++17, Metal, libmpv (MPVKit GPL 1.1.1), UIKit, XcodeGen, GitHub Actions.

## Global constraints
- iOS 16+, unsigned .ipa, bundle id `uk.co.jzmxl.jelly5`.
- App code calls only `gfx.h`, `touch.h`, `nuvio_player.h`, `ime.h`, `jf_http.h`, `jf_ws.h`, `platform.h`.
- Nothing but the user's servers is contacted.

## Review focus
- Rotating during playback, with a sheet open, and on the sign-in page: same page, same place.
- Server gone or slow: the app never freezes on touch.
- App sent to the background mid-film and back: no GPU work in the background, playback paused, position kept.
- Files with no subtitles, no audio language, no duration.
- Long names and large text in upright width.

## Tasks
- [ ] 1 Drawing layer and Linux harness: sign-in and home screenshots from a pretend server.
- [ ] 2 Touch: `touch::zone`, `touch::scroll`, back swipe; scripted taps reach a film page.
- [ ] 3 Upright layout for nav, home, library, detail, search, sign-in, profiles, settings, item menu.
- [ ] 4 Player on libmpv: start, pause, seek, tracks, subtitles, end, next, progress reports; touch controls.
- [ ] 5 iOS host: Metal, keyboard, rotation, audio session, controller, HTTP, web socket.
- [ ] 6 Build workflow: .ipa, simulator run against the pretend server, screenshots, release.
