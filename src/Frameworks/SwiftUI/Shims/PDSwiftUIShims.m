/* PDSwiftUIShims.m - text layout over CoreText and drawing over CoreGraphics for the SwiftUI module
 * Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0 */
#import "PDSwiftUIShims.h"
#import <CoreText/CoreText.h>
#import <CoreGraphics/CoreGraphics.h>
#import <AppKit/AppKit.h>
#include <math.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
	CTLineRef line;
	double width, ascent, descent, height;
} PDLine;

static NSMutableDictionary *fontCache;
static pthread_mutex_t fontCacheLock = PTHREAD_MUTEX_INITIALIZER;

static NSString *weightName(int weight, int design) {
	int w = weight < 150 ? 100 : weight < 250 ? 200 : weight < 350 ? 300 : weight < 450 ? 400 : weight < 550 ? 500 : weight < 650 ? 600 : weight < 750 ? 700 : weight < 850 ? 800 : 900;
	if (design == 3) {
		switch (w) { case 100: case 200: return @"ExtraLight"; case 300: return @"Light"; case 400: return @"Regular"; case 500: return @"Medium"; case 600: return @"Semibold"; case 700: return @"Bold"; case 800: return @"Black"; default: return @"Black"; }
	}
	switch (w) { case 100: return @"Thin"; case 200: return @"ExtraLight"; case 300: return @"Light"; case 400: return @"Regular"; case 500: return @"Medium"; case 600: return @"SemiBold"; case 700: return @"Bold"; case 800: return @"ExtraBold"; default: return @"Black"; }
}

static CTFontRef makeFont(const PDTextRun *r, double scale) {
	NSString *name;
	if (r->fontName) name = [NSString stringWithUTF8String:r->fontName];
	else if (r->design == 3) name = [NSString stringWithFormat:@"SourceCodePro-%@%@", weightName(r->weight, 3), r->italic ? @"Italic" : @""];
	else if (r->design == 1) name = r->weight >= 600 ? (r->italic ? @"TeXGyreTermes-BoldItalic" : @"TeXGyreTermes-Bold") : (r->italic ? @"TeXGyreTermes-Italic" : @"TeXGyreTermes-Regular");
	else {
		NSString *w = weightName(r->weight, 0);
		if (r->italic) name = [NSString stringWithFormat:@"Inter-%@Italic", [w isEqualToString:@"Regular"] ? @"" : w];
		else name = [NSString stringWithFormat:@"Inter-%@", w];
	}
	double size = r->size * scale;
	NSString *key = [NSString stringWithFormat:@"%@/%.3f", name, size];
	// text is measured from more than one thread, the cache keeps one reference per font
	pthread_mutex_lock(&fontCacheLock);
	if (!fontCache) fontCache = [[NSMutableDictionary alloc] init];
	NSValue *v = [fontCache objectForKey:key];
	CTFontRef f = v ? (CTFontRef)[v pointerValue] : NULL;
	if (!f) {
		f = CTFontCreateWithName((CFStringRef)name, size, NULL);
		if (!f) f = CTFontCreateWithName(CFSTR("Inter-Regular"), size, NULL);
		[fontCache setObject:[NSValue valueWithPointer:f] forKey:key];
	}
	pthread_mutex_unlock(&fontCacheLock);
	return f;
}

@implementation PDText {
	NSString *_plain;
	NSMutableArray *_texts;
	PDTextRun *_runs;
	long _count;
	NSMutableArray *_names;
}

+ (PDText *)textWithRuns:(const PDTextRun *)runs count:(long)count {
	PDText *t = [[[PDText alloc] init] autorelease];
	t->_runs = calloc(count ? count : 1, sizeof(PDTextRun));
	t->_count = count;
	t->_texts = [[NSMutableArray alloc] init];
	t->_names = [[NSMutableArray alloc] init];
	NSMutableString *all = [NSMutableString string];
	for (long i = 0; i < count; i++) {
		t->_runs[i] = runs[i];
		NSString *s = [NSString stringWithUTF8String:runs[i].utf8 ? runs[i].utf8 : ""];
		[t->_texts addObject:s];
		[all appendString:s];
		NSString *fn = runs[i].fontName ? [NSString stringWithUTF8String:runs[i].fontName] : nil;
		[t->_names addObject:fn ? fn : [NSNull null]];
		t->_runs[i].utf8 = NULL;
		t->_runs[i].fontName = fn ? [fn UTF8String] : NULL;
	}
	t->_plain = [all copy];
	return t;
}

- (void)dealloc {
	free(_runs);
	[_texts release]; [_names release]; [_plain release];
	[super dealloc];
}

- (CFAttributedStringRef)copyStringScale:(double)scale {
	CFMutableAttributedStringRef s = CFAttributedStringCreateMutable(NULL, 0);
	for (long i = 0; i < _count; i++) {
		NSString *t = [_texts objectAtIndex:i];
		if ([t length] == 0) continue;
		CFIndex at = CFAttributedStringGetLength(s);
		CFAttributedStringReplaceString(s, CFRangeMake(at, 0), (CFStringRef)t);
		CFRange rg = CFRangeMake(at, [t length]);
		CTFontRef f = makeFont(&_runs[i], scale);
		CFAttributedStringSetAttribute(s, rg, kCTFontAttributeName, f);
		/* characters the font has no glyph for take the font the system falls back to */
		CFCharacterSetRef have = CTFontCopyCharacterSet(f);
		if (have) {
			for (CFIndex k = 0; k < rg.length;) {
				UTF32Char ch = [t characterAtIndex:k];
				CFIndex n = 1;
				if (CFStringIsSurrogateHighCharacter(ch) && k + 1 < rg.length) { ch = CFStringGetLongCharacterForSurrogatePair(ch, [t characterAtIndex:k + 1]); n = 2; }
				if (ch > 0x20 && !CFCharacterSetIsLongCharacterMember(have, ch)) {
					CFRange one = CFRangeMake(k, n);
					CTFontRef fb = CTFontCreateForString(f, (CFStringRef)t, one);
					if (fb && fb != f) CFAttributedStringSetAttribute(s, CFRangeMake(at + k, n), kCTFontAttributeName, fb);
				}
				k += n;
			}
			CFRelease(have);
		}
		CGColorRef col = CGColorCreateGenericRGB(_runs[i].r, _runs[i].g, _runs[i].b, _runs[i].a);
		CFAttributedStringSetAttribute(s, rg, kCTForegroundColorAttributeName, col);
		CGColorRelease(col);
		double kern = (_runs[i].tracking + _runs[i].kerning) * scale;
		if (kern != 0) {
			CFNumberRef n = CFNumberCreate(NULL, kCFNumberDoubleType, &kern);
			CFAttributedStringSetAttribute(s, rg, kCTKernAttributeName, n);
			CFRelease(n);
		}
	}
	return s;
}

/* a line that wrapped does not count the space it broke at, the last line of a paragraph keeps its own */
static double lineWidthOf(CTLineRef l, BOOL wrapped) {
	double w = CTLineGetTypographicBounds(l, NULL, NULL, NULL);
	return wrapped ? w - CTLineGetTrailingWhitespaceWidth(l) : w;
}

static PDLine makeLine(CTLineRef l, BOOL wrapped) {
	PDLine r;
	double a, d, g;
	CTLineGetTypographicBounds(l, &a, &d, &g);
	r.line = l; r.width = lineWidthOf(l, wrapped); r.ascent = a; r.descent = d;
	r.height = ceil(a + d + g);
	return r;
}

/* lays the lines out at one font scale, returns the number of lines and whether text was cut off */
- (long)layoutScale:(double)scale width:(double)width limit:(long)limit truncation:(int)trunc lines:(PDLine **)out cut:(BOOL *)cut {
	CFAttributedStringRef str = [self copyStringScale:scale];
	CFIndex total = CFAttributedStringGetLength(str);
	long cap = 16, n = 0;
	PDLine *lines = malloc(sizeof(PDLine) * cap);
	*cut = NO;
	CFStringRef plain = CFAttributedStringGetString(str);
	CFIndex pstart = 0;
	BOOL done = NO;
	CTFontRef base = _count ? makeFont(&_runs[0], scale) : makeFont(&(PDTextRun){.size = 13, .weight = 400}, scale);
	if (total == 0) {
		/* an empty text is one line of a fixed height whatever its font */
		PDLine e; e.line = NULL; e.width = 0; e.ascent = CTFontGetAscent(base); e.descent = CTFontGetDescent(base); e.height = 14;
		lines[n++] = e;
		done = YES;
	}
	while (!done) {
		/* the next paragraph */
		CFIndex pend = pstart;
		while (pend < total && CFStringGetCharacterAtIndex(plain, pend) != '\n') pend++;
		CFIndex plen = pend - pstart;
		BOOL last = pend >= total;
		CTTypesetterRef ts = NULL;
		if (plen > 0) {
			CFAttributedStringRef sub = CFAttributedStringCreateWithSubstring(NULL, str, CFRangeMake(pstart, plen));
			ts = CTTypesetterCreateWithAttributedString(sub);
			CFRelease(sub);
		}
		CFIndex start = 0;
		if (plen == 0) {
			if (n == cap) { cap *= 2; lines = realloc(lines, sizeof(PDLine) * cap); }
			PDLine e; e.line = NULL; e.width = 0; e.ascent = CTFontGetAscent(base); e.descent = CTFontGetDescent(base);
			e.height = ceil(e.ascent + e.descent + CTFontGetLeading(base));
			lines[n++] = e;
			if (limit > 0 && n >= limit && !last) { *cut = YES; done = YES; }
		}
		while (start < plen && !done) {
			CFIndex cnt = CTTypesetterSuggestLineBreak(ts, start, width < 0 ? 1e9 : width);
			if (cnt <= 0) cnt = 1;
			if (start + cnt > plen) cnt = plen - start;
			BOOL lastLine = (limit > 0 && n + 1 >= limit);
			BOOL more = (start + cnt < plen) || !last;
			CTLineRef l;
			if (lastLine && more) {
				*cut = YES;
				l = CTTypesetterCreateLine(ts, CFRangeMake(start, plen - start));
				if (width >= 0) {
					CFStringRef fk[] = {kCTFontAttributeName}; CFTypeRef fv[] = {(CFTypeRef)base};
					CFDictionaryRef fd = CFDictionaryCreate(NULL, (const void **)fk, (const void **)fv, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
					CFAttributedStringRef ta = CFAttributedStringCreate(NULL, CFSTR("\xE2\x80\xA6"), fd);
					CTLineRef tok = CTLineCreateWithAttributedString(ta);
					CFRelease(ta); CFRelease(fd);
					CTLineTruncationType tt = trunc == 1 ? kCTLineTruncationStart : trunc == 2 ? kCTLineTruncationMiddle : kCTLineTruncationEnd;
					CTLineRef t2 = CTLineCreateTruncatedLine(l, width, tt, tok);
					if (t2) { CFRelease(l); l = t2; }
					CFRelease(tok);
				}
				done = YES;
			} else {
				l = CTTypesetterCreateLine(ts, CFRangeMake(start, cnt));
			}
			if (n == cap) { cap *= 2; lines = realloc(lines, sizeof(PDLine) * cap); }
			lines[n++] = makeLine(l, start + cnt < plen);
			start += cnt;
		}
		if (ts) CFRelease(ts);
		if (last) done = YES;
		pstart = pend + 1;
	}
	CFRelease(str);
	*out = lines;
	return n;
}

- (long)layoutWidth:(double)width limit:(long)limit truncation:(int)trunc minScale:(double)minScale lines:(PDLine **)out {
	BOOL cut = NO;
	double scale = 1;
	long n = [self layoutScale:scale width:width limit:limit truncation:trunc lines:out cut:&cut];
	while (minScale < 1 && width >= 0 && scale > minScale + 1e-9) {
		BOOL fits = !cut;
		for (long i = 0; i < n && fits; i++) if ((*out)[i].width > width + 0.01) fits = NO;
		if (fits) break;
		for (long i = 0; i < n; i++) if ((*out)[i].line) CFRelease((*out)[i].line);
		free(*out);
		scale = fmax(minScale, scale - 0.05);
		n = [self layoutScale:scale width:width limit:limit truncation:trunc lines:out cut:&cut];
	}
	return n;
}

static void freeLines(PDLine *lines, long n) {
	for (long i = 0; i < n; i++) if (lines[i].line) CFRelease(lines[i].line);
	free(lines);
}

- (PDTextMetrics)measureWidth:(double)width limit:(long)limit truncation:(int)trunc spacing:(double)spacing minScale:(double)minScale {
	PDLine *lines;
	long n = [self layoutWidth:width limit:limit truncation:trunc minScale:minScale lines:&lines];
	PDTextMetrics m = {0, 0, 0, 0, n};
	double y = 0;
	for (long i = 0; i < n; i++) {
		if (lines[i].width > m.width) m.width = lines[i].width;
		if (i == 0) m.firstBaseline = lines[i].ascent;
		if (i == n - 1) m.lastBaseline = y + lines[i].ascent;
		y += lines[i].height + (i < n - 1 ? spacing : 0);
	}
	m.height = y;
	freeLines(lines, n);
	return m;
}

- (void)drawIn:(id)ctx x:(double)x y:(double)y boxWidth:(double)boxWidth width:(double)width limit:(long)limit truncation:(int)trunc spacing:(double)spacing minScale:(double)minScale alignment:(int)alignment {
	PDLine *lines;
	long n = [self layoutWidth:width limit:limit truncation:trunc minScale:minScale lines:&lines];
	CGContextRef c = (CGContextRef)ctx;
	CGContextSaveGState(c);
	CGContextSetTextMatrix(c, CGAffineTransformMake(1, 0, 0, -1, 0, 0));
	double top = y;
	for (long i = 0; i < n; i++) {
		if (lines[i].line) {
			double dx = alignment == 1 ? (boxWidth - lines[i].width) / 2 : alignment == 2 ? boxWidth - lines[i].width : 0;
			CGContextSetTextPosition(c, x + dx, top + lines[i].ascent);
			CTLineDraw(lines[i].line, c);
		}
		top += lines[i].height + spacing;
	}
	CGContextRestoreGState(c);
	freeLines(lines, n);
}
@end

void PDCtxSave(id ctx) { CGContextSaveGState((CGContextRef)ctx); }
void PDCtxRestore(id ctx) { CGContextRestoreGState((CGContextRef)ctx); }
void PDCtxAlpha(id ctx, double a) { CGContextSetAlpha((CGContextRef)ctx, a); }
void PDCtxClipRect(id ctx, double x, double y, double w, double h) { CGContextClipToRect((CGContextRef)ctx, CGRectMake(x, y, w, h)); }

static void addPath(CGContextRef c, const double *el, long n) {
	CGContextBeginPath(c);
	for (long i = 0; i < n; i++) {
		const double *e = el + i * 7;
		switch ((int)e[0]) {
		case 0: CGContextMoveToPoint(c, e[1], e[2]); break;
		case 1: CGContextAddLineToPoint(c, e[1], e[2]); break;
		case 2: CGContextAddQuadCurveToPoint(c, e[1], e[2], e[3], e[4]); break;
		case 3: CGContextAddCurveToPoint(c, e[1], e[2], e[3], e[4], e[5], e[6]); break;
		default: CGContextClosePath(c); break;
		}
	}
}

void PDCtxClipPath(id ctx, const double *el, long n) { CGContextRef c = (CGContextRef)ctx; addPath(c, el, n); CGContextClip(c); }
void PDCtxFillRect(id ctx, double x, double y, double w, double h, double r, double g, double b, double a) {
	CGContextRef c = (CGContextRef)ctx;
	CGContextSetRGBFillColor(c, r, g, b, a);
	CGContextFillRect(c, CGRectMake(x, y, w, h));
}
void PDCtxFillPath(id ctx, const double *el, long n, double r, double g, double b, double a, int evenOdd) {
	CGContextRef c = (CGContextRef)ctx;
	CGContextSetRGBFillColor(c, r, g, b, a);
	addPath(c, el, n);
	if (evenOdd) CGContextEOFillPath(c); else CGContextFillPath(c);
}
void PDCtxStrokePath(id ctx, const double *el, long n, double lw, double r, double g, double b, double a) {
	CGContextRef c = (CGContextRef)ctx;
	CGContextSetRGBStrokeColor(c, r, g, b, a);
	CGContextSetLineWidth(c, lw);
	addPath(c, el, n);
	CGContextStrokePath(c);
}

BOOL PDSnapshotPNG(id view, const char *path) {
	NSView *v = (NSView *)view;
	NSBitmapImageRep *rep = [v bitmapImageRepForCachingDisplayInRect:[v bounds]];
	if (!rep) return NO;
	[v cacheDisplayInRect:[v bounds] toBitmapImageRep:rep];
	NSData *d = [rep representationUsingType:NSPNGFileType properties:nil];
	return d ? [d writeToFile:[NSString stringWithUTF8String:path] atomically:NO] : NO;
}

@interface PDControlTarget : NSObject {
@public
	int kind;
	void (^voidBlock)(void);
	void (^boolBlock)(BOOL);
	void (^textBlock)(const char *);
	void (^numBlock)(double);
	void (^submitBlock)(void);
}
- (void)fire:(id)sender;
- (void)controlTextDidChange:(NSNotification *)note;
@end

@implementation PDControlTarget
- (void)dealloc {
	[voidBlock release]; [boolBlock release]; [textBlock release]; [numBlock release]; [submitBlock release];
	[super dealloc];
}
- (void)fire:(id)sender {
	switch (kind) {
	case 0: if (voidBlock) voidBlock(); break;
	case 1: if (boolBlock) boolBlock([(NSButton *)sender state] != 0); break;
	case 2:
		if (textBlock) textBlock([[(NSTextField *)sender stringValue] UTF8String]);
		if (submitBlock) submitBlock();
		break;
	case 3: if (numBlock) numBlock([(NSSlider *)sender doubleValue]); break;
	case 4: if (numBlock) numBlock((double)([(NSPopUpButton *)sender indexOfSelectedItem] - 1)); break;
	}
}
- (void)controlTextDidChange:(NSNotification *)note {
	if (kind == 2 && textBlock) textBlock([[(NSTextField *)[note object] stringValue] UTF8String]);
}
- (void)textDidChange:(NSNotification *)note {
	if (kind == 5 && textBlock) textBlock([[(NSTextView *)[note object] string] UTF8String]);
}
@end

@interface PDHitView : NSView {
@public
	void (^pointer)(int, double, double, long);
	void (^scroll)(double, double, double);
}
@end

@implementation PDHitView
- (BOOL)isFlipped { return YES; }
- (BOOL)acceptsFirstMouse:(NSEvent *)e { return YES; }
- (void)mouseDown:(NSEvent *)e {
	NSPoint p = [self convertPoint:[e locationInWindow] fromView:nil];
	if (pointer) pointer(0, p.x, p.y, [e clickCount]);
}
- (void)mouseDragged:(NSEvent *)e {
	NSPoint p = [self convertPoint:[e locationInWindow] fromView:nil];
	if (pointer) pointer(1, p.x, p.y, 0);
}
- (void)mouseUp:(NSEvent *)e {
	NSPoint p = [self convertPoint:[e locationInWindow] fromView:nil];
	if (pointer) pointer(2, p.x, p.y, 0);
}
- (void)scrollWheel:(NSEvent *)e {
	NSPoint p = [self convertPoint:[e locationInWindow] fromView:nil];
	if (scroll) scroll(p.x, p.y, [e deltaY]);
}
- (void)dealloc { [pointer release]; [scroll release]; [super dealloc]; }
@end

@interface PDMenuTarget : NSObject { @public void (^select)(long); }
- (void)pick:(id)sender;
@end
@implementation PDMenuTarget
- (void)pick:(id)sender { if (select) select([sender tag]); }
- (void)dealloc { [select release]; [super dealloc]; }
@end

void PDMenuInstall(const char *title, const char *const *titles, const char *const *keys, long count, void (^select)(long)) {
	NSMenu *main = [NSApp mainMenu];
	if (!main) { main = [[[NSMenu alloc] initWithTitle:@"Main"] autorelease]; [NSApp setMainMenu:main]; }
	NSString *t = [NSString stringWithUTF8String:title];
	NSMenu *sub = [[[NSMenu alloc] initWithTitle:t] autorelease];
	PDMenuTarget *target = [[PDMenuTarget alloc] init];
	target->select = [select copy];
	for (long i = 0; i < count; i++) {
		if (strcmp(titles[i], "-") == 0) { [sub addItem:[NSMenuItem separatorItem]]; continue; }
		const char *k = keys[i];
		NSString *key = @"";
		const char *plus = strrchr(k, '+');
		key = [NSString stringWithUTF8String:plus ? plus + 1 : k];
		NSMenuItem *it = [[[NSMenuItem alloc] initWithTitle:[NSString stringWithUTF8String:titles[i]] action:@selector(pick:) keyEquivalent:key] autorelease];
		[it setTarget:target];
		[it setTag:i];
		if (strstr(k, "cmd+")) [it setKeyEquivalentModifierMask:NSCommandKeyMask];
		[sub addItem:it];
	}
	NSMenuItem *top = [[[NSMenuItem alloc] initWithTitle:t action:NULL keyEquivalent:@""] autorelease];
	[top setSubmenu:sub];
	[main addItem:top];
}

/* the frame for a control's alignment rect, with the shadow room a push bezel keeps when AppKit does not add it itself */
static NSRect PDFrameForAlignment(NSControl *c, NSRect r) {
	NSRect f = [c frameForAlignmentRect:r];
	if (NSEqualRects(f, r)) f = NSInsetRect(r, -10, -6);
	return f;
}

PDSize PDControlSize(int kind, const char *title) {
	NSControl *c = nil;
	switch (kind) {
	case 0: { NSButton *b = [[NSButton alloc] initWithFrame:NSMakeRect(0, 0, 10, 10)]; [b setTitle:[NSString stringWithUTF8String:title ? title : ""]]; [b setBezelStyle:NSRoundedBezelStyle]; c = b; break; }
	case 1: { NSButton *b = [[NSButton alloc] initWithFrame:NSMakeRect(0, 0, 10, 10)]; [b setButtonType:NSSwitchButton]; [b setTitle:@""]; c = b; break; }
	case 2: { NSTextField *t = [[NSTextField alloc] initWithFrame:NSMakeRect(0, 0, 100, 20)]; [t setStringValue:[NSString stringWithUTF8String:title ? title : ""]]; c = t; break; }
	default: { NSSlider *s = [[NSSlider alloc] initWithFrame:NSMakeRect(0, 0, 100, 20)]; c = s; break; }
	}
	[c sizeToFit];
	NSSize sz = [c frame].size;
	NSRect frame = [c frame];
	NSRect align = [c alignmentRectForFrame:frame];
	BOOL insets = align.size.width != frame.size.width || align.size.height != frame.size.height;
	[c release];
	/* an AppKit that predates NSSliderCell's size says ten thousand points */
	if (sz.height > 200) sz.height = 21;
	if (sz.width > 4000) sz.width = 100;
	/* what layout sees is the control's alignment rect: the frame less the room a bezel keeps for its shadow */
	PDSize r = {sz.width, sz.height};
	switch (kind) {
	case 0: r.w = insets ? align.size.width : sz.width - 20; r.h = insets ? align.size.height : sz.height - 12; break;
	case 1: r.w = sz.width - 11; r.h = sz.height - 2; break;
	case 2: break;
	default: r.h = sz.height - 1; break;
	}
	return r;
}

@implementation PDControlHost {
	NSView *_view;
	PDHitView *_hit;
	NSMutableDictionary *_controls;   /* key -> NSArray { control, target, kind } */
	NSMutableSet *_used;
}

- (instancetype)initWithView:(id)view {
	self = [super init];
	_view = view;
	PDHitView *h = [[PDHitView alloc] initWithFrame:[_view bounds]];
	[_view addSubview:h];
	_hit = h;
	[h release];
	_controls = [[NSMutableDictionary alloc] init];
	_used = [[NSMutableSet alloc] init];
	return self;
}

- (void)dealloc { [_controls release]; [_used release]; [super dealloc]; }

- (void)setPointer:(void (^)(int, double, double, long))pointer scroll:(void (^)(double, double, double))scroll {
	[_hit->pointer release]; _hit->pointer = [pointer copy];
	[_hit->scroll release]; _hit->scroll = [scroll copy];
}

- (void)begin { [_used removeAllObjects]; }

- (void)end {
	[_hit setFrame:[_view bounds]];
	for (NSNumber *k in [_controls allKeys]) {
		if ([_used containsObject:k]) continue;
		NSArray *e = [_controls objectForKey:k];
		NSView *gone = [e objectAtIndex:0];
		/* a view that takes the keyboard focus with it when it goes leaves the window with none, and the next click only sets it again */
		NSWindow *w = [gone window];
		id fr = [w firstResponder];
		if (w && [fr isKindOfClass:[NSView class]] && [(NSView *)fr isDescendantOf:gone]) [w makeFirstResponder:w];
		[gone removeFromSuperview];
		[_controls removeObjectForKey:k];
	}
}

- (NSArray *)entryKey:(long)key kind:(int)kind make:(NSControl *(^)(void))make {
	NSNumber *k = [NSNumber numberWithLong:key];
	NSArray *e = [_controls objectForKey:k];
	if (e && [[e objectAtIndex:2] intValue] != kind) { [(NSView *)[e objectAtIndex:0] removeFromSuperview]; [_controls removeObjectForKey:k]; e = nil; }
	if (!e) {
		NSControl *c = make();
		PDControlTarget *t = [[[PDControlTarget alloc] init] autorelease];
		t->kind = kind;
		[c setTarget:t];
		[c setAction:@selector(fire:)];
		[_view addSubview:c];
		e = [NSArray arrayWithObjects:c, t, [NSNumber numberWithInt:kind], nil];
		[_controls setObject:e forKey:k];
		[c release];
	}
	[_used addObject:k];
	return e;
}

- (void)buttonKey:(long)key title:(const char *)title frame:(CGRect)frame enabled:(BOOL)enabled action:(void (^)(void))action {
	NSArray *e = [self entryKey:key kind:0 make:^NSControl *{
		NSButton *b = [[NSButton alloc] initWithFrame:NSMakeRect(0, 0, 10, 10)];
		[b setBezelStyle:NSRoundedBezelStyle];
		return b;
	}];
	NSButton *b = [e objectAtIndex:0]; PDControlTarget *t = [e objectAtIndex:1];
	[t->voidBlock release]; t->voidBlock = [action copy];
	NSString *ts = [NSString stringWithUTF8String:title ? title : ""];
	if (![[b title] isEqualToString:ts]) [b setTitle:ts];
	[b setEnabled:enabled];
	[b setFrame:PDFrameForAlignment(b, NSMakeRect(frame.origin.x, frame.origin.y, frame.size.width, frame.size.height))];
	if (title && !title[0]) { [b setBordered:NO]; [b setTransparent:YES]; }
}

- (void)checkboxKey:(long)key on:(BOOL)on frame:(CGRect)frame enabled:(BOOL)enabled action:(void (^)(BOOL))action {
	NSArray *e = [self entryKey:key kind:1 make:^NSControl *{
		NSButton *b = [[NSButton alloc] initWithFrame:NSMakeRect(0, 0, 16, 16)];
		[b setButtonType:NSSwitchButton];
		[b setTitle:@""];
		return b;
	}];
	NSButton *b = [e objectAtIndex:0]; PDControlTarget *t = [e objectAtIndex:1];
	[t->boolBlock release]; t->boolBlock = [action copy];
	if (([b state] != 0) != on) [b setState:on ? 1 : 0];
	[b setEnabled:enabled];
	[b setFrame:NSMakeRect(frame.origin.x, frame.origin.y, frame.size.width, frame.size.height)];
}

- (void)textKey:(long)key text:(const char *)text placeholder:(const char *)placeholder frame:(CGRect)frame enabled:(BOOL)enabled change:(void (^)(const char *))change submit:(void (^)(void))submit {
	NSArray *e = [self entryKey:key kind:2 make:^NSControl *{
		NSTextField *f = [[NSTextField alloc] initWithFrame:NSMakeRect(0, 0, 100, 22)];
		[f setEditable:YES]; [f setBezeled:YES]; [f setDrawsBackground:YES];
		return f;
	}];
	NSTextField *f = [e objectAtIndex:0]; PDControlTarget *t = [e objectAtIndex:1];
	[t->textBlock release]; t->textBlock = [change copy];
	[t->submitBlock release]; t->submitBlock = [submit copy];
	[f setDelegate:t];
	[f setBackgroundColor:[NSColor whiteColor]];
	[f setTextColor:[NSColor blackColor]];
	NSString *s = [NSString stringWithUTF8String:text ? text : ""];
	if (![[f stringValue] isEqualToString:s]) [f setStringValue:s];
	if ([f respondsToSelector:@selector(setPlaceholderString:)]) [f setPlaceholderString:[NSString stringWithUTF8String:placeholder ? placeholder : ""]];
	[f setEnabled:enabled];
	[f setFrame:NSMakeRect(frame.origin.x, frame.origin.y, frame.size.width, frame.size.height)];
}

- (void)sliderKey:(long)key value:(double)value min:(double)min max:(double)max frame:(CGRect)frame enabled:(BOOL)enabled change:(void (^)(double))change {
	NSArray *e = [self entryKey:key kind:3 make:^NSControl *{
		return [[NSSlider alloc] initWithFrame:NSMakeRect(0, 0, 100, 20)];
	}];
	NSSlider *s = [e objectAtIndex:0]; PDControlTarget *t = [e objectAtIndex:1];
	[t->numBlock release]; t->numBlock = [change copy];
	[s setMinValue:min]; [s setMaxValue:max];
	if ([s doubleValue] != value) [s setDoubleValue:value];
	[s setEnabled:enabled];
	[s setFrame:NSMakeRect(frame.origin.x, frame.origin.y, frame.size.width, frame.size.height)];
}

- (void)menuKey:(long)key title:(const char *)title items:(const char *const *)items count:(long)count frame:(CGRect)frame enabled:(BOOL)enabled select:(void (^)(long))select {
	NSArray *e = [self entryKey:key kind:4 make:^NSControl *{
		NSPopUpButton *b = [[NSPopUpButton alloc] initWithFrame:NSMakeRect(0, 0, 80, 22) pullsDown:YES];
		return b;
	}];
	NSPopUpButton *b = [e objectAtIndex:0]; PDControlTarget *t = [e objectAtIndex:1];
	[t->numBlock release];
	t->numBlock = [^(double v) { if (select) select((long)v); } copy];
	t->kind = 4;
	[b removeAllItems];
	[b addItemWithTitle:[NSString stringWithUTF8String:title]];
	for (long i = 0; i < count; i++) { if (strcmp(items[i], "-") != 0) [b addItemWithTitle:[NSString stringWithUTF8String:items[i]]]; }
	[b setEnabled:enabled];
	[b setFrame:PDFrameForAlignment(b, NSMakeRect(frame.origin.x, frame.origin.y, frame.size.width, frame.size.height))];
}

- (void)embedKey:(long)key view:(id)view frame:(CGRect)frame {
	NSNumber *k = [NSNumber numberWithLong:key];
	NSArray *e = [_controls objectForKey:k];
	if (e && [e objectAtIndex:0] != view) { [(NSView *)[e objectAtIndex:0] removeFromSuperview]; [_controls removeObjectForKey:k]; e = nil; }
	if (!e) {
		[_view addSubview:view];
		[_controls setObject:[NSArray arrayWithObjects:view, [NSNull null], [NSNumber numberWithInt:6], nil] forKey:k];
	}
	[_used addObject:k];
	[(NSView *)view setFrame:NSMakeRect(frame.origin.x, frame.origin.y, frame.size.width, frame.size.height)];
}

- (void)editorKey:(long)key text:(const char *)text frame:(CGRect)frame enabled:(BOOL)enabled change:(void (^)(const char *))change {
	NSNumber *k = [NSNumber numberWithLong:key];
	NSArray *e = [_controls objectForKey:k];
	if (!e) {
		NSScrollView *sv = [[NSScrollView alloc] initWithFrame:NSMakeRect(0, 0, 100, 100)];
		[sv setHasVerticalScroller:YES];
		[sv setBorderType:NSBezelBorder];
		NSTextView *tv = [[NSTextView alloc] initWithFrame:NSMakeRect(0, 0, 100, 100)];
		[tv setMinSize:NSMakeSize(0, 0)];
		[tv setMaxSize:NSMakeSize(1e7, 1e7)];
		[tv setVerticallyResizable:YES];
		[tv setHorizontallyResizable:NO];
		[tv setAutoresizingMask:NSViewWidthSizable];
		[tv setBackgroundColor:[NSColor whiteColor]];
		[tv setTextColor:[NSColor blackColor]];
		PDControlTarget *t = [[[PDControlTarget alloc] init] autorelease];
		t->kind = 5;
		[tv setDelegate:t];
		[sv setDocumentView:tv];
		[_view addSubview:sv];
		e = [NSArray arrayWithObjects:sv, t, [NSNumber numberWithInt:5], tv, nil];
		[_controls setObject:e forKey:k];
		[tv release]; [sv release];
	}
	[_used addObject:k];
	NSScrollView *sv = [e objectAtIndex:0]; PDControlTarget *t = [e objectAtIndex:1]; NSTextView *tv = [e objectAtIndex:3];
	[t->textBlock release]; t->textBlock = [change copy];
	NSString *s = [NSString stringWithUTF8String:text ? text : ""];
	if (![[tv string] isEqualToString:s]) [tv setString:s];
	[sv setFrame:NSMakeRect(frame.origin.x, frame.origin.y, frame.size.width, frame.size.height)];
	[tv setEditable:enabled];
}

- (BOOL)simulateKey:(long)key text:(const char *)text value:(double)value {
	NSArray *e = [_controls objectForKey:[NSNumber numberWithLong:key]];
	if (!e) return NO;
	NSControl *c = [e objectAtIndex:0];
	PDControlTarget *t = [e objectAtIndex:1];
	switch (t->kind) {
	case 0: [(NSButton *)c performClick:nil]; break;
	case 1: [(NSButton *)c performClick:nil]; break;
	case 2:
		[(NSTextField *)c setStringValue:[NSString stringWithUTF8String:text ? text : ""]];
		[t controlTextDidChange:[NSNotification notificationWithName:@"NSControlTextDidChangeNotification" object:c]];
		break;
	case 3: [(NSSlider *)c setDoubleValue:value]; [t fire:c]; break;
	}
	return YES;
}

- (long)count { return (long)[_controls count]; }

- (long)keyAtIndex:(long)i kind:(int *)kind {
	NSArray *keys = [[_controls allKeys] sortedArrayUsingSelector:@selector(compare:)];
	if (i >= (long)[keys count]) return 0;
	NSNumber *k = [keys objectAtIndex:i];
	if (kind) *kind = [[[_controls objectForKey:k] objectAtIndex:2] intValue];
	return [k longValue];
}
@end

void PDOpenURL(const char *utf8) {
	NSURL *url = [NSURL URLWithString:[NSString stringWithUTF8String:utf8]];

	if (url) [[NSWorkspace sharedWorkspace] openURL:url];
}

#include <os/log.h>
void *PDRuntimeIssuesLog(void) {
    static os_log_t log;
    if (!log) log = os_log_create("com.apple.SwiftUI", "Runtime Issues");
    return (void *)log;
}
