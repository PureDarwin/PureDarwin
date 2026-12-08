// Lifecycle.swift - onAppear, task and onChange, run once the view is on screen and again when what they watch changes
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
import Foundation

extension View {
	// runs `act` on the main queue when the place is new, and again when the watched value differs from the last one seen
	func _lifecycle<V: Equatable>(file: String, line: Int, watching value: V, initial: Bool = true, _ act: @escaping (V?, V) -> Void) -> some View {
		_mod { env, child in
			if let rt = env.runtime {
				let key = "\(env.identity)|\(file)|\(line)"
				if let old = rt.seen[key] as? V {
					if old != value {
						rt.seen[key] = value
						DispatchQueue.main.async { act(old, value) }
					}
				} else {
					rt.seen[key] = value
					if initial { DispatchQueue.main.async { act(nil, value) } }
				}
			}
			return child(env)
		}
	}

	public func onAppear(perform action: (() -> Void)? = nil) -> some View {
		modifier(_AppearanceActionModifier(appear: action))
	}

	public func task(name: String? = nil, priority: TaskPriority = .userInitiated, file: String = #fileID, line: Int = #line, _ action: @escaping @Sendable () async -> Void) -> some View {
		_lifecycle(file: file, line: line, watching: 0) { _, _ in Task(priority: priority) { await action() } }
	}

	public func task<T: Equatable>(id value: T, name: String? = nil, priority: TaskPriority = .userInitiated, file: String = #fileID, line: Int = #line, _ action: @escaping @Sendable () async -> Void) -> some View {
		_lifecycle(file: file, line: line, watching: value) { _, _ in Task(priority: priority) { await action() } }
	}

	public func onChange<V: Equatable>(of value: V, initial: Bool = false, file: String = #fileID, line: Int = #line, _ action: @escaping (V, V) -> Void) -> some View {
		_lifecycle(file: file, line: line, watching: value, initial: initial) { old, new in action(old ?? new, new) }
	}

	public func onChange<V: Equatable>(of value: V, initial: Bool = false, file: String = #fileID, line: Int = #line, _ action: @escaping () -> Void) -> some View {
		_lifecycle(file: file, line: line, watching: value, initial: initial) { _, _ in action() }
	}

	public func onChange<V: Equatable>(of value: V, file: String = #fileID, line: Int = #line, perform action: @escaping (V) -> Void) -> some View {
		_lifecycle(file: file, line: line, watching: value, initial: false) { _, new in action(new) }
	}
}
