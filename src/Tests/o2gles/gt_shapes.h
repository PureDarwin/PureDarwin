// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// the shapes both the real Quartz and our Onyx2D draw, so their pixels can be compared
#define GW 320
#define GH 240
static void gtDraw(CGContextRef c)
{
    CGContextSetRGBFillColor(c, 1, 1, 1, 1);
    CGContextFillRect(c, CGRectMake(0, 0, GW, GH));
    CGContextSetShouldAntialias(c, 1);
    // filled ellipse with fractional edges
    CGContextSetRGBFillColor(c, 0, 0, 0, 1);
    CGContextBeginPath(c);
    CGContextAddEllipseInRect(c, CGRectMake(10.3, 150.7, 100.4, 60.2));
    CGContextFillPath(c);
    // 1 px ellipse stroke
    CGContextSetRGBStrokeColor(c, 0, 0, 0, 1);
    CGContextSetLineWidth(c, 1);
    CGContextBeginPath(c);
    CGContextAddEllipseInRect(c, CGRectMake(130.5, 150.5, 100, 28));
    CGContextStrokePath(c);
    // 3 px ellipse stroke
    CGContextSetLineWidth(c, 3);
    CGContextBeginPath(c);
    CGContextAddEllipseInRect(c, CGRectMake(130.5, 190.5, 90, 40));
    CGContextStrokePath(c);
    // a curve with 6 px stroke
    CGContextSetLineWidth(c, 6);
    CGContextBeginPath(c);
    CGContextMoveToPoint(c, 10, 20);
    CGContextAddCurveToPoint(c, 60, 120, 120, -40, 170, 80);
    CGContextStrokePath(c);
    // a half pixel rect and a triangle
    CGContextSetRGBFillColor(c, 0, 0, 0, 1);
    CGContextFillRect(c, CGRectMake(190.5, 40.25, 40.25, 30.5));
    CGContextBeginPath(c);
    CGContextMoveToPoint(c, 250, 20);
    CGContextAddLineToPoint(c, 310, 60);
    CGContextAddLineToPoint(c, 265, 100);
    CGContextClosePath(c);
    CGContextFillPath(c);
    // a rounded stroke with joins
    CGContextSetLineWidth(c, 2);
    CGContextBeginPath(c);
    CGContextMoveToPoint(c, 240, 130);
    CGContextAddLineToPoint(c, 280, 200);
    CGContextAddLineToPoint(c, 310, 140);
    CGContextStrokePath(c);
}
