/* Jelly5 for iPhone. SPDX-License-Identifier: GPL-3.0-or-later
 * The phone around the app: its window, fingers, keyboard, controller, sound and lock
 * screen (platform.h). Jelly5's own loop runs on a thread of its own. */
#import "Phone.h"
#include "app/remote.h"
#include "nuvio_input.h"
#include "platform.h"
#include "platform/ime.h"
#import <AVFoundation/AVFoundation.h>
#import <CoreText/CoreText.h>
#import <GameController/GameController.h>
#import <MediaPlayer/MediaPlayer.h>
#import <Metal/Metal.h>
#import <UIKit/UIKit.h>
#include <atomic>
#include <pthread.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

/* ---- layers -------------------------------------------------------------------------- */

/* The film's layer. Always as large as the view: MoltenVK sets it to 1x1 between pictures,
 * and mpv reads the size back from here. */
@interface FilmLayer : CAMetalLayer
@end
@implementation FilmLayer
- (void)setDrawableSize:(CGSize)s
{
    const CGSize b = self.bounds.size;
    const CGFloat k = self.contentsScale;
    [super setDrawableSize:b.width > 1 && b.height > 1 ? CGSizeMake(round(b.width * k), round(b.height * k)) : s];
}
@end
@interface FilmView : UIView
@end
@implementation FilmView
+ (Class)layerClass { return FilmLayer.class; }
@end
@interface AppView : UIView
@end
@implementation AppView
+ (Class)layerClass { return CAMetalLayer.class; }
@end

static CAMetalLayer *s_ui_layer;
static FilmLayer *s_film_layer;
CAMetalLayer *phone_ui_layer(void) { return s_ui_layer; }

/* ---- the keyboard's bar ---------------------------------------------------------------- */

@interface KeyBar : UIView <UITextFieldDelegate>
@property UILabel *title;
@property UITextField *field;
@property BOOL live;    /* search: what is typed goes straight to the app, which shows it */
@end
@implementation KeyBar
- (instancetype)init
{
    self = [super initWithFrame:CGRectZero];
    self.hidden = YES;
    UIVisualEffectView *back = [[UIVisualEffectView alloc] initWithEffect:[UIBlurEffect effectWithStyle:UIBlurEffectStyleSystemThickMaterialDark]];
    back.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    self.layer.cornerRadius = 22;
    self.clipsToBounds = YES;
    [self addSubview:back];
    _title = [UILabel new];
    _title.font = [UIFont systemFontOfSize:13 weight:UIFontWeightMedium];
    _title.textColor = [UIColor colorWithWhite:1 alpha:0.6];
    [self addSubview:_title];
    _field = [UITextField new];
    _field.font = [UIFont systemFontOfSize:19 weight:UIFontWeightSemibold];
    _field.textColor = UIColor.whiteColor;
    _field.tintColor = [UIColor colorWithRed:0 green:0.64 blue:0.86 alpha:1];
    _field.keyboardAppearance = UIKeyboardAppearanceDark;
    _field.clearButtonMode = UITextFieldViewModeWhileEditing;
    _field.delegate = self;
    [_field addTarget:self action:@selector(typed) forControlEvents:UIControlEventEditingChanged];
    [self addSubview:_field];
    return self;
}
- (void)layoutSubviews
{
    [super layoutSubviews];
    const CGRect b = self.bounds;
    self.subviews.firstObject.frame = b;
    _title.frame = CGRectMake(18, 10, b.size.width - 36, 18);
    _field.frame = CGRectMake(18, 28, b.size.width - 30, 36);
}
- (void)showKind:(int)kind title:(NSString *)t text:(NSString *)text
{
    const ime::Kind k = (ime::Kind)kind;
    _live = k == ime::Kind::Search;
    _title.text = t;
    _field.text = text;
    _field.secureTextEntry = k == ime::Kind::Password;
    _field.keyboardType = k == ime::Kind::Url ? UIKeyboardTypeURL : UIKeyboardTypeDefault;
    _field.autocorrectionType = k == ime::Kind::Search ? UITextAutocorrectionTypeDefault : UITextAutocorrectionTypeNo;
    _field.autocapitalizationType = UITextAutocapitalizationTypeNone;
    _field.textContentType = k == ime::Kind::Password ? UITextContentTypePassword : k == ime::Kind::Url ? UITextContentTypeURL
                             : k == ime::Kind::Text ? UITextContentTypeUsername : nil;
    _field.returnKeyType = _live ? UIReturnKeySearch : UIReturnKeyDone;
    self.hidden = NO;
    self.alpha = _live ? 0.01 : 1;   /* search shows its words in its own field */
    [_field reloadInputViews];
    [_field becomeFirstResponder];
}
- (void)close
{
    self.hidden = YES;
    [_field resignFirstResponder];
}
- (void)finish:(int)done
{
    if (self.hidden)
        return;
    port_keyboard_text((_field.text ?: @"").UTF8String, done);
    port_redraw();
    [self close];
}
- (void)typed
{
    if (_live)
        port_keyboard_text((_field.text ?: @"").UTF8String, 0), port_redraw();
}
- (BOOL)textFieldShouldReturn:(UITextField *)f
{
    [self finish:1];
    return NO;
}
- (void)textFieldDidEndEditing:(UITextField *)f { [self finish:_live ? 1 : 2]; }   /* the keyboard was put away */
@end

/* ---- the one screen ----------------------------------------------------------------------- */

@interface Screen : UIViewController
@property FilmView *film;
@property AppView *app;
@property KeyBar *bar;
@property UILabel *note;
@property CGFloat keyboard;   /* the height it covers */
@property (nonatomic) BOOL watching;
@property UITouch *finger;
@end
static __weak Screen *s_screen;

static void *app_thread(void *)
{
    pthread_setname_np("jelly5");
    jelly5_app_main();
    return nullptr;
}

@implementation Screen
- (void)viewDidLoad
{
    [super viewDidLoad];
    s_screen = self;
    self.view.backgroundColor = UIColor.blackColor;
    id<MTLDevice> gpu = MTLCreateSystemDefaultDevice();
    _film = [[FilmView alloc] initWithFrame:self.view.bounds];
    _film.hidden = YES;
    _film.userInteractionEnabled = NO;
    s_film_layer = (FilmLayer *)_film.layer;
    s_film_layer.device = gpu;
    s_film_layer.framebufferOnly = YES;
    s_film_layer.backgroundColor = UIColor.blackColor.CGColor;
    s_film_layer.wantsExtendedDynamicRangeContent = YES;
    _app = [[AppView alloc] initWithFrame:self.view.bounds];
    _app.userInteractionEnabled = NO;
    _app.opaque = NO;
    s_ui_layer = (CAMetalLayer *)_app.layer;
    s_ui_layer.device = gpu;
    s_ui_layer.opaque = NO;
    s_ui_layer.pixelFormat = MTLPixelFormatBGRA8Unorm;
    s_ui_layer.framebufferOnly = YES;
    CGColorSpaceRef rgb = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    s_ui_layer.colorspace = rgb;
    CGColorSpaceRelease(rgb);
    for (UIView *v in @[ _film, _app ])
        [self.view addSubview:v];
    _bar = [KeyBar new];
    [self.view addSubview:_bar];
    _note = [UILabel new];
    _note.font = [UIFont systemFontOfSize:15 weight:UIFontWeightSemibold];
    _note.textColor = UIColor.whiteColor;
    _note.backgroundColor = [UIColor colorWithWhite:0.13 alpha:0.96];
    _note.textAlignment = NSTextAlignmentCenter;
    _note.numberOfLines = 3;
    _note.layer.cornerRadius = 18;
    _note.clipsToBounds = YES;
    _note.alpha = 0;
    [self.view addSubview:_note];
    self.view.multipleTouchEnabled = NO;
    [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(keys:) name:UIKeyboardWillChangeFrameNotification object:nil];
}
- (void)viewDidLayoutSubviews
{
    [super viewDidLayoutSubviews];
    const CGRect b = self.view.bounds;
    const CGFloat k = self.view.window ? self.view.window.screen.scale : UIScreen.mainScreen.scale;
    for (UIView *v in @[ _film, _app ]) {
        v.contentScaleFactor = k;
        v.layer.contentsScale = k;
        v.frame = b;
    }
    s_film_layer.drawableSize = CGSizeZero;
    const UIEdgeInsets e = self.view.safeAreaInsets;
    port_resize((int)lround(b.size.width * k), (int)lround(b.size.height * k), (float)k, (float)(e.top * k), (float)(e.left * k),
                (float)(e.bottom * k), (float)(e.right * k));
    port_video_resized();
    port_redraw();
    [self placeBar];
    static bool started = false;
    if (!started && self.view.window) {
        started = true;
        pthread_attr_t a;
        pthread_attr_init(&a);
        pthread_attr_setstacksize(&a, 8u << 20);
        pthread_attr_set_qos_class_np(&a, QOS_CLASS_USER_INTERACTIVE, 0);
        pthread_t t;
        pthread_create(&t, &a, app_thread, nullptr);
        pthread_detach(t);
    }
}
- (void)viewSafeAreaInsetsDidChange
{
    [super viewSafeAreaInsetsDidChange];
    [self.view setNeedsLayout];
}
- (void)placeBar
{
    const CGRect b = self.view.bounds;
    const UIEdgeInsets e = self.view.safeAreaInsets;
    const CGFloat w = MIN(560, b.size.width - MAX(e.left, 12) - MAX(e.right, 12));
    _bar.frame = CGRectMake((b.size.width - w) / 2, b.size.height - _keyboard - 76 - 12, w, 76);
}
- (void)keys:(NSNotification *)n
{
    const CGRect f = [self.view convertRect:[n.userInfo[UIKeyboardFrameEndUserInfoKey] CGRectValue] fromView:nil];
    _keyboard = MAX(0, self.view.bounds.size.height - f.origin.y);
    [UIView animateWithDuration:[n.userInfo[UIKeyboardAnimationDurationUserInfoKey] doubleValue] animations:^{ [self placeBar]; }];
}
- (void)say:(NSString *)t
{
    _note.text = t;
    const CGRect b = self.view.bounds;
    const CGSize s = [_note sizeThatFits:CGSizeMake(b.size.width - 80, 200)];
    const CGFloat w = MIN(s.width + 36, b.size.width - 32);
    _note.frame = CGRectMake((b.size.width - w) / 2, self.view.safeAreaInsets.top + 10, w, s.height + 20);
    [self.view bringSubviewToFront:_note];
    [_note.layer removeAllAnimations];
    _note.alpha = 1;
    [UIView animateWithDuration:0.4 delay:3 options:0 animations:^{ self.note.alpha = 0; } completion:nil];
}
- (void)setWatching:(BOOL)on
{
    _watching = on;
    [self setNeedsStatusBarAppearanceUpdate];
    [self setNeedsUpdateOfHomeIndicatorAutoHidden];
    [self setNeedsUpdateOfScreenEdgesDeferringSystemGestures];
}
- (UIStatusBarStyle)preferredStatusBarStyle { return UIStatusBarStyleLightContent; }
- (BOOL)prefersStatusBarHidden { return _watching || self.view.bounds.size.width > self.view.bounds.size.height; }
- (BOOL)prefersHomeIndicatorAutoHidden { return _watching; }
- (UIRectEdge)preferredScreenEdgesDeferringSystemGestures { return _watching ? UIRectEdgeBottom : UIRectEdgeNone; }
- (UIInterfaceOrientationMask)supportedInterfaceOrientations { return UIInterfaceOrientationMaskAllButUpsideDown; }

/* One finger drives the app. */
- (void)send:(int)phase touch:(UITouch *)t
{
    const CGPoint p = [t locationInView:self.view];
    const CGFloat k = _app.contentScaleFactor;
    port_touch(phase, (float)(p.x * k), (float)(p.y * k));
    port_redraw();
}
- (void)touchesBegan:(NSSet<UITouch *> *)t withEvent:(UIEvent *)e
{
    if (_finger)
        return;
    _finger = t.anyObject;
    if (!_bar.hidden) {   /* beside the keyboard: put it away */
        [_bar finish:_bar.live ? 1 : 2];
        if (!_bar.live)
            return;
    }
    [self send:0 touch:_finger];
}
- (void)touchesMoved:(NSSet<UITouch *> *)t withEvent:(UIEvent *)e
{
    if (_finger && [t containsObject:_finger])
        [self send:1 touch:_finger];
}
- (void)touchesEnded:(NSSet<UITouch *> *)t withEvent:(UIEvent *)e
{
    if (_finger && [t containsObject:_finger])
        [self send:2 touch:_finger], _finger = nil;
}
- (void)touchesCancelled:(NSSet<UITouch *> *)t withEvent:(UIEvent *)e
{
    if (_finger && [t containsObject:_finger])
        [self send:3 touch:_finger], _finger = nil;
}
@end

/* ---- a paired controller ---------------------------------------------------------------------- */

static void press(uint32_t b, BOOL down)
{
    port_button(b, down);
    port_redraw();
}
static void watch_pad(GCController *c)
{
    GCExtendedGamepad *g = c.extendedGamepad;
    if (!g)
        return;
    auto on = [](GCControllerButtonInput *i, uint32_t b) {
        i.pressedChangedHandler = ^(GCControllerButtonInput *, float, BOOL down) { press(b, down); };
    };
    on(g.buttonA, NUVIO_BTN_CROSS), on(g.buttonB, NUVIO_BTN_CIRCLE), on(g.buttonX, NUVIO_BTN_SQUARE), on(g.buttonY, NUVIO_BTN_TRIANGLE);
    on(g.leftShoulder, NUVIO_BTN_L1), on(g.rightShoulder, NUVIO_BTN_R1), on(g.leftTrigger, NUVIO_BTN_L2), on(g.rightTrigger, NUVIO_BTN_R2);
    on(g.dpad.up, NUVIO_BTN_UP), on(g.dpad.down, NUVIO_BTN_DOWN), on(g.dpad.left, NUVIO_BTN_LEFT), on(g.dpad.right, NUVIO_BTN_RIGHT);
    on(g.buttonMenu, NUVIO_BTN_OPTIONS);
    if (g.leftThumbstickButton) on(g.leftThumbstickButton, NUVIO_BTN_L3);
    if (g.rightThumbstickButton) on(g.rightThumbstickButton, NUVIO_BTN_R3);
    if ([g isKindOfClass:GCDualSenseGamepad.class]) on(((GCDualSenseGamepad *)g).touchpadButton, NUVIO_BTN_TOUCHPAD);
    else if ([g isKindOfClass:GCDualShockGamepad.class]) on(((GCDualShockGamepad *)g).touchpadButton, NUVIO_BTN_TOUCHPAD);
    else if (g.buttonOptions) on(g.buttonOptions, NUVIO_BTN_TOUCHPAD);
    __block uint32_t tilted = 0;   /* the left stick steps like the arrows */
    g.leftThumbstick.valueChangedHandler = ^(GCControllerDirectionPad *, float x, float y) {
        uint32_t now = 0;
        const float lim = tilted ? 0.4f : 0.6f;
        if (fabsf(x) > fabsf(y)) now = x > lim ? NUVIO_BTN_RIGHT : x < -lim ? NUVIO_BTN_LEFT : 0;
        else now = y > lim ? NUVIO_BTN_UP : y < -lim ? NUVIO_BTN_DOWN : 0;
        if (now == tilted)
            return;
        if (tilted) press(tilted, NO);
        if (now) press(now, YES);
        tilted = now;
    };
}

/* ---- sound and the lock screen ------------------------------------------------------------------ */

static void order(remote::Command::Kind k, double at = 0)
{
    remote::Command c;
    c.kind = k;
    c.seek_ticks = (int64_t)(at * 1e7);
    remote::send(c);
    port_redraw();
}
static std::atomic<bool> s_playing{false};
static void setup_sound()
{
    MPRemoteCommandCenter *r = MPRemoteCommandCenter.sharedCommandCenter;
    auto on = [](MPRemoteCommand *c, remote::Command::Kind k) {
        [c addTargetWithHandler:^(MPRemoteCommandEvent *) { order(k); return MPRemoteCommandHandlerStatusSuccess; }];
    };
    on(r.playCommand, remote::Command::Unpause), on(r.pauseCommand, remote::Command::Pause);
    on(r.togglePlayPauseCommand, remote::Command::PlayPause), on(r.stopCommand, remote::Command::Stop);
    on(r.nextTrackCommand, remote::Command::Next), on(r.previousTrackCommand, remote::Command::Previous);
    [r.changePlaybackPositionCommand addTargetWithHandler:^(MPRemoteCommandEvent *e) {
      order(remote::Command::Seek, ((MPChangePlaybackPositionCommandEvent *)e).positionTime);
      return MPRemoteCommandHandlerStatusSuccess;
    }];
    NSNotificationCenter *n = NSNotificationCenter.defaultCenter;
    [n addObserverForName:AVAudioSessionInterruptionNotification object:nil queue:nil usingBlock:^(NSNotification *x) {
      if (!s_playing)
          return;
      static bool ours = false;   /* paused by the call, so played on after it */
      if ([x.userInfo[AVAudioSessionInterruptionTypeKey] intValue] == AVAudioSessionInterruptionTypeBegan) {
          ours = true;
          order(remote::Command::Pause);
      } else if (ours) {
          ours = false;
          if ([x.userInfo[AVAudioSessionInterruptionOptionKey] intValue] & AVAudioSessionInterruptionOptionShouldResume) {
              [AVAudioSession.sharedInstance setActive:YES error:nil];
              order(remote::Command::Unpause);
          }
      }
    }];
    [n addObserverForName:AVAudioSessionRouteChangeNotification object:nil queue:nil usingBlock:^(NSNotification *x) {
      if (s_playing && [x.userInfo[AVAudioSessionRouteChangeReasonKey] intValue] == AVAudioSessionRouteChangeReasonOldDeviceUnavailable)
          order(remote::Command::Pause);   /* the headphones came out */
    }];
}
static void sound_on()
{
    AVAudioSession *a = AVAudioSession.sharedInstance;
    NSError *e = nil;
    [a setCategory:AVAudioSessionCategoryPlayback mode:AVAudioSessionModeMoviePlayback options:0 error:&e];
    [a setSupportsMultichannelContent:YES error:nil];
    [a setActive:YES error:&e];
    if (e)
        NSLog(@"jelly5: sound: %@", e);
}

/* ---- platform.h ------------------------------------------------------------------------------------ */

static NSString *text(const char *t) { return t ? (@(t) ?: @"") : @""; }
extern "C" {
const char *port_assets_dir(void)
{
    static const std::string s = [NSBundle.mainBundle.bundlePath stringByAppendingPathComponent:@"assets"].UTF8String;
    return s.c_str();
}
void port_notify(const char *t)
{
    NSString *s = [text(t) componentsSeparatedByString:@"\n"].firstObject;   /* (the rest is for a log) */
    if ([s hasPrefix:@"Jelly5: "] && s.length > 9)
        s = [[s substringWithRange:NSMakeRange(8, 1)].uppercaseString stringByAppendingString:[s substringFromIndex:9]];
    dispatch_async(dispatch_get_main_queue(), ^{ [s_screen say:s]; });
}
void port_keyboard_show(int kind, const char *title, const char *initial)
{
    NSString *t = text(title), *i = text(initial);
    dispatch_async(dispatch_get_main_queue(), ^{ [s_screen.bar showKind:kind title:t text:i]; });
}
void port_open_url(const char *u)
{
    NSURL *l = [NSURL URLWithString:text(u)];
    if ([l.scheme isEqualToString:@"https"] || [l.scheme isEqualToString:@"http"])
        dispatch_async(dispatch_get_main_queue(), ^{ [UIApplication.sharedApplication openURL:l options:@{} completionHandler:nil]; });
}
void port_keyboard_hide(void) { dispatch_async(dispatch_get_main_queue(), ^{ [s_screen.bar close]; }); }
const char *port_language(void)
{
    static const std::string s = (NSLocale.preferredLanguages.firstObject ?: @"en-GB").UTF8String;
    return s.c_str();
}
const char *port_device_id(void)
{
    static const std::string s = [] {
        NSUserDefaults *d = NSUserDefaults.standardUserDefaults;
        NSString *v = [d stringForKey:@"device"];
        if (!v.length)
            [d setObject:(v = NSUUID.UUID.UUIDString) forKey:@"device"];
        return std::string(v.UTF8String);
    }();
    return s.c_str();
}
const char *port_device_name(void)
{
    static const std::string s = UIDevice.currentDevice.name.UTF8String;
    return s.c_str();
}
void port_player_active(int on, int video)
{
    if (on)
        sound_on();
    dispatch_async(dispatch_get_main_queue(), ^{
      UIApplication.sharedApplication.idleTimerDisabled = on && video;
      s_screen.film.hidden = !(on && video);
      s_screen.watching = on && video;
    });
}
void *port_video_layer(void)
{
    if (getenv("JELLY5_NO_PICTURE"))   /* a test machine without a graphics chip: the simulator's driver falls over */
        return nullptr;
    return (__bridge void *)s_film_layer;
}

void port_now_playing(const char *title, const char *artist, const char *cover, double pos, double dur, int paused)
{
    const bool any = pos >= 0;
    if (any && !s_playing.exchange(true))
        sound_on();
    if (!any)
        s_playing = false;
    NSString *t = text(title), *a = text(artist), *c = text(cover);
    dispatch_async(dispatch_get_main_queue(), ^{
      static NSString *shown = nil;
      static MPMediaItemArtwork *art = nil;
      MPNowPlayingInfoCenter *n = MPNowPlayingInfoCenter.defaultCenter;
      if (!any) {
          n.nowPlayingInfo = nil;
          return;
      }
      if (![shown isEqualToString:c]) {
          shown = c, art = nil;
          if (c.length)
              dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
                size_t len = 0;
                uint8_t *p = port_fetch(c.UTF8String, &len, 10, 16u << 20);
                UIImage *i = p ? [UIImage imageWithData:[NSData dataWithBytesNoCopy:p length:len freeWhenDone:YES]] : nil;
                if (i)
                    dispatch_async(dispatch_get_main_queue(), ^{
                      if ([shown isEqualToString:c])
                          art = [[MPMediaItemArtwork alloc] initWithBoundsSize:i.size requestHandler:^(CGSize) { return i; }];
                    });
              });
      }
      NSMutableDictionary *d = [@{MPMediaItemPropertyTitle : t, MPMediaItemPropertyArtist : a,
                                  MPNowPlayingInfoPropertyElapsedPlaybackTime : @(pos),
                                  MPNowPlayingInfoPropertyPlaybackRate : @(paused ? 0 : 1)} mutableCopy];
      if (dur > 0)
          d[MPMediaItemPropertyPlaybackDuration] = @(dur);
      if (art)
          d[MPMediaItemPropertyArtwork] = art;
      n.nowPlayingInfo = d;
    });
}

/* The phone's own font for a script Inter lacks, put together table by table: its files
 * are collections, some in a form FreeType cannot read. */
uint8_t *port_system_font(const char *script, int bold, size_t *size)
{
    @autoreleasepool {
        const std::string s = script;
        NSArray<NSString *> *names = s == "ja"   ? (bold ? @[ @"HiraginoSans-W6" ] : @[ @"HiraginoSans-W3" ])
                                     : s == "ko" ? (bold ? @[ @"AppleSDGothicNeo-Bold" ] : @[ @"AppleSDGothicNeo-Regular" ])
                                     : s == "th" ? (bold ? @[ @"Thonburi-Bold" ] : @[ @"Thonburi" ])
                                                 : (bold ? @[ @"PingFangSC-Semibold", @"HiraginoSans-W6" ] : @[ @"PingFangSC-Regular", @"HiraginoSans-W3" ]);
        for (NSString *name in names) {
            CTFontRef f = CTFontCreateWithName((__bridge CFStringRef)name, 24, NULL);
            NSString *got = CFBridgingRelease(CTFontCopyPostScriptName(f));
            NSArray *tags = CFBridgingRelease(CTFontCopyAvailableTables(f, kCTFontTableOptionNoOptions));
            const auto has = [&](uint32_t want) {
                for (CFIndex i = 0; i < (CFIndex)tags.count; i++)
                    if ((uint32_t)(uintptr_t)CFArrayGetValueAtIndex((__bridge CFArrayRef)tags, i) == want)
                        return true;
                return false;
            };
            if (![got isEqualToString:name] || !(has('glyf') || has('CFF ') || has('CFF2'))) {
                CFRelease(f);
                continue;
            }
            struct Table { uint32_t tag; NSData *data; };
            std::vector<Table> v;
            for (CFIndex i = 0; i < (CFIndex)tags.count; i++) {
                const uint32_t tag = (uint32_t)(uintptr_t)CFArrayGetValueAtIndex((__bridge CFArrayRef)tags, i);
                if (NSData *d = CFBridgingRelease(CTFontCopyTable(f, tag, kCTFontTableOptionNoOptions)))
                    v.push_back({tag, d});
            }
            CFRelease(f);
            size_t n = 12 + 16 * v.size();
            for (const Table &t : v)
                n += (t.data.length + 3) & ~(size_t)3;
            uint8_t *out = (uint8_t *)std::calloc(1, n);
            if (!out)
                return nullptr;
            const auto be = [&](size_t at, uint32_t x) { for (int i = 0; i < 4; i++) out[at + i] = (uint8_t)(x >> (24 - 8 * i)); };
            be(0, has('CFF ') || has('CFF2') ? 'OTTO' : 0x00010000);
            out[4] = (uint8_t)(v.size() >> 8), out[5] = (uint8_t)v.size();
            size_t at = 12 + 16 * v.size();
            for (size_t i = 0; i < v.size(); i++) {
                be(12 + 16 * i, v[i].tag), be(20 + 16 * i, (uint32_t)at), be(24 + 16 * i, (uint32_t)v[i].data.length);
                std::memcpy(out + at, v[i].data.bytes, v[i].data.length);
                at += (v[i].data.length + 3) & ~(size_t)3;
            }
            *size = n;
            return out;
        }
        return nullptr;
    }
}
}

/* ---- a script for the simulator (test/ios.sh): as port/host/host.cpp's ------------------------------- */
#if TARGET_OS_SIMULATOR
static void run_script(NSString *path)
{
    NSString *all = [NSString stringWithContentsOfFile:path encoding:NSUTF8StringEncoding error:nil];
    const auto nap = [](double s) { usleep((useconds_t)(s * 1e6)); };
    for (NSString *line in [all componentsSeparatedByString:@"\n"]) {
        NSArray<NSString *> *w = [line componentsSeparatedByString:@" "];
        NSString *c = w.firstObject;
        __block CGSize px = CGSizeZero;
        dispatch_sync(dispatch_get_main_queue(), ^{
          px = CGSizeMake(s_screen.view.bounds.size.width * s_screen.app.contentScaleFactor, s_screen.view.bounds.size.height * s_screen.app.contentScaleFactor);
        });
        const CGSize all_px = px;
        const auto n = [&](NSUInteger i) { return i < w.count ? w[i].doubleValue : 0.0; };
        const auto X = [&](NSUInteger i) { return (float)(n(i) * all_px.width); };
        const auto Y = [&](NSUInteger i) { return (float)(n(i) * all_px.height); };
        if ([c isEqualToString:@"wait"]) nap(n(1));
        else if ([c isEqualToString:@"tap"]) port_touch(0, X(1), Y(2)), nap(0.06), port_touch(2, X(1), Y(2)), nap(0.1);
        else if ([c isEqualToString:@"drag"]) {
            port_touch(0, X(1), Y(2));
            for (int i = 1; i <= 25; i++) nap(0.01), port_touch(1, X(1) + (X(3) - X(1)) * i / 25, Y(2) + (Y(4) - Y(2)) * i / 25);
            port_touch(2, X(3), Y(4));
        } else if ([c isEqualToString:@"text"]) {
            NSString *t = [line substringFromIndex:5];
            for (int i = 0; i < 100; i++) {
                __block BOOL up = NO;
                dispatch_sync(dispatch_get_main_queue(), ^{ up = !s_screen.bar.hidden; });
                if (up) break;
                nap(0.1);
            }
            nap(0.5);
            dispatch_sync(dispatch_get_main_queue(), ^{ s_screen.bar.field.text = t; });
        } else if ([c isEqualToString:@"enter"]) dispatch_sync(dispatch_get_main_queue(), ^{ [s_screen.bar finish:1]; });
        else if ([c isEqualToString:@"turn"]) {
            const BOOL side = [w[1] isEqualToString:@"sideways"];
            dispatch_sync(dispatch_get_main_queue(), ^{
              UIWindowSceneGeometryPreferencesIOS *g = [[UIWindowSceneGeometryPreferencesIOS alloc]
                  initWithInterfaceOrientations:side ? UIInterfaceOrientationMaskLandscapeRight : UIInterfaceOrientationMaskPortrait];
              [s_screen.view.window.windowScene requestGeometryUpdateWithPreferences:g errorHandler:^(NSError *e) { NSLog(@"turn: %@", e); }];
            });
        } else if ([c isEqualToString:@"shot"]) {   /* the test takes the picture, then deletes the file */
            NSString *f = [path stringByAppendingPathExtension:w[1]];
            [NSData.data writeToFile:f atomically:NO];
            for (int i = 0; i < 1200 && [NSFileManager.defaultManager fileExistsAtPath:f]; i++) nap(0.1);
        }
    }
    [NSData.data writeToFile:[path stringByAppendingPathExtension:@"done"] atomically:NO];
}
#endif

/* ---- start --------------------------------------------------------------------------------------------- */

@interface Delegate : UIResponder <UIApplicationDelegate, UIWindowSceneDelegate>
@property (strong, nonatomic) UIWindow *window;
@end
@implementation Delegate
- (BOOL)application:(UIApplication *)a didFinishLaunchingWithOptions:(NSDictionary *)o
{
    NSURL *dir = [NSFileManager.defaultManager URLForDirectory:NSApplicationSupportDirectory inDomain:NSUserDomainMask appropriateForURL:nil create:YES error:nil];
    chdir(dir.fileSystemRepresentation);   /* Jelly5 keeps its files in jelly5/ where it runs */
    mkdir("jelly5", 0700), mkdir("jelly5/img", 0700);
    [[dir URLByAppendingPathComponent:@"jelly5/img"] setResourceValue:@YES forKey:NSURLIsExcludedFromBackupKey error:nil];
    setup_sound();
    for (GCController *c in GCController.controllers)
        watch_pad(c);
    [NSNotificationCenter.defaultCenter addObserverForName:GCControllerDidConnectNotification object:nil queue:NSOperationQueue.mainQueue
                                                usingBlock:^(NSNotification *n) { watch_pad(n.object); }];
    return YES;
}
- (UISceneConfiguration *)application:(UIApplication *)a configurationForConnectingSceneSession:(UISceneSession *)s options:(UISceneConnectionOptions *)o
{
    UISceneConfiguration *c = [[UISceneConfiguration alloc] initWithName:nil sessionRole:s.role];
    c.delegateClass = Delegate.class;
    return c;
}
- (void)scene:(UIScene *)scene willConnectToSession:(UISceneSession *)s options:(UISceneConnectionOptions *)o
{
    self.window = [[UIWindow alloc] initWithWindowScene:(UIWindowScene *)scene];
    self.window.rootViewController = [Screen new];
    self.window.overrideUserInterfaceStyle = UIUserInterfaceStyleDark;
    [self.window makeKeyAndVisible];
#if TARGET_OS_SIMULATOR
    if (const char *f = getenv("JELLY5_SCRIPT")) {
        NSString *path = @(f);
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_DEFAULT, 0), ^{ run_script(path); });
    }
#endif
}
- (void)sceneDidEnterBackground:(UIScene *)s
{
    port_set_active(0);
    dev::wait_idle();   /* a frame half made here would end the app */
}
- (void)sceneWillEnterForeground:(UIScene *)s { port_set_active(1); }
@end

int main(int argc, char *argv[])
{
    @autoreleasepool {
        return UIApplicationMain(argc, argv, nil, NSStringFromClass(Delegate.class));
    }
}
