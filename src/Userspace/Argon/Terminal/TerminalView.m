/*
 * TerminalView.m - a cell grid over libvterm, fed by a pseudo-terminal.
 *
 * Copyright (c) 2026 The PureDarwin Project
 *
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */

#import "TerminalView.h"
#include <CoreText/CoreText.h>
#include <utmpx.h>
#include <sys/time.h>

#include <errno.h>
#include <pwd.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>
#include <util.h>

#define SCROLLBACK_LINES 5000
#define DEFAULT_FONT_SIZE 13.0
// a synchronized frame longer than this is shown as it comes
#define HELD_BYTES_MAX (2 * 1024 * 1024)

extern char **environ;

// what a run of cells shares, cells with equal styles draw in one go
typedef struct {
    uint8_t fg[3], bg[3];
    uint8_t bold, italic, underline, strike; // underline is libvterm's none, single, double or curly
} CellStyle;

static VTermColor defaultFg, defaultBg;

static NSColor *colorFromRGB(const uint8_t rgb[3])
{
    return [NSColor colorWithCalibratedRed:rgb[0] / 255.0 green:rgb[1] / 255.0
                                      blue:rgb[2] / 255.0 alpha:1.0];
}

@interface TerminalView (Callbacks)
- (void)damageRect:(VTermRect)rect;
- (void)moveCursorTo:(VTermPos)pos from:(VTermPos)old visible:(BOOL)visible;
- (void)setTermProp:(VTermProp)prop value:(VTermValue *)value;
- (void)pushLine:(const VTermScreenCell *)cells cols:(int)cols;
- (BOOL)popLine:(VTermScreenCell *)cells cols:(int)cols;
- (void)clearScrollback;
- (void)ringBell;
- (void)writeToChild:(const char *)bytes length:(size_t)length;
- (int)osc:(int)command fragment:(VTermStringFragment)frag;
- (int)csi:(const char *)leader args:(const long *)args count:(int)count intermediates:(const char *)intermed
   command:(char)command;
@end

static int onDamage(VTermRect rect, void *user)
{
    [(TerminalView *)user damageRect:rect];
    return 1;
}

static int onMoveCursor(VTermPos pos, VTermPos oldpos, int visible, void *user)
{
    [(TerminalView *)user moveCursorTo:pos from:oldpos visible:visible];
    return 1;
}

static int onSetTermProp(VTermProp prop, VTermValue *val, void *user)
{
    [(TerminalView *)user setTermProp:prop value:val];
    return 1;
}

static int onBell(void *user)
{
    [(TerminalView *)user ringBell];
    return 1;
}

static int onPushLine(int cols, const VTermScreenCell *cells, void *user)
{
    [(TerminalView *)user pushLine:cells cols:cols];
    return 1;
}

static int onPopLine(int cols, VTermScreenCell *cells, void *user)
{
    return [(TerminalView *)user popLine:cells cols:cols];
}

static int onClearScrollback(void *user)
{
    [(TerminalView *)user clearScrollback];
    return 1;
}

static void onOutput(const char *s, size_t len, void *user)
{
    [(TerminalView *)user writeToChild:s length:len];
}

static const VTermScreenCallbacks screenCallbacks = {
    .damage = onDamage,
    .movecursor = onMoveCursor,
    .settermprop = onSetTermProp,
    .bell = onBell,
    .sb_pushline = onPushLine,
    .sb_popline = onPopLine,
    .sb_clear = onClearScrollback,
};

static int onOSC(int command, VTermStringFragment frag, void *user)
{
    return [(TerminalView *)user osc:command fragment:frag];
}

// bytes in the UTF-8 character that starts with c, 1 for ASCII and for what starts none
static int utf8Length(unsigned char c)
{
    return c >= 0xf0 && c < 0xf8 ? 4 : c >= 0xe0 && c < 0xf0 ? 3 : c >= 0xc0 && c < 0xe0 ? 2 : 1;
}

static int onCSI(const char *leader, const long args[], int argcount, const char *intermed, char command, void *user)
{
    return [(TerminalView *)user csi:leader args:args count:argcount intermediates:intermed command:command];
}

// what libvterm leaves to its user: colour queries and window reports
static const VTermStateFallbacks fallbacks = {
    .osc = onOSC,
    .csi = onCSI,
};

static VTermModifier modifiersForEvent(NSEvent *event)
{
    NSUInteger flags = [event modifierFlags];
    VTermModifier mod = VTERM_MOD_NONE;

    if (flags & NSShiftKeyMask)
        mod |= VTERM_MOD_SHIFT;
    if (flags & NSControlKeyMask)
        mod |= VTERM_MOD_CTRL;
    if (flags & NSAlternateKeyMask)
        mod |= VTERM_MOD_ALT;
    return mod;
}

// the wheel over the scroll bar scrolls the terminal as it does anywhere else in the view
@interface TerminalScroller : NSScroller
@end

@implementation TerminalScroller

- (void)scrollWheel:(NSEvent *)event
{
    [[self superview] scrollWheel:event];
}

@end

@implementation TerminalView

// regular, bold, italic and bold italic faces of the fixed-pitch font, and the cell they fill
- (void)useFontSize:(CGFloat)size
{
    NSFontManager *manager = [NSFontManager sharedFontManager];
    NSFont *font = [NSFont userFixedPitchFontOfSize:size];
    NSFont *faces[4];

    faces[0] = font;
    faces[1] = [manager convertFont:font toHaveTrait:NSBoldFontMask];
    faces[2] = [manager convertFont:font toHaveTrait:NSItalicFontMask];
    faces[3] = [manager convertFont:faces[1] toHaveTrait:NSItalicFontMask];
    for (int i = 0; i < 4; i++) {
        [faces[i] retain];
        [_fonts[i] release];
        _fonts[i] = faces[i] != nil ? faces[i] : [font retain];
    }
    _fontSize = size;

    // ten glyphs average out any rounding in a single advance
    NSDictionary *attrs = [NSDictionary dictionaryWithObject:font forKey:NSFontAttributeName];
    _cellWidth = [@"MMMMMMMMMM" sizeWithAttributes:attrs].width / 10.0;
    _ascent = ceil([font ascender]);
    _cellHeight = _ascent + ceil(-[font descender]) + 1.0;
    // the text system puts a font's line gap above the text, so a string drawn at a point has its
    // baseline the line height less the descent below it, not the ascender, and is raised to the cell's
    NSLayoutManager *layout = [[NSLayoutManager alloc] init];
    CGFloat baseline = ceil([layout defaultLineHeightForFont:font]) - round(-[font descender]);
    _textRaise = baseline > _ascent ? baseline - _ascent : 0;

    // string drawing does not fall back to other fonts, so cells the face has no glyph for go to one that has
    if (_covered != NULL)
        CFRelease(_covered);
    _covered = CTFontCreateWithName((CFStringRef)[font fontName], size, NULL);
    // the last one, Nerd Font's icons, only for private-use characters
    static NSString *const fallbackNames[4][2] = {
        { @"DejaVu Sans Mono", @"DejaVuSansMono" },
        { @"DejaVu Sans", @"DejaVuSans" },
        { @"Noto Emoji", @"NotoEmoji" },
        { @"Symbols Nerd Font Mono", @"SymbolsNFM" },
    };
    for (int i = 0; i < 4; i++) {
        NSFont *fallback = [NSFont fontWithName:fallbackNames[i][0] size:size];
        if (fallback == nil)
            fallback = [NSFont fontWithName:fallbackNames[i][1] size:size];
        [fallback retain];
        [_fallbacks[i] release];
        if (_fallbackCovered[i] != NULL)
            CFRelease(_fallbackCovered[i]);
        _fallbacks[i] = fallback;
        _fallbackCovered[i] = fallback != nil ? CTFontCreateWithName((CFStringRef)[fallback fontName], size, NULL) : NULL;
        if (fallback != nil) {
            // the stand-in's baseline sits on the regular face's
            CGFloat b = ceil([layout defaultLineHeightForFont:fallback]) - round(-[fallback descender]);
            _fallbackRaise[i] = b - _ascent;
        }
    }
    [layout release];
}

- (instancetype)initWithRows:(int)rows cols:(int)cols
{
    [self useFontSize:DEFAULT_FONT_SIZE];

    // a bar that stays: an overlay one only shows while something scrolls, and a touchpad that cannot
    // send scroll events would never bring it up
    CGFloat scrollerWidth = [NSScroller scrollerWidthForControlSize:NSRegularControlSize
                                                      scrollerStyle:NSScrollerStyleLegacy];
    self = [super initWithFrame:NSMakeRect(0, 0, ceil(cols * _cellWidth) + scrollerWidth, rows * _cellHeight)];
    if (self == nil)
        return nil;

    _scrollerWidth = scrollerWidth;
    NSRect bounds = [self bounds];
    _scroller = [[TerminalScroller alloc] initWithFrame:NSMakeRect(NSMaxX(bounds) - scrollerWidth, 0,
                                                            scrollerWidth, NSHeight(bounds))];
    [_scroller setScrollerStyle:NSScrollerStyleLegacy];
    [_scroller setAutoresizingMask:NSViewMinXMargin | NSViewHeightSizable];
    [_scroller setTarget:self];
    [_scroller setAction:@selector(scrollerMoved:)];
    [_scroller setEnabled:NO];
    [self addSubview:_scroller];

    _rows = rows;
    _cols = cols;
    _master = -1;
    _cursorVisible = YES;
    _cursorShape = VTERM_PROP_CURSORSHAPE_BLOCK;
    _title = [[NSMutableData alloc] init];
    _osc = [[NSMutableData alloc] init];
    _held = [[NSMutableData alloc] init];

    _vt = vterm_new(rows, cols);
    vterm_set_utf8(_vt, 1);
    vterm_output_set_callback(_vt, onOutput, self);

    vterm_color_rgb(&defaultFg, 0xd8, 0xd8, 0xd8);
    vterm_color_rgb(&defaultBg, 0x1d, 0x1f, 0x21);

    // the 16 ANSI colours, with blues light enough to read on the dark background
    static const uint32_t ansi[16] = {
        0x000000, 0xcd3131, 0x0dbc79, 0xe5e510, 0x2472c8, 0xbc3fbc, 0x11a8cd, 0xe5e5e5,
        0x666666, 0xf14c4c, 0x23d18b, 0xf5f543, 0x3b8eea, 0xd670d6, 0x29b8db, 0xffffff,
    };
    VTermState *state = vterm_obtain_state(_vt);
    for (int i = 0; i < 16; i++) {
        VTermColor color;
        vterm_color_rgb(&color, ansi[i] >> 16, (ansi[i] >> 8) & 0xff, ansi[i] & 0xff);
        vterm_state_set_palette_color(state, i, &color);
    }
    // bold text in the first eight colours uses their bright forms, as Terminal does by default
    vterm_state_set_bold_highbright(state, 1);

    _screen = vterm_obtain_screen(_vt);
    vterm_screen_set_callbacks(_screen, &screenCallbacks, self);
    vterm_screen_set_unrecognised_fallbacks(_screen, &fallbacks, self);
    vterm_screen_set_default_colors(_screen, &defaultFg, &defaultBg);
    vterm_screen_set_damage_merge(_screen, VTERM_DAMAGE_ROW);
    vterm_screen_enable_altscreen(_screen, 1);
    vterm_screen_enable_reflow(_screen, true);
    vterm_screen_reset(_screen, 1);

    defaultFg.type |= VTERM_COLOR_DEFAULT_FG;
    defaultBg.type |= VTERM_COLOR_DEFAULT_BG;

    _sbCapacity = SCROLLBACK_LINES;
    _sbLines = calloc(_sbCapacity, sizeof(*_sbLines));
    _sbCols = calloc(_sbCapacity, sizeof(*_sbCols));
    _sbWraps = calloc(_sbCapacity, sizeof(*_sbWraps));

    [self setAutoresizingMask:NSViewWidthSizable | NSViewHeightSizable];
    return self;
}

- (void)dealloc
{
    [[NSNotificationCenter defaultCenter] removeObserver:self];
    if (_readSource != NULL) {
        dispatch_source_cancel(_readSource);
        dispatch_release(_readSource);
    }
    if (_master >= 0)
        close(_master);

    [self clearScrollback];
    free(_sbLines);
    free(_sbCols);
    free(_sbWraps);
    vterm_free(_vt);
    for (int i = 0; i < 4; i++)
        [_fonts[i] release];
    if (_covered != NULL)
        CFRelease(_covered);
    for (int i = 0; i < 4; i++) {
        [_fallbacks[i] release];
        if (_fallbackCovered[i] != NULL)
            CFRelease(_fallbackCovered[i]);
    }
    [_scroller release];
    [_title release];
    [_osc release];
    [_held release];
    [_titleString release];
    [super dealloc];
}

- (NSSize)sizeForRows:(int)rows cols:(int)cols
{
    return NSMakeSize(ceil(cols * _cellWidth) + _scrollerWidth, rows * _cellHeight);
}

- (BOOL)isFlipped
{
    return YES;
}

- (BOOL)isOpaque
{
    return YES;
}

- (BOOL)acceptsFirstResponder
{
    return YES;
}

- (void)viewDidMoveToWindow
{
    NSNotificationCenter *center = [NSNotificationCenter defaultCenter];

    [center removeObserver:self];
    if ([self window] == nil)
        return;

    // the cursor is drawn hollow while the window is not key
    [center addObserver:self selector:@selector(keyStateChanged:)
                   name:NSWindowDidBecomeKeyNotification object:[self window]];
    [center addObserver:self selector:@selector(keyStateChanged:)
                   name:NSWindowDidResignKeyNotification object:[self window]];
}

- (void)keyStateChanged:(NSNotification *)note
{
    // a program that set mode 1004 hears CSI I and CSI O as the window gains and loses the keyboard
    VTermState *state = vterm_obtain_state(_vt);
    if ([[note name] isEqualToString:NSWindowDidBecomeKeyNotification])
        vterm_state_focus_in(state);
    else
        vterm_state_focus_out(state);
    [self setNeedsDisplay:YES];
}

// an I-beam over text, an arrow while the program takes the mouse
- (void)resetCursorRects
{
    NSCursor *cursor = _mouseMode != VTERM_PROP_MOUSE_NONE ? [NSCursor arrowCursor] : [NSCursor IBeamCursor];

    NSRect text = [self visibleRect];

    text.size.width = MAX(0, NSWidth(text) - _scrollerWidth);
    [self addCursorRect:text cursor:cursor];
}

// the child process

- (BOOL)startShell
{
    struct winsize ws = { (unsigned short)_rows, (unsigned short)_cols,
                          (unsigned short)(_cols * _cellWidth), (unsigned short)(_rows * _cellHeight) };
    int master, slave;

    if (openpty(&master, &slave, NULL, NULL, &ws) < 0) {
        NSLog(@"Terminal: openpty: %s", strerror(errno));
        return NO;
    }
    const char *tty = ttyname(slave);
    strlcpy(_line, tty != NULL && strncmp(tty, "/dev/", 5) == 0 ? tty + 5 : "ttys000", sizeof(_line));
    // read before this session is written, or the last login would be this one
    [self showLastLogin];

    struct passwd *pw = getpwuid(getuid());
    const char *shell = getenv("SHELL");
    if (shell == NULL || *shell == '\0')
        shell = (pw != NULL && pw->pw_shell != NULL && *pw->pw_shell) ? pw->pw_shell : "/bin/zsh";
    const char *home = getenv("HOME");
    if (home == NULL && pw != NULL)
        home = pw->pw_dir;

    // a leading dash makes it a login shell
    const char *base = strrchr(shell, '/');
    char arg0[256];
    snprintf(arg0, sizeof(arg0), "-%s", base != NULL ? base + 1 : shell);

    // everything the child needs is built here: after fork only exec-safe calls remain
    static const char *overrides[] = {
        "TERM=xterm-256color", "COLORTERM=truecolor", "TERM_PROGRAM=Terminal",
    };
    int count = 0;
    while (environ[count] != NULL)
        count++;

    const int extra = sizeof(overrides) / sizeof(overrides[0]);
    char **envp = calloc(count + extra + 3, sizeof(char *));
    int n = 0;
    for (int i = 0; i < count; i++) {
        if (strncmp(environ[i], "TERM=", 5) == 0 || strncmp(environ[i], "COLORTERM=", 10) == 0 ||
            strncmp(environ[i], "TERM_PROGRAM=", 13) == 0 || strncmp(environ[i], "SHELL=", 6) == 0)
            continue;
        envp[n++] = environ[i];
    }
    for (int i = 0; i < extra; i++)
        envp[n++] = (char *)overrides[i];

    char shellVar[1024];
    snprintf(shellVar, sizeof(shellVar), "SHELL=%s", shell);
    envp[n++] = shellVar;
    if (getenv("HOME") == NULL && home != NULL) {
        static char homeVar[1024];
        snprintf(homeVar, sizeof(homeVar), "HOME=%s", home);
        envp[n++] = homeVar;
    }

    pid_t pid = fork();
    if (pid < 0) {
        NSLog(@"Terminal: fork: %s", strerror(errno));
        free(envp);
        close(master);
        close(slave);
        return NO;
    }

    if (pid == 0) {
        close(master);
        if (login_tty(slave) < 0)
            _exit(126);
        // the shell gets the tty and nothing else of Terminal: its GPU and Wayland descriptors
        // otherwise filled every command's open file limit
        for (int fd = getdtablesize() - 1; fd > 2; fd--)
            close(fd);

        // the shell starts with every signal at its default, whatever this process inherited
        for (int sig = 1; sig < NSIG; sig++) {
            if (sig != SIGKILL && sig != SIGSTOP)
                signal(sig, SIG_DFL);
        }
        sigset_t none;
        sigemptyset(&none);
        sigprocmask(SIG_SETMASK, &none, NULL);

        if (home != NULL)
            chdir(home);
        char *argv[] = { arg0, NULL };
        execve(shell, argv, envp);
        _exit(127);
    }

    free(envp);
    close(slave);
    _master = master;
    _child = pid;
    [self recordLoginForPid:pid];

    // the main queue is drained by the AppKit event loop, so output lands on the main thread
    _readSource = dispatch_source_create(DISPATCH_SOURCE_TYPE_READ, master, 0,
                                         dispatch_get_main_queue());
    dispatch_source_set_event_handler(_readSource, ^{
        [self readFromChild];
    });
    dispatch_resume(_readSource);
    return YES;
}

- (void)readFromChild
{
    char buf[65536];
    ssize_t n = read(_master, buf, sizeof(buf));

    if (n < 0 && (errno == EINTR || errno == EAGAIN))
        return;
    if (n <= 0) {
        [self childExited];
        return;
    }

    [self receiveBytes:buf length:n];
    vterm_screen_flush_damage(_screen);
    [self updateScroller];
}

// libvterm loses a UTF-8 character split between two writes when ASCII comes before it: the halves go to
// two decoders and show as U+FFFD, so an unfinished one waits for its other bytes
- (void)writeToScreen:(const char *)bytes length:(size_t)length
{
    NSMutableData *joined = nil;

    if (length == 0)
        return;
    if (_partialLength > 0) {
        joined = [[NSMutableData alloc] initWithBytes:_partial length:_partialLength];
        [joined appendBytes:bytes length:length];
        bytes = [joined bytes];
        length = [joined length];
        _partialLength = 0;
    }
    for (size_t back = 1; back <= 3 && back <= length; back++) {
        unsigned char c = bytes[length - back];
        if ((c & 0xc0) == 0x80)
            continue;
        if (utf8Length(c) > (int)back) {
            memcpy(_partial, bytes + length - back, back);
            _partialLength = back;
            length -= back;
        }
        break;
    }
    if (length > 0)
        vterm_input_write(_vt, bytes, length);
    [joined release];
}

// mode 2026, which libvterm does not know: the bytes between CSI ? 2026 h and l are held until the end or a
// timeout, so a scroll or focus change meanwhile still draws the last whole frame
- (void)receiveBytes:(const char *)buf length:(ssize_t)n
{
    static const char prefix[] = "\033[?2026";
    const int plen = sizeof(prefix) - 1;
    ssize_t start = 0;

    for (ssize_t i = 0; i < n; i++) {
        char c = buf[i];
        if (_syncMatch < plen) {
            _syncMatch = c == prefix[_syncMatch] ? _syncMatch + 1 : (c == prefix[0] ? 1 : 0);
            continue;
        }
        _syncMatch = c == prefix[0] ? 1 : 0;
        if (c == 'h' && !_synchronized) {
            [self writeToScreen:buf + start length:i + 1 - start];
            start = i + 1;
            [self beginSynchronizedOutput];
        } else if (c == 'l' && _synchronized) {
            [_held appendBytes:buf + start length:i + 1 - start];
            start = i + 1;
            [self endSynchronizedOutput];
        }
    }

    if (!_synchronized) {
        [self writeToScreen:buf + start length:n - start];
        return;
    }
    [_held appendBytes:buf + start length:n - start];
    if ([_held length] > HELD_BYTES_MAX)
        [self endSynchronizedOutput];
}

- (void)beginSynchronizedOutput
{
    _synchronized = YES;
    unsigned generation = ++_syncGeneration;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 150 * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{
        if (!_synchronized || _syncGeneration != generation)
            return;
        [self endSynchronizedOutput];
        vterm_screen_flush_damage(_screen);
        [self updateScroller];
    });
}

- (void)endSynchronizedOutput
{
    _synchronized = NO;
    [self writeToScreen:[_held bytes] length:[_held length]];
    [_held setLength:0];
}

// OSC 4, 10, 11 and 12 with a question mark ask for a colour, programs pick a light or dark theme by them
- (int)osc:(int)command fragment:(VTermStringFragment)frag
{
    if (command != 4 && command != 10 && command != 11 && command != 12)
        return 0;
    if (frag.initial)
        [_osc setLength:0];
    [_osc appendBytes:frag.str length:frag.len];
    if (!frag.final)
        return 1;

    NSString *text = [[[NSString alloc] initWithData:_osc encoding:NSUTF8StringEncoding] autorelease];
    VTermState *state = vterm_obtain_state(_vt);
    VTermColor color;
    char reply[96];
    int len;

    if (command == 4) {
        NSArray *parts = [text componentsSeparatedByString:@";"];
        // pairs of index and spec, only queries are answered, setting the palette stays unsupported
        for (NSUInteger i = 0; i + 1 < [parts count]; i += 2) {
            if (![[parts objectAtIndex:i + 1] isEqualToString:@"?"])
                continue;
            int index = [[parts objectAtIndex:i] intValue];
            if (index < 0 || index > 255)
                continue;
            vterm_state_get_palette_color(state, index, &color);
            vterm_screen_convert_color_to_rgb(_screen, &color);
            len = snprintf(reply, sizeof(reply), "\033]4;%d;rgb:%02x%02x/%02x%02x/%02x%02x\033\\", index,
                           color.rgb.red, color.rgb.red, color.rgb.green, color.rgb.green, color.rgb.blue, color.rgb.blue);
            [self writeToChild:reply length:len];
        }
        return 1;
    }
    if (![text isEqualToString:@"?"])
        return 1;
    color = command == 11 ? defaultBg : defaultFg;
    len = snprintf(reply, sizeof(reply), "\033]%d;rgb:%02x%02x/%02x%02x/%02x%02x\033\\", command,
                   color.rgb.red, color.rgb.red, color.rgb.green, color.rgb.green, color.rgb.blue, color.rgb.blue);
    [self writeToChild:reply length:len];
    return 1;
}

// CSI 14 t, 16 t and 18 t report the text area in pixels, a cell in pixels and the text area in cells
- (int)csi:(const char *)leader args:(const long *)args count:(int)count intermediates:(const char *)intermed
   command:(char)command
{
    if (command != 't' || leader != NULL || intermed != NULL || count < 1)
        return 0;

    char reply[64];
    int len;
    switch (CSI_ARG(args[0])) {
    case 14:
        len = snprintf(reply, sizeof(reply), "\033[4;%d;%dt", (int)(_rows * _cellHeight), (int)(_cols * _cellWidth));
        break;
    case 16:
        len = snprintf(reply, sizeof(reply), "\033[6;%d;%dt", (int)_cellHeight, (int)round(_cellWidth));
        break;
    case 18:
        len = snprintf(reply, sizeof(reply), "\033[8;%d;%dt", _rows, _cols);
        break;
    default:
        return 0;
    }
    [self writeToChild:reply length:len];
    return 1;
}

- (void)childExited
{
    int status;

    if (_synchronized)
        [self endSynchronizedOutput];
    dispatch_source_cancel(_readSource);
    waitpid(_child, &status, 0);
    [self recordLogout];
    if (_delegate != nil)
        [_delegate terminalViewDidExit:self];
    else
        [NSApp terminate:self];
}

- (void)hangUp
{
    if (_child > 0)
        kill(_child, SIGHUP);
    if (_readSource != NULL)
        dispatch_source_cancel(_readSource);
    [self recordLogout];
}

- (void)setDelegate:(id<TerminalViewDelegate>)delegate
{
    _delegate = delegate;
}

- (NSString *)title
{
    return _titleString;
}

// a utmpx record like login(1) writes, which also files the session as this user's last login
- (void)recordLoginForPid:(pid_t)pid
{
    struct utmpx ux;
    const char *user = getpwuid(getuid()) != NULL ? getpwuid(getuid())->pw_name : "root";

    memset(&ux, 0, sizeof(ux));
    strlcpy(ux.ut_user, user, sizeof(ux.ut_user));
    strlcpy(ux.ut_line, _line, sizeof(ux.ut_line));
    // the id is the tty's last four characters, s000 for ttys000, as Darwin's login uses
    strncpy(ux.ut_id, strlen(_line) > 4 ? _line + strlen(_line) - 4 : _line, sizeof(ux.ut_id));
    ux.ut_pid = pid;
    ux.ut_type = USER_PROCESS;
    gettimeofday(&ux.ut_tv, NULL);
    setutxent();
    pututxline(&ux);
    endutxent();
    _loggedIn = YES;
}

- (void)recordLogout
{
    struct utmpx ux;

    if (!_loggedIn)
        return;
    _loggedIn = NO;
    memset(&ux, 0, sizeof(ux));
    // the user stays on the dead record, so the session still counts as a past login
    if (getpwuid(getuid()) != NULL)
        strlcpy(ux.ut_user, getpwuid(getuid())->pw_name, sizeof(ux.ut_user));
    strlcpy(ux.ut_line, _line, sizeof(ux.ut_line));
    strncpy(ux.ut_id, strlen(_line) > 4 ? _line + strlen(_line) - 4 : _line, sizeof(ux.ut_id));
    ux.ut_pid = _child;
    ux.ut_type = DEAD_PROCESS;
    gettimeofday(&ux.ut_tv, NULL);
    setutxent();
    pututxline(&ux);
    endutxent();
}

// macOS's login prints the previous login before the shell starts, in ctime's style without the year
- (void)showLastLogin
{
    struct passwd *pw = getpwuid(getuid());
    struct lastlogx last;
    char when[64], text[160];
    time_t t;
    int n;

    if (pw == NULL)
        return;
    memset(&last, 0, sizeof(last));
    // the ASL store keeps lastlog on macOS, utmpx still has this boot's sessions when it doesn't
    if (getlastlogxbyname(pw->pw_name, &last) == NULL || last.ll_tv.tv_sec == 0) {
        struct utmpx *u;

        memset(&last, 0, sizeof(last));
        setutxent();
        while ((u = getutxent()) != NULL) {
            if ((u->ut_type == USER_PROCESS || u->ut_type == DEAD_PROCESS) &&
                strncmp(u->ut_user, pw->pw_name, sizeof(u->ut_user)) == 0 && u->ut_tv.tv_sec > last.ll_tv.tv_sec) {
                last.ll_tv = u->ut_tv;
                strlcpy(last.ll_line, u->ut_line, sizeof(last.ll_line));
            }
        }
        endutxent();
        if (last.ll_tv.tv_sec == 0)
            return;
    }
    t = last.ll_tv.tv_sec;
    strftime(when, sizeof(when), "%a %b %e %H:%M:%S", localtime(&t));
    n = snprintf(text, sizeof(text), "\033[90mLast login: %s on %s\033[0m\r\n", when, last.ll_line[0] ? last.ll_line : "console");
    vterm_input_write(_vt, text, MIN(n, (int)sizeof(text) - 1));
    vterm_screen_flush_damage(_screen);
}

- (void)writeToChild:(const char *)bytes length:(size_t)length
{
    while (length > 0 && _master >= 0) {
        ssize_t n = write(_master, bytes, length);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            return;

        bytes += n;
        length -= n;
    }
}

// libvterm callbacks

- (NSRect)rectForRow:(int)row col:(int)col rows:(int)rows cols:(int)cols
{
    CGFloat x0 = floor(col * _cellWidth), x1 = floor((col + cols) * _cellWidth);
    return NSMakeRect(x0, row * _cellHeight, x1 - x0, rows * _cellHeight);
}

// scrolled back, the screen's rows sit lower in the view or below its end, where nothing needs drawing
- (void)invalidateRow:(int)row col:(int)col rows:(int)rows cols:(int)cols
{
    int first = row + _scrollOffset, last = MIN(first + rows, _rows);

    if (first < last)
        [self setNeedsDisplayInRect:[self rectForRow:first col:col rows:last - first cols:cols]];
}

- (void)damageRect:(VTermRect)rect
{
    [self invalidateRow:rect.start_row col:rect.start_col rows:rect.end_row - rect.start_row
                   cols:rect.end_col - rect.start_col + 1];
}

- (void)moveCursorTo:(VTermPos)pos from:(VTermPos)old visible:(BOOL)visible
{
    [self invalidateRow:old.row col:old.col rows:1 cols:2];
    [self invalidateRow:pos.row col:pos.col rows:1 cols:2];
    _cursor = pos;
}

- (void)setTermProp:(VTermProp)prop value:(VTermValue *)value
{
    switch (prop) {
    case VTERM_PROP_CURSORVISIBLE:
        _cursorVisible = value->boolean;
        [self invalidateRow:_cursor.row col:_cursor.col rows:1 cols:2];
        break;

    case VTERM_PROP_CURSORSHAPE:
        _cursorShape = value->number;
        [self invalidateRow:_cursor.row col:_cursor.col rows:1 cols:2];
        break;

    case VTERM_PROP_ALTSCREEN:
        _altScreen = value->boolean;
        [self updateScroller];
        break;

    case VTERM_PROP_MOUSE:
        _mouseMode = value->number;
        [[self window] invalidateCursorRectsForView:self];
        break;

    case VTERM_PROP_TITLE:
        if (value->string.initial)
            [_title setLength:0];
        [_title appendBytes:value->string.str length:value->string.len];
        if (value->string.final) {
            NSString *title = [[NSString alloc] initWithData:_title encoding:NSUTF8StringEncoding];
            if (title != nil) {
                [_titleString release];
                _titleString = [title retain];
                if (_delegate != nil)
                    [_delegate terminalViewTitleChanged:self];
                else
                    [[self window] setTitle:title];
            }
            [title release];
        }
        break;

    default:
        break;
    }
}

// a visual bell: the view flashes briefly, and bells during the flash fold into it
- (void)ringBell
{
    if (_bellShowing)
        return;

    _bellShowing = YES;
    [self setNeedsDisplay:YES];
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 120 * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{
        [self endBell];
    });
}

- (void)endBell
{
    _bellShowing = NO;
    [self setNeedsDisplay:YES];
}

- (void)pushLine:(const VTermScreenCell *)cells cols:(int)cols
{
    // a full buffer drops its oldest line, which shifts every virtual line up by one
    if (_sbCount == _sbCapacity) {
        free(_sbLines[0]);
        memmove(_sbLines, _sbLines + 1, (_sbCapacity - 1) * sizeof(*_sbLines));
        memmove(_sbCols, _sbCols + 1, (_sbCapacity - 1) * sizeof(*_sbCols));
        memmove(_sbWraps, _sbWraps + 1, (_sbCapacity - 1) * sizeof(*_sbWraps));
        _sbCount--;
        _selAnchor.row--;
        _selEnd.row--;
        // scrolled to the very top the view was on the dropped line
        if (_scrollOffset > _sbCount)
            [self setNeedsDisplay:YES];
    }

    _sbLines[_sbCount] = malloc(cols * sizeof(VTermScreenCell));
    memcpy(_sbLines[_sbCount], cells, cols * sizeof(VTermScreenCell));
    _sbCols[_sbCount] = cols;

    // libvterm has already scrolled its line flags: the new top row says whether it continues this line
    const VTermLineInfo *next = vterm_state_get_lineinfo(vterm_obtain_state(_vt), 0);
    _sbWraps[_sbCount] = next != NULL && next->continuation;
    _sbCount++;

    // keep a scrolled-back view on the same lines while output arrives
    if (_scrollOffset > 0) {
        // damage libvterm has yet to report is from before the move, and rows under a scroll region move too
        [self invalidateRow:0 col:0 rows:_rows cols:_cols];
        _scrollOffset++;
        if (_scrollOffset > _sbCount)
            _scrollOffset = _sbCount;
    }
}

- (BOOL)popLine:(VTermScreenCell *)cells cols:(int)cols
{
    if (_sbCount == 0)
        return NO;

    _sbCount--;
    VTermScreenCell *line = _sbLines[_sbCount];
    int have = _sbCols[_sbCount];

    for (int c = 0; c < cols; c++) {
        if (c < have) {
            cells[c] = line[c];
            continue;
        }

        memset(&cells[c], 0, sizeof(cells[c]));
        cells[c].width = 1;
        cells[c].fg = defaultFg;
        cells[c].bg = defaultBg;
    }
    free(line);

    if (_scrollOffset > _sbCount)
        _scrollOffset = _sbCount;
    return YES;
}

- (void)clearScrollback
{
    for (int i = 0; i < _sbCount; i++)
        free(_sbLines[i]);

    _sbCount = 0;
    _scrollOffset = 0;
    _hasSelection = NO;
    [self setNeedsDisplay:YES];
    [self updateScroller];
}

// cell access over scrollback plus screen

- (int)topLine
{
    return _sbCount - _scrollOffset;
}

- (int)lineCount
{
    return _sbCount + _rows;
}

- (void)getCell:(VTermScreenCell *)cell line:(int)line col:(int)col
{
    memset(cell, 0, sizeof(*cell));
    cell->width = 1;
    cell->fg = defaultFg;
    cell->bg = defaultBg;

    if (line < _sbCount) {
        if (col < _sbCols[line])
            *cell = _sbLines[line][col];
    } else {
        vterm_screen_get_cell(_screen, (VTermPos){ .row = line - _sbCount, .col = col }, cell);
    }

    // reflow can leave never-written cells zeroed, which read as black on black unless drawn as blank
    static const VTermColor zero;
    if (cell->chars[0] == 0 && memcmp(&cell->fg, &zero, sizeof(zero)) == 0 &&
        memcmp(&cell->bg, &zero, sizeof(zero)) == 0) {
        cell->fg = defaultFg;
        cell->bg = defaultBg;
    }
}

// whether the line after this one is its soft-wrapped continuation
- (BOOL)lineWraps:(int)line
{
    if (line < _sbCount)
        return _sbWraps[line];

    int next = line - _sbCount + 1;
    if (next >= _rows)
        return NO;

    const VTermLineInfo *info = vterm_state_get_lineinfo(vterm_obtain_state(_vt), next);
    return info != NULL && info->continuation;
}

- (BOOL)isSelectedLine:(int)line col:(int)col
{
    if (!_hasSelection)
        return NO;

    long a = (long)_selAnchor.row * _cols + _selAnchor.col;
    long b = (long)_selEnd.row * _cols + _selEnd.col;
    long p = (long)line * _cols + col;
    return p >= MIN(a, b) && p < MAX(a, b);
}

- (CellStyle)styleForCell:(VTermScreenCell *)cell line:(int)line col:(int)col
{
    CellStyle style;
    VTermColor fg = cell->fg, bg = cell->bg;

    memset(&style, 0, sizeof(style));
    vterm_screen_convert_color_to_rgb(_screen, &fg);
    vterm_screen_convert_color_to_rgb(_screen, &bg);

    BOOL reverse = cell->attrs.reverse;
    if ([self isSelectedLine:line col:col])
        reverse = !reverse;
    BOOL atCursor = _scrollOffset == 0 && _cursorVisible && line - _sbCount == _cursor.row &&
        col == _cursor.col && _cursorShape == VTERM_PROP_CURSORSHAPE_BLOCK && [[self window] isKeyWindow];
    if (atCursor)
        reverse = !reverse;

    VTermColor *f = reverse ? &bg : &fg, *b = reverse ? &fg : &bg;
    style.fg[0] = f->rgb.red, style.fg[1] = f->rgb.green, style.fg[2] = f->rgb.blue;
    style.bg[0] = b->rgb.red, style.bg[1] = b->rgb.green, style.bg[2] = b->rgb.blue;
    if (cell->attrs.conceal)
        memcpy(style.fg, style.bg, 3);

    style.bold = cell->attrs.bold;
    style.italic = cell->attrs.italic;
    style.underline = cell->attrs.underline;
    style.strike = cell->attrs.strike;
    return style;
}

// drawing

static void appendCodepoint(unichar *buf, int *len, uint32_t c)
{
    if (c == 0 || c == (uint32_t)-1)
        c = ' ';
    if (c >= 0x10000) {
        c -= 0x10000;
        buf[(*len)++] = 0xd800 + (c >> 10);
        buf[(*len)++] = 0xdc00 + (c & 0x3ff);
        return;
    }
    buf[(*len)++] = c;
}

- (void)drawRun:(unichar *)text length:(int)length style:(CellStyle *)style
            row:(int)row col:(int)col cols:(int)cols
{
    NSRect rect = [self rectForRow:row col:col rows:1 cols:cols];

    [colorFromRGB(style->bg) set];
    NSRectFill(rect);

    BOOL blank = YES;
    for (int i = 0; i < length && blank; i++)
        blank = text[i] == ' ';

    NSColor *fg = colorFromRGB(style->fg);
    if (!blank) {
        NSString *string = [[NSString alloc] initWithCharacters:text length:length];
        NSDictionary *attrs = [NSDictionary dictionaryWithObjectsAndKeys:
            _fonts[(style->bold ? 1 : 0) | (style->italic ? 2 : 0)], NSFontAttributeName,
            fg, NSForegroundColorAttributeName, nil];

        [string drawAtPoint:NSMakePoint(col * _cellWidth, row * _cellHeight - _textRaise) withAttributes:attrs];
        [string release];
    }

    [fg set];
    CGFloat under = rect.origin.y + _ascent + 1;
    if (style->underline == VTERM_UNDERLINE_SINGLE || style->underline == VTERM_UNDERLINE_DOUBLE)
        NSRectFill(NSMakeRect(rect.origin.x, under, rect.size.width, 1));
    if (style->underline == VTERM_UNDERLINE_DOUBLE)
        NSRectFill(NSMakeRect(rect.origin.x, under + 2, rect.size.width, 1));
    if (style->underline == VTERM_UNDERLINE_CURLY) {
        // a wave two pixels high and four wide in the descent below the baseline
        NSBezierPath *wave = [NSBezierPath bezierPath];
        [wave setLineWidth:1.0];
        [wave moveToPoint:NSMakePoint(rect.origin.x, under + 0.5)];
        for (int i = 1; rect.origin.x + 2 * (i - 1) < NSMaxX(rect); i++)
            [wave lineToPoint:NSMakePoint(rect.origin.x + 2 * i, under + (i % 2 ? 2.5 : 0.5))];
        [NSGraphicsContext saveGraphicsState];
        NSRectClip(rect);
        [wave stroke];
        [NSGraphicsContext restoreGraphicsState];
    }
    if (style->strike)
        NSRectFill(NSMakeRect(rect.origin.x, rect.origin.y + floor(_cellHeight / 2), rect.size.width, 1));
}

// the arms of U+2500 to U+257F from the cell's centre, up, right, down and left: 0 none, 1 light, 2 heavy,
// 3 double. Dashed lines draw solid, the arcs and diagonals are drawn on their own
static const char *const boxArms[128] = {
    "0101", "0202", "1010", "2020", "0101", "0202", "1010", "2020", // 2500
    "0101", "0202", "1010", "2020", "0110", "0210", "0120", "0220", // 2508
    "0011", "0012", "0021", "0022", "1100", "1200", "2100", "2200", // 2510
    "1001", "1002", "2001", "2002", "1110", "1210", "2110", "1120", // 2518
    "2120", "2210", "1220", "2220", "1011", "1012", "2011", "1021", // 2520
    "2021", "2012", "1022", "2022", "0111", "0112", "0211", "0212", // 2528
    "0121", "0122", "0221", "0222", "1101", "1102", "1201", "1202", // 2530
    "2101", "2102", "2201", "2202", "1111", "1112", "1211", "1212", // 2538
    "2111", "1121", "2121", "2112", "2211", "1122", "1221", "2212", // 2540
    "1222", "2122", "2221", "2222", "0101", "0202", "1010", "2020", // 2548
    "0303", "3030", "0310", "0130", "0330", "0013", "0031", "0033", // 2550
    "1300", "3100", "3300", "1003", "3001", "3003", "1310", "3130", // 2558
    "3330", "1013", "3031", "3033", "0313", "0131", "0333", "1303", // 2560
    "3101", "3303", "1313", "3131", "3333", NULL, NULL, NULL,       // 2568
    NULL, NULL, NULL, NULL, "0001", "1000", "0100", "0010",         // 2570
    "0002", "2000", "0200", "0020", "0201", "1020", "0102", "2010", // 2578
};

// a line drawing or block element, drawn to fill the cell exactly so neighbours join
static BOOL isBoxCharacter(uint32_t c)
{
    return c >= 0x2500 && c <= 0x259f;
}

static void fillShare(NSRect r, CGFloat x0, CGFloat y0, CGFloat x1, CGFloat y1)
{
    CGFloat left = round(r.origin.x + r.size.width * x0), right = round(r.origin.x + r.size.width * x1);
    CGFloat top = round(r.origin.y + r.size.height * y0), bottom = round(r.origin.y + r.size.height * y1);
    NSRectFill(NSMakeRect(left, top, right - left, bottom - top));
}

- (void)drawBoxCharacter:(uint32_t)c inRect:(NSRect)r style:(CellStyle *)style
{
    NSColor *fg = colorFromRGB(style->fg);

    [fg set];
    if (c >= 0x2580) {
        // blocks: halves, eighths, shades and quadrants
        switch (c) {
        case 0x2580: fillShare(r, 0, 0, 1, 0.5); return;
        case 0x2590: fillShare(r, 0.5, 0, 1, 1); return;
        case 0x2594: fillShare(r, 0, 0, 1, 0.125); return;
        case 0x2595: fillShare(r, 0.875, 0, 1, 1); return;
        case 0x2591: case 0x2592: case 0x2593:
            [[fg colorWithAlphaComponent:(c - 0x2590) * 0.25] set];
            NSRectFillUsingOperation(r, NSCompositeSourceOver);
            return;
        }
        if (c >= 0x2581 && c <= 0x2588) {
            fillShare(r, 0, 1 - (c - 0x2580) / 8.0, 1, 1);
            return;
        }
        if (c >= 0x2589 && c <= 0x258f) {
            fillShare(r, 0, 0, (0x2590 - c) / 8.0, 1);
            return;
        }
        // quadrants, upper left, upper right, lower left and lower right
        static const uint8_t quads[10] = { 4, 8, 1, 1 | 4 | 8, 1 | 8, 1 | 2 | 4, 1 | 2 | 8, 2, 2 | 4, 2 | 4 | 8 };
        uint8_t q = quads[c - 0x2596];
        if (q & 1) fillShare(r, 0, 0, 0.5, 0.5);
        if (q & 2) fillShare(r, 0.5, 0, 1, 0.5);
        if (q & 4) fillShare(r, 0, 0.5, 0.5, 1);
        if (q & 8) fillShare(r, 0.5, 0.5, 1, 1);
        return;
    }

    CGFloat light = MAX(1.0, round(_cellWidth / 8.0)), heavy = light * 2;
    CGFloat cx = r.origin.x + floor((r.size.width - light) / 2), cy = r.origin.y + floor((r.size.height - light) / 2);
    const char *arms = boxArms[c - 0x2500];

    if (arms == NULL) {
        CGFloat mx = cx + light / 2, my = cy + light / 2;
        NSBezierPath *path = [NSBezierPath bezierPath];
        [path setLineWidth:light];
        if (c >= 0x2571) {
            if (c != 0x2572) {
                [path moveToPoint:NSMakePoint(NSMaxX(r), r.origin.y)];
                [path lineToPoint:NSMakePoint(r.origin.x, NSMaxY(r))];
            }
            if (c != 0x2571) {
                [path moveToPoint:NSMakePoint(r.origin.x, r.origin.y)];
                [path lineToPoint:NSMakePoint(NSMaxX(r), NSMaxY(r))];
            }
        } else {
            // rounded corners: a quarter circle from the centre to the two edges it joins
            BOOL right = c == 0x256d || c == 0x2570, down = c == 0x256d || c == 0x256e;
            CGFloat ex = right ? NSMaxX(r) : r.origin.x, ey = down ? NSMaxY(r) : r.origin.y;
            CGFloat radius = MIN(r.size.width, r.size.height) / 2;
            [path moveToPoint:NSMakePoint(mx, ey)];
            [path lineToPoint:NSMakePoint(mx, my + (down ? radius : -radius))];
            [path curveToPoint:NSMakePoint(mx + (right ? radius : -radius), my)
                 controlPoint1:NSMakePoint(mx, my) controlPoint2:NSMakePoint(mx, my)];
            [path lineToPoint:NSMakePoint(ex, my)];
        }
        [NSGraphicsContext saveGraphicsState];
        NSRectClip(r);
        [path stroke];
        [NSGraphicsContext restoreGraphicsState];
        return;
    }

    // each arm runs from the far side of the lines it meets to the edge. Whole pixels only: a fill that needs
    // edge coverage is drawn by the CPU, which reads the window back from the GPU for every one of them
    for (int a = 0; a < 4; a++) {
        int kind = arms[a] - '0';
        if (kind == 0)
            continue;
        CGFloat w = kind == 2 ? heavy : light;
        // where the arm starts, and how much of the crossing it covers
        BOOL heavyAcross = arms[(a + 1) % 4] == '2' || arms[(a + 3) % 4] == '2';
        CGFloat across = kind == 3 ? light * 3 : heavyAcross ? heavy : light;
        CGFloat back = floor((light - across) / 2);
        // a double line is two light ones a line apart
        CGFloat offsets[2] = { kind == 3 ? -light : 0, kind == 3 ? light : 0 };
        for (int k = 0; k < (kind == 3 ? 2 : 1); k++) {
            CGFloat o = offsets[k] + floor((light - w) / 2);
            switch (a) {
            case 0: NSRectFill(NSMakeRect(cx + o, r.origin.y, w, cy + back + across - r.origin.y)); break;
            case 2: NSRectFill(NSMakeRect(cx + o, cy + back, w, NSMaxY(r) - (cy + back))); break;
            case 1: NSRectFill(NSMakeRect(cx + back, cy + o, NSMaxX(r) - (cx + back), w)); break;
            case 3: NSRectFill(NSMakeRect(r.origin.x, cy + o, cx + back + across - r.origin.x, w)); break;
            }
        }
    }
}

// NSFont's coveredCharacterSet is empty here, CoreText answers per character
static BOOL fontHasCharacter(CTFontRef font, uint32_t c)
{
    UniChar units[2];
    CGGlyph glyphs[2];
    int n = 1;

    if (c >= 0x10000) {
        units[0] = 0xd800 + ((c - 0x10000) >> 10);
        units[1] = 0xdc00 + ((c - 0x10000) & 0x3ff);
        n = 2;
    } else {
        units[0] = c;
    }
    return CTFontGetGlyphsForCharacters(font, units, glyphs, n);
}

// the face for a cell's characters: the regular one if it has them all, else the first stand-in that does
- (NSFont *)fontForCell:(VTermScreenCell *)cell style:(CellStyle *)style raise:(CGFloat *)raise
{
    NSFont *font = _fonts[(style->bold ? 1 : 0) | (style->italic ? 2 : 0)];
    BOOL have = YES;

    *raise = _textRaise;
    for (int i = 0; i < VTERM_MAX_CHARS_PER_CELL && cell->chars[i] && have; i++)
        have = _covered == NULL || fontHasCharacter(_covered, cell->chars[i]);
    if (have)
        return font;

    // Nerd Font icons are private-use characters, they go to its face first and nothing else goes to it
    uint32_t c = cell->chars[0];
    BOOL privateUse = (c >= 0xe000 && c <= 0xf8ff) || c >= 0xf0000;
    static const int order[2][4] = { { 0, 1, 2, -1 }, { 3, 0, 1, 2 } };
    for (int k = 0; k < 4; k++) {
        int f = order[privateUse][k];
        if (f < 0)
            break;
        if (_fallbacks[f] == nil || _fallbackCovered[f] == NULL)
            continue;
        // combining marks may be missing from a face that has the base, the base decides
        if (fontHasCharacter(_fallbackCovered[f], cell->chars[0])) {
            *raise = _fallbackRaise[f];
            return _fallbacks[f];
        }
    }
    return font;
}

// a cell the regular face cannot lay out in a run: anything past ASCII, drawn at its own column
- (void)drawCell:(VTermScreenCell *)cell style:(CellStyle *)style row:(int)row col:(int)col cols:(int)cols
{
    unichar text[2 * VTERM_MAX_CHARS_PER_CELL];
    int length = 0;

    // the background and any underline first, the glyph over them
    [self drawRun:text length:0 style:style row:row col:col cols:cols];
    if (cell->chars[0] == 0 || cell->chars[0] == ' ')
        return;

    NSRect rect = [self rectForRow:row col:col rows:1 cols:cols];
    if (isBoxCharacter(cell->chars[0]) && cell->chars[1] == 0) {
        [self drawBoxCharacter:cell->chars[0] inRect:rect style:style];
        return;
    }

    for (int i = 0; i < VTERM_MAX_CHARS_PER_CELL && cell->chars[i]; i++)
        appendCodepoint(text, &length, cell->chars[i]);
    CGFloat raise;
    NSFont *font = [self fontForCell:cell style:style raise:&raise];
    NSString *string = [[NSString alloc] initWithCharacters:text length:length];
    NSDictionary *attrs = [NSDictionary dictionaryWithObjectsAndKeys:
        font, NSFontAttributeName, colorFromRGB(style->fg), NSForegroundColorAttributeName, nil];

    // a stand-in face may be wider than the cell, it stays inside its own cells
    [NSGraphicsContext saveGraphicsState];
    NSRectClip(rect);
    [string drawAtPoint:NSMakePoint(rect.origin.x, row * _cellHeight - raise) withAttributes:attrs];
    [NSGraphicsContext restoreGraphicsState];
    [string release];
}

static BOOL drawsAlone(VTermScreenCell *cell)
{
    return cell->chars[0] >= 0x80 || cell->chars[1] != 0 || cell->width == 2;
}

- (void)drawRow:(int)row
{
    int line = [self topLine] + row;
    VTermScreenCell cells[_cols];
    unichar text[_cols * 2 * VTERM_MAX_CHARS_PER_CELL];

    for (int c = 0; c < _cols; c++)
        [self getCell:&cells[c] line:line col:c];

    for (int c = 0; c < _cols;) {
        int start = c, length = 0;
        CellStyle style = [self styleForCell:&cells[c] line:line col:c];

        // the right half of a wide glyph is drawn with its left
        if (cells[c].chars[0] == (uint32_t)-1) {
            c++;
            continue;
        }

        // ASCII draws in runs, everything else at its own column so a glyph from another face or with
        // another advance never shifts the ones after it
        if (drawsAlone(&cells[c])) {
            int w = cells[c].width == 2 && c + 1 < _cols ? 2 : 1;
            [self drawCell:&cells[c] style:&style row:row col:c cols:w];
            c += w;
            continue;
        }

        while (c < _cols) {
            CellStyle next = [self styleForCell:&cells[c] line:line col:c];

            if (c > start && (drawsAlone(&cells[c]) || cells[c].chars[0] == (uint32_t)-1 ||
                              memcmp(&next, &style, sizeof(style)) != 0))
                break;

            if (cells[c].chars[0] == 0)
                appendCodepoint(text, &length, ' ');
            for (int i = 0; i < VTERM_MAX_CHARS_PER_CELL && cells[c].chars[i]; i++)
                appendCodepoint(text, &length, cells[c].chars[i]);
            c++;
        }
        [self drawRun:text length:length style:&style row:row col:start cols:c - start];
    }
}

- (void)drawCursor
{
    if (!_cursorVisible || _scrollOffset != 0)
        return;

    VTermScreenCell cell;
    [self getCell:&cell line:_sbCount + _cursor.row col:_cursor.col];
    CellStyle style = [self styleForCell:&cell line:_sbCount + _cursor.row col:_cursor.col];
    NSRect rect = [self rectForRow:_cursor.row col:_cursor.col rows:1 cols:1];

    [colorFromRGB(style.fg) set];
    // a hollow block while another window has the keyboard, a key window's block is drawn reversed
    if (![[self window] isKeyWindow])
        NSFrameRect(rect);
    else if (_cursorShape == VTERM_PROP_CURSORSHAPE_UNDERLINE)
        NSRectFill(NSMakeRect(rect.origin.x, NSMaxY(rect) - 2, rect.size.width, 2));
    else if (_cursorShape == VTERM_PROP_CURSORSHAPE_BAR_LEFT)
        NSRectFill(NSMakeRect(rect.origin.x, rect.origin.y, 2, rect.size.height));
}

- (void)drawRect:(NSRect)dirty
{
    VTermColor bg = defaultBg;
    uint8_t rgb[3] = { bg.rgb.red, bg.rgb.green, bg.rgb.blue };

    // the margin past the last whole cell
    [colorFromRGB(rgb) set];
    NSRectFill(dirty);

    int first = MAX(0, (int)floor(NSMinY(dirty) / _cellHeight));
    int last = MIN(_rows - 1, (int)ceil(NSMaxY(dirty) / _cellHeight));
    for (int row = first; row <= last; row++)
        [self drawRow:row];

    [self drawCursor];

    if (_bellShowing) {
        [[NSColor colorWithCalibratedWhite:1.0 alpha:0.2] set];
        NSRectFillUsingOperation(dirty, NSCompositeSourceOver);
    }
}

// geometry

- (void)setFrameSize:(NSSize)size
{
    [super setFrameSize:size];
    if (_vt == NULL)
        return;

    // libvterm aborts when a resize leaves no room for the cursor, so the grid never gets that small
    int cols = MAX(10, (int)floor((size.width - _scrollerWidth) / _cellWidth));
    int rows = MAX(3, (int)floor(size.height / _cellHeight));
    if (cols == _cols && rows == _rows)
        return;

    _cols = cols;
    _rows = rows;
    _hasSelection = NO;
    vterm_set_size(_vt, rows, cols);
    vterm_screen_flush_damage(_screen);

    // the kernel sends the foreground job SIGWINCH
    struct winsize ws = { (unsigned short)rows, (unsigned short)cols,
                          (unsigned short)(cols * _cellWidth), (unsigned short)(rows * _cellHeight) };
    if (_master >= 0)
        ioctl(_master, TIOCSWINSZ, &ws);
    [self setNeedsDisplay:YES];
    [self updateScroller];
}

- (void)scrollBy:(int)lines
{
    int offset = MAX(0, MIN(_sbCount, _scrollOffset + lines));

    if (offset == _scrollOffset)
        return;
    _scrollOffset = offset;
    [self setNeedsDisplay:YES];
    [self updateScroller];
}

// the knob is the screen's share of scrollback plus screen and sits where the view is; with nothing
// to scroll, or on the alternate screen, the bar is disabled
- (void)updateScroller
{
    BOOL enabled = _sbCount > 0 && !_altScreen;
    // floats as the scroller keeps them, a double would differ from what it was set to and redraw it every time
    float value = enabled ? (float)(_sbCount - _scrollOffset) / _sbCount : 1;
    float proportion = enabled ? (float)_rows / (_sbCount + _rows) : 1;

    if (enabled != [_scroller isEnabled])
        [_scroller setEnabled:enabled];
    if (value != [_scroller floatValue] || proportion != [_scroller knobProportion])
        [_scroller setFloatValue:value knobProportion:proportion];
}

- (void)scrollerMoved:(id)sender
{
    int page = MAX(1, _rows - 1);

    switch ([_scroller hitPart]) {
    case NSScrollerDecrementLine:
        [self scrollBy:1];
        break;
    case NSScrollerIncrementLine:
        [self scrollBy:-1];
        break;
    case NSScrollerDecrementPage:
        [self scrollBy:page];
        break;
    case NSScrollerIncrementPage:
        [self scrollBy:-page];
        break;
    default: {
        // the knob follows the pointer, the view moves in whole lines
        int offset = (int)lround((1.0 - [_scroller floatValue]) * _sbCount);
        [self scrollBy:offset - _scrollOffset];
        break;
    }
    }
}

// a normal window keeps its rows and columns, a zoomed or full-screen one its size
- (void)setFontSize:(CGFloat)size
{
    NSWindow *window = [self window];

    size = MAX(7.0, MIN(72.0, size));
    if (size == _fontSize)
        return;

    int rows = _rows, cols = _cols;
    [self useFontSize:size];
    if (window != nil && !([window styleMask] & NSFullScreenWindowMask) && ![window isZoomed]) {
        if (_delegate != nil)
            [_delegate terminalView:self wantsSize:[self sizeForRows:rows cols:cols]];
        else
            [window setContentSize:[self sizeForRows:rows cols:cols]];
    }

    [self setFrameSize:[self frame].size];
    [self setNeedsDisplay:YES];
}

- (void)biggerFont:(id)sender
{
    [self setFontSize:_fontSize + 1.0];
}

- (void)smallerFont:(id)sender
{
    [self setFontSize:_fontSize - 1.0];
}

- (void)defaultFontSize:(id)sender
{
    [self setFontSize:DEFAULT_FONT_SIZE];
}

// keyboard

static VTermKey keyForFunctionKey(unichar c)
{
    switch (c) {
    case NSUpArrowFunctionKey: return VTERM_KEY_UP;
    case NSDownArrowFunctionKey: return VTERM_KEY_DOWN;
    case NSLeftArrowFunctionKey: return VTERM_KEY_LEFT;
    case NSRightArrowFunctionKey: return VTERM_KEY_RIGHT;
    case NSInsertFunctionKey: return VTERM_KEY_INS;
    case NSDeleteFunctionKey: return VTERM_KEY_DEL;
    case NSHomeFunctionKey: return VTERM_KEY_HOME;
    case NSEndFunctionKey: return VTERM_KEY_END;
    case NSPageUpFunctionKey: return VTERM_KEY_PAGEUP;
    case NSPageDownFunctionKey: return VTERM_KEY_PAGEDOWN;
    case '\r': case 0x03: return VTERM_KEY_ENTER;
    case '\t': case 0x19: return VTERM_KEY_TAB;
    case 0x7f: case '\b': return VTERM_KEY_BACKSPACE;
    case 0x1b: return VTERM_KEY_ESCAPE;
    }
    if (c >= NSF1FunctionKey && c <= NSF35FunctionKey)
        return VTERM_KEY_FUNCTION(c - NSF1FunctionKey + 1);
    return VTERM_KEY_NONE;
}

// command shortcuts that work with or without a menu bar
- (BOOL)performKeyEquivalent:(NSEvent *)event
{
    NSUInteger flags = [event modifierFlags];
    NSString *key = [event charactersIgnoringModifiers];

    if (!(flags & NSCommandKeyMask) || [key length] != 1 || [[self window] firstResponder] != self)
        return [super performKeyEquivalent:event];

    switch ([key characterAtIndex:0]) {
    case 'f': case 'F':
        if (!(flags & NSControlKeyMask))
            return NO;
        [[self window] toggleFullScreen:self];
        return YES;
    case '+': case '=':
        [self biggerFont:self];
        return YES;
    case '-': case '_':
        [self smallerFont:self];
        return YES;
    case '0':
        [self defaultFontSize:self];
        return YES;
    case 'k':
        [self clearScrollback:self];
        return YES;
    case 'a':
        [self selectAll:self];
        return YES;
    case 'c':
        [self copy:self];
        return YES;
    case 'v':
        [self paste:self];
        return YES;
    }
    return [super performKeyEquivalent:event];
}

- (void)keyDown:(NSEvent *)event
{
    NSString *chars = [event characters];
    NSString *plain = [event charactersIgnoringModifiers];
    NSUInteger flags = [event modifierFlags];

    // command keys are shortcuts, never input
    if (flags & NSCommandKeyMask)
        return;

    VTermModifier mod = modifiersForEvent(event);
    unichar key = [plain length] > 0 ? [plain characterAtIndex:0] : 0;

    // pc keyboards: control-shift-c and -v copy and paste, plain control-c stays the interrupt
    if ((flags & NSControlKeyMask) && (flags & NSShiftKeyMask)) {
        if (key == 'c' || key == 'C') {
            [self copy:self];
            return;
        }
        if (key == 'v' || key == 'V') {
            [self paste:self];
            return;
        }
    }

    // shift-page keys page through the scrollback and never reach the program
    if ((flags & NSShiftKeyMask) && (key == NSPageUpFunctionKey || key == NSPageDownFunctionKey)) {
        [self scrollBy:(key == NSPageUpFunctionKey ? 1 : -1) * MAX(1, _rows - 1)];
        return;
    }

    [self scrollBy:-_scrollOffset];

    VTermKey vkey = keyForFunctionKey(key);
    if (vkey != VTERM_KEY_NONE) {
        // the window server reports shift-tab as its own character
        if (key == 0x19)
            mod |= VTERM_MOD_SHIFT;
        vterm_keyboard_key(_vt, vkey, mod);
        return;
    }

    // control combinations go by the unmodified key, the way libvterm encodes them
    if ((mod & (VTERM_MOD_CTRL | VTERM_MOD_ALT)) && [plain length] == 1) {
        vterm_keyboard_unichar(_vt, key, mod & ~VTERM_MOD_SHIFT);
        return;
    }

    NSUInteger length = [chars length];
    for (NSUInteger i = 0; i < length; i++) {
        uint32_t c = [chars characterAtIndex:i];

        if (c >= 0xd800 && c < 0xdc00 && i + 1 < length) {
            uint32_t low = [chars characterAtIndex:++i];
            c = 0x10000 + ((c - 0xd800) << 10) + (low - 0xdc00);
        }
        if (c >= 0xf700 && c < 0xf900)
            continue;
        vterm_keyboard_unichar(_vt, c, VTERM_MOD_NONE);
    }
}

// mouse: reports to programs that ask, otherwise selection and scrolling

- (VTermPos)cellForEvent:(NSEvent *)event
{
    NSPoint p = [self convertPoint:[event locationInWindow] fromView:nil];
    int row = MAX(0, MIN(_rows - 1, (int)floor(p.y / _cellHeight)));
    int col = MAX(0, MIN(_cols - 1, (int)floor(p.x / _cellWidth)));

    return (VTermPos){ .row = row, .col = col };
}

// a program that turned on mouse reporting gets the mouse, shift keeps it for selection
- (BOOL)reportsMouse:(NSEvent *)event
{
    return _mouseMode != VTERM_PROP_MOUSE_NONE && _scrollOffset == 0 &&
        !([event modifierFlags] & NSShiftKeyMask);
}

- (void)reportMouse:(NSEvent *)event button:(int)button pressed:(BOOL)pressed
{
    VTermPos cell = [self cellForEvent:event];
    VTermModifier mod = modifiersForEvent(event);

    vterm_mouse_move(_vt, cell.row, cell.col, mod);
    if (button != 0)
        vterm_mouse_button(_vt, button, pressed, mod);
}

- (VTermPos)lineAndColumnForEvent:(NSEvent *)event
{
    NSPoint p = [self convertPoint:[event locationInWindow] fromView:nil];
    int row = MAX(0, MIN(_rows - 1, (int)floor(p.y / _cellHeight)));
    int col = MAX(0, MIN(_cols, (int)floor(p.x / _cellWidth + 0.5)));

    return (VTermPos){ .row = [self topLine] + row, .col = col };
}

static BOOL isWordCharacter(uint32_t c)
{
    return c != 0 && c != ' ' && c != (uint32_t)-1 && strchr("()[]{}<>'\"`,;|&", (int)(c < 128 ? c : 'a')) == NULL;
}

// a double click takes the word under the pointer, a triple click the whole line
- (void)selectUnitAt:(VTermPos)pos clicks:(NSInteger)clicks
{
    int line = pos.row, start = 0, end = _cols;

    if (clicks == 2) {
        VTermScreenCell cell;
        int col = MIN(pos.col, _cols - 1);

        [self getCell:&cell line:line col:col];
        if (!isWordCharacter(cell.chars[0]))
            return;
        for (start = col; start > 0; start--) {
            [self getCell:&cell line:line col:start - 1];
            if (!isWordCharacter(cell.chars[0]))
                break;
        }
        for (end = col + 1; end < _cols; end++) {
            [self getCell:&cell line:line col:end];
            if (!isWordCharacter(cell.chars[0]))
                break;
        }
    }
    _selAnchor = (VTermPos){ .row = line, .col = start };
    _selEnd = (VTermPos){ .row = line, .col = end };
    _hasSelection = YES;
}

- (void)mouseDown:(NSEvent *)event
{
    [[self window] makeFirstResponder:self];
    if ([self reportsMouse:event]) {
        _reportingClick = YES;
        [self reportMouse:event button:1 pressed:YES];
        return;
    }

    _selAnchor = _selEnd = [self lineAndColumnForEvent:event];
    _hasSelection = NO;
    _selecting = YES;
    if ([event clickCount] >= 2) {
        [self selectUnitAt:_selAnchor clicks:[event clickCount] >= 3 ? 3 : 2];
        _selecting = NO;
    }
    [self setNeedsDisplay:YES];
}

- (void)mouseDragged:(NSEvent *)event
{
    if (_reportingClick) {
        [self reportMouse:event button:0 pressed:NO];
        return;
    }
    if (!_selecting)
        return;

    _selEnd = [self lineAndColumnForEvent:event];
    _hasSelection = vterm_pos_cmp(_selAnchor, _selEnd) != 0;
    [self setNeedsDisplay:YES];
}

- (void)mouseUp:(NSEvent *)event
{
    if (_reportingClick) {
        _reportingClick = NO;
        [self reportMouse:event button:1 pressed:NO];
        return;
    }
    [self mouseDragged:event];
    _selecting = NO;
}

- (void)rightMouseDown:(NSEvent *)event
{
    if ([self reportsMouse:event])
        [self reportMouse:event button:3 pressed:YES];
}

- (void)rightMouseUp:(NSEvent *)event
{
    if ([self reportsMouse:event])
        [self reportMouse:event button:3 pressed:NO];
}

- (void)otherMouseDown:(NSEvent *)event
{
    if ([self reportsMouse:event])
        [self reportMouse:event button:2 pressed:YES];
    else
        [self paste:self];
}

- (void)otherMouseUp:(NSEvent *)event
{
    if ([self reportsMouse:event])
        [self reportMouse:event button:2 pressed:NO];
}

- (void)mouseMoved:(NSEvent *)event
{
    if (_mouseMode == VTERM_PROP_MOUSE_MOVE && [self reportsMouse:event])
        [self reportMouse:event button:0 pressed:NO];
}

- (void)scrollWheel:(NSEvent *)event
{
    CGFloat dy = [event deltaY];

    if (dy == 0)
        return;
    int lines = (int)(dy > 0 ? ceil(dy) : floor(dy));

    // wheel buttons 4 and 5 for a program reading the mouse
    if ([self reportsMouse:event]) {
        for (int i = 0; i < abs(lines); i++)
            [self reportMouse:event button:lines > 0 ? 4 : 5 pressed:YES];
        return;
    }

    // the alternate screen has no scrollback, so the wheel moves the program's view with arrow keys
    if (_altScreen) {
        for (int i = 0; i < abs(lines) * 3; i++)
            vterm_keyboard_key(_vt, lines > 0 ? VTERM_KEY_UP : VTERM_KEY_DOWN, VTERM_MOD_NONE);
        return;
    }

    // notches queued while the view drew share one draw, for 8 ms at most or a turning wheel would hold it back
    NSEvent *next;
    NSTimeInterval end = [NSDate timeIntervalSinceReferenceDate] + 0.008;
    while ([NSDate timeIntervalSinceReferenceDate] < end &&
           (next = [NSApp nextEventMatchingMask:NSScrollWheelMask untilDate:[NSDate distantPast]
                                         inMode:NSEventTrackingRunLoopMode dequeue:YES]) != nil) {
        dy = [next deltaY];
        if ([next window] != [self window] ||
            !NSPointInRect([self convertPoint:[next locationInWindow] fromView:nil], [self bounds])) {
            [NSApp postEvent:next atStart:YES];
            break;
        }
        lines += (int)(dy > 0 ? ceil(dy) : floor(dy));
    }
    [self scrollBy:lines * 3];
}

// the pasteboard

- (NSString *)selectedText
{
    if (!_hasSelection)
        return nil;

    VTermPos a = _selAnchor, b = _selEnd;
    if (vterm_pos_cmp(a, b) > 0) {
        VTermPos t = a;
        a = b;
        b = t;
    }

    NSMutableString *text = [NSMutableString string];
    for (int line = a.row; line <= b.row; line++) {
        int from = line == a.row ? a.col : 0;
        int to = line == b.row ? b.col : _cols;
        unichar buf[_cols * 2 * VTERM_MAX_CHARS_PER_CELL + 1];
        int length = 0;

        for (int col = from; col < to; col++) {
            VTermScreenCell cell;
            [self getCell:&cell line:line col:col];
            if (cell.chars[0] == (uint32_t)-1)
                continue;
            if (cell.chars[0] == 0)
                appendCodepoint(buf, &length, ' ');
            for (int i = 0; i < VTERM_MAX_CHARS_PER_CELL && cell.chars[i]; i++)
                appendCodepoint(buf, &length, cell.chars[i]);
        }

        // a soft-wrapped line runs on into the next, elsewhere trailing blanks are padding
        BOOL wraps = line != b.row && [self lineWraps:line];
        while (!wraps && length > 0 && buf[length - 1] == ' ')
            length--;
        [text appendString:[NSString stringWithCharacters:buf length:length]];
        if (line != b.row && !wraps)
            [text appendString:@"\n"];
    }
    return text;
}

- (void)copy:(id)sender
{
    NSString *text = [self selectedText];
    if (text == nil)
        return;

    NSPasteboard *pasteboard = [NSPasteboard generalPasteboard];
    [pasteboard clearContents];
    [pasteboard setString:text forType:NSPasteboardTypeString];
}

- (void)paste:(id)sender
{
    NSString *text = [[NSPasteboard generalPasteboard] stringForType:NSPasteboardTypeString];
    if ([text length] == 0)
        return;

    [self scrollBy:-_scrollOffset];
    vterm_keyboard_start_paste(_vt);
    NSUInteger length = [text length];
    for (NSUInteger i = 0; i < length; i++) {
        uint32_t c = [text characterAtIndex:i];

        if (c >= 0xd800 && c < 0xdc00 && i + 1 < length) {
            uint32_t low = [text characterAtIndex:++i];
            c = 0x10000 + ((c - 0xd800) << 10) + (low - 0xdc00);
        }
        // line ends go in as returns, a CRLF pair as one
        if (c == '\r' && i + 1 < length && [text characterAtIndex:i + 1] == '\n')
            continue;
        vterm_keyboard_unichar(_vt, c == '\n' ? '\r' : c, VTERM_MOD_NONE);
    }
    vterm_keyboard_end_paste(_vt);
}

- (void)selectAll:(id)sender
{
    _selAnchor = (VTermPos){ .row = 0, .col = 0 };
    _selEnd = (VTermPos){ .row = [self lineCount] - 1, .col = _cols };
    _hasSelection = YES;
    [self setNeedsDisplay:YES];
}

- (void)clearScrollback:(id)sender
{
    [self clearScrollback];
}

- (BOOL)validateMenuItem:(NSMenuItem *)item
{
    if ([item action] == @selector(copy:))
        return _hasSelection;

    if ([item action] == @selector(paste:)) {
        NSString *text = [[NSPasteboard generalPasteboard] stringForType:NSPasteboardTypeString];
        return [text length] > 0;
    }

    return YES;
}

@end
