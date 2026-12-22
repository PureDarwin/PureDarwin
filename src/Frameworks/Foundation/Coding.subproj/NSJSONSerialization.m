/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

/* A direct recursive-descent JSON reader and writer over the Foundation
 * containers. UTF-8 only, which is the encoding JSON is defined in. */

#import <Foundation/NSJSONSerialization.h>
#import <Foundation/NSString.h>
#import <Foundation/NSArray.h>
#import <Foundation/NSDictionary.h>
#import <Foundation/NSData.h>
#import <Foundation/NSNumber.h>
#import <Foundation/NSNull.h>
#import <Foundation/NSError.h>
#import <Foundation/NSException.h>
#import <Foundation/FoundationErrors.h>
#import <Foundation/NSStream.h>
#include <errno.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

/* ---- reading ------------------------------------------------------------ */

typedef struct {
    const char *bytes;
    size_t length;
    size_t position;
    BOOL failed;
} JSONReader;

static id _parseValue(JSONReader *reader);

static void _skipWhitespace(JSONReader *reader) {
    while (reader->position < reader->length) {
        char c = reader->bytes[reader->position];

        if (c != ' ' && c != '\t' && c != '\n' && c != '\r') {
            break;
        }
        reader->position++;
    }
}

// the four digits at the reader's position
static BOOL _parseHex(JSONReader *reader, unsigned int *code) {
    unsigned int value = 0;

    if (reader->position + 4 > reader->length)
        return NO;
    for (int i = 0; i < 4; i++) {
        char c = reader->bytes[reader->position++];

        value <<= 4;
        if (c >= '0' && c <= '9')
            value |= (unsigned int)(c - '0');
        else if ((c | 0x20) >= 'a' && (c | 0x20) <= 'f')
            value |= (unsigned int)((c | 0x20) - 'a' + 10);
        else
            return NO;
    }
    *code = value;
    return YES;
}

static NSString *_parseString(JSONReader *reader) {
    if (reader->position >= reader->length || reader->bytes[reader->position] != '"') {
        reader->failed = YES;
        return nil;
    }
    reader->position++;

    NSMutableData *out = [NSMutableData data];

    while (reader->position < reader->length) {
        char c = reader->bytes[reader->position++];

        if (c == '"') {
            return [[[NSString alloc] initWithData:out
                                          encoding:NSUTF8StringEncoding] autorelease];
        }
        if (c != '\\') {
            [out appendBytes:&c length:1];
            continue;
        }
        if (reader->position >= reader->length) {
            break;
        }

        char escape = reader->bytes[reader->position++];
        char decoded = 0;

        switch (escape) {
            case '"':  decoded = '"';  break;
            case '\\': decoded = '\\'; break;
            case '/':  decoded = '/';  break;
            case 'b':  decoded = '\b'; break;
            case 'f':  decoded = '\f'; break;
            case 'n':  decoded = '\n'; break;
            case 'r':  decoded = '\r'; break;
            case 't':  decoded = '\t'; break;
            case 'u': {
                unsigned int code, low;
                char utf8[4];
                int count = 1;

                // characters past the first plane come as two escapes, and half a pair is not a character
                if (!_parseHex(reader, &code) || (code >= 0xDC00 && code <= 0xDFFF)) {
                    reader->failed = YES;
                    return nil;
                }
                if (code >= 0xD800 && code <= 0xDBFF) {
                    if (reader->position + 2 > reader->length || reader->bytes[reader->position] != '\\'
                        || reader->bytes[reader->position + 1] != 'u') {
                        reader->failed = YES;
                        return nil;
                    }
                    reader->position += 2;
                    if (!_parseHex(reader, &low) || low < 0xDC00 || low > 0xDFFF) {
                        reader->failed = YES;
                        return nil;
                    }
                    code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
                }
                if (code < 0x80) {
                    utf8[0] = (char)code;
                } else if (code < 0x800) {
                    utf8[0] = (char)(0xC0 | code >> 6);
                    utf8[1] = (char)(0x80 | (code & 0x3F));
                    count = 2;
                } else if (code < 0x10000) {
                    utf8[0] = (char)(0xE0 | code >> 12);
                    utf8[1] = (char)(0x80 | (code >> 6 & 0x3F));
                    utf8[2] = (char)(0x80 | (code & 0x3F));
                    count = 3;
                } else {
                    utf8[0] = (char)(0xF0 | code >> 18);
                    utf8[1] = (char)(0x80 | (code >> 12 & 0x3F));
                    utf8[2] = (char)(0x80 | (code >> 6 & 0x3F));
                    utf8[3] = (char)(0x80 | (code & 0x3F));
                    count = 4;
                }
                [out appendBytes:utf8 length:(NSUInteger)count];
                continue;
            }
            default:
                reader->failed = YES;
                return nil;
        }
        [out appendBytes:&decoded length:1];
    }
    reader->failed = YES;
    return nil;
}

static id _parseNumber(JSONReader *reader) {
    size_t start = reader->position;
    BOOL isReal = NO;

    while (reader->position < reader->length) {
        char c = reader->bytes[reader->position];

        if (c == '-' || c == '+' || (c >= '0' && c <= '9')) {
            reader->position++;
        } else if (c == '.' || c == 'e' || c == 'E') {
            isReal = YES;
            reader->position++;
        } else {
            break;
        }
    }
    if (reader->position == start) {
        reader->failed = YES;
        return nil;
    }

    char text[64];
    size_t length = reader->position - start;

    if (length >= sizeof(text)) {
        reader->failed = YES;
        return nil;
    }
    memcpy(text, reader->bytes + start, length);
    text[length] = '\0';

    char *end;

    // integers that do not fit are read as reals, digits and signs in no order are an error
    if (!isReal) {
        errno = 0;
        long long value = strtoll(text, &end, 10);

        if (*end == '\0' && errno == 0)
            return [NSNumber numberWithLongLong:value];
        if (*end == '\0' && text[0] != '-') {
            errno = 0;
            unsigned long long large = strtoull(text, &end, 10);

            if (*end == '\0' && errno == 0)
                return [NSNumber numberWithUnsignedLongLong:large];
        }
    }
    double real = strtod(text, &end);

    if (*end != '\0') {
        reader->failed = YES;
        return nil;
    }
    return [NSNumber numberWithDouble:real];
}

static id _parseArray(JSONReader *reader) {
    reader->position++;   /* '[' */

    NSMutableArray *array = [NSMutableArray array];

    _skipWhitespace(reader);
    if (reader->position < reader->length && reader->bytes[reader->position] == ']') {
        reader->position++;
        return array;
    }

    for (;;) {
        id value = _parseValue(reader);

        if (reader->failed) {
            return nil;
        }
        [array addObject:value];

        _skipWhitespace(reader);
        if (reader->position >= reader->length) {
            break;
        }

        char c = reader->bytes[reader->position++];

        if (c == ']') {
            return array;
        }
        if (c != ',') {
            break;
        }
    }
    reader->failed = YES;
    return nil;
}

static id _parseObject(JSONReader *reader) {
    reader->position++;   /* '{' */

    NSMutableDictionary *object = [NSMutableDictionary dictionary];

    _skipWhitespace(reader);
    if (reader->position < reader->length && reader->bytes[reader->position] == '}') {
        reader->position++;
        return object;
    }

    for (;;) {
        _skipWhitespace(reader);

        NSString *key = _parseString(reader);

        if (reader->failed || key == nil) {
            return nil;
        }

        _skipWhitespace(reader);
        if (reader->position >= reader->length || reader->bytes[reader->position++] != ':') {
            break;
        }

        id value = _parseValue(reader);

        if (reader->failed) {
            return nil;
        }
        [object setObject:value forKey:key];

        _skipWhitespace(reader);
        if (reader->position >= reader->length) {
            break;
        }

        char c = reader->bytes[reader->position++];

        if (c == '}') {
            return object;
        }
        if (c != ',') {
            break;
        }
    }
    reader->failed = YES;
    return nil;
}

static id _parseValue(JSONReader *reader) {
    _skipWhitespace(reader);
    if (reader->position >= reader->length) {
        reader->failed = YES;
        return nil;
    }

    char c = reader->bytes[reader->position];

    if (c == '{') {
        return _parseObject(reader);
    }
    if (c == '[') {
        return _parseArray(reader);
    }
    if (c == '"') {
        return _parseString(reader);
    }
    if (reader->length - reader->position >= 4 &&
        strncmp(reader->bytes + reader->position, "true", 4) == 0) {
        reader->position += 4;
        return [NSNumber numberWithBool:YES];
    }
    if (reader->length - reader->position >= 5 &&
        strncmp(reader->bytes + reader->position, "false", 5) == 0) {
        reader->position += 5;
        return [NSNumber numberWithBool:NO];
    }
    if (reader->length - reader->position >= 4 &&
        strncmp(reader->bytes + reader->position, "null", 4) == 0) {
        reader->position += 4;
        return [NSNull null];
    }
    return _parseNumber(reader);
}

/* ---- writing ------------------------------------------------------------ */

// DEPTH is the nesting level for pretty printing, negative for compact output
static BOOL _writeValue(id object, NSMutableData *out, BOOL sorted, int depth);

static void _writeIndent(NSMutableData *out, int depth) {
    if (depth < 0)
        return;
    [out appendBytes:"\n" length:1];
    for (int i = 0; i < depth; i++)
        [out appendBytes:"  " length:2];
}

static void _writeString(NSString *string, NSMutableData *out) {
    [out appendBytes:"\"" length:1];

    const char *utf8 = [string UTF8String];

    for (const char *p = utf8; p != NULL && *p != '\0'; p++) {
        unsigned char c = (unsigned char)*p;

        switch (c) {
            case '"':  [out appendBytes:"\\\"" length:2]; break;
            case '\\': [out appendBytes:"\\\\" length:2]; break;
            case '\b': [out appendBytes:"\\b" length:2]; break;
            case '\f': [out appendBytes:"\\f" length:2]; break;
            case '\n': [out appendBytes:"\\n" length:2]; break;
            case '\r': [out appendBytes:"\\r" length:2]; break;
            case '\t': [out appendBytes:"\\t" length:2]; break;
            default:
                if (c < 0x20) {
                    char escape[7];

                    snprintf(escape, sizeof(escape), "\\u%04x", c);
                    [out appendBytes:escape length:6];
                } else {
                    [out appendBytes:p length:1];
                }
                break;
        }
    }
    [out appendBytes:"\"" length:1];
}

static BOOL _writeValue(id object, NSMutableData *out, BOOL sorted, int depth) {
    int inner = depth < 0 ? depth : depth + 1;

    if (object == nil || [object isKindOfClass:[NSNull class]]) {
        [out appendBytes:"null" length:4];
        return YES;
    }
    if ([object isKindOfClass:[NSString class]]) {
        _writeString(object, out);
        return YES;
    }
    if ([object isKindOfClass:[NSNumber class]]) {
        const char *type = [object objCType];
        char text[64];

        if (type != NULL && (*type == 'c' || *type == 'B')) {
            const char *literal = [object boolValue] ? "true" : "false";

            [out appendBytes:literal length:strlen(literal)];
            return YES;
        }
        if (type != NULL && (*type == 'f' || *type == 'd')) {
            double value = [object doubleValue];

            // JSON has no infinity or NaN, the shortest digits that read back the same are written
            if (!isfinite(value))
                return NO;
            for (int digits = 15; digits <= 17; digits++) {
                snprintf(text, sizeof(text), "%.*g", digits, value);
                if (strtod(text, NULL) == value)
                    break;
            }
        } else if (type != NULL && *type == 'Q') {
            snprintf(text, sizeof(text), "%llu", [object unsignedLongLongValue]);
        } else {
            snprintf(text, sizeof(text), "%lld", [object longLongValue]);
        }
        [out appendBytes:text length:strlen(text)];
        return YES;
    }
    if ([object isKindOfClass:[NSArray class]]) {
        [out appendBytes:"[" length:1];

        NSUInteger index = 0;

        for (id value in object) {
            if (index++ > 0) {
                [out appendBytes:"," length:1];
            }
            _writeIndent(out, inner);
            if (!_writeValue(value, out, sorted, inner)) {
                return NO;
            }
        }
        if (index > 0)
            _writeIndent(out, depth);
        [out appendBytes:"]" length:1];
        return YES;
    }
    if ([object isKindOfClass:[NSDictionary class]]) {
        [out appendBytes:"{" length:1];

        NSArray *keys = [object allKeys];

        if (sorted) {
            keys = [keys sortedArrayUsingSelector:@selector(compare:)];
        }

        NSUInteger index = 0;

        for (id key in keys) {
            if (![key isKindOfClass:[NSString class]]) {
                return NO;
            }
            if (index++ > 0) {
                [out appendBytes:"," length:1];
            }
            _writeIndent(out, inner);
            _writeString(key, out);
            if (depth < 0)
                [out appendBytes:":" length:1];
            else
                [out appendBytes:" : " length:3];
            if (!_writeValue([object objectForKey:key], out, sorted, inner)) {
                return NO;
            }
        }
        if (index > 0)
            _writeIndent(out, depth);
        [out appendBytes:"}" length:1];
        return YES;
    }
    return NO;
}

@implementation NSJSONSerialization

+ (BOOL)isValidJSONObject:(id)object {
    if (![object isKindOfClass:[NSArray class]] &&
        ![object isKindOfClass:[NSDictionary class]]) {
        return NO;
    }

    NSMutableData *scratch = [NSMutableData data];

    return _writeValue(object, scratch, NO, -1);
}

+ (NSData *)dataWithJSONObject:(id)object
                       options:(NSJSONWritingOptions)options
                         error:(NSError **)error {
    NSMutableData *out = [NSMutableData data];
    BOOL isContainer = [object isKindOfClass:[NSArray class]] || [object isKindOfClass:[NSDictionary class]];

    if ((!isContainer && (options & NSJSONWritingFragmentsAllowed) == 0) || object == nil
        || !_writeValue(object, out, (options & NSJSONWritingSortedKeys) != 0,
                        (options & NSJSONWritingPrettyPrinted) ? 0 : -1))
        [NSException raise:NSInvalidArgumentException
                    format:@"*** +[NSJSONSerialization %s]: %@ cannot be written as JSON", sel_getName(_cmd),
                           NSStringFromClass([object class])];
    return out;
}

static id _readFailed(NSError **error, NSString *why) {
    if (error != NULL)
        *error = [NSError errorWithDomain:NSCocoaErrorDomain code:NSPropertyListReadCorruptError
                                 userInfo:[NSDictionary dictionaryWithObject:why forKey:@"NSDebugDescription"]];
    return nil;
}

+ (id)JSONObjectWithData:(NSData *)data
                 options:(NSJSONReadingOptions)options
                   error:(NSError **)error {
    if (data == nil)
        [NSException raise:NSInvalidArgumentException format:@"data parameter is nil"];

    JSONReader reader = { (const char *)[data bytes], [data length], 0, NO };

    if (reader.length >= 3 && memcmp(reader.bytes, "\xef\xbb\xbf", 3) == 0)
        reader.position = 3;

    id result = _parseValue(&reader);

    if (reader.failed || result == nil)
        return _readFailed(error, [NSString stringWithFormat:@"Invalid value around character %lu.",
                                                             (unsigned long)reader.position]);
    _skipWhitespace(&reader);
    if (reader.position < reader.length)
        return _readFailed(error, [NSString stringWithFormat:@"Garbage at end around character %lu.",
                                                             (unsigned long)reader.position]);
    if ((options & NSJSONReadingFragmentsAllowed) == 0 && ![result isKindOfClass:[NSArray class]]
        && ![result isKindOfClass:[NSDictionary class]])
        return _readFailed(error, @"JSON text did not start with array or object and option to allow fragments not set.");
    return result;
}

+ (id)JSONObjectWithStream:(NSInputStream *)stream options:(NSJSONReadingOptions)options error:(NSError **)error {
    NSMutableData *data = [NSMutableData data];
    uint8_t buffer[4096];
    NSInteger got;

    while ((got = [stream read:buffer maxLength:sizeof(buffer)]) > 0)
        [data appendBytes:buffer length:(NSUInteger)got];
    if (got < 0) {
        if (error != NULL)
            *error = [stream streamError];
        return nil;
    }
    return [self JSONObjectWithData:data options:options error:error];
}

+ (NSInteger)writeJSONObject:(id)object toStream:(NSOutputStream *)stream options:(NSJSONWritingOptions)options
                       error:(NSError **)error {
    NSData *data = [self dataWithJSONObject:object options:options error:error];
    NSUInteger written = 0;

    while (written < [data length]) {
        NSInteger wrote = [stream write:(const uint8_t *)[data bytes] + written maxLength:[data length] - written];

        if (wrote <= 0) {
            if (error != NULL)
                *error = [stream streamError];
            return 0;
        }
        written += (NSUInteger)wrote;
    }
    return (NSInteger)written;
}

@end
