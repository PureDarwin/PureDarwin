// foundation-localization.swift - String.LocalizationValue, LocalizedStringResource and String(localized:), the same output on macOS and PD
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
import Foundation

func out(_ s: String) { print(s); fflush(stdout) }

let n = 3
let name = "Ada"
out(String(localized: "Plain text"))
out(String(localized: "Count \(n) for \(name)"))
out(String(localized: "Ratio \(0.5, specifier: "%.2f") done"))
out(String(localized: "Fifty \(50)% off"))
out(String(localized: "greeting.key", defaultValue: "Hi \(name)"))
let v: String.LocalizationValue = "Total \(n)"
out(String(localized: v, table: "Missing", locale: Locale(identifier: "en_US")))
out("equal \(v == "Total \(n)") \(v == String.LocalizationValue("Total 3"))")
let r: LocalizedStringResource = "Resource \(n)"
out(String(localized: r))
out("key \(r.key) table \(r.table ?? "nil")")
let r2 = LocalizedStringResource("Named \(name)", table: "T", bundle: .main)
out("\(String(localized: r2)) \(r2.table ?? "nil") \(r2.key)")
let r3 = LocalizedStringResource("res.key", defaultValue: "Default \(n)")
out("\(String(localized: r3)) \(r3.key)")
struct Thing: CustomLocalizedStringResourceConvertible {
	var localizedStringResource: LocalizedStringResource { "A thing" }
}
out(String(localized: Thing().localizedStringResource))
let data = try! JSONEncoder().encode(v)
let v2 = try! JSONDecoder().decode(String.LocalizationValue.self, from: data)
out("codable \(v2 == v)")
