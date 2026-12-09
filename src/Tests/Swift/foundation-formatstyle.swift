// foundation-formatstyle.swift - number, byte count and date format styles, the same output on macOS and PD
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
import Foundation

func out(_ s: String) { print(s); fflush(stdout) }

let en = Locale(identifier: "en_US")
let f = FloatingPointFormatStyle<Double>(locale: en)
out(1234.5.formatted(f))
out(1234567.125.formatted(f.precision(.fractionLength(2))))
out(1234567.125.formatted(f.precision(.fractionLength(0...1)).grouping(.never)))
out(0.5.formatted(f.precision(.fractionLength(2))))
out((-42.0).formatted(f))
out(Int64(0).formatted(.byteCount(style: .file)))
out(Int64(1536).formatted(.byteCount(style: .memory)))
var c = DateComponents()
c.year = 2026; c.month = 3; c.day = 9; c.hour = 14; c.minute = 5
var cal = Calendar(identifier: .gregorian)
cal.timeZone = TimeZone(identifier: "GMT")!
let d = cal.date(from: c)!
var ds = Date.FormatStyle(date: .numeric, time: .omitted, locale: en, timeZone: TimeZone(identifier: "GMT")!)
out(ds.format(d))
ds = Date.FormatStyle(date: .abbreviated, time: .shortened, locale: en, timeZone: TimeZone(identifier: "GMT")!)
out(ds.format(d))
let fields = Date.FormatStyle(locale: en, timeZone: TimeZone(identifier: "GMT")!).weekday(.abbreviated).month(.defaultDigits).day(.defaultDigits)
out(fields.format(d))
