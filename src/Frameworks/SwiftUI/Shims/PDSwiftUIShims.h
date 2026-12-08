/* PDSwiftUIShims.h - text layout and drawing helpers the SwiftUI module calls through plain C types
 * Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0 */
#import <Foundation/Foundation.h>

typedef struct {
	const char *utf8;
	double size;
	int weight;      /* 100 ultra light ... 900 black */
	int design;      /* 0 default, 1 serif, 2 rounded, 3 monospaced */
	int italic;
	double tracking;
	double kerning;
	double r, g, b, a;
	const char *fontName;
} PDTextRun;

typedef struct {
	double width, height, firstBaseline, lastBaseline;
	long lines;
} PDTextMetrics;

/* width < 0 lays out without a width limit, truncation 0 tail 1 head 2 middle, limit 0 for no line limit */
@interface PDText : NSObject
+ (PDText *)textWithRuns:(const PDTextRun *)runs count:(long)count;
- (PDTextMetrics)measureWidth:(double)width limit:(long)limit truncation:(int)truncation spacing:(double)spacing minScale:(double)minScale;
- (void)drawIn:(id)ctx x:(double)x y:(double)y boxWidth:(double)boxWidth width:(double)width limit:(long)limit truncation:(int)truncation spacing:(double)spacing minScale:(double)minScale alignment:(int)alignment;
@end

/* path elements are 7 doubles each: kind (0 move, 1 line, 2 quad, 3 curve, 4 close) and three points */
void PDCtxSave(id ctx);
void PDCtxRestore(id ctx);
void PDCtxAlpha(id ctx, double a);
void PDCtxClipRect(id ctx, double x, double y, double w, double h);
void PDCtxClipPath(id ctx, const double *el, long n);
void PDCtxFillRect(id ctx, double x, double y, double w, double h, double r, double g, double b, double a);
void PDCtxFillPath(id ctx, const double *el, long n, double r, double g, double b, double a, int evenOdd);
void PDCtxStrokePath(id ctx, const double *el, long n, double lineWidth, double r, double g, double b, double a);

/* draws a view into a bitmap and writes it as a PNG, for the probe tools */
BOOL PDSnapshotPNG(id view, const char *path);

typedef struct { double w, h; } PDSize;

/* the controls of a view tree as AppKit controls: kind 0 push button, 1 check box, 2 text field, 3 slider */
PDSize PDControlSize(int kind, const char *title);

@interface PDControlHost : NSObject
- (instancetype)initWithView:(id)view;
- (void)begin;
- (void)end;
- (void)buttonKey:(long)key title:(const char *)title frame:(CGRect)frame enabled:(BOOL)enabled action:(void (^)(void))action;
- (void)checkboxKey:(long)key on:(BOOL)on frame:(CGRect)frame enabled:(BOOL)enabled action:(void (^)(BOOL))action;
- (void)textKey:(long)key text:(const char *)text placeholder:(const char *)placeholder frame:(CGRect)frame enabled:(BOOL)enabled change:(void (^)(const char *))change submit:(void (^)(void))submit;
- (void)sliderKey:(long)key value:(double)value min:(double)min max:(double)max frame:(CGRect)frame enabled:(BOOL)enabled change:(void (^)(double))change;
/* what a click, typing or a drag does to the control with this key, for the tools that drive a window without a pointer */
- (BOOL)simulateKey:(long)key text:(const char *)text value:(double)value;
- (void)menuKey:(long)key title:(const char *)title items:(const char *const *)items count:(long)count frame:(CGRect)frame enabled:(BOOL)enabled select:(void (^)(long))select;
- (void)editorKey:(long)key text:(const char *)text frame:(CGRect)frame enabled:(BOOL)enabled change:(void (^)(const char *))change;
/* clicks and scrolls that land on the view and not on a control, in the view's own coordinates */
- (void)setPointer:(void (^)(int phase, double x, double y, long clicks))pointer scroll:(void (^)(double, double, double))scroll;
- (void)embedKey:(long)key view:(id)view frame:(CGRect)frame;
- (long)count;
- (long)keyAtIndex:(long)i kind:(int *)kind;
@end

/* a menu in the menu bar: items are titles, "-" for a separator, with key equivalents like "cmd+n" */
void PDMenuInstall(const char *title, const char *const *titles, const char *const *keys, long count, void (^select)(long));

/* opens a URL in whatever handles it */
void PDOpenURL(const char *utf8);
void *PDRuntimeIssuesLog(void);
