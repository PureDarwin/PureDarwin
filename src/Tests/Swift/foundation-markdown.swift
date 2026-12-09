// foundation-markdown.swift - AttributedString(markdown:) runs, inline and block presentation intents, the same output on macOS and PD
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
import Foundation

func out(_ s: String) { print(s); fflush(stdout) }

func kindName(_ k: PresentationIntent.Kind) -> String {
	switch k {
	case .paragraph: return "paragraph"
	case .header(let l): return "header(\(l))"
	case .orderedList: return "orderedList"
	case .unorderedList: return "unorderedList"
	case .listItem(let o): return "listItem(\(o))"
	case .codeBlock(let h): return "codeBlock(\(h ?? "nil"))"
	case .blockQuote: return "blockQuote"
	case .thematicBreak: return "thematicBreak"
	case .table(let c): return "table(\(c.map { a -> String in switch a.alignment { case .left: return "L"; case .center: return "C"; case .right: return "R"; @unknown default: return "?" } }.joined()))"
	case .tableHeaderRow: return "tableHeaderRow"
	case .tableRow(let r): return "tableRow(\(r))"
	case .tableCell(let c): return "tableCell(\(c))"
	@unknown default: return "unknown"
	}
}

func dump(_ md: String, _ options: AttributedString.MarkdownParsingOptions = .init()) {
	out("== \(md.debugDescription)")
	do {
		let a = try AttributedString(markdown: md, options: options)
		for run in a.runs {
			var line = "  \(String(a[run.range].characters).debugDescription)"
			if let i = run.inlinePresentationIntent { line += " inline=\(i.rawValue)" }
			if let l = run.link { line += " link=\(l.absoluteString)" }
			if let p = run.presentationIntent {
				line += " block=" + p.components.map { "\(kindName($0.kind))#\($0.identity)" }.joined(separator: ",")
				line += " indent=\(p.indentationLevel)"
			}
			if let s = run.markdownSourcePosition { line += " src=\(s.startLine):\(s.startColumn)-\(s.endLine):\(s.endColumn)" }
			out(line)
		}
	} catch {
		out("  error")
	}
}

dump("Plain text")
dump("Some *emphasis* and **strong** and `code` and ~~gone~~")
dump("A [link](https://example.com/x) here")
dump("# Title\n\nFirst paragraph.\n\nSecond *one*.")
dump("- one\n- two\n\n1. first\n2. second")
dump("> quoted **text**\n\n---\n\n```swift\nlet x = 1\n```")
dump("| a | b |\n|:--|--:|\n| 1 | 2 |")
dump("line one\nline two")
dump("**bold**  \nbreak")
dump("keep  *spaces*\nhere", .init(interpretedSyntax: .inlineOnlyPreservingWhitespace))
dump("only *inline*\n\n# not a header", .init(interpretedSyntax: .inlineOnly))
dump("# Pos\n\ntext", .init(allowsExtendedAttributes: false, interpretedSyntax: .full, failurePolicy: .returnPartiallyParsedIfPossible, languageCode: nil, appliesSourcePositionAttributes: true))
let pi = PresentationIntent(.paragraph, identity: 7, parent: PresentationIntent(.blockQuote, identity: 3))
out("built \(pi.components.map { "\(kindName($0.kind))#\($0.identity)" }) \(pi.indentationLevel)")
let pt = PresentationIntent(types: pi.components)
out("types \(pt == pi) \(PresentationIntent.Kind.header(level: 2) == .header(level: 2))")
func domain<E: Error>(_ e: E) -> String { e._domain }
out("domain \(domain(CocoaError(.fileNoSuchFile))) \(("a-b|c"[...].dropFirst()).contains("|"))")
