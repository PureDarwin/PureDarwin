// CFStringTokenizer.c - CFStringTokenizer over ICU's break iterators
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// Words, sentences, line breaks and word boundaries come from ICU, paragraphs from a scan for
// paragraph separators. No sub-tokens and no language detection: a Latin transcription is
// the only attribute, via CFStringTransform, the language attribute is NULL as for text the
// system has no detector for.

#include <CoreFoundation/CFStringTokenizer.h>
#include "CFInternal.h"
#include <unicode/ubrk.h>
#include <unicode/uchar.h>
#include <unicode/uloc.h>
#include <unicode/utypes.h>

struct __CFStringTokenizer {
    CFRuntimeBase _base;
    CFStringRef string;
    CFRange range;
    CFOptionFlags unit;
    UChar *text;            // the range, copied out as UTF-16
    UBreakIterator *iter;
    CFIndex tokStart, tokEnd;   // relative to range.location, tokEnd < 0 when there is no current token
    CFIndex next;               // where AdvanceToNextToken resumes
    CFStringTokenizerTokenType tokType;
};

static CFTypeID __kCFStringTokenizerTypeID = _kCFRuntimeNotATypeID;

static void __CFStringTokenizerRelease(struct __CFStringTokenizer *t) {
    if (t->iter) ubrk_close(t->iter);
    t->iter = NULL;
    free(t->text);
    t->text = NULL;
    if (t->string) CFRelease(t->string);
    t->string = NULL;
}

static void __CFStringTokenizerDeallocate(CFTypeRef cf) {
    __CFStringTokenizerRelease((struct __CFStringTokenizer *)cf);
}

static const CFRuntimeClass __CFStringTokenizerClass = {
    _kCFRuntimeScannedObject, "CFStringTokenizer", NULL, NULL, __CFStringTokenizerDeallocate, NULL, NULL, NULL, NULL
};

CFTypeID CFStringTokenizerGetTypeID(void) {
    static dispatch_once_t once;
    dispatch_once(&once, ^{ __kCFStringTokenizerTypeID = _CFRuntimeRegisterClass(&__CFStringTokenizerClass); });
    return __kCFStringTokenizerTypeID;
}

static Boolean __isParagraphSep(UChar c) {
    return c == 0x0A || c == 0x0D || c == 0x2029 || c == 0x85 || c == 0x0B || c == 0x0C;
}

static const char *__localeName(CFLocaleRef locale, char *buf, size_t n) {
    if (!locale) return NULL;
    CFStringRef id = CFLocaleGetIdentifier(locale);
    if (!id || !CFStringGetCString(id, buf, (CFIndex)n, kCFStringEncodingASCII)) return NULL;
    return buf;
}

static Boolean __load(struct __CFStringTokenizer *t, CFStringRef string, CFRange range, CFLocaleRef locale) {
    __CFStringTokenizerRelease(t);
    CFIndex len = string ? CFStringGetLength(string) : 0;
    if (range.location < 0 || range.length < 0 || range.location > len) range = CFRangeMake(0, len);
    if (range.location + range.length > len) range.length = len - range.location;
    t->string = string ? CFRetain(string) : NULL;
    t->range = range;
    t->tokEnd = -1;
    t->tokStart = 0;
    t->next = 0;
    t->tokType = kCFStringTokenizerTokenNone;
    t->text = (UChar *)malloc(sizeof(UChar) * (size_t)(range.length + 1));
    if (!t->text) return false;
    if (range.length) CFStringGetCharacters(string, range, (UniChar *)t->text);
    t->text[range.length] = 0;
    UBreakIteratorType type;
    switch (t->unit) {
    case kCFStringTokenizerUnitSentence: type = UBRK_SENTENCE; break;
    case kCFStringTokenizerUnitLineBreak: type = UBRK_LINE; break;
    case kCFStringTokenizerUnitParagraph: return true;
    default: type = UBRK_WORD; break;
    }
    char name[ULOC_FULLNAME_CAPACITY];
    UErrorCode err = U_ZERO_ERROR;
    t->iter = ubrk_open(type, __localeName(locale, name, sizeof name), t->text, (int32_t)range.length, &err);
    if (U_FAILURE(err)) t->iter = NULL;
    return t->iter != NULL;
}

CFStringTokenizerRef CFStringTokenizerCreate(CFAllocatorRef alloc, CFStringRef string, CFRange range, CFOptionFlags options, CFLocaleRef locale) {
    struct __CFStringTokenizer *t = (struct __CFStringTokenizer *)_CFRuntimeCreateInstance(alloc, CFStringTokenizerGetTypeID(), sizeof(struct __CFStringTokenizer) - sizeof(CFRuntimeBase), NULL);
    if (!t) return NULL;
    t->string = NULL; t->text = NULL; t->iter = NULL;
    t->unit = options & 0xFFFF;
    if (t->unit > kCFStringTokenizerUnitWordBoundary) t->unit = kCFStringTokenizerUnitWord;
    if (!__load(t, string, range, locale) && t->unit != kCFStringTokenizerUnitParagraph) {
        CFRelease(t);
        return NULL;
    }
    return t;
}

void CFStringTokenizerSetString(CFStringTokenizerRef tokenizer, CFStringRef string, CFRange range) {
    // the iterator is rebuilt with the default locale rules
    __load((struct __CFStringTokenizer *)tokenizer, string, range, NULL);
}

// the segment [start, end) as a token: flags for numbers, other non-letters and CJ text
static CFStringTokenizerTokenType __classify(struct __CFStringTokenizer *t, CFIndex start, CFIndex end, int32_t status) {
    CFStringTokenizerTokenType type = kCFStringTokenizerTokenNormal;
    for (CFIndex i = start; i < end; i++) {
        UChar c = t->text[i];
        if (c >= '0' && c <= '9') type |= kCFStringTokenizerTokenHasHasNumbersMask;
        else if (!u_isalpha(c)) type |= kCFStringTokenizerTokenHasNonLettersMask;
    }
    if (t->unit == kCFStringTokenizerUnitWord && status >= UBRK_WORD_KANA && status < UBRK_WORD_IDEO_LIMIT)
        type |= kCFStringTokenizerTokenIsCJWordMask;
    return type;
}

static CFStringTokenizerTokenType __step(struct __CFStringTokenizer *t, CFIndex from) {
    CFIndex len = t->range.length;
    CFIndex s = from, e;
    int32_t status = 0;
    t->tokEnd = -1;
    t->tokType = kCFStringTokenizerTokenNone;
    t->next = len;
    if (s >= len) return kCFStringTokenizerTokenNone;
    if (t->unit == kCFStringTokenizerUnitParagraph) {
        e = s;
        while (e < len && !__isParagraphSep(t->text[e])) e++;
        if (e < len) {
            e += (t->text[e] == 0x0D && e + 1 < len && t->text[e + 1] == 0x0A) ? 2 : 1;
        }
    } else {
        for (;;) {
            e = ubrk_following(t->iter, (int32_t)s);
            if (e == UBRK_DONE) return kCFStringTokenizerTokenNone;
            status = ubrk_getRuleStatus(t->iter);
            // words skip what ICU tags as spaces, punctuation and symbols
            if (t->unit == kCFStringTokenizerUnitWord && status < UBRK_WORD_NONE_LIMIT) {
                s = e;
                if (s >= len) return kCFStringTokenizerTokenNone;
                continue;
            }
            break;
        }
    }
    t->tokStart = s;
    t->tokEnd = e;
    t->next = e;
    t->tokType = __classify(t, s, e, status);
    return t->tokType;
}

CFStringTokenizerTokenType CFStringTokenizerAdvanceToNextToken(CFStringTokenizerRef tokenizer) {
    struct __CFStringTokenizer *t = (struct __CFStringTokenizer *)tokenizer;
    return __step(t, t->next);
}

CFStringTokenizerTokenType CFStringTokenizerGoToTokenAtIndex(CFStringTokenizerRef tokenizer, CFIndex index) {
    struct __CFStringTokenizer *t = (struct __CFStringTokenizer *)tokenizer;
    CFIndex rel = index - t->range.location;
    if (rel < 0 || rel >= t->range.length) { t->tokEnd = -1; t->tokType = kCFStringTokenizerTokenNone; return t->tokType; }
    CFIndex from = 0;
    if (t->unit == kCFStringTokenizerUnitParagraph) {
        // walk the paragraphs from the start up to the one holding index
        CFStringTokenizerTokenType r = __step(t, 0);
        while (r != kCFStringTokenizerTokenNone && t->tokEnd <= rel) r = __step(t, t->tokEnd);
        return r;
    }
    from = ubrk_preceding(t->iter, (int32_t)rel + 1);
    if (from == UBRK_DONE) from = 0;
    CFStringTokenizerTokenType r = __step(t, from);
    // a word token begins at or after the boundary: index inside skipped text finds no token
    if (r != kCFStringTokenizerTokenNone && (rel < t->tokStart || rel >= t->tokEnd)) {
        t->tokEnd = -1; t->tokType = kCFStringTokenizerTokenNone; return t->tokType;
    }
    return r;
}

CFRange CFStringTokenizerGetCurrentTokenRange(CFStringTokenizerRef tokenizer) {
    struct __CFStringTokenizer *t = (struct __CFStringTokenizer *)tokenizer;
    if (t->tokEnd < 0) return CFRangeMake(kCFNotFound, 0);
    return CFRangeMake(t->range.location + t->tokStart, t->tokEnd - t->tokStart);
}

CFTypeRef CFStringTokenizerCopyCurrentTokenAttribute(CFStringTokenizerRef tokenizer, CFOptionFlags attribute) {
    struct __CFStringTokenizer *t = (struct __CFStringTokenizer *)tokenizer;
    if (t->tokEnd < 0 || !(attribute & kCFStringTokenizerAttributeLatinTranscription)) return NULL;
    CFStringRef sub = CFStringCreateWithCharacters(kCFAllocatorSystemDefault, (const UniChar *)t->text + t->tokStart, t->tokEnd - t->tokStart);
    CFMutableStringRef m = CFStringCreateMutableCopy(kCFAllocatorSystemDefault, 0, sub);
    CFRelease(sub);
    if (!m) return NULL;
    if (!CFStringTransform(m, NULL, kCFStringTransformToLatin, false)) { CFRelease(m); return NULL; }
    return m;
}

CFIndex CFStringTokenizerGetCurrentSubTokens(CFStringTokenizerRef tokenizer, CFRange *ranges, CFIndex maxRangeLength, CFMutableArrayRef derivedSubTokens) {
    (void)tokenizer; (void)ranges; (void)maxRangeLength; (void)derivedSubTokens;
    return 0;
}

CFStringRef CFStringTokenizerCopyBestStringLanguage(CFStringRef string, CFRange range) {
    (void)string; (void)range;
    return NULL;
}
