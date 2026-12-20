// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#include <CoreFoundation/CoreFoundation.h>
#include "common.h"

// the spans CFStringTokenizer hands back for a string, joined as "start+length " pairs
static void spans(CFStringRef s, CFOptionFlags unit, char *out, size_t n)
{
    CFStringTokenizerRef t = CFStringTokenizerCreate(kCFAllocatorDefault, s, CFRangeMake(0, CFStringGetLength(s)), unit, NULL);
    out[0] = 0;
    if (!t) {
        snprintf(out, n, "(null)");
        return;
    }
    while (CFStringTokenizerAdvanceToNextToken(t) != kCFStringTokenizerTokenNone) {
        CFRange r = CFStringTokenizerGetCurrentTokenRange(t);
        size_t l = strlen(out);
        snprintf(out + l, n - l, "%ld+%ld ", (long)r.location, (long)r.length);
    }
    CFRelease(t);
}

int main(void)
{
    char out[256];
    CFStringRef s = CFSTR("Hello, big world 42");
    spans(s, kCFStringTokenizerUnitWord, out, sizeof out);
    CHECK(!strcmp(out, "0+5 7+3 11+5 17+2 "), "word tokens skip spaces and punctuation: %s", out);
    spans(s, kCFStringTokenizerUnitWordBoundary, out, sizeof out);
    CHECK(!strcmp(out, "0+5 5+1 6+1 7+3 10+1 11+5 16+1 17+2 "), "word boundaries cover everything: %s", out);
    spans(CFSTR("One. Two! Three"), kCFStringTokenizerUnitSentence, out, sizeof out);
    CHECK(!strcmp(out, "0+5 5+5 10+5 "), "sentences: %s", out);
    spans(CFSTR("a\nb\r\nc"), kCFStringTokenizerUnitParagraph, out, sizeof out);
    CHECK(!strcmp(out, "0+2 2+3 5+1 "), "paragraphs: %s", out);

    CFStringTokenizerRef t = CFStringTokenizerCreate(kCFAllocatorDefault, s, CFRangeMake(0, CFStringGetLength(s)), kCFStringTokenizerUnitWord, NULL);
    CFStringTokenizerTokenType type = CFStringTokenizerGoToTokenAtIndex(t, 8);
    CFRange r = CFStringTokenizerGetCurrentTokenRange(t);
    CHECK(type != kCFStringTokenizerTokenNone && r.location == 7 && r.length == 3, "token at index 8: %ld+%ld", (long)r.location, (long)r.length);
    CHECK(CFStringTokenizerAdvanceToNextToken(t) != kCFStringTokenizerTokenNone && CFStringTokenizerGetCurrentTokenRange(t).location == 11, "advance after go-to");
    type = CFStringTokenizerGoToTokenAtIndex(t, 17);
    CHECK(type & kCFStringTokenizerTokenHasHasNumbersMask, "numbers flag on 42");
    CHECK(CFStringTokenizerGoToTokenAtIndex(t, 5) == kCFStringTokenizerTokenNone, "no token on punctuation");
    CFRelease(t);
    DONE("CFStringTokenizer");
}
