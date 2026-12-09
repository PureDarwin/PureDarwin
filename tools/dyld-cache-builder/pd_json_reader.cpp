// pd_json_reader.cpp - dyld's JSONReader.h calls over a small JSON parser, the Linux host has no Foundation
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>

#include "Diagnostics.h"
#include "JSONReader.h"

namespace json {

static Node sEmpty;

// a node holds a value, a map or an array, a lookup on the wrong kind is an error
static bool notMap(Diagnostics& diags, const Node& node, const char* key)
{
    if ( !node.array.empty() || !node.value.empty() ) {
        diags.error("JSON node is not a map, looking for key '%s'\n", key);
        return true;
    }
    return false;
}

const Node& getRequiredValue(Diagnostics& diags, const Node& node, const char* key)
{
    if ( diags.hasError() || notMap(diags, node, key) )
        return sEmpty;
    auto it = node.map.find(key);
    if ( it == node.map.end() ) {
        diags.error("JSON map has no key '%s'\n", key);
        return sEmpty;
    }
    return it->second;
}

const Node* getOptionalValue(Diagnostics& diags, const Node& node, const char* key)
{
    if ( diags.hasError() || notMap(diags, node, key) )
        return nullptr;
    auto it = node.map.find(key);
    return it == node.map.end() ? nullptr : &it->second;
}

static bool notValue(Diagnostics& diags, const Node& node)
{
    if ( !node.array.empty() || !node.map.empty() || node.value.empty() ) {
        diags.error("JSON node is not a value\n");
        return true;
    }
    return false;
}

uint64_t parseRequiredInt(Diagnostics& diags, const Node& node)
{
    if ( diags.hasError() || notValue(diags, node) )
        return 0;
    return (uint64_t)atoi(node.value.c_str());
}

bool parseRequiredBool(Diagnostics& diags, const Node& node)
{
    if ( diags.hasError() || notValue(diags, node) )
        return false;
    if ( node.value == "true" || node.value == "1" )
        return true;
    if ( node.value == "false" || node.value == "0" )
        return false;
    diags.error("JSON boolean is not true, false, 0 or 1\n");
    return false;
}

const std::string& parseRequiredString(Diagnostics& diags, const Node& node)
{
    static std::string empty;
    if ( diags.hasError() || notValue(diags, node) )
        return empty;
    return node.value;
}

namespace {

struct Parser {
    Diagnostics& diags;
    const char*  p;
    const char*  end;
    bool         json5;

    void skip()
    {
        while ( p < end ) {
            if ( *p == ' ' || *p == '\t' || *p == '\n' || *p == '\r' ) {
                ++p;
            }
            else if ( json5 && p + 1 < end && p[0] == '/' && p[1] == '/' ) {
                while ( p < end && *p != '\n' )
                    ++p;
            }
            else if ( json5 && p + 1 < end && p[0] == '/' && p[1] == '*' ) {
                p += 2;
                while ( p + 1 < end && !(p[0] == '*' && p[1] == '/') )
                    ++p;
                p += 2;
            }
            else {
                break;
            }
        }
    }

    bool fail(const char* what)
    {
        if ( !diags.hasError() )
            diags.error("JSON parse error: %s\n", what);
        return false;
    }

    static void putUTF8(std::string& s, uint32_t c)
    {
        if ( c < 0x80 ) {
            s += (char)c;
        }
        else if ( c < 0x800 ) {
            s += (char)(0xC0 | (c >> 6));
            s += (char)(0x80 | (c & 0x3F));
        }
        else if ( c < 0x10000 ) {
            s += (char)(0xE0 | (c >> 12));
            s += (char)(0x80 | ((c >> 6) & 0x3F));
            s += (char)(0x80 | (c & 0x3F));
        }
        else {
            s += (char)(0xF0 | (c >> 18));
            s += (char)(0x80 | ((c >> 12) & 0x3F));
            s += (char)(0x80 | ((c >> 6) & 0x3F));
            s += (char)(0x80 | (c & 0x3F));
        }
    }

    bool hex4(uint32_t& c)
    {
        if ( end - p < 4 )
            return fail("short \\u escape");
        char buf[5] = { p[0], p[1], p[2], p[3], 0 };
        char* e;
        c = (uint32_t)strtoul(buf, &e, 16);
        if ( e != buf + 4 )
            return fail("bad \\u escape");
        p += 4;
        return true;
    }

    bool string(std::string& out)
    {
        char quote = *p++;
        while ( p < end && *p != quote ) {
            char c = *p++;
            if ( c != '\\' ) {
                out += c;
                continue;
            }
            if ( p >= end )
                return fail("unterminated escape");
            c = *p++;
            switch ( c ) {
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'u': {
                    uint32_t cp;
                    if ( !hex4(cp) )
                        return false;
                    if ( cp >= 0xD800 && cp < 0xDC00 && end - p >= 6 && p[0] == '\\' && p[1] == 'u' ) {
                        p += 2;
                        uint32_t lo;
                        if ( !hex4(lo) )
                            return false;
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    }
                    putUTF8(out, cp);
                    break;
                }
                default: out += c; break;
            }
        }
        if ( p >= end )
            return fail("unterminated string");
        ++p;
        return true;
    }

    bool value(Node& node)
    {
        skip();
        if ( p >= end )
            return fail("unexpected end");
        if ( *p == '{' ) {
            ++p;
            node.type = NodeValueType::Map;
            skip();
            while ( p < end && *p != '}' ) {
                std::string key;
                if ( *p == '"' || (json5 && *p == '\'') ) {
                    if ( !string(key) )
                        return false;
                }
                else if ( json5 ) {
                    while ( p < end && (isalnum((unsigned char)*p) || *p == '_' || *p == '$') )
                        key += *p++;
                }
                else {
                    return fail("expected a key");
                }
                skip();
                if ( p >= end || *p != ':' )
                    return fail("expected ':'");
                ++p;
                Node child;
                if ( !value(child) )
                    return false;
                node.map[key] = std::move(child);
                skip();
                if ( p < end && *p == ',' ) {
                    ++p;
                    skip();
                }
                else if ( p < end && *p != '}' ) {
                    return fail("expected ',' or '}'");
                }
            }
            if ( p >= end )
                return fail("unterminated map");
            ++p;
            return true;
        }
        if ( *p == '[' ) {
            ++p;
            node.type = NodeValueType::Array;
            skip();
            while ( p < end && *p != ']' ) {
                Node child;
                if ( !value(child) )
                    return false;
                node.array.push_back(std::move(child));
                skip();
                if ( p < end && *p == ',' ) {
                    ++p;
                    skip();
                }
                else if ( p < end && *p != ']' ) {
                    return fail("expected ',' or ']'");
                }
            }
            if ( p >= end )
                return fail("unterminated array");
            ++p;
            return true;
        }
        node.type = NodeValueType::String;
        if ( *p == '"' || (json5 && *p == '\'') )
            return string(node.value);
        // numbers keep their text, true and false read as 1 and 0
        if ( end - p >= 4 && strncmp(p, "true", 4) == 0 ) {
            node.value = "1";
            p += 4;
            return true;
        }
        if ( end - p >= 5 && strncmp(p, "false", 5) == 0 ) {
            node.value = "0";
            p += 5;
            return true;
        }
        if ( end - p >= 4 && strncmp(p, "null", 4) == 0 ) {
            node = Node();
            p += 4;
            return true;
        }
        const char* start = p;
        while ( p < end && (isalnum((unsigned char)*p) || *p == '-' || *p == '+' || *p == '.') )
            ++p;
        if ( p == start )
            return fail("unexpected character");
        node.value.assign(start, p);
        return true;
    }
};

}

Node readJSON(Diagnostics& diags, const void* contents, size_t length, bool useJSON5)
{
    Parser parser { diags, (const char*)contents, (const char*)contents + length, useJSON5 };
    Node   node;
    if ( !parser.value(node) )
        return Node();
    return node;
}

Node readJSON(Diagnostics& diags, const char* filePath, bool useJSON5)
{
    FILE* f = fopen(filePath, "rb");
    if ( f == nullptr ) {
        diags.error("could not open JSON file '%s'\n", filePath);
        return Node();
    }
    std::string data;
    char        buf[65536];
    size_t      n;
    while ( (n = fread(buf, 1, sizeof(buf), f)) > 0 )
        data.append(buf, n);
    fclose(f);
    return readJSON(diags, data.data(), data.size(), useJSON5);
}

}
