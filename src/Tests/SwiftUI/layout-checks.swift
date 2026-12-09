// layout-checks.swift - SwiftUI layout checks with the sizes the Mac gives, printed as PASS or FAIL lines
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
import SwiftUI
import AppKit

nonisolated(unsafe) var calls: [String] = []

struct Pager: Layout {
	var page: Int
	func makeCache(subviews: Subviews) -> Int { calls.append("makeCache"); return 0 }
	func updateCache(_ cache: inout Int, subviews: Subviews) { calls.append("updateCache") }
	func sizeThatFits(proposal: ProposedViewSize, subviews: Subviews, cache: inout Int) -> CGSize {
		calls.append("size")
		let h = subviews.map { $0.sizeThatFits(.unspecified).height }.max() ?? 0
		return CGSize(width: proposal.width ?? 100, height: h)
	}
	func placeSubviews(in b: CGRect, proposal: ProposedViewSize, subviews: Subviews, cache: inout Int) {
		calls.append("place")
		for (i, v) in subviews.enumerated() {
			v.place(at: CGPoint(x: b.minX + CGFloat(i - page) * b.width, y: b.minY), anchor: .topLeading, proposal: ProposedViewSize(width: b.width, height: b.height))
		}
	}
}

struct Tag: LayoutValueKey { static let defaultValue = -1 }

struct Tags: Layout {
	func sizeThatFits(proposal: ProposedViewSize, subviews: Subviews, cache: inout ()) -> CGSize {
		CGSize(width: subviews.map { CGFloat($0[Tag.self]) }.reduce(0, +), height: 1)
	}
	func placeSubviews(in b: CGRect, proposal: ProposedViewSize, subviews: Subviews, cache: inout ()) {}
}

func check(_ ok: Bool, _ what: String) { print(ok ? "PASS \(what)" : "FAIL \(what)") }

func fit<V: View>(_ v: V) -> CGSize { NSHostingView(rootView: v).fittingSize }

nonisolated(unsafe) var measured: [String: CGSize] = [:]
struct Probe: View {
	let name: String
	var body: some View { GeometryReader { g in let _ = (measured[name] = g.size); Color.clear } }
}

// lays a view out in a window of the given size and returns what each Probe got
@MainActor func lay<V: View>(_ v: V, _ w: CGFloat, _ h: CGFloat) -> [String: CGSize] {
	measured = [:]
	let win = NSWindow(contentRect: NSRect(x: 0, y: 0, width: w, height: h), styleMask: [.titled], backing: .buffered, defer: false)
	let hv = NSHostingView(rootView: v)
	hv.sizingOptions = []
	win.contentView = hv
	hv.frame = NSRect(x: 0, y: 0, width: w, height: h)
	win.orderFront(win)
	hv.layoutSubtreeIfNeeded()
	hv.display()
	RunLoop.main.run(until: Date().addingTimeInterval(0.3))
	win.orderOut(win)
	return measured
}

// PureDarwin's AppKit takes colour space names as strings
extension Optional where Wrapped == String {
	static var deviceRGB: String? { "NSDeviceRGBColorSpace" }
}

struct Card: ButtonStyle {
	func makeBody(configuration: Configuration) -> some View {
		configuration.label.frame(width: 100, height: 30).background(Color.blue)
	}
}

@main
struct LayoutChecks {
	@MainActor static func main() {
		setbuf(stdout, nil)
		let lists = fit(HStack(spacing: 0) { ForEach(0..<3) { _ in Color.red.frame(width: 10, height: 10) }.padding(5) })
		check(lists == CGSize(width: 60, height: 20), "a modifier on a ForEach applies to each view \(lists)")
		let group = fit(VStack(spacing: 0) { Group { Color.red.frame(width: 10, height: 10); Color.blue.frame(width: 10, height: 10) }.frame(width: 30) })
		check(group == CGSize(width: 30, height: 20), "a modifier on a Group applies to each view \(group)")
		let ideal = NSHostingView(rootView: VStack { Color.red.frame(width: 300, height: 200) }).intrinsicContentSize
		check(ideal == CGSize(width: 300, height: 200), "the intrinsic size of a hosting view is the ideal size of its tree \(ideal)")
		let none = NSHostingView(rootView: Color.red.frame(width: 30, height: 20))
		none.sizingOptions = []
		check(none.intrinsicContentSize == CGSize(width: -1, height: -1), "no intrinsic size without the option")
		let pager = fit(Pager(page: 1) { Color.red.frame(width: 50, height: 16); Color.blue.frame(width: 50, height: 12) }.frame(width: 200))
		check(pager == CGSize(width: 200, height: 16), "a custom layout sizes its subviews \(pager)")
		check(calls.first == "makeCache" && calls.filter { $0 == "makeCache" }.count == 1, "the cache is made once \(calls)")
		let tags = fit(Tags() { Color.red.layoutValue(key: Tag.self, value: 7); Color.blue.layoutValue(key: Tag.self, value: 3); Color.green })
		check(tags.width == 9, "layout values reach the layout, with the default for the rest \(tags)")
		let stack = fit(HStackLayout(spacing: 4) { Color.red.frame(width: 10, height: 10); Color.blue.frame(width: 10, height: 10) })
		check(stack == CGSize(width: 24, height: 10), "HStackLayout lays out like HStack \(stack)")
		func layout<T>(_ t: T.Type, _ size: Int, _ stride: Int, _ align: Int, _ name: String) {
			let got = (MemoryLayout<T>.size, MemoryLayout<T>.stride, MemoryLayout<T>.alignment)
			check(got == (size, stride, align), "\(name) has the size, stride and alignment Mac apps are built against \(got)")
		}
		layout(ScrollPosition.self, 88, 88, 8, "ScrollPosition")
		layout(ScrollPhaseChangeContext.self, 129, 136, 8, "ScrollPhaseChangeContext")
		layout(ScrollAnchorRole.self, 1, 1, 1, "ScrollAnchorRole")
		layout(ViewAlignedScrollTargetBehavior.self, 1, 1, 1, "ViewAlignedScrollTargetBehavior")
		layout(ViewAlignedScrollTargetBehavior.LimitBehavior.self, 1, 1, 1, "LimitBehavior")
		layout(CoordinateSpace.self, 41, 48, 8, "CoordinateSpace")
		layout(NamedCoordinateSpace.self, 41, 48, 8, "NamedCoordinateSpace")
		layout(GeometryProxy.self, 52, 52, 4, "GeometryProxy")
		layout(ScrollGeometry.self, 112, 112, 8, "ScrollGeometry")
		layout(ScrollPhase.self, 1, 1, 1, "ScrollPhase")
		layout(AppStorage<Bool>.self, 8, 8, 8, "AppStorage")
		layout(ToolbarItemPlacement.self, 41, 48, 8, "ToolbarItemPlacement")
		layout(Text.self, 32, 32, 8, "Text")
		layout(ToolbarItem<(), Text>.self, 83, 88, 8, "ToolbarItem")
		let phases: [ScrollPhase] = [.idle, .tracking, .interacting, .decelerating, .animating]
		check(phases.map { unsafeBitCast($0, to: UInt8.self) } == [0, 1, 2, 3, 4], "scroll phases keep the Mac case order")
		check(!ScrollPhase.idle.isScrolling && ScrollPhase.decelerating.isScrolling, "only the idle phase is not scrolling")
		let roles: [ScrollAnchorRole] = [.alignment, .initialOffset, .sizeChanges]
		check(roles.map { unsafeBitCast($0, to: UInt8.self) } == [2, 0, 1], "scroll anchor roles keep the Mac values")
		let limits: [ViewAlignedScrollTargetBehavior.LimitBehavior] = [.automatic, .always, .never]
		check(limits.map { unsafeBitCast($0, to: UInt8.self) } == [0, 1, 3], "limit behaviours keep the Mac values")
		var spaces: [CoordinateSpace] = [.global, .local]
		spaces.append(.named("x"))
		_ = NSApplication.shared
		let padded = fit(Color.red.frame(width: 10, height: 10).padding(CGFloat(5)))
		check(padded == CGSize(width: 20, height: 20), "padding by a length pads every edge \(padded)")
		var moved = Path()
		moved.addPath(Path(CGRect(x: 0, y: 0, width: 4, height: 4)), transform: CGAffineTransform(a: 1, b: 0, c: 0, d: 1, tx: 10, ty: 0))
		check(moved.boundingRect == CGRect(x: 10, y: 0, width: 4, height: 4), "addPath applies its transform \(moved.boundingRect)")
		check(Edge.Set(.bottom) == .bottom && Edge.Set(.leading) == .leading, "an edge set made from one edge")
		var picked = 1
		let list = fit(List(selection: Binding(get: { picked }, set: { picked = $0 })) { Text("A").tag(1) }.frame(width: 50, height: 40))
		check(list == CGSize(width: 50, height: 40), "a list with a plain selection binding lays out \(list)")
		var route: [Int] = []
		let navStack = fit(NavigationStack(path: Binding(get: { route }, set: { route = $0 })) { Color.red.frame(width: 30, height: 20) })
		check(navStack.width >= 30 && navStack.height >= 20, "a navigation stack with a path of values lays out \(navStack)")
		let rep = NSBitmapImageRep(bitmapDataPlanes: nil, pixelsWide: 20, pixelsHigh: 10, bitsPerSample: 8, samplesPerPixel: 4, hasAlpha: true, isPlanar: false, colorSpaceName: .deviceRGB, bytesPerRow: 80, bitsPerPixel: 32)!
		let picture = NSImage(size: NSSize(width: 20, height: 10))
		picture.addRepresentation(rep)
		let natural = fit(Image(nsImage: picture))
		check(natural == CGSize(width: 20, height: 10), "an image takes the size of its picture \(natural)")
		let stretched = lay(VStack { Image(nsImage: picture).resizable().frame(width: 50, height: 40).background(Probe(name: "img")) }, 200, 100)
		check(stretched["img"] == CGSize(width: 50, height: 40), "a resizable image fills its frame \(stretched)")
		let inStack = fit(HStack(spacing: 0) { Image(nsImage: picture); Color.red.frame(width: 5, height: 5) })
		check(inStack == CGSize(width: 25, height: 10), "an image lays out in a stack \(inStack)")
		if let cg = rep.cgImage {
			let half = fit(Image(decorative: cg, scale: 2))
			check(half == CGSize(width: 10, height: 5), "a picture with scale 2 takes half its pixel size \(half)")
		} else { check(false, "the bitmap gives a CGImage") }
		let card = fit(Button("Hi") {}.buttonStyle(Card()))
		check(card == CGSize(width: 100, height: 30), "a custom button style draws its body \(card)")
		let plain = fit(Button("Hello") {}.buttonStyle(.plain)), text = fit(Text("Hello"))
		check(plain == text, "a plain button is the size of its text \(plain) \(text)")
		let row = fit(Button {} label: { HStack { Color.red.frame(width: 8, height: 8); Text("A") } }.buttonStyle(.plain))
		let rowAlone = fit(HStack { Color.red.frame(width: 8, height: 8); Text("A") })
		check(row == rowAlone, "a plain button with a row label is the size of the row \(row)")
		let inner = fit(VStack { Button("Hi") {} }.buttonStyle(Card()))
		check(inner == CGSize(width: 100, height: 30), "a button style reaches the buttons inside \(inner)")
		let scroll = lay(ScrollView(.horizontal) { HStack(spacing: 0) { Probe(name: "full").containerRelativeFrame(.horizontal); Probe(name: "less").containerRelativeFrame(.horizontal) { l, _ in l - 40 } } }.frame(width: 300, height: 100), 300, 100)
		check(scroll["full"] == CGSize(width: 300, height: 100) && scroll["less"] == CGSize(width: 260, height: 100), "containerRelativeFrame takes the size of the scroll view \(scroll)")
		let span = lay(ScrollView(.horizontal) { Probe(name: "span").containerRelativeFrame(.horizontal, count: 3, span: 2, spacing: 10) }.frame(width: 300, height: 100), 300, 100)
		check(abs((span["span"]?.width ?? 0) - 196.667) < 0.01, "containerRelativeFrame with a count and span \(span)")
		let window = lay(VStack { Probe(name: "half").containerRelativeFrame(.horizontal) { l, _ in l / 2 } }.frame(width: 200, height: 150), 400, 300)
		check(window["half"] == CGSize(width: 200, height: 150), "outside a scroll view the container is the window \(window)")
		let bare = lay(ScrollView(.horizontal) { Probe(name: "bare") }.frame(width: 300, height: 100), 300, 100)
		check(bare["bare"] == CGSize(width: 10, height: 100), "a geometry reader in a horizontal scroll view gets the default width \(bare)")
		let inset = lay(Probe(name: "main").safeAreaInset(edge: .bottom) { Probe(name: "inset").frame(width: 50, height: 20) }, 200, 100)
		check(inset["main"] == CGSize(width: 200, height: 72) && inset["inset"] == CGSize(width: 50, height: 20), "a bottom inset takes its height and the spacing from the view \(inset)")
		let lead = lay(Probe(name: "main").safeAreaInset(edge: .bottom, alignment: .leading, spacing: 5) { Probe(name: "inset").frame(width: 50, height: 20) }, 200, 100)
		check(lead["main"] == CGSize(width: 200, height: 75), "an inset with its own spacing \(lead)")
		let wide = fit(ViewThatFits { Color.red.frame(width: 300, height: 10); Color.blue.frame(width: 80, height: 20) }.frame(width: 100))
		check(wide == CGSize(width: 100, height: 20), "ViewThatFits takes the first child that fits \(wide)")
		let first = fit(ViewThatFits { Color.red.frame(width: 60, height: 10); Color.blue.frame(width: 80, height: 20) }.frame(width: 100))
		check(first == CGSize(width: 100, height: 10), "ViewThatFits keeps the first child when it fits \(first)")
		let lastFit = fit(ViewThatFits { Color.red.frame(width: 300, height: 10); Color.blue.frame(width: 200, height: 20) }.frame(width: 100))
		check(lastFit == CGSize(width: 100, height: 20), "ViewThatFits falls back to the last child \(lastFit)")
		let tags2 = spaces.map { c in withUnsafeBytes(of: c) { $0[40] } }
		check(tags2 == [2, 2, 0], "coordinate spaces keep the Mac case layout")
		print("DONE")
	}
}
