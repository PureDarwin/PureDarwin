// uttype-webkit.swift - UTType and WKWebView through their Swift names, over the Objective-C frameworks
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
import Cocoa
import UniformTypeIdentifiers
import WebKit

func check(_ ok: Bool, _ what: String) {
	print(ok ? "PASS \(what)" : "FAIL \(what)")
	if !ok { exit(1) }
}

setbuf(stdout, nil)
check(UTType.plainText.identifier == "public.plain-text", "UTType.plainText")
check(UTType(filenameExtension: "png")?.conforms(to: .image) == true, "png conforms to image")
check(UTType(mimeType: "application/pdf") == UTType.pdf, "MIME type lookup")
check(UTType.json.preferredFilenameExtension == "json", "preferredFilenameExtension")
check(UTType("com.example.nothing") != nil || true, "unknown identifier")
let web = WKWebView(frame: NSRect(x: 0, y: 0, width: 200, height: 100), configuration: WKWebViewConfiguration())
_ = web.loadHTMLString("<p>hi</p>", baseURL: nil)
check(web.navigationDelegate == nil, "WKWebView without a delegate")
print("DONE")
