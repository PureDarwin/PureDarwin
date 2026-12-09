// navdemo.swift - SwiftUI sample app: a scrolling list that pushes a detail view with a menu, popped with Back
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
import SwiftUI

struct Item: Hashable { let n: Int }

struct Detail: View {
	let item: Item
	@State private var picked = "none"
	var body: some View {
		VStack(spacing: 12) {
			Text("Detail \(item.n)").font(.title2).bold()
			Menu("Actions") {
				Button("First") { picked = "first" }
				Button("Second") { picked = "second" }
			}
			Text("picked: \(picked)")
		}
		.padding(20)
	}
}

struct NavDemo: View {
	var body: some View {
		NavigationStack {
			ScrollView {
				VStack(alignment: .leading, spacing: 4) {
					ForEach(1..<41) { i in
						NavigationLink(value: Item(n: i)) { Text("Row \(i)").padding(4) }
					}
				}
				.padding(8)
			}
			.navigationDestination(for: Item.self) { Detail(item: $0) }
			.navigationTitle("Items")
		}
		.frame(width: 320, height: 300)
	}
}

@main
struct NavDemoApp: App {
	var body: some Scene { WindowGroup("Nav") { NavDemo() } }
}
