// counter.swift - SwiftUI sample app, run as a window on the pdlinux desktop (PD_SWIFTUI_SCRIPT drives its controls)
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
import SwiftUI

struct CounterView: View {
	@State private var count = 0

	var body: some View {
		VStack(spacing: 12) {
			Text("Count: \(count)").font(.title)
			HStack {
				Button("Decrement") { count -= 1 }
				Button("Increment") { count += 1 }
			}
		}
		.padding(24)
	}
}

@main
struct CounterApp: App {
	var body: some Scene {
		WindowGroup("Counter") { CounterView() }
	}
}
