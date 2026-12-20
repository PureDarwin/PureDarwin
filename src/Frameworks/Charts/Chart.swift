// Chart.swift - Charts.framework: the Chart view, its scales, plot layout and chart proxy
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
import Foundation
import CoreGraphics
import SwiftUI

// a linear scale over a data range, extended to whole tick steps as the automatic scales are
struct _PDScale {
	var lo: Double
	var hi: Double
	var step: Double

	init(lo inLo: Double, hi inHi: Double, includeZero: Bool, ticks: Int) {
		var lo = inLo, hi = inHi
		if !(lo <= hi) { lo = 0; hi = 1 }
		if includeZero { lo = min(lo, 0); hi = max(hi, 0) }
		if lo == hi {
			// a single value still gets a range around it
			let pad = lo == 0 ? 1 : abs(lo) * 0.5
			lo -= pad; hi += pad
		}
		let s = _pdNiceStep(hi - lo, max(ticks, 1))
		self.step = s
		self.lo = (lo / s).rounded(.down) * s
		self.hi = (hi / s).rounded(.up) * s
		if self.hi <= self.lo { self.hi = self.lo + s }
	}

	// 0 at lo and 1 at hi
	func unit(_ v: Double) -> Double { (v - lo) / (hi - lo) }

	var ticks: [Double] {
		var out: [Double] = []
		let n = Int(((hi - lo) / step).rounded())
		if n < 0 || n > 1000 { return [lo, hi] }
		for i in 0...n { out.append(lo + Double(i) * step) }
		return out
	}
}

// 1, 2, 2.5 or 5 times a power of ten, the step that gives about count ticks
func _pdNiceStep(_ span: Double, _ count: Int) -> Double {
	let raw = span / Double(count)
	guard raw > 0, raw.isFinite else { return 1 }
	let mag = pow(10, (log10(raw)).rounded(.down))
	let f = raw / mag
	let nf: Double = f <= 1 ? 1 : f <= 2 ? 2 : f <= 2.5 ? 2.5 : f <= 5 ? 5 : 10
	return nf * mag
}

// a tick value as text, with as many decimals as the step needs
func _pdFormat(_ v: Double, step: Double) -> String {
	let decimals = step >= 1 ? 0 : min(6, Int((-log10(step)).rounded(.up)))
	if decimals == 0 {
		let r = v.rounded()
		if abs(r) < 1e15 { return String(Int(r)) }
		return String(r)
	}
	return String(format: "%.\(decimals)f", v)
}

// the data extent of a set of marks, nil on an axis no mark sets
struct _PDExtent {
	var x: (Double, Double)?
	var y: (Double, Double)?
	init(_ marks: [_PDMark]) {
		func add(_ r: inout (Double, Double)?, _ vs: Double...) {
			for v in vs { r = r.map { (min($0.0, v), max($0.1, v)) } ?? (v, v) }
		}
		for m in marks {
			switch m.kind {
			case .rule(let x, _, _): add(&self.x, x)
			case .rect(let a, let b, let c, let d): add(&self.x, a, b); add(&self.y, c, d)
			}
		}
	}
}

// where the plot sits in the chart, and its scales
struct _PDPlot {
	var size: CGSize
	var x: _PDScale
	var y: _PDScale
	func px(_ v: Double) -> CGFloat { CGFloat(x.unit(v)) * size.width }
	func py(_ v: Double) -> CGFloat { size.height - CGFloat(y.unit(v)) * size.height }
}

// one mark, drawn in the plot's coordinates
struct _PDMarkShape: Shape {
	let kind: _PDMark.Kind
	let plot: _PDPlot

	func path(in rect: CGRect) -> Path {
		var p = Path()
		switch kind {
		case .rule(let x, let ys, let ye):
			let px = plot.px(x)
			p.move(to: CGPoint(x: px, y: ys ?? 0))
			p.addLine(to: CGPoint(x: px, y: ye ?? plot.size.height))
		case .rect(let a, let b, let c, let d):
			let x0 = plot.px(a), x1 = plot.px(b), y0 = plot.py(c), y1 = plot.py(d)
			p.addRect(CGRect(x: min(x0, x1), y: min(y0, y1), width: abs(x1 - x0), height: abs(y1 - y0)))
		}
		return p
	}
}

// axis lines, one path for every grid line or tick of a style
struct _PDLinesShape: Shape {
	let lines: [(CGPoint, CGPoint)]
	func path(in rect: CGRect) -> Path {
		var p = Path()
		for (a, b) in lines { p.move(to: a); p.addLine(to: b) }
		return p
	}
}

public struct Chart<Content: ChartContent>: View {
	let content: Content
	@Environment(\._pdChartXAxis) var xAxis
	@Environment(\._pdChartOverlay) var overlay
	@Environment(\._pdChartXSelection) var xSelection

	public init(@ChartContentBuilder content: () -> Content) {
		self.content = content()
	}

	public var body: some View {
		var marks: [_PDMark] = []
		_pdCollect(content, &marks)
		let layout = _PDChartLayout(marks: marks, xAxis: xAxis ?? .automatic, overlay: overlay, selection: xSelection)
		return GeometryReader { geo in layout.view(geo.size) }
	}
}

// the pieces of a laid out chart, built once the chart knows its size
struct _PDChartLayout {
	let marks: [_PDMark]
	let xAxis: _PDAxisSpec
	let overlay: _PDOverlaySpec?
	let selection: ((Double?) -> Void)?

	// room under the plot for x ticks and labels, beside it for y labels
	static let labelHeight: CGFloat = 16
	static let labelGap: CGFloat = 2
	static let charWidth: CGFloat = 6.5

	@MainActor func view(_ size: CGSize) -> some View {
		let extent = _PDExtent(marks)
		let xr = extent.x ?? (0, 1), yr = extent.y ?? (0, 1)

		// the x axis elements come first, they decide how much room sits under the plot
		let xTicksWanted = max(2, min(10, Int(size.width / 80)))
		var xScale = _PDScale(lo: xr.0, hi: xr.1, includeZero: false, ticks: xTicksWanted)
		var xItems = xAxis.items(xScale)
		let maxTick = xItems.reduce(CGFloat(0)) { max($0, $1.tickLength ?? 0) }
		let hasLabels = xItems.contains { $0.label != nil }
		let bottom = (maxTick > 0 ? maxTick : 0) + (hasLabels ? Self.labelGap + Self.labelHeight : 0)

		let plotH = max(1, size.height - bottom)
		let yTicksWanted = max(2, min(8, Int(plotH / 40)))
		let yScale = _PDScale(lo: yr.0, hi: yr.1, includeZero: extent.y != nil, ticks: yTicksWanted)
		let yLabels = yScale.ticks.map { _pdFormat($0, step: yScale.step) }
		let yWidth = (yLabels.map { CGFloat($0.count) }.max() ?? 0) * Self.charWidth + 2 * Self.labelGap
		let plotW = max(1, size.width - yWidth)

		// with the plot narrower than the chart the x ticks may want a different step
		let xTicksFinal = max(2, min(10, Int(plotW / 80)))
		if xTicksFinal != xTicksWanted {
			xScale = _PDScale(lo: xr.0, hi: xr.1, includeZero: false, ticks: xTicksFinal)
			xItems = xAxis.items(xScale)
		}

		let plot = _PDPlot(size: CGSize(width: plotW, height: plotH), x: xScale, y: yScale)
		let proxy = ChartProxy(plot)

		// y axis, automatic: grid lines across the plot and labels on its trailing side
		let yGrid = yScale.ticks.map { v -> (CGPoint, CGPoint) in
			let y = plot.py(v)
			return (CGPoint(x: 0, y: y), CGPoint(x: plotW, y: y))
		}
		let yLabelViews: [(CGPoint, AnyView)] = zip(yScale.ticks, yLabels).map { v, s in
			(CGPoint(x: plotW + Self.labelGap + CGFloat(s.count) * Self.charWidth / 2, y: plot.py(v)),
			 AnyView(Text(s).font(.caption).foregroundStyle(.secondary).fixedSize()))
		}

		// x axis: grid lines up the plot, ticks below it, labels under the ticks
		var xLines: [(StrokeStyle, [(CGPoint, CGPoint)])] = []
		var xLabelViews: [(CGPoint, AnyView)] = []
		for item in xItems {
			let x = plot.px(item.value)
			guard x >= -0.5, x <= plotW + 0.5 else { continue }
			if let grid = item.grid { xLines.append((grid, [(CGPoint(x: x, y: 0), CGPoint(x: x, y: plotH))])) }
			if let tick = item.tickLength, let st = item.tickStroke {
				xLines.append((st, [(CGPoint(x: x, y: plotH), CGPoint(x: x, y: plotH + tick))]))
			}
			if let label = item.label {
				let y = plotH + maxTick + Self.labelGap + Self.labelHeight / 2
				xLabelViews.append((CGPoint(x: x, y: y), label))
			}
		}

		let gridColor = Color.gray.opacity(0.35)
		let markViews: [AnyView] = marks.map { m in
			let shape = _PDMarkShape(kind: m.kind, plot: plot)
			let how: _PDMarkPaint
			switch m.kind {
			case .rule: how = .stroke(m.stroke?.lineWidth ?? 1)
			case .rect: how = .fill
			}
			if let paint = m.paint { return paint(shape, how) }
			switch how {
			case .fill: return AnyView(shape.fill(Color.accentColor))
			case .stroke(let w): return AnyView(shape.stroke(Color.accentColor, lineWidth: w))
			}
		}
		let overlayView: AnyView? = overlay.map { $0.make(proxy) }
		let selection = self.selection

		return ZStack(alignment: .topLeading) {
			_PDLinesShape(lines: yGrid).stroke(gridColor, lineWidth: 0.5)
				.frame(width: size.width, height: size.height, alignment: .topLeading)
			ForEach(0..<xLines.count, id: \.self) { i in
				_PDLinesShape(lines: xLines[i].1).stroke(gridColor, lineWidth: xLines[i].0.lineWidth)
					.frame(width: size.width, height: size.height, alignment: .topLeading)
			}
			ForEach(0..<markViews.count, id: \.self) { i in
				markViews[i]
					.frame(width: plotW, height: plotH, alignment: .topLeading)
					.clipped()
			}
			ForEach(0..<yLabelViews.count, id: \.self) { i in
				yLabelViews[i].1.position(yLabelViews[i].0)
			}
			ForEach(0..<xLabelViews.count, id: \.self) { i in
				xLabelViews[i].1.position(xLabelViews[i].0)
			}
			if let selection {
				Rectangle().fill(Color.clear)
					.frame(width: plotW, height: plotH)
					.contentShape(Rectangle())
					.gesture(DragGesture(minimumDistance: 0)
						.onChanged { v in selection(proxy.number(atX: v.location.x)) }
						.onEnded { _ in selection(nil) })
			}
			if let overlayView, let o = overlay {
				overlayView.frame(width: size.width, height: size.height, alignment: o.alignment)
			}
		}
		.frame(width: size.width, height: size.height, alignment: .topLeading)
	}
}

public struct ChartProxy {
	let plotSize: CGSize
	let x: _PDScale
	let y: _PDScale

	init(_ plot: _PDPlot) { plotSize = plot.size; x = plot.x; y = plot.y }

	// x positions are relative to the plot, which starts at the chart's leading edge
	public func position<P: Plottable>(forX value: P) -> CGFloat? {
		guard let v = _pdNumber(value) else { return nil }
		return CGFloat(x.unit(v)) * plotSize.width
	}

	func number(atX px: CGFloat) -> Double? {
		guard plotSize.width > 0 else { return nil }
		let u = Double(min(max(px, 0), plotSize.width) / plotSize.width)
		return x.lo + u * (x.hi - x.lo)
	}
}

// what the view modifiers hand down to the chart

struct _PDOverlaySpec {
	let alignment: Alignment
	let make: (ChartProxy) -> AnyView
}

private struct _PDChartXAxisKey: EnvironmentKey { static var defaultValue: _PDAxisSpec? { nil } }
private struct _PDChartOverlayKey: EnvironmentKey { static var defaultValue: _PDOverlaySpec? { nil } }
private struct _PDChartXSelectionKey: EnvironmentKey { static var defaultValue: ((Double?) -> Void)? { nil } }

extension EnvironmentValues {
	var _pdChartXAxis: _PDAxisSpec? {
		get { self[_PDChartXAxisKey.self] }
		set { self[_PDChartXAxisKey.self] = newValue }
	}
	var _pdChartOverlay: _PDOverlaySpec? {
		get { self[_PDChartOverlayKey.self] }
		set { self[_PDChartOverlayKey.self] = newValue }
	}
	var _pdChartXSelection: ((Double?) -> Void)? {
		get { self[_PDChartXSelectionKey.self] }
		set { self[_PDChartXSelectionKey.self] = newValue }
	}
}

extension View {
	public func chartXAxis<C: AxisContent>(@AxisContentBuilder content: () -> C) -> some View {
		var parts: [_PDAxisMarksSpec] = []
		_pdCollectAxis(content(), &parts)
		return environment(\._pdChartXAxis, _PDAxisSpec(parts: parts))
	}

	public func chartOverlay<V: View>(alignment: Alignment = .center, content: @escaping (ChartProxy) -> V) -> some View {
		environment(\._pdChartOverlay, _PDOverlaySpec(alignment: alignment, make: { AnyView(content($0)) }))
	}

	// a drag over the plot selects the x value under the pointer, letting go clears it
	public func chartXSelection<P: Plottable>(value: Binding<P?>) -> some View {
		environment(\._pdChartXSelection, { v in value.wrappedValue = v.flatMap { _pdValue($0, as: P.self) } })
	}
}
