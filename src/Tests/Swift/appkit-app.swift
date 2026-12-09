// appkit-app.swift - Swift AppKit smoke app: a window with a button, a text field and a view that draws with CoreGraphics, an @Observable model behind them
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
import Foundation
import AppKit
import Observation

@Observable
final class Counter {
	var count = 0
}

final class Controller: NSObject {
	let model = Counter()
	var field: NSTextField?

	@objc func pressed(_ sender: Any?) {
		model.count += 1
		field?.stringValue = "count \(model.count)"
	}
}

final class CanvasView: NSView {
	var drew = false

	override func draw(_ dirtyRect: NSRect) {
		guard let ctx = NSGraphicsContext.current?.graphicsPort else { return }
		CGContextSetRGBFillColor(ctx, 1, 0, 0, 1)
		CGContextFillRect(ctx, CGRect(origin: CGPoint(x: 10, y: 10), size: CGSize(width: 50, height: 50)))
		drew = true
	}
}

// a view with a natural size of its own
final class SizedView: NSView {
	override var intrinsicContentSize: NSSize { NSSize(width: 120, height: 80) }
}

func check(_ ok: Bool, _ what: String) {
	print(ok ? "PASS \(what)" : "FAIL \(what)")
	if !ok { exit(1) }
}

setbuf(stdout, nil)

let app = NSApplication.shared
let controller = Controller()
let window = NSWindow(contentRect: NSRect(origin: CGPoint(x: 0, y: 0), size: CGSize(width: 320, height: 200)), styleMask: [.titled], backing: .buffered, defer: false)
window.title = "Swift"
let content = window.contentView!
let button = NSButton(frame: NSRect(origin: CGPoint(x: 10, y: 150), size: CGSize(width: 80, height: 24)))
button.title = "Press"
button.target = controller
button.action = #selector(Controller.pressed(_:))
content.addSubview(button)
let field = NSTextField(frame: NSRect(origin: CGPoint(x: 100, y: 150), size: CGSize(width: 120, height: 24)))
field.stringValue = "hello"
controller.field = field
content.addSubview(field)
let canvas = CanvasView(frame: NSRect(origin: CGPoint(x: 10, y: 10), size: CGSize(width: 200, height: 100)))
content.addSubview(canvas)
check(content.subviews.count == 3, "views in the window")

var tracked = 0
withObservationTracking({ _ = controller.model.count }, onChange: { tracked += 1 })
button.performClick(button)
check(field.stringValue as String == "count 1" && controller.model.count == 1, "button click drives the model and the field")
check(tracked == 1, "the model change was observed")

// a plain container laid out by constraints is as tall as what it holds, through a container in between
let outer = NSView(frame: NSRect(origin: CGPoint(x: 0, y: 0), size: CGSize(width: 300, height: 10)))
let middle = NSView(frame: .zero)
let inner = SizedView(frame: .zero)
middle.translatesAutoresizingMaskIntoConstraints = false
inner.translatesAutoresizingMaskIntoConstraints = false
outer.addSubview(middle)
middle.addSubview(inner)
outer.addConstraints([
	NSLayoutConstraint(item: middle, attribute: .left, relatedBy: .equal, toItem: outer, attribute: .left, multiplier: 1, constant: 0),
	NSLayoutConstraint(item: middle, attribute: .top, relatedBy: .equal, toItem: outer, attribute: .top, multiplier: 1, constant: 0),
	NSLayoutConstraint(item: middle, attribute: .width, relatedBy: .equal, toItem: outer, attribute: .width, multiplier: 1, constant: 0),
])
middle.addConstraints([
	NSLayoutConstraint(item: inner, attribute: .left, relatedBy: .equal, toItem: middle, attribute: .left, multiplier: 1, constant: 0),
	NSLayoutConstraint(item: inner, attribute: .right, relatedBy: .equal, toItem: middle, attribute: .right, multiplier: 1, constant: 0),
	NSLayoutConstraint(item: inner, attribute: .top, relatedBy: .equal, toItem: middle, attribute: .top, multiplier: 1, constant: 0),
	NSLayoutConstraint(item: inner, attribute: .bottom, relatedBy: .equal, toItem: middle, attribute: .bottom, multiplier: 1, constant: 0),
])
outer.layoutSubtreeIfNeeded()
check(middle.frame.size.height == 80 && middle.frame.size.width == 300 && inner.frame.size.height == 80, "a constraint container takes the height of what it holds")
print("DONE")
