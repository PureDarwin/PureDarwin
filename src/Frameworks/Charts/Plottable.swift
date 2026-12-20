// Plottable.swift - Charts.framework: plottable data values and their numeric positions
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
import Foundation

public protocol Plottable {
	associatedtype PrimitivePlottable: PrimitivePlottableProtocol
	var primitivePlottable: PrimitivePlottable { get }
	init?(primitivePlottable: PrimitivePlottable)
}

// the primitive types the scales understand, each its own primitive
public protocol PrimitivePlottableProtocol: Plottable {}

extension Double: PrimitivePlottableProtocol {
	public var primitivePlottable: Double { self }
	public init?(primitivePlottable: Double) { self = primitivePlottable }
}

extension Int: PrimitivePlottableProtocol {
	public var primitivePlottable: Int { self }
	public init?(primitivePlottable: Int) { self = primitivePlottable }
}

extension Float: PrimitivePlottableProtocol {
	public var primitivePlottable: Float { self }
	public init?(primitivePlottable: Float) { self = primitivePlottable }
}

extension String: PrimitivePlottableProtocol {
	public var primitivePlottable: String { self }
	public init?(primitivePlottable: String) { self = primitivePlottable }
}

extension Date: PrimitivePlottableProtocol {
	public var primitivePlottable: Date { self }
	public init?(primitivePlottable: Date) { self = primitivePlottable }
}

// a value's position on a quantitative scale, nil for categories which are not drawn yet
func _pdNumber<P: Plottable>(_ v: P) -> Double? {
	switch v.primitivePlottable as Any {
	case let d as Double: return d.isFinite ? d : nil
	case let i as Int: return Double(i)
	case let f as Float: return f.isFinite ? Double(f) : nil
	case let d as Date: return d.timeIntervalSinceReferenceDate
	default: return nil
	}
}

// the inverse, a scale position as a value of the caller's type
func _pdValue<P: Plottable>(_ x: Double, as type: P.Type) -> P? {
	guard x.isFinite else { return nil }
	let prim: Any
	switch P.PrimitivePlottable.self {
	case is Double.Type: prim = x
	case is Int.Type:
		let r = x.rounded()
		guard r >= Double(Int.min), r <= Double(Int.max) else { return nil }
		prim = Int(r)
	case is Float.Type: prim = Float(x)
	case is Date.Type: prim = Date(timeIntervalSinceReferenceDate: x)
	default: return nil
	}
	guard let p = prim as? P.PrimitivePlottable else { return nil }
	return P(primitivePlottable: p)
}

public struct PlottableValue<Value: Plottable> {
	let label: String
	let value: Value

	public static func value<S: StringProtocol>(_ label: S, _ value: Value) -> PlottableValue<Value> {
		PlottableValue(label: String(label), value: value)
	}
}
