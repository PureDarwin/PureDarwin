// Markdown.swift - PresentationIntent, the Markdown attribute keys and AttributedString(markdown:), with a small
// CommonMark block and inline parser of its own
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
@_exported import Foundation

// the block structure a run of Markdown text sits in, innermost block first
public struct PresentationIntent: Hashable, Codable, Sendable, CustomDebugStringConvertible {
	public enum Kind: Hashable, Codable, Sendable, CustomDebugStringConvertible {
		case paragraph
		case header(level: Int)
		case orderedList
		case unorderedList
		case listItem(ordinal: Int)
		case codeBlock(languageHint: String?)
		case blockQuote
		case thematicBreak
		case table(columns: [TableColumn])
		case tableHeaderRow
		case tableRow(rowIndex: Int)
		case tableCell(columnIndex: Int)

		public static func == (a: Kind, b: Kind) -> Bool {
			switch (a, b) {
			case (.paragraph, .paragraph), (.orderedList, .orderedList), (.unorderedList, .unorderedList), (.blockQuote, .blockQuote),
			     (.thematicBreak, .thematicBreak), (.tableHeaderRow, .tableHeaderRow):
				return true
			case (.header(let x), .header(let y)), (.listItem(let x), .listItem(let y)), (.tableRow(let x), .tableRow(let y)),
			     (.tableCell(let x), .tableCell(let y)):
				return x == y
			case (.codeBlock(let x), .codeBlock(let y)): return x == y
			case (.table(let x), .table(let y)): return x == y
			default: return false
			}
		}

		public func hash(into h: inout Hasher) {
			switch self {
			case .paragraph: h.combine(0)
			case .header(let l): h.combine(1); h.combine(l)
			case .orderedList: h.combine(2)
			case .unorderedList: h.combine(3)
			case .listItem(let o): h.combine(4); h.combine(o)
			case .codeBlock(let s): h.combine(5); h.combine(s)
			case .blockQuote: h.combine(6)
			case .thematicBreak: h.combine(7)
			case .table(let c): h.combine(8); h.combine(c)
			case .tableHeaderRow: h.combine(9)
			case .tableRow(let r): h.combine(10); h.combine(r)
			case .tableCell(let c): h.combine(11); h.combine(c)
			}
		}

		public var debugDescription: String {
			switch self {
			case .paragraph: return "paragraph"
			case .header(let l): return "header \(l)"
			case .orderedList: return "orderedList"
			case .unorderedList: return "unorderedList"
			case .listItem(let o): return "listItem \(o)"
			case .codeBlock(let s): return "codeBlock '\(s ?? "")'"
			case .blockQuote: return "blockQuote"
			case .thematicBreak: return "thematicBreak"
			case .table(let c): return "table \(c.map { "\($0.alignment)" })"
			case .tableHeaderRow: return "tableHeaderRow"
			case .tableRow(let r): return "tableRow \(r)"
			case .tableCell(let c): return "tableCell \(c)"
			}
		}
	}

	public struct TableColumn: Hashable, Codable, Sendable {
		public enum Alignment: Hashable, Codable, Sendable {
			case left
			case center
			case right
		}

		public var alignment: Alignment

		public init(alignment: Alignment) { self.alignment = alignment }
	}

	public struct IntentType: Hashable, Codable, Sendable, CustomDebugStringConvertible {
		public var kind: Kind
		public var identity: Int

		public init(kind: Kind, identity: Int) {
			self.kind = kind
			self.identity = identity
		}

		public var debugDescription: String { "\(kind.debugDescription) (id \(identity))" }
	}

	final class Box: @unchecked Sendable {
		let components: [IntentType]
		init(_ c: [IntentType]) { components = c }
	}

	var box: Box

	public var components: [IntentType] { box.components }

	public init(types: [IntentType]) { box = Box(types) }

	public init(_ kind: Kind, identity: Int, parent: PresentationIntent? = nil) {
		box = Box([IntentType(kind: kind, identity: identity)] + (parent?.components ?? []))
	}

	// the lists and block quotes this block is nested in
	public var indentationLevel: Int {
		components.reduce(0) { n, c in
			switch c.kind {
			case .orderedList, .unorderedList, .blockQuote: return n + 1
			default: return n
			}
		}
	}

	public static func == (a: PresentationIntent, b: PresentationIntent) -> Bool { a.components == b.components }
	public func hash(into h: inout Hasher) { h.combine(components) }

	public init(from decoder: Decoder) throws {
		box = Box(try decoder.singleValueContainer().decode([IntentType].self))
	}

	public func encode(to encoder: Encoder) throws {
		var c = encoder.singleValueContainer()
		try c.encode(components)
	}

	public var debugDescription: String { "[" + components.map { $0.debugDescription }.joined(separator: ", ") + "]" }
}

extension AttributedString {
	// where a run's text came from in the Markdown source, lines and columns counted from 1
	public struct MarkdownSourcePosition: Hashable, Codable, Sendable {
		public let startLine: Int
		public let startColumn: Int
		public let endLine: Int
		public let endColumn: Int

		public init(startLine: Int, startColumn: Int, endLine: Int, endColumn: Int) {
			self.startLine = startLine
			self.startColumn = startColumn
			self.endLine = endLine
			self.endColumn = endColumn
		}
	}

	public struct MarkdownParsingOptions: Hashable, Codable, Sendable {
		public enum InterpretedSyntax: Hashable, Codable, Sendable {
			case full
			case inlineOnly
			case inlineOnlyPreservingWhitespace
		}

		public enum FailurePolicy: Hashable, Codable, Sendable {
			case throwError
			case returnPartiallyParsedIfPossible
		}

		public var allowsExtendedAttributes: Bool
		public var interpretedSyntax: InterpretedSyntax
		public var failurePolicy: FailurePolicy
		public var languageCode: String?
		public var appliesSourcePositionAttributes: Bool

		public init(allowsExtendedAttributes: Bool = false, interpretedSyntax: InterpretedSyntax = .full, failurePolicy: FailurePolicy = .throwError, languageCode: String? = nil) {
			self.init(allowsExtendedAttributes: allowsExtendedAttributes, interpretedSyntax: interpretedSyntax, failurePolicy: failurePolicy, languageCode: languageCode, appliesSourcePositionAttributes: false)
		}

		public init(allowsExtendedAttributes: Bool = false, interpretedSyntax: InterpretedSyntax = .full, failurePolicy: FailurePolicy = .throwError, languageCode: String? = nil, appliesSourcePositionAttributes: Bool = false) {
			self.allowsExtendedAttributes = allowsExtendedAttributes
			self.interpretedSyntax = interpretedSyntax
			self.failurePolicy = failurePolicy
			self.languageCode = languageCode
			self.appliesSourcePositionAttributes = appliesSourcePositionAttributes
		}
	}
}

extension AttributeScopes.FoundationAttributes {
	@frozen
	public enum InlinePresentationIntentAttribute: CodableAttributedStringKey {
		public typealias Value = InlinePresentationIntent
		public static let name = "NSInlinePresentationIntent"
	}

	@frozen
	public enum PresentationIntentAttribute: CodableAttributedStringKey {
		public typealias Value = PresentationIntent
		public static let name = "NSPresentationIntent"
	}

	@frozen
	public enum MarkdownSourcePositionAttribute: CodableAttributedStringKey {
		public typealias Value = AttributedString.MarkdownSourcePosition
		public static let name = "NSMarkdownSourcePosition"
	}
}

// the parser: blocks first, then the inline text of each leaf block

struct _MDLine {
	var text: Substring
	var line: Int
	var column: Int
}

struct _MDText {
	var chars: [Character] = []
	var where_: [(Int, Int)] = []

	mutating func append(_ l: _MDLine) {
		var col = l.column
		for ch in l.text {
			chars.append(ch)
			where_.append((l.line, col))
			col += ch.utf8.count
		}
	}

	mutating func newline(after l: _MDLine) {
		chars.append("\n")
		where_.append((l.line, l.column + l.text.utf8.count))
	}
}

struct _MDParser {
	let options: AttributedString.MarkdownParsingOptions
	let baseURL: URL?
	var identity = 0
	var result = AttributedString()

	init(options: AttributedString.MarkdownParsingOptions, baseURL: URL?) {
		self.options = options
		self.baseURL = baseURL
	}

	mutating func next() -> Int {
		identity += 1
		return identity
	}

	static func strip(_ l: _MDLine, _ n: Int) -> _MDLine {
		var l = l
		let k = min(n, l.text.count)
		l.text = l.text.dropFirst(k)
		l.column += k
		return l
	}

	static func indent(_ s: Substring) -> Int { s.prefix { $0 == " " }.count }
	static func isBlank(_ s: Substring) -> Bool { s.allSatisfy { $0 == " " || $0 == "\t" } }

	static func isBreak(_ s: Substring) -> Bool {
		let t = s.filter { $0 != " " }
		guard t.count >= 3, let c = t.first, "-*_".contains(c) else { return false }
		return t.allSatisfy { $0 == c } && indent(s) < 4
	}

	static func header(_ s: Substring) -> (Int, Int)? {
		let i = indent(s)
		guard i < 4 else { return nil }
		let t = s.dropFirst(i)
		let n = t.prefix { $0 == "#" }.count
		guard n >= 1, n <= 6 else { return nil }
		let rest = t.dropFirst(n)
		guard rest.isEmpty || rest.first == " " else { return nil }
		return (n, i + n + rest.prefix { $0 == " " }.count)
	}

	// a list marker: ordered or not, its start number, and how far the item's text starts
	static func listMarker(_ s: Substring) -> (ordered: Bool, start: Int, width: Int, delimiter: Character)? {
		let i = indent(s)
		guard i < 4 else { return nil }
		let t = s.dropFirst(i)
		if let c = t.first, "-*+".contains(c) {
			let rest = t.dropFirst()
			guard rest.first == " " || rest.isEmpty else { return nil }
			return (false, 0, i + 1 + max(1, min(4, rest.prefix { $0 == " " }.count)), c)
		}
		let digits = t.prefix { $0.isASCII && $0.isNumber }
		guard !digits.isEmpty, digits.count <= 9 else { return nil }
		let rest = t.dropFirst(digits.count)
		guard let d = rest.first, d == "." || d == ")" else { return nil }
		let after = rest.dropFirst()
		guard after.first == " " || after.isEmpty else { return nil }
		return (true, Int(digits) ?? 1, i + digits.count + 1 + max(1, min(4, after.prefix { $0 == " " }.count)), d)
	}

	static func fence(_ s: Substring) -> (Character, Int, Int)? {
		let i = indent(s)
		guard i < 4 else { return nil }
		let t = s.dropFirst(i)
		guard let c = t.first, c == "`" || c == "~" else { return nil }
		let n = t.prefix { $0 == c }.count
		return n >= 3 ? (c, n, i) : nil
	}

	static func cells(_ s: Substring) -> [Substring] {
		var t = s
		while t.first == " " { t = t.dropFirst() }
		while t.last == " " { t = t.dropLast() }
		if t.hasPrefix("|") { t = t.dropFirst() }
		if t.hasSuffix("|") && !t.hasSuffix("\\|") { t = t.dropLast() }
		var out: [Substring] = []
		var start = t.startIndex
		var i = t.startIndex
		while i < t.endIndex {
			if t[i] == "\\" { i = t.index(after: i); if i < t.endIndex { i = t.index(after: i) }; continue }
			if t[i] == "|" { out.append(t[start..<i]); start = t.index(after: i) }
			i = t.index(after: i)
		}
		out.append(t[start..<t.endIndex])
		return out
	}

	static func delimiterRow(_ s: Substring) -> [PresentationIntent.TableColumn]? {
		guard s.contains("-") else { return nil }
		var cols: [PresentationIntent.TableColumn] = []
		for c in cells(s) {
			let t = c.trimmingCharacters(in: .whitespaces)
			guard !t.isEmpty, t.allSatisfy({ $0 == "-" || $0 == ":" }), t.contains("-") else { return nil }
			let l = t.hasPrefix(":"), r = t.hasSuffix(":")
			cols.append(PresentationIntent.TableColumn(alignment: l && r ? .center : r ? .right : .left))
		}
		return cols
	}

	static func startsBlock(_ s: Substring) -> Bool {
		isBreak(s) || header(s) != nil || fence(s) != nil || s.dropFirst(indent(s)).hasPrefix(">") || listMarker(s) != nil
	}

	mutating func blocks(_ lines: [_MDLine], parent: PresentationIntent?) {
		var i = 0
		while i < lines.count {
			let l = lines[i]
			let s = l.text
			if _MDParser.isBlank(s) { i += 1; continue }
			if let (c, n, ind) = _MDParser.fence(s) {
				let info = s.dropFirst(ind + n).trimmingCharacters(in: .whitespaces)
				var body = ""
				i += 1
				while i < lines.count {
					let t = lines[i].text
					if let (c2, n2, _) = _MDParser.fence(t), c2 == c, n2 >= n, _MDParser.isBlank(t.dropFirst(_MDParser.indent(t) + n2)) { i += 1; break }
					body += String(t.dropFirst(min(ind, _MDParser.indent(t)))) + "\n"
					i += 1
				}
				let hint = info.isEmpty ? nil : String(info.split(separator: " ").first!)
				emit(body, PresentationIntent(.codeBlock(languageHint: hint), identity: next(), parent: parent), nil)
				continue
			}
			if _MDParser.indent(s) >= 4 {
				var body = ""
				while i < lines.count, _MDParser.indent(lines[i].text) >= 4 || _MDParser.isBlank(lines[i].text) {
					body += String(lines[i].text.dropFirst(min(4, lines[i].text.count))) + "\n"
					i += 1
				}
				while body.hasSuffix("\n\n") { body.removeLast() }
				emit(body, PresentationIntent(.codeBlock(languageHint: nil), identity: next(), parent: parent), nil)
				continue
			}
			if _MDParser.isBreak(s) {
				emit("\u{2E3B}", PresentationIntent(.thematicBreak, identity: next(), parent: parent), nil)
				i += 1
				continue
			}
			if let (level, skip) = _MDParser.header(s) {
				var h = _MDParser.strip(l, skip)
				var t = h.text
				while t.last == " " { t = t.dropLast() }
				let hashes = t.reversed().prefix { $0 == "#" }.count
				if hashes > 0 && (hashes == t.count || t.dropLast(hashes).last == " ") { t = t.dropLast(hashes) }
				while t.last == " " { t = t.dropLast() }
				h.text = t
				var text = _MDText()
				text.append(h)
				inline(text, PresentationIntent(.header(level: level), identity: next(), parent: parent))
				i += 1
				continue
			}
			if s.dropFirst(_MDParser.indent(s)).hasPrefix(">") {
				var inner: [_MDLine] = []
				while i < lines.count {
					let t = lines[i].text
					let ind = _MDParser.indent(t)
					if t.dropFirst(ind).hasPrefix(">") {
						var q = _MDParser.strip(lines[i], ind + 1)
						if q.text.first == " " { q = _MDParser.strip(q, 1) }
						inner.append(q)
					} else if !_MDParser.isBlank(t) && !inner.isEmpty && !_MDParser.isBlank(inner.last!.text) && !_MDParser.startsBlock(t) {
						inner.append(lines[i])
					} else {
						break
					}
					i += 1
				}
				let q = PresentationIntent(.blockQuote, identity: next(), parent: parent)
				blocks(inner, parent: q)
				continue
			}
			if let first = _MDParser.listMarker(s) {
				let list = PresentationIntent(first.ordered ? .orderedList : .unorderedList, identity: next(), parent: parent)
				var ordinal = 0
				while i < lines.count, let m = _MDParser.listMarker(lines[i].text), m.ordered == first.ordered, m.delimiter == first.delimiter {
					ordinal += 1
					var item: [_MDLine] = [_MDParser.strip(lines[i], m.width)]
					i += 1
					while i < lines.count {
						let t = lines[i].text
						if _MDParser.isBlank(t) {
							if i + 1 < lines.count, _MDParser.indent(lines[i + 1].text) >= m.width { item.append(lines[i]); i += 1; continue }
							break
						}
						if _MDParser.indent(t) >= m.width { item.append(_MDParser.strip(lines[i], m.width)); i += 1; continue }
						if _MDParser.startsBlock(t) || _MDParser.isBlank(item.last!.text) { break }
						item.append(lines[i])
						i += 1
					}
					let it = PresentationIntent(.listItem(ordinal: first.ordered ? first.start + ordinal - 1 : ordinal), identity: next(), parent: list)
					blocks(item, parent: it)
					if i < lines.count, _MDParser.isBlank(lines[i].text), i + 1 < lines.count, let m2 = _MDParser.listMarker(lines[i + 1].text), m2.ordered == first.ordered, m2.delimiter == first.delimiter { i += 1 }
				}
				continue
			}
			if s.contains("|"), i + 1 < lines.count, let cols = _MDParser.delimiterRow(lines[i + 1].text), cols.count == _MDParser.cells(s).count {
				let table = PresentationIntent(.table(columns: cols), identity: next(), parent: parent)
				var row = 0
				var j = i
				while j < lines.count, !_MDParser.isBlank(lines[j].text), j == i || j == i + 1 || lines[j].text.contains("|") || !_MDParser.startsBlock(lines[j].text) {
					if j == i + 1 { j += 1; continue }
					let rowIntent = PresentationIntent(row == 0 ? .tableHeaderRow : .tableRow(rowIndex: row), identity: next(), parent: table)
					var col = 0
					let base = lines[j]
					for c in _MDParser.cells(base.text).prefix(cols.count) {
						var cl = _MDLine(text: c, line: base.line, column: base.column + base.text[base.text.startIndex..<c.startIndex].utf8.count)
						let lead = _MDParser.indent(cl.text)
						cl = _MDParser.strip(cl, lead)
						while cl.text.last == " " { cl.text = cl.text.dropLast() }
						var text = _MDText()
						text.append(cl)
						inline(text, PresentationIntent(.tableCell(columnIndex: col), identity: next(), parent: rowIntent))
						col += 1
					}
					row += 1
					j += 1
				}
				i = j
				continue
			}
			// a paragraph runs to a blank line or the start of another block
			var text = _MDText()
			var first = true
			while i < lines.count {
				let t = lines[i].text
				if _MDParser.isBlank(t) || (!first && _MDParser.startsBlock(t)) { break }
				if !first { text.newline(after: lines[i - 1]) }
				text.append(_MDParser.strip(lines[i], _MDParser.indent(t)))
				first = false
				i += 1
			}
			while text.chars.last == " " { text.chars.removeLast(); text.where_.removeLast() }
			inline(text, PresentationIntent(.paragraph, identity: next(), parent: parent))
		}
	}

	mutating func emit(_ s: String, _ block: PresentationIntent?, _ pos: AttributedString.MarkdownSourcePosition?, inline: InlinePresentationIntent = [], link: URL? = nil) {
		if s.isEmpty { return }
		var a = AttributedString(s)
		var c = AttributeContainer()
		if let b = block { c[AttributeScopes.FoundationAttributes.PresentationIntentAttribute.self] = b }
		if !inline.isEmpty { c[AttributeScopes.FoundationAttributes.InlinePresentationIntentAttribute.self] = inline }
		if let l = link { c.link = l }
		if options.appliesSourcePositionAttributes, let p = pos { c[AttributeScopes.FoundationAttributes.MarkdownSourcePositionAttribute.self] = p }
		a.mergeAttributes(c)
		result.append(a)
	}

	// inline spans: the text, its styles and link, and the source characters it came from
	struct Span {
		var text: String
		var intent: InlinePresentationIntent
		var link: URL?
		var from: Int
		var to: Int
	}

	func spans(_ t: _MDText, _ lo: Int, _ hi: Int, _ intent: InlinePresentationIntent, _ link: URL?, softBreaks: Bool) -> [Span] {
		let c = t.chars
		var out: [Span] = []
		var buf = ""
		var bufStart = lo
		var i = lo
		func flush(_ end: Int) {
			if !buf.isEmpty { out.append(Span(text: buf, intent: intent, link: link, from: bufStart, to: end - 1)) }
			buf = ""
		}
		func closing(_ d: [Character], from: Int) -> Int? {
			var j = from
			while j + d.count <= hi {
				if c[j] == "\\" { j += 2; continue }
				if c[j] == "`" {
					let n = run(of: "`", at: j)
					if let e = codeEnd(j + n, n) { j = e + n; continue }
				}
				if Array(c[j..<j + d.count]) == d, j > from, c[j - 1] != " ", (j + d.count >= hi || c[j + d.count] != d[0]) {
					return j
				}
				j += 1
			}
			return nil
		}
		func run(of ch: Character, at j: Int) -> Int {
			var k = j
			while k < hi && c[k] == ch { k += 1 }
			return k - j
		}
		func codeEnd(_ from: Int, _ n: Int) -> Int? {
			var j = from
			while j < hi {
				if c[j] == "`" {
					let m = run(of: "`", at: j)
					if m == n { return j }
					j += m
				} else { j += 1 }
			}
			return nil
		}
		while i < hi {
			let ch = c[i]
			if ch == "\\", i + 1 < hi {
				let nx = c[i + 1]
				if nx == "\n" && softBreaks {
					flush(i)
					out.append(Span(text: "\n", intent: intent.union(.lineBreak), link: link, from: i, to: i + 1))
					i += 2; bufStart = i; continue
				}
				if nx.isASCII && nx.isPunctuation || nx.isASCII && nx.isSymbol {
					if buf.isEmpty { bufStart = i }
					buf.append(nx); i += 2; continue
				}
			}
			if ch == "\n" && softBreaks {
				var trailing = 0
				while buf.hasSuffix(" ") { buf.removeLast(); trailing += 1 }
				flush(i - trailing)
				if trailing >= 2 {
					out.append(Span(text: "\n", intent: intent.union(.lineBreak), link: link, from: i, to: i))
				} else {
					out.append(Span(text: " ", intent: intent.union(.softBreak), link: link, from: i, to: i))
				}
				i += 1
				while i < hi && c[i] == " " { i += 1 }
				bufStart = i
				continue
			}
			if ch == "`" {
				let n = run(of: "`", at: i)
				if let e = codeEnd(i + n, n) {
					flush(i)
					var code = String(c[(i + n)..<e]).replacingOccurrences(of: "\n", with: " ")
					if code.count >= 2, code.hasPrefix(" "), code.hasSuffix(" "), code.contains(where: { $0 != " " }) { code = String(code.dropFirst().dropLast()) }
					out.append(Span(text: code, intent: intent.union(.code), link: link, from: i, to: e + n - 1))
					i = e + n; bufStart = i; continue
				}
				if buf.isEmpty { bufStart = i }
				buf += String(repeating: "`", count: n); i += n; continue
			}
			if ch == "*" || ch == "_" || ch == "~" {
				let n = run(of: ch, at: i)
				let canOpen = i + n < hi && c[i + n] != " " && c[i + n] != "\n"
				let intraword = ch == "_" && i > lo && (c[i - 1].isLetter || c[i - 1].isNumber)
				if canOpen && !intraword {
					let strong = ch != "~" && n >= 2
					let d: [Character] = ch == "~" ? Array(repeating: "~", count: min(n, 2)) : strong ? [ch, ch] : [ch]
					if let e = closing(d, from: i + d.count) {
						flush(i)
						let add: InlinePresentationIntent = ch == "~" ? .strikethrough : strong ? .stronglyEmphasized : .emphasized
						out += spans(t, i + d.count, e, intent.union(add), link, softBreaks: softBreaks)
						i = e + d.count; bufStart = i; continue
					}
				}
				if buf.isEmpty { bufStart = i }
				buf += String(repeating: String(ch), count: n); i += n; continue
			}
			if ch == "[" || (ch == "!" && i + 1 < hi && c[i + 1] == "[") {
				let open = ch == "!" ? i + 1 : i
				var depth = 0
				var j = open
				var close: Int? = nil
				while j < hi {
					if c[j] == "\\" { j += 2; continue }
					if c[j] == "[" { depth += 1 } else if c[j] == "]" { depth -= 1; if depth == 0 { close = j; break } }
					j += 1
				}
				if let cl = close, cl + 1 < hi, c[cl + 1] == "(" {
					var k = cl + 2
					var par = 1
					while k < hi {
						if c[k] == "\\" { k += 2; continue }
						if c[k] == "(" { par += 1 } else if c[k] == ")" { par -= 1; if par == 0 { break } }
						k += 1
					}
					if k < hi {
						var dest = String(c[(cl + 2)..<k]).trimmingCharacters(in: .whitespaces)
						if let sp = dest.firstIndex(where: { $0 == " " }), !dest.hasPrefix("<") { dest = String(dest[..<sp]) }
						if dest.hasPrefix("<"), let gt = dest.firstIndex(of: ">") { dest = String(dest[dest.index(after: dest.startIndex)..<gt]) }
						flush(i)
						let url = URL(string: dest, relativeTo: baseURL)
						out += spans(t, open + 1, cl, intent, url ?? link, softBreaks: softBreaks)
						i = k + 1; bufStart = i; continue
					}
				}
			}
			if ch == "<", let gt = c[i..<hi].firstIndex(of: ">") {
				let inner = String(c[(i + 1)..<gt])
				if inner.contains(":"), !inner.contains(" "), let url = URL(string: inner) {
					flush(i)
					out.append(Span(text: inner, intent: intent, link: url, from: i, to: gt))
					i = gt + 1; bufStart = i; continue
				}
			}
			if buf.isEmpty { bufStart = i }
			buf.append(ch)
			i += 1
		}
		flush(hi)
		return out
	}

	mutating func inline(_ t: _MDText, _ block: PresentationIntent?, softBreaks: Bool = true) {
		for s in spans(t, 0, t.chars.count, [], nil, softBreaks: softBreaks) {
			var pos: AttributedString.MarkdownSourcePosition? = nil
			if s.from < t.where_.count, s.to < t.where_.count, s.to >= s.from {
				let a = t.where_[s.from], b = t.where_[s.to]
				pos = AttributedString.MarkdownSourcePosition(startLine: a.0, startColumn: a.1, endLine: b.0, endColumn: b.1)
			}
			emit(s.text, block, pos, inline: s.intent, link: s.link)
		}
	}
}

extension AttributedString {
	public init(markdown: String, options: MarkdownParsingOptions = .init(), baseURL: URL? = nil) throws {
		var p = _MDParser(options: options, baseURL: baseURL)
		var lines: [_MDLine] = []
		var n = 0
		for l in markdown.split(separator: "\n", omittingEmptySubsequences: false) {
			n += 1
			var s = l
			if s.hasSuffix("\r") { s = s.dropLast() }
			lines.append(_MDLine(text: s, line: n, column: 1))
		}
		if options.interpretedSyntax == .full {
			p.blocks(lines, parent: nil)
		} else {
			var text = _MDText()
			for (k, l) in lines.enumerated() {
				if k > 0 { text.newline(after: lines[k - 1]) }
				text.append(l)
			}
			p.inline(text, nil, softBreaks: false)
		}
		self = p.result
	}

	public init(markdown: Data, options: MarkdownParsingOptions = .init(), baseURL: URL? = nil) throws {
		guard let s = String(data: markdown, encoding: .utf8) else { throw CocoaError(.fileReadCorruptFile) }
		try self.init(markdown: s, options: options, baseURL: baseURL)
	}
}

extension AttributeDynamicLookup {
	public subscript<T: AttributedStringKey>(dynamicMember keyPath: KeyPath<AttributeScopes.FoundationAttributes.MarkdownKeys, T>) -> T {
		return self[T.self]
	}
}

extension AttributeScopes.FoundationAttributes {
	// the Markdown keys as a scope, so runs read them by name
	public struct MarkdownKeys: AttributeScope {
		public let presentationIntent: PresentationIntentAttribute
		public let markdownSourcePosition: MarkdownSourcePositionAttribute
		public let listItemDelimiter: ListItemDelimiterAttribute
	}
}
