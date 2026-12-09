// hostwin.swift - SwiftUI in an AppKit window through NSHostingController, the way AppKit apps embed it
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// PD_HOSTWIN_FULLSIZE=1 uses a full-size content view under a transparent titlebar, PD_HOSTWIN_LAYER=1 makes the
// hosting view layer-backed, PD_HOSTWIN_EFFECT=1 puts it inside an NSVisualEffectView, PD_HOSTWIN_METAL=1 makes
// (PD_HOSTWIN_STYLE=hex sets the style mask exactly, PD_HOSTWIN_DARK=1 uses the dark appearance)
// the Metal device first, as apps that also use the GPU do
import AppKit
import SwiftUI

struct Panel: View {
	var body: some View {
		VStack(alignment: .leading, spacing: 10) {
			Text("Hosted in AppKit").font(.title)
			Text("This text comes from a SwiftUI view inside an NSHostingController.")
			RoundedRectangle(cornerRadius: 8).fill(Color.blue).frame(width: 120, height: 40)
		}
		.padding(20)
		.fixedSize()
	}
}

final class Delegate: NSObject, NSApplicationDelegate {
	var window: NSWindow?
	@objc func applicationDidFinishLaunching(_ note: Notification) {
		NSLog("%@", "hostwin: did finish launching")
		var style: NSWindow.StyleMask = [.titled, .closable]
		let fullSize = ProcessInfo.processInfo.environment["PD_HOSTWIN_FULLSIZE"] != nil
		if fullSize { style.insert(.fullSizeContentView) }
		if let raw = ProcessInfo.processInfo.environment["PD_HOSTWIN_STYLE"], let v = UInt(raw, radix: 16) { style = NSWindow.StyleMask(rawValue: v) }
		let w = NSWindow(contentRect: NSRect(x: 0, y: 0, width: 10, height: 10), styleMask: style, backing: .buffered, defer: false)
		if fullSize { w.titlebarAppearsTransparent = true; w.titleVisibility = .hidden }
		w.title = "Hosting"
		let env = ProcessInfo.processInfo.environment
		if env["PD_HOSTWIN_METAL"] != nil, let h = dlopen("/System/Library/Frameworks/Metal.framework/Metal", RTLD_NOW), let f = dlsym(h, "MTLCreateSystemDefaultDevice") {
			typealias Make = @convention(c) () -> Unmanaged<AnyObject>?
			let device = unsafeBitCast(f, to: Make.self)()
			NSLog("%@", "hostwin: metal device \(device != nil)")
		}
		let hc = NSHostingController(rootView: Panel())
		if env["PD_HOSTWIN_LAYER"] != nil { hc.view.wantsLayer = true }
		if env["PD_HOSTWIN_EFFECT"] != nil {
			let fx = NSVisualEffectView(frame: NSRect(x: 0, y: 0, width: 460, height: 200))
			fx.material = .windowBackground
			hc.view.frame = fx.bounds
			fx.addSubview(hc.view)
			w.contentView = fx
		} else {
			w.contentViewController = hc
		}
		w.center()
		w.makeKeyAndOrderFront(nil)
		window = w
		NSLog("%@", "hostwin: window \(w.frame) visible \(w.isVisible) content \(type(of: w.contentView!)) \(w.contentView!.frame)")
	}
}

@main
enum HostWin {
	static func main() {
		NSLog("%@", "hostwin: main")
		let app = NSApplication.shared
		let delegate = Delegate()
		app.delegate = delegate
		app.setActivationPolicy(.regular)
		if ProcessInfo.processInfo.environment["PD_HOSTWIN_DARK"] != nil { app.appearance = NSAppearance(named: .darkAqua) }
		NSLog("%@", "hostwin: delegate set \(app.delegate != nil)")
		withExtendedLifetime(delegate) { app.run() }
	}
}
