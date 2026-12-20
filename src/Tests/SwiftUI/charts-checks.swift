// charts-checks.swift - Charts checks: a chart laid out in a window, its proxy and axis values, printed as PASS or FAIL lines
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
import SwiftUI
import Charts
import AppKit

func check(_ ok: Bool, _ what: String) { print(ok ? "PASS \(what)" : "FAIL \(what)") }

struct Span: Identifiable {
	let id: Int
	let start: Double
	let end: Double
	let height: Double
}

nonisolated(unsafe) var positions: [Double: CGFloat] = [:]
nonisolated(unsafe) var overlaySize: CGSize = .zero
nonisolated(unsafe) var axisValues: [Double] = []
nonisolated(unsafe) var axisCount = 0

// the chart shape iTerm2 uses: rectangles and rules, an x axis with custom labels, an overlay reading the proxy
struct Sample: View {
	let spans = [Span(id: 0, start: 0, end: 2, height: 3), Span(id: 1, start: 3, end: 7, height: 5), Span(id: 2, start: 8, end: 10, height: 1)]
	@State var selected: Double? = nil
	var body: some View {
		Chart {
			ForEach(spans, id: \.id) { s in
				RectangleMark(xStart: .value("Start", s.start), xEnd: .value("End", s.end), yStart: .value("Low", 0.0), yEnd: .value("High", s.height))
					.foregroundStyle(Color.green)
			}
			RuleMark(x: .value("Now", 5.0), yStart: nil, yEnd: nil)
				.lineStyle(StrokeStyle(lineWidth: 2))
				.foregroundStyle(Color.red)
		}
		.chartXAxis {
			AxisMarks(preset: .automatic, position: .automatic, values: .automatic) { value in
				AxisGridLine(centered: nil, stroke: StrokeStyle(lineWidth: 1))
				AxisTick(centered: nil, length: .automatic, stroke: nil)
				AxisValueLabel(centered: nil, anchor: nil, multiLabelAlignment: nil, collisionResolution: .automatic, offsetsMarks: nil, orientation: .automatic, horizontalSpacing: nil, verticalSpacing: nil) {
					let _ = (axisValues.append(value.as(Double.self) ?? -1), axisCount = value.count)
					Text("\(Int(value.as(Double.self) ?? 0))s")
				}
			}
		}
		.chartOverlay(alignment: .topLeading) { proxy in
			GeometryReader { g in
				let _ = {
					overlaySize = g.size
					for v in [0.0, 5.0, 10.0] { positions[v] = proxy.position(forX: v) ?? -1 }
				}()
				Color.clear
			}
		}
		.chartXSelection(value: $selected)
	}
}

@main
struct ChartsChecks {
	@MainActor static func main() {
		setbuf(stdout, nil)
		let win = NSWindow(contentRect: NSRect(x: 0, y: 0, width: 400, height: 200), styleMask: [.titled], backing: .buffered, defer: false)
		let hv = NSHostingView(rootView: Sample())
		hv.sizingOptions = []
		win.contentView = hv
		hv.frame = NSRect(x: 0, y: 0, width: 400, height: 200)
		win.orderFront(win)
		hv.layoutSubtreeIfNeeded()
		hv.display()
		RunLoop.main.run(until: Date().addingTimeInterval(0.5))

		check(overlaySize == CGSize(width: 400, height: 200), "the overlay covers the chart \(overlaySize)")
		let p0 = positions[0] ?? -1, p5 = positions[5] ?? -1, p10 = positions[10] ?? -1
		check(p0 == 0, "x 0 is the plot's leading edge \(p0)")
		check(p10 > 300 && p10 < 400, "x 10 is the plot's trailing edge, left of the y labels \(p10)")
		check(abs(p5 - p10 / 2) < 0.5, "x 5 is half way \(p5)")
		check(axisValues.contains(0) && axisValues.contains(10), "the x axis labels are asked for 0 and 10 \(axisValues)")
		check(axisCount >= 2, "axis values know their count \(axisCount)")
		print("DONE charts-checks")
		// --hold keeps the window up for a screenshot
		if CommandLine.arguments.contains("--hold") { RunLoop.main.run(until: Date().addingTimeInterval(60)) }
		win.orderOut(win)
	}
}
