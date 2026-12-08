#!/usr/bin/env python3
# propertize.py - declare the getter and setter method pairs of Objective-C headers as properties
# usage: propertize.py DIR...  rewrites every .h under DIR in place
#
# PureDarwin's framework headers declare accessors as methods, Swift needs properties to import them as such.
# The selectors stay the same, so the ABI does not change: this runs on the copies a Swift build compiles against.
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
import os
import re
import sys

GETTER = re.compile(r'^(\s*)([-+])\s*(?:\(\s*([^()]+?)\s*\))?\s*([A-Za-z_]\w*)\s*((?:NS_[A-Z_0-9]+(?:\([^)]*\))?\s*|API_[A-Z_]+(?:\([^)]*\))?\s*|__attribute__\(\([^)]*\)\)\s*)*);(\s*(?://.*|/\*.*\*/)?)$')
SETTER = re.compile(r'^(\s*)-\s*\(\s*void\s*\)\s*set([A-Za-z_]\w*)\s*:\s*(?:\(\s*([^()]+?)\s*\)\s*)?\w+\s*;')
SKIP = {'class', 'self', 'retain', 'release', 'autorelease', 'retainCount', 'copy', 'mutableCopy', 'dealloc', 'zone', 'isa', 'superclass', 'copyWithZone', 'mutableCopyWithZone', 'init', 'new', 'alloc', 'load', 'initialize', 'runModal', 'synchronize', 'clearContents'}
BLOCK_OPEN = re.compile(r'^\s*@(interface|protocol)\b')
BLOCK_CLOSE = re.compile(r'^\s*@end\b')


def norm(t):
    return re.sub(r'\s+', ' ', t).replace(' *', '*').replace('* ', '*').strip()


NONOBJ = re.compile(r'\b(char|void|int|long|short|float|double|BOOL|unsigned|signed|struct|union|enum|SEL|Class|IMP)\b|_t\b|\bCF\w*Ref\b|\bCG\w*\b')


def is_object(t):
    t = re.sub(r'\b(const|__strong|__weak|__unsafe_unretained|_Nullable|_Nonnull|_Null_unspecified)\b', '', t).strip()
    if t in ('id', 'ObjectType', 'KeyType', 'ValueType') or t.startswith('id<') or t.startswith('id <'):
        return True
    if t.endswith('*') and not NONOBJ.search(t):
        return t.rstrip('* ').strip()[:1].isupper() or True
    return False


def attrs_for(t, readonly):
    a = []
    if readonly:
        a.append('readonly')
    a.append('nonatomic')
    if '(^' in t:
        a.append('copy')
    elif is_object(t) and not readonly and re.match(r'^(NSString|NSArray|NSDictionary|NSSet|NSOrderedSet|NSData|NSURL|NSDate|NSUUID|NSIndexSet|NSAttributedString)\b', t):
        a.append('copy')
    elif is_object(t):
        a.append('strong')
    else:
        a.append('assign')
    return a


def convert_block(lines, seen):
    # decl line index -> (kind, match)
    getters = {}
    setters = {}
    for i, l in enumerate(lines):
        m = GETTER.match(l)
        if m and (m.group(3) or 'id') != 'void':
            kind, name = m.group(2), m.group(4)
            if kind == '+' and name in ('new', 'alloc', 'load', 'initialize', 'class', 'superclass'):
                continue
            if name.startswith('init') or name in SKIP:
                continue
            getters.setdefault((kind, name), []).append(i)
        s = SETTER.match(l)
        if s:
            setters.setdefault(s.group(2), []).append((i, re.sub(r'^(nullable|nonnull|null_resettable|null_unspecified)\s+', '', norm(s.group(3) or 'id'))))
    drop = set()
    out = {}
    for (kind, name), idxs in getters.items():
        if len(idxs) != 1:
            continue
        i = idxs[0]
        m = GETTER.match(lines[i])
        t = norm(m.group(3) or 'id')
        if t == 'void' or t.endswith('instancetype'):
            continue
        nul = re.match(r'^(nullable|nonnull|null_resettable|null_unspecified)\s+(.*)$', t)
        nulattr = ''
        if nul:
            nulattr, t = nul.group(1), nul.group(2)
        prop = name
        getter_attr = ''
        isbool = name.startswith('is') and len(name) > 2 and name[2].isupper() and t in ('BOOL', 'bool')
        if isbool:
            prop = name[2].lower() + name[3:]
            getter_attr = 'getter=%s' % name
        # the property name's setter is set + capitalised first letter
        sname = prop[0].upper() + prop[1:]
        setter = None
        if kind == '-':
            cands = setters.get(sname, [])
            if len(cands) == 1 and cands[0][1] == t:
                setter = cands[0][0]
            elif isbool and len(setters.get(name[2:], [])) == 1 and setters[name[2:]][0][1] == t:
                setter = setters[name[2:]][0][0]
        if (kind, prop) in seen:
            continue
        seen.add((kind, prop))
        a = attrs_for(t, setter is None)
        if nulattr:
            a.append(nulattr)
        if kind == '+':
            a.insert(0, 'class')
        if getter_attr:
            a.append(getter_attr)
        ts = t.replace('*', ' *').replace('  ', ' ').strip()
        decl = '@property(%s) %s%s;' % (', '.join(a), ts, prop) if ts.endswith('*') else '@property(%s) %s %s;' % (', '.join(a), ts, prop)
        tail = m.group(5).strip()
        if tail:
            decl = decl[:-1] + ' ' + tail + ';'
        out[i] = m.group(1) + decl + m.group(6)
        if setter is not None:
            drop.add(setter)
    res = []
    for i, l in enumerate(lines):
        if i in drop:
            continue
        res.append(out.get(i, l))
    return res


PROP = re.compile(r'^(\s*@property\s*\()([^)]*)\)(\s*)(NSString|NSArray|NSDictionary|NSSet|NSOrderedSet|NSData|NSURL|NSDate|NSUUID|NSIndexSet|NSAttributedString)\b')


def copy_bridged(text):
    # a settable property of a bridged class is `copy`, or Swift imports it as the Objective-C class, not the value type
    out = []
    for l in text.split('\n'):
        m = PROP.match(l)
        if m and 'readonly' not in m.group(2) and 'copy' not in m.group(2) and 'strong' in m.group(2):
            l = m.group(1) + re.sub(r'\bstrong\b', 'copy', m.group(2)) + ')' + l[m.end(1) + len(m.group(2)) + 1:]
        out.append(l)
    return '\n'.join(out)


def convert(text):
    seen = set()
    for m in re.finditer(r'@property\s*(\([^)]*\))?[^;]*?\b(\w+)\s*;', text):
        seen.add(('+' if 'class' in (m.group(1) or '') else '-', m.group(2)))
    lines = text.split('\n')
    res = []
    block = None
    for l in lines:
        if block is None:
            if BLOCK_OPEN.match(l):
                block = [l]
            else:
                res.append(l)
        else:
            block.append(l)
            if BLOCK_CLOSE.match(l):
                res.extend(convert_block(block, seen))
                block = None
    if block:
        res.extend(block)
    return '\n'.join(res)


for root in sys.argv[1:]:
    for d, _, files in os.walk(root):
        for f in files:
            if not f.endswith('.h'):
                continue
            p = os.path.join(d, f)
            try:
                s = open(p, encoding='utf-8').read()
            except UnicodeDecodeError:
                continue
            n = copy_bridged(convert(s))
            if n != s:
                os.chmod(p, 0o644)
                open(p, 'w', encoding='utf-8').write(n)
