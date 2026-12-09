// notes.swift - SwiftUI sample app with a sidebar, a note editor, a toolbar, a menu, an alert, a sheet and a command menu
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
import SwiftUI

struct Note: Identifiable, Hashable {
	let id: Int
	var title: String
	var body: String
}

struct NotesView: View {
	@State private var notes = [
		Note(id: 1, title: "Groceries", body: "Milk\nEggs\nBread"),
		Note(id: 2, title: "Ideas", body: "A SwiftUI for PureDarwin"),
		Note(id: 3, title: "Reading list", body: "The C Programming Language"),
	]
	@State private var selection: Int? = 1
	@State private var nextID = 4
	@State private var confirmDelete = false
	@State private var showAbout = false

	private var selected: Int? { notes.firstIndex { $0.id == selection } }

	var body: some View {
		NavigationSplitView {
			List(notes, selection: $selection) { note in
				Text(note.title)
			}
		} detail: {
			Group {
				if let i = selected {
					VStack(alignment: .leading, spacing: 8) {
						Text(notes[i].title).font(.title2).bold()
						TextEditor(text: $notes[i].body)
					}
					.padding(12)
				} else {
					Text("No note selected").foregroundStyle(.secondary)
				}
			}
			.toolbar {
				ToolbarItem(placement: .navigation) {
					Button("New") {
						notes.append(Note(id: nextID, title: "Note \(nextID)", body: ""))
						selection = nextID
						nextID += 1
					}
				}
				ToolbarItem(placement: .primaryAction) { Button("About") { showAbout = true } }
				ToolbarItem(placement: .primaryAction) { Button("Delete") { confirmDelete = true } }
				ToolbarItem(placement: .primaryAction) {
					Menu("More") {
						Button("Say hello") { print("hello") }
						Divider()
						Button("Nothing") {}
					}
				}
			}
		}
		.frame(width: 640, height: 400)
		.alert("Delete this note?", isPresented: $confirmDelete) {
			Button("Delete") {
				if let i = selected { notes.remove(at: i); selection = notes.first?.id }
			}
			Button("Cancel") {}
		} message: {
			Text("This cannot be undone.")
		}
		.sheet(isPresented: $showAbout) { AboutView() }
	}
}

struct AboutView: View {
	@Environment(\.dismiss) private var dismiss
	var body: some View {
		VStack(spacing: 10) {
			Text("Notes").font(.title).bold()
			Text("A sample for SwiftUI on PureDarwin").foregroundStyle(.secondary)
			Button("Close") { dismiss() }
		}
	}
}

@main
struct NotesApp: App {
	var body: some Scene {
		WindowGroup("Notes") { NotesView() }
			.commands {
				CommandMenu("Notes") {
					Button("Say hello") { print("hello from the Notes menu") }
						.keyboardShortcut("h")
				}
			}
	}
}
