// foundation-locale.swift - Swift command-line smoke test: TimeZone, Locale and Calendar on the CoreFoundation backend
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
import Darwin
import Foundation

func check(_ ok: Bool, _ what: String) {
	print(ok ? "PASS \(what)" : "FAIL \(what)")
	if !ok { exit(1) }
}

setbuf(stdout, nil)

let ny = TimeZone(identifier: "America/New_York")
check(ny != nil, "TimeZone by name")
let winter = Date(timeIntervalSince1970: 1_700_000_000)
let summer = Date(timeIntervalSince1970: 1_690_000_000)
check(ny?.secondsFromGMT(for: winter) == -18000, "New York winter offset")
check(ny?.isDaylightSavingTime(for: summer) == true && ny?.abbreviation(for: summer) == "EDT", "New York summer time")
check(TimeZone(secondsFromGMT: 3600)?.secondsFromGMT() == 3600, "fixed offset zone")

check(Locale(identifier: "de_DE").decimalSeparator == ",", "de_DE decimal separator")
check(Locale(identifier: "en_US").region?.identifier == "US", "en_US region")
check(Locale(identifier: "ja_JP").languageCode == "ja", "ja_JP language")

var cal = Calendar(identifier: .gregorian)
cal.timeZone = ny!
let c = cal.dateComponents([.year, .month, .day, .hour], from: winter)
check(c.year == 2023 && c.month == 11 && c.day == 14 && c.hour == 17, "date components in New York")
let back = cal.date(from: DateComponents(timeZone: ny, year: 2023, month: 11, day: 14, hour: 17, minute: 13, second: 20))
check(back == winter, "date from components")
check(Calendar(identifier: .iso8601).firstWeekday == 2, "ISO 8601 week starts on Monday")

// the calendars ICU knows beyond the Gregorian one, on NSCalendar
let utc = TimeZone(secondsFromGMT: 0)!
let epoch = Date(timeIntervalSince1970: 0)
func year(_ id: Calendar.Identifier) -> Int? {
	var k = Calendar(identifier: id)
	k.timeZone = utc
	return k.dateComponents([.year], from: epoch).year
}
check(year(.buddhist) == 2513, "Buddhist year of 1970")
check(year(.hebrew) == 5730, "Hebrew year of 1970")
check(year(.japanese) == 45, "Japanese year of 1970 (Showa 45)")
check(year(.islamicCivil) == 1389, "Islamic civil year of 1970")
check(year(.republicOfChina) == 59, "Republic of China year of 1970")
check(year(.persian) == 1348, "Persian year of 1970")
var heb = Calendar(identifier: .hebrew)
heb.timeZone = utc
let hd = heb.dateComponents([.year, .month, .day], from: epoch)
check(heb.date(from: hd) == epoch, "Hebrew date round trip")
check(heb.range(of: .month, in: .year, for: epoch)?.count == 13, "Hebrew leap year has 13 months")
let plus = heb.date(byAdding: DateComponents(month: 1), to: epoch)
check(plus != nil && plus! > epoch, "add a Hebrew month")
check(heb.isDate(epoch, inSameDayAs: epoch.addingTimeInterval(60)), "same day in the Hebrew calendar")
check(heb.dateInterval(of: .day, for: epoch)?.duration == 86400, "day interval")
var bud = Calendar(identifier: .buddhist)
bud.timeZone = utc
bud.firstWeekday = 2
check(bud.firstWeekday == 2 && bud != Calendar(identifier: .buddhist), "firstWeekday is kept and counts for equality")

print("DONE")
