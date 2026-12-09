// mactor.swift - checks that Swift concurrency hops back to the main actor while AppKit runs the main run loop
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// prints one line per check, then "mactor: done n/4" and quits
import AppKit

final class Delegate: NSObject, NSApplicationDelegate {
	var passed = 0
	func pass(_ what: String) {
		passed += 1
		NSLog("%@", "mactor: \(what) ok")
		if passed == 4 { NSLog("%@", "mactor: done 4/4"); NSApp.terminate(nil) }
	}
	@objc func applicationDidFinishLaunching(_ note: Notification) {
		NSLog("%@", "mactor: launched")
		// the checks start from a timer, the way a click handler runs inside the event loop
		Timer.scheduledTimer(withTimeInterval: 0.5, repeats: false) { _ in self.start() }
		DispatchQueue.main.asyncAfter(deadline: .now() + 20) { NSLog("%@", "mactor: done \(self.passed)/4") }
	}
	func start() {
		Task { @MainActor in
			await Task.yield()
			self.pass("Task @MainActor yield")
		}
		Task.detached {
			await MainActor.run { self.pass("Task.detached MainActor.run") }
		}
		Task.detached {
			try? await Task.sleep(nanoseconds: 100_000_000)
			await self.hop()
		}
		DispatchQueue.main.async { self.pass("DispatchQueue.main.async") }
	}
	@MainActor func hop() { pass("await @MainActor method after sleep") }
}

@main
enum MActor {
	static func main() {
		let delegate = Delegate()
		let app = NSApplication.shared
		app.setActivationPolicy(.regular)
		app.delegate = delegate
		withExtendedLifetime(delegate) { app.run() }
	}
}
