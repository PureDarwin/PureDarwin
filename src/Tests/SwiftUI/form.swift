// form.swift - SwiftUI sample app, run as a window on the pdlinux desktop (PD_SWIFTUI_SCRIPT drives its controls)
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
import SwiftUI
import Observation

@Observable
final class Profile {
	var name = ""
	var volume = 30.0
}

struct FormView: View {
	@State private var notifications = false
	@State private var dark = true
	@State private var profile = Profile()

	var body: some View {
		VStack(alignment: .leading, spacing: 10) {
			Text("Settings").font(.title2).bold()
			HStack {
				Text("Name")
				TextField("Your name", text: Bindable(profile).name)
			}
			Toggle("Notifications", isOn: $notifications)
			Toggle("Dark theme", isOn: $dark)
			HStack {
				Text("Volume")
				Slider(value: Bindable(profile).volume, in: 0...100, step: 1)
				Text("\(Int(profile.volume))")
			}
			Text(summary).font(.footnote).foregroundStyle(.secondary)
		}
		.padding(20)
		.frame(width: 360)
	}

	var summary: String {
		"\(profile.name.isEmpty ? "Nobody" : profile.name), notifications \(notifications ? "on" : "off"), \(dark ? "dark" : "light")"
	}
}

@main
struct FormApp: App {
	var body: some Scene {
		WindowGroup("Form") { FormView() }
	}
}
