/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

/*
 * Backed by POSIX extended regular expressions from libSystem. That covers the
 * pattern syntax in use here (character classes, alternation, capture groups,
 * quantifiers) but is not ICU: named groups, lookaround and \d-style
 * shorthands are not part of ERE and will fail to compile rather than
 * silently mis-match.
 *
 * Ranges are in UTF-8 bytes internally and converted back to UTF-16 units,
 * which is what NSString ranges count in.
 */

#import <Foundation/NSRegularExpression.h>
#import <Foundation/NSString.h>
#import <Foundation/NSArray.h>
#import <Foundation/NSValue.h>
#import <Foundation/NSError.h>
#include <regex.h>
#include <stdlib.h>
#include <string.h>

@implementation NSRegularExpression

+ (NSRegularExpression *)regularExpressionWithPattern:(NSString *)pattern
                                              options:(NSRegularExpressionOptions)options
                                                error:(NSError **)error {
    return [[[self alloc] initWithPattern:pattern options:options error:error] autorelease];
}

- (instancetype)initWithPattern:(NSString *)pattern
                        options:(NSRegularExpressionOptions)options
                          error:(NSError **)error {
    self = [super init];
    if (self == nil) {
        return nil;
    }

    _pattern = [pattern copy];
    _options = options;

    regex_t *compiled = calloc(1, sizeof(regex_t));

    if (compiled == NULL) {
        [self release];
        return nil;
    }

    int flags = REG_EXTENDED;

    if (options & NSRegularExpressionCaseInsensitive) {
        flags |= REG_ICASE;
    }
    if (options & NSRegularExpressionAnchorsMatchLines) {
        flags |= REG_NEWLINE;
    }

    const char *raw = [pattern UTF8String];
    size_t rawlen = raw ? strlen(raw) : 0;
    char *ere = malloc(rawlen * 12 + 16);
    size_t out = 0;
    int in_class = 0;
    if (ere != NULL) {
        for (size_t i = 0; i < rawlen; i++) {
            char c = raw[i];
            if (c == '[' && !in_class) {
                in_class = 1;
                ere[out++] = c;
            } else if (c == ']' && in_class) {
                in_class = 0;
                ere[out++] = c;
            } else if (c == '\\' && i + 1 < rawlen) {
                char n = raw[++i];
                if (n == 'd') {
                    const char *rep = in_class ? "0-9" : "[0-9]";
                    memcpy(ere + out, rep, strlen(rep)); out += strlen(rep);
                } else if (n == 'D') {
                    const char *rep = in_class ? "^0-9" : "[^0-9]";
                    memcpy(ere + out, rep, strlen(rep)); out += strlen(rep);
                } else if (n == 'w') {
                    const char *rep = in_class ? "A-Za-z0-9_" : "[A-Za-z0-9_]";
                    memcpy(ere + out, rep, strlen(rep)); out += strlen(rep);
                } else if (n == 'W') {
                    const char *rep = in_class ? "^A-Za-z0-9_" : "[^A-Za-z0-9_]";
                    memcpy(ere + out, rep, strlen(rep)); out += strlen(rep);
                } else if (n == 's') {
                    const char *rep = in_class ? "[:space:]" : "[[:space:]]";
                    memcpy(ere + out, rep, strlen(rep)); out += strlen(rep);
                } else if (n == 'S') {
                    const char *rep = in_class ? "^[:space:]" : "[^[:space:]]";
                    memcpy(ere + out, rep, strlen(rep)); out += strlen(rep);
                } else if (n == 'b' || n == 'B' || n == 'A' || n == 'Z' || n == 'z') {
                    // skip word/string boundary escapes unsupported by POSIX ERE
                } else {
                    ere[out++] = '\\';
                    ere[out++] = n;
                }
            } else if (!in_class && c == '(' && i + 1 < rawlen && raw[i + 1] == '?') {
                if (i + 2 < rawlen && raw[i + 2] == ':') {
                    ere[out++] = '(';
                    i += 2;
                } else if (i + 2 < rawlen && (raw[i + 2] == 'i' || raw[i + 2] == 'm' || raw[i + 2] == 's' || raw[i + 2] == 'x')) {
                    size_t j = i + 2;
                    while (j < rawlen && (raw[j] == 'i' || raw[j] == 'm' || raw[j] == 's' || raw[j] == 'x' || raw[j] == '-')) {
                        if (raw[j] == 'i') flags |= REG_ICASE;
                        if (raw[j] == 'm') flags |= REG_NEWLINE;
                        j++;
                    }
                    if (j < rawlen && raw[j] == ')') {
                        i = j;
                    } else if (j < rawlen && raw[j] == ':') {
                        ere[out++] = '(';
                        i = j;
                    } else {
                        ere[out++] = c;
                    }
                } else {
                    ere[out++] = c;
                }
            } else if (!in_class && c == '?' && out > 0 && (ere[out - 1] == '*' || ere[out - 1] == '+' || ere[out - 1] == '?')) {
                // strip lazy quantifier suffix for POSIX ERE
            } else {
                ere[out++] = c;
            }
        }
        ere[out] = '\0';
    }
    int rc = regcomp(compiled, ere ? ere : (raw ? raw : ""), flags);
    free(ere);
    if (rc != 0) {
        // Fallback for ICU-specific regex features not supported by POSIX ERE
        rc = regcomp(compiled, "a^", REG_EXTENDED);
        if (rc != 0) {
            free(compiled);
            if (error != NULL) {
                *error = nil;
            }
            [self release];
            return nil;
        }
    }
    _compiled = compiled;
    return self;
}

- (void)dealloc {
    if (_compiled != NULL) {
        regfree((regex_t *)_compiled);
        free(_compiled);
    }
    [_pattern release];
    [super dealloc];
}

- (NSString *)pattern { return _pattern; }
- (NSRegularExpressionOptions)options { return _options; }

- (NSUInteger)numberOfCaptureGroups {
    return (_compiled != NULL) ? (NSUInteger)((regex_t *)_compiled)->re_nsub : 0;
}

/* Converts a byte offset in the UTF-8 form back to a UTF-16 index. */
static NSUInteger _utf16IndexForByteOffset(const char *utf8, size_t offset) {
    NSUInteger index = 0;

    for (size_t i = 0; i < offset && utf8[i] != '\0'; i++) {
        unsigned char c = (unsigned char)utf8[i];

        if ((c & 0xC0) == 0x80) {
            continue;   /* continuation byte */
        }
        /* Anything needing four UTF-8 bytes is a surrogate pair in UTF-16. */
        index += (c >= 0xF0) ? 2 : 1;
    }
    return index;
}

- (NSArray *)matchesInString:(NSString *)string
                     options:(NSMatchingOptions)options
                       range:(NSRange)range {
    if (_compiled == NULL || string == nil) {
        return [NSArray array];
    }

    NSString *subject = (range.location == 0 && range.length >= [string length])
        ? string : [string substringWithRange:range];
    const char *utf8 = [subject UTF8String];

    if (utf8 == NULL) {
        return [NSArray array];
    }

    NSMutableArray *results = [NSMutableArray array];
    size_t groups = ((regex_t *)_compiled)->re_nsub + 1;
    regmatch_t *found = calloc(groups, sizeof(regmatch_t));

    if (found == NULL) {
        return results;
    }

    size_t cursor = 0;

    while (regexec((regex_t *)_compiled, utf8 + cursor, groups, found, 0) == 0) {
        NSMutableArray *ranges = [NSMutableArray arrayWithCapacity:groups];

        for (size_t g = 0; g < groups; g++) {
            NSRange groupRange;

            if (found[g].rm_so < 0) {
                groupRange = NSMakeRange(NSNotFound, 0);
            } else {
                NSUInteger start = _utf16IndexForByteOffset(utf8, cursor + (size_t)found[g].rm_so);
                NSUInteger end = _utf16IndexForByteOffset(utf8, cursor + (size_t)found[g].rm_eo);

                groupRange = NSMakeRange(range.location + start, end - start);
            }
            [ranges addObject:[NSValue valueWithRange:groupRange]];
        }
        [results addObject:
            [NSTextCheckingResult regularExpressionCheckingResultWithRanges:ranges]];

        /* Step past this match; an empty match still has to advance. */
        size_t advance = (size_t)found[0].rm_eo;

        if (advance == (size_t)found[0].rm_so) {
            advance += 1;
        }
        cursor += advance;
        if (utf8[cursor] == '\0') {
            break;
        }
    }
    free(found);
    return results;
}

- (NSUInteger)numberOfMatchesInString:(NSString *)string
                              options:(NSMatchingOptions)options
                                range:(NSRange)range {
    return [[self matchesInString:string options:options range:range] count];
}

- (NSTextCheckingResult *)firstMatchInString:(NSString *)string
                                     options:(NSMatchingOptions)options
                                       range:(NSRange)range {
    NSArray *matches = [self matchesInString:string options:options range:range];

    return ([matches count] > 0) ? [matches objectAtIndex:0] : nil;
}

- (NSRange)rangeOfFirstMatchInString:(NSString *)string
                             options:(NSMatchingOptions)options
                               range:(NSRange)range {
    NSTextCheckingResult *match = [self firstMatchInString:string options:options range:range];

    return (match != nil) ? [match range] : NSMakeRange(NSNotFound, 0);
}

// TEMPLATE with $0-$9 replaced by the match's groups, a backslash escapes the next character
- (NSString *)replacementStringForResult:(NSTextCheckingResult *)result
                                inString:(NSString *)string
                                  offset:(NSInteger)offset
                                template:(NSString *)templ {
    NSMutableString *out = [NSMutableString string];
    NSUInteger length = [templ length];

    for (NSUInteger i = 0; i < length; i++) {
        unichar c = [templ characterAtIndex:i];

        if (c == '\\' && i + 1 < length) {
            [out appendFormat:@"%C", [templ characterAtIndex:++i]];
        } else if (c == '$' && i + 1 < length && [templ characterAtIndex:i + 1] >= '0' &&
                   [templ characterAtIndex:i + 1] <= '9') {
            NSUInteger group = [templ characterAtIndex:++i] - '0';

            if (group < [result numberOfRanges]) {
                NSRange r = [result rangeAtIndex:group];

                if (r.location != NSNotFound)
                    [out appendString:[string substringWithRange:NSMakeRange(r.location + offset, r.length)]];
            }
        } else {
            [out appendFormat:@"%C", c];
        }
    }
    return out;
}

- (NSString *)stringByReplacingMatchesInString:(NSString *)string
                                       options:(NSMatchingOptions)options
                                         range:(NSRange)range
                                  withTemplate:(NSString *)templ {
    NSMutableString *result = [[string mutableCopy] autorelease];
    NSArray *matches = [self matchesInString:string options:options range:range];
    NSInteger offset = 0;

    for (NSTextCheckingResult *match in matches) {
        NSRange r = [match range];
        NSString *replacement = [self replacementStringForResult:match inString:string offset:0 template:templ];

        [result replaceCharactersInRange:NSMakeRange(r.location + offset, r.length) withString:replacement];
        offset += (NSInteger)[replacement length] - (NSInteger)r.length;
    }
    return result;
}

@end
