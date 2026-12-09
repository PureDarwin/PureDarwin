// appintents.swift - intents, parameters, entities and their queries declared and run directly, the same output on macOS and PD
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
import AppIntents
import Foundation

func out(_ s: String) { print(s); fflush(stdout) }
func bytes<T>(_ v: T) -> String { withUnsafeBytes(of: v) { $0.map { String($0) }.joined(separator: ",") } }
func text(_ r: LocalizedStringResource?) -> String { r.map { String(localized: $0) } ?? "nil" }

struct Greet: AppIntent {
	static var title: LocalizedStringResource = "Greet Someone"
	static var description: IntentDescription? = IntentDescription("Says hello")

	@Parameter(title: "Name") var name: String
	@Parameter(title: "Count", default: 3, controlStyle: .stepper, inclusiveRange: (0, 10)) var count: Int
	@Parameter(title: "Loud", default: false, displayName: Bool.IntentDisplayName(true: "Loud", false: "Quiet")) var loud: Bool
	@Parameter(title: "Note") var note: String?

	static var parameterSummary: some ParameterSummary {
		When(\.$loud, .equalTo, true) {
			Summary("Shout at \(\.$name)")
		} otherwise: {
			Summary("Greet \(\.$name) \(\.$count) times")
		}
	}

	func perform() async throws -> some IntentResult & ReturnsValue<String> {
		let s = String(repeating: "hi ", count: count) + name
		return .result(value: loud ? s.uppercased() : s)
	}
}

struct Plain: AppIntent {
	static var title: LocalizedStringResource = "Plain"
	static var openAppWhenRun = true
	func perform() async throws -> some IntentResult {
		try await requestConfirmation()
		return .result()
	}
}

enum Outer {
	struct Inner: AppIntent {
		static var title: LocalizedStringResource = "Inner"
		func perform() async throws -> some IntentResult { .result() }
	}
}

struct Migrated: CustomIntentMigratedAppIntent {
	static var intentClassName = "OldIntentClass"
	static var title: LocalizedStringResource = "Migrated"
	func perform() async throws -> some IntentResult { .result() }
}

struct Note: AppEntity {
	static var typeDisplayRepresentation: TypeDisplayRepresentation = "Note"
	static var defaultQuery = NoteQuery()
	var id: String
	@Property(title: "Body") var body: String
	@Property(title: "Due") var due: Date?
	var displayRepresentation: DisplayRepresentation { DisplayRepresentation(title: "\(id)", subtitle: "a note") }
	init(id: String) { self.id = id; body = "body of " + id }
}

struct NoteQuery: EntityQuery {
	func entities(for identifiers: [String]) async throws -> [Note] { identifiers.map { Note(id: $0) } }
	func suggestedEntities() async throws -> [Note] { [Note(id: "first"), Note(id: "second")] }
}

struct NoteSearch: EntityStringQuery {
	func entities(matching string: String) async throws -> [Note] { [Note(id: string)] }
	func entities(for identifiers: [String]) async throws -> [Note] { [] }
}

struct Scratch: TransientAppEntity {
	static var typeDisplayRepresentation: TypeDisplayRepresentation = "Scratch"
	var displayRepresentation: DisplayRepresentation { "scratch" }
	@Property(title: "Label") var label: String
	init() {}
}

struct OpenNote: OpenIntent {
	static var title: LocalizedStringResource = "Open Note"
	@Parameter(title: "Note") var target: Note
	func perform() async throws -> some IntentResult { .result() }
}

func layout<T>(_: T.Type) -> String { "\(MemoryLayout<T>.size)/\(MemoryLayout<T>.stride)/\(MemoryLayout<T>.alignment)" }
func defaultValueType<Q: DynamicOptionsProvider>(_: Q.Type) -> Any.Type { Q.DefaultValue.self }

out("ids \(Greet.persistentIdentifier) \(Outer.Inner.persistentIdentifier) \(Migrated.persistentIdentifier) \(Note.persistentIdentifier) \(NoteQuery.persistentIdentifier) \(Scratch.persistentIdentifier)")
out("title \(String(localized: Greet.title)) \(String(localized: Plain.title))")
out("statics \(Greet.description != nil) \(Plain.description == nil) \(Greet.openAppWhenRun) \(Plain.openAppWhenRun) \(Greet.isDiscoverable)")
out("auth \(bytes(Greet.authenticationPolicy)) \(bytes(IntentAuthenticationPolicy.requiresAuthentication)) \(bytes(IntentAuthenticationPolicy.requiresLocalDeviceAuthentication))")
out("enums \(bytes(InputConnectionBehavior.default)) \(bytes(InputConnectionBehavior.never)) \(bytes(InputConnectionBehavior.connectToPreviousIntentResult)) \(bytes(EquatableComparisonOperator.equalTo)) \(bytes(EquatableComparisonOperator.notEqualTo)) \(bytes(IntentParameter<Int>.IntControlStyle.stepper)) \(bytes(IntentParameter<Int>.IntControlStyle.field))")
out("sizes \(MemoryLayout<InputConnectionBehavior>.size) \(MemoryLayout<EquatableComparisonOperator>.size) \(MemoryLayout<IntentAuthenticationPolicy>.size) \(MemoryLayout<IntentParameter<String>>.size) \(MemoryLayout<EmptyResolverSpecification<String>>.size)")

var g = Greet()
g.name = "Ada"
out("params \(g.name) \(g.count) \(g.loud) \(g.note == nil) \(text(g.$name.title)) \(text(g.$count.title))")
out("perform \(try await g.perform().value ?? "nil")")
g.loud = true
g.count = 1
g.note = "n"
out("perform \(try await g.perform().value ?? "nil") \(g.note ?? "nil")")
let copy = g
g.name = "Bob"
out("shared \(copy.name)")
_ = Greet.parameterSummary
do {
	_ = try await Plain().perform()
	out("plain performed")
} catch {
	out("plain \(error) \(String(reflecting: error))")
}

let n = Note(id: "x")
out("entity \(text(n.displayRepresentation.title)) \(text(n.displayRepresentation.subtitle)) \(n.localizedStringResource.key) \(text(n.localizedStringResource)) \(n.body) \(n.due == nil)")
let things = TypeDisplayRepresentation(name: "Thing", numericFormat: "\(placeholder: .int) things")
out("type \(text(Note.typeDisplayRepresentation.name)) \(text(things.name)) \(things.numericFormat?.key ?? "nil") \(text(things.numericFormat))")
let ph: String.LocalizationValue = "a \(placeholder: .uint) b \(placeholder: .double) c \(placeholder: .object)"
out("placeholder \(String(localized: ph))")
out("query \(try await NoteQuery().suggestedEntities().map(\.id)) \(try await NoteQuery().results().map(\.id)) \(try await NoteQuery().entities(for: ["p", "q"]).map(\.id)) \(await NoteQuery().defaultResult()?.id ?? "nil")")
out("search \(try await NoteSearch().entities(matching: "abc").map(\.id)) \(try await NoteSearch().suggestedEntities().count) \(try await NoteSearch().results().count)")
out("defaultValue \(defaultValueType(NoteQuery.self)) \(defaultValueType(NoteSearch.self))")

var s = Scratch()
s.label = "tmp"
out("transient \(s.label) \(s.id == s.id) \(Scratch.defaultQuery) \(try await Scratch.defaultQuery.suggestedEntities().count)")

var o = OpenNote()
o.target = n
out("open \(o.target.id) \(text(o.$target.title))")

let u = UUID(uuidString: "E621E1F8-C36C-495A-93FC-0C247A3E6E5F")!
out("uuid \(u.entityIdentifierString) \(UUID.entityIdentifier(for: "e621e1f8-c36c-495a-93fc-0c247a3e6e5f")?.uuidString ?? "nil") \(UUID.entityIdentifier(for: "zz") == nil)")
out("string \("abc".entityIdentifierString) \(String.entityIdentifier(for: "q") ?? "nil") \(42.entityIdentifierString) \(Int.entityIdentifier(for: "7") ?? -1) \(Int.entityIdentifier(for: "x") == nil)")

let names = Bool.IntentDisplayName(true: "On", false: "Off")
out("bool \(text(names.true)) \(text(names.false))")
let rep = DisplayRepresentation(title: "T", subtitle: nil, image: .init(systemName: "star"))
out("rep \(text(rep.title)) \(rep.subtitle == nil) \(rep.image != nil)")
out("layout \(layout(IntentDialog.self)) \(layout(DisplayRepresentation.self)) \(layout(DisplayRepresentation.Image.self)) \(layout(TypeDisplayRepresentation.self)) \(layout(Bool.IntentDisplayName.self)) \(layout(IntentDescription.self)) \(layout(String.IntentInputOptions.self))")
out("foundation \(layout(LocalizedStringResource.self)) \(layout(String.LocalizationValue.self)) \(MemoryLayout<LocalizedStringResource>.offset(of: \.table) ?? -1) \(MemoryLayout<LocalizedStringResource>.offset(of: \.locale) ?? -1)")
out("generic \(layout(ParameterSummaryString<Greet>.self)) \(layout(IntentParameterSummary<Greet>.self)) \(layout(IntentResultContainer<Never, Never, Never, Never>.self)) \(layout(IntentResultContainer<String, Never, Never, Never>.self)) \(layout(EntityProperty<String>.self))")
out("done")
