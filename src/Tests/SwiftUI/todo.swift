// todo.swift - SwiftUI sample app, run as a window on the pdlinux desktop (PD_SWIFTUI_SCRIPT drives its controls)
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
import SwiftUI

struct Todo: Identifiable {
	let id: Int
	var title: String
	var done = false
}

struct TodoRow: View {
	@Binding var todo: Todo
	let delete: () -> Void
	var body: some View {
		HStack {
			Toggle(todo.title, isOn: $todo.done)
			Spacer()
			Button("Delete", action: delete)
		}
	}
}

struct TodoView: View {
	@State private var todos = [Todo(id: 1, title: "Buy milk"), Todo(id: 2, title: "Write code")]
	@State private var draft = ""
	@State private var nextID = 3

	var body: some View {
		VStack(alignment: .leading, spacing: 8) {
			Text("To do (\(todos.filter { !$0.done }.count) left)").font(.title2).bold()
			ForEach($todos) { $todo in
				TodoRow(todo: $todo) { todos.removeAll { $0.id == todo.id } }
			}
			HStack {
				TextField("New item", text: $draft)
				Button("Add") {
					guard !draft.isEmpty else { return }
					todos.append(Todo(id: nextID, title: draft))
					nextID += 1
					draft = ""
				}
			}
		}
		.padding(20)
		.frame(width: 380)
	}
}

@main
struct TodoApp: App {
	var body: some Scene {
		WindowGroup("To do") { TodoView() }
	}
}
