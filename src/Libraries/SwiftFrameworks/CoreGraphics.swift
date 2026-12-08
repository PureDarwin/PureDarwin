// CoreGraphics.swift - the CoreGraphics module, whose geometry conveniences live in the Foundation module
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
@_exported import Foundation

extension CGMutablePath {
	public func addRelativeArc(center: CGPoint, radius: CGFloat, startAngle: CGFloat, delta: CGFloat, transform: CGAffineTransform = CGAffineTransformIdentity) {
		var t = transform
		CGPathAddArc(self, &t, center.x, center.y, radius, startAngle, startAngle + delta, delta < 0)
	}

	public func addArc(center: CGPoint, radius: CGFloat, startAngle: CGFloat, endAngle: CGFloat, clockwise: Bool, transform: CGAffineTransform = CGAffineTransformIdentity) {
		var t = transform
		CGPathAddArc(self, &t, center.x, center.y, radius, startAngle, endAngle, clockwise)
	}

	public func move(to point: CGPoint, transform: CGAffineTransform = CGAffineTransformIdentity) {
		var t = transform
		CGPathMoveToPoint(self, &t, point.x, point.y)
	}

	public func addLine(to point: CGPoint, transform: CGAffineTransform = CGAffineTransformIdentity) {
		var t = transform
		CGPathAddLineToPoint(self, &t, point.x, point.y)
	}
}

extension CGContext {
	public func addArc(center: CGPoint, radius: CGFloat, startAngle: CGFloat, endAngle: CGFloat, clockwise: Bool) {
		CGContextAddArc(self, center.x, center.y, radius, startAngle, endAngle, clockwise)
	}
}
