/* Copyright (c) 2026 The PureDarwin Project. Distributed under the terms of the MIT
   licence that accompanies the rest of this framework. */

#import <Foundation/NSObject.h>
#import <Foundation/NSGeometry.h>

@class NSString, NSDictionary, NSMutableDictionary, NSInterfacePart;

/* Names NSGraphicsStyle looks up. A theme need not define all of them: any it
 * leaves out falls back to the style's own drawing, so a partial theme is
 * valid and an empty one is exactly the untouched appearance. */
extern NSString *const NSInterfaceThemeMenuBarBackground;
extern NSString *const NSInterfaceThemeMenuBarItemSelected;
extern NSString *const NSInterfaceThemeMenuWindowBackground;
extern NSString *const NSInterfaceThemeMenuSelection;
extern NSString *const NSInterfaceThemePushButtonNormal;
extern NSString *const NSInterfaceThemePushButtonPressed;
extern NSString *const NSInterfaceThemePushButtonHighlighted;
extern NSString *const NSInterfaceThemeScrollerTrack;
extern NSString *const NSInterfaceThemeScrollerKnob;
extern NSString *const NSInterfaceThemeTableViewHeader;

/* Posted by +setCurrentTheme: so open windows can lay out and draw again. */
extern NSString *const NSInterfaceThemeDidChangeNotification;

@class NSColor, NSImage, NSShadow;

/* A theme bundle may name a loadable bundle under "codeBundle" whose
 * principal class draws parts itself. It sees every part before the theme's
 * images and effects and returns YES when it drew. The context holds
 * "flipped" and "dark" (NSNumber), "alpha" and "theme". An exception switches
 * the app back to PD. PD_THEME_NO_CODE=1 turns theme code off. */
@protocol PDThemeRenderer
- (BOOL)drawPart:(NSString *)part state:(NSString *)state inRect:(NSRect)rect context:(NSDictionary *)context;
@end

/* A theme is a folder Name.theme in ~/Library/Themes, /Library/Themes or
 * /System/Library/Themes, with an Info.plist and images, or an older plain
 * Name.plist in /System/Library/Themes.
 * Besides the parts above it
 * may hold "metrics" (numbers) and "colors" ("r g b [a]" strings, or a
 * dictionary with "light" and "dark" strings), "renderer" (an NSGraphicsStyle
 * subclass that draws the controls, from "rendererBundle" if given) and
 * "inherits" (the theme it builds on, PD unless it says otherwise). PD is
 * the built-in theme: its values live in NSInterfaceTheme.m and are the ones
 * every other theme falls back to. The theme comes from PUREDARWIN_THEME (a
 * name or a path), then the PDTheme user default (PDInterfaceTheme before
 * it), then PD. */
@interface NSInterfaceTheme : NSObject {
    NSMutableDictionary *_parts;
    NSMutableDictionary *_metrics;
    NSMutableDictionary *_colors;
    NSString *_name;
    Class _rendererClass;
    NSString *_directory;
    NSInterfaceTheme *_parent;
    NSMutableDictionary *_fileColors;
    NSMutableDictionary *_found;
    NSDictionary *_insets;
    NSDictionary *_fonts;
    NSArray *_tiled;
    NSMutableDictionary *_effects;
    id _renderer;
}

+ (NSInterfaceTheme *)currentTheme;
+ (void)setCurrentTheme:(NSInterfaceTheme *)theme;
/* A theme by name, PD or a file in /System/Library/Themes, or by path. */
+ (NSInterfaceTheme *)themeNamed:(NSString *)name;

- initWithContentsOfFile:(NSString *)path;
- initWithDictionary:(NSDictionary *)description;
/* Relative "file" paths in image parts resolve against this directory. */
- initWithDictionary:(NSDictionary *)description directory:(NSString *)directory;

- (NSString *)name;
- (CGFloat)metricNamed:(NSString *)name;
- (NSColor *)colorNamed:(NSString *)name dark:(BOOL)dark;
/* The class every view's -graphicsStyle is made from. */
- (Class)rendererClass;

- (NSInterfacePart *)partNamed:(NSString *)name;

/* Draws the named part and returns YES, or returns NO without drawing when the
 * theme does not define it - which is the caller's signal to draw its own. */
- (BOOL)drawPartNamed:(NSString *)name inRect:(NSRect)rect;

/* A part in a state, "on.pressed" say. The lookup tries name.on.pressed, then
 * name.on, then name, each first with ".dark" added when dark. A part the
 * theme does not name in Info.plist may be an image Images/<name>.png. */
- (NSInterfacePart *)partNamed:(NSString *)name state:(NSString *)state dark:(BOOL)dark;
- (BOOL)drawPartNamed:(NSString *)name state:(NSString *)state inRect:(NSRect)rect flipped:(BOOL)flipped dark:(BOOL)dark;
- (BOOL)drawPartNamed:(NSString *)name state:(NSString *)state inRect:(NSRect)rect flipped:(BOOL)flipped dark:(BOOL)dark alpha:(CGFloat)alpha;

/* Icons/<name>.png, .tiff or .icns, name being an image name, a file type or
 * a bundle identifier. */
- (NSImage *)iconNamed:(NSString *)name;
/* The "effects" entry for a part, or nil. */
- (NSDictionary *)effectsNamed:(NSString *)name;
/* The font name for "system", "systemBold", "menu" or "title", or nil. */
- (NSString *)fontNameFor:(NSString *)role;
/* A colour only when the theme file sets it, so system colours stay as they are. */
- (NSColor *)fileColorNamed:(NSString *)name dark:(BOOL)dark;

@end

/* Shorthands for the current theme, what AppKit's drawing and layout code calls. */
CGFloat PDThemeMetric(NSString *name);
NSColor *PDThemeColor(NSString *name, BOOL dark);
BOOL PDThemeDrawPart(NSString *name, NSString *state, NSRect rect, BOOL flipped, BOOL dark);
NSImage *PDThemeIcon(NSString *name);
NSString *PDThemeFontName(NSString *role);
NSColor *PDThemeSystemColor(NSString *name, BOOL dark);
BOOL PDThemeDrawPartWithAlpha(NSString *name, NSString *state, NSRect rect, BOOL flipped, BOOL dark, CGFloat alpha);
/* Exactly that name, with no fallback through shorter ones. */
BOOL PDThemeHasPart(NSString *name);
/* YES once after a draw that left a transition running, so the caller draws again soon. */
BOOL PDThemeWantsFrame(void);
NSShadow *PDThemeTextShadow(NSString *part);
// a number from a part's effects, such as padding, height or fontSize, 0 when the theme gives none
CGFloat PDThemePartMetric(NSString *part, NSString *key);
BOOL PDThemeCodeAllowed(void);
