#import <Foundation/NSXMLNode.h>
#import <Foundation/NSXMLElement.h>
#import <Foundation/NSXMLDocument.h>
#import <Foundation/NSDictionary.h>
#import <Foundation/NSException.h>
#import <objc/runtime.h>

#include <pthread.h>

#include <libxml/tree.h>
#include <libxml/xpath.h>
#include <libxml/xpathInternals.h>

// only elements and attributes have the ns field, other node types keep something else there
static xmlNsPtr _PDXMLNamespace(xmlNodePtr node)
{
    if (node == NULL || (node->type != XML_ELEMENT_NODE && node->type != XML_ATTRIBUTE_NODE)) {
        return NULL;
    }
    return node->ns;
}

extern id objc_loadWeakRetained(id *location);
extern id objc_storeWeak(id *location, id object);

// guards the _private fields and the owners, not the trees, which are the caller's to serialize. Recursive, set up
// by +initialize
static pthread_mutex_t _PDXMLLock;

// a DTD is linked beside the children in libxml2, but it is not one of the document's child nodes
static xmlNodePtr _PDXMLSkipForward(xmlNodePtr node)
{
    while (node != NULL && node->type == XML_DTD_NODE)
        node = node->next;
    return node;
}

static xmlNodePtr _PDXMLSkipBack(xmlNodePtr node)
{
    while (node != NULL && node->type == XML_DTD_NODE)
        node = node->prev;
    return node;
}

// only elements and documents have children here, libxml2 also hangs an attribute's text below it
static BOOL _PDXMLHasChildren(xmlNodePtr node)
{
    return node != NULL && (node->type == XML_ELEMENT_NODE || node->type == XML_DOCUMENT_NODE);
}

static xmlNodePtr _PDXMLFirstChild(xmlNodePtr node)
{
    return _PDXMLHasChildren(node) ? _PDXMLSkipForward(node->children) : NULL;
}

static xmlNodePtr _PDXMLLastChild(xmlNodePtr node)
{
    return _PDXMLHasChildren(node) ? _PDXMLSkipBack(node->last) : NULL;
}

// attributes and documents have no siblings
static BOOL _PDXMLIsChild(xmlNodePtr node)
{
    return node != NULL && node->type != XML_ATTRIBUTE_NODE && _PDXMLHasChildren(node->parent);
}

static xmlNodePtr _PDXMLNextSibling(xmlNodePtr node)
{
    return _PDXMLIsChild(node) ? _PDXMLSkipForward(node->next) : NULL;
}

static xmlNodePtr _PDXMLPreviousSibling(xmlNodePtr node)
{
    return _PDXMLIsChild(node) ? _PDXMLSkipBack(node->prev) : NULL;
}

static xmlNodePtr _PDXMLChildAtIndex(xmlNodePtr node, NSUInteger index)
{
    xmlNodePtr child = _PDXMLFirstChild(node);

    while (child != NULL && index-- > 0)
        child = _PDXMLNextSibling(child);
    return child;
}

// the next node of the subtree at top, in document order
static xmlNodePtr _PDXMLNextInTree(xmlNodePtr node, xmlNodePtr top)
{
    xmlNodePtr next = _PDXMLFirstChild(node);

    while (next == NULL && node != top && node != NULL) {
        next = _PDXMLNextSibling(node);
        node = node->parent;
    }
    return next;
}

static BOOL _PDXMLDeclares(xmlNodePtr node, xmlNodePtr top, xmlNsPtr ns)
{
    for (;; node = node->parent) {
        for (xmlNsPtr def = node->nsDef; def != NULL; def = def->next) {
            if (def == ns)
                return YES;
        }
        if (node == top)
            return NO;
    }
}

// a namespace equal to ns that is declared within the subtree at top
static xmlNsPtr _PDXMLLocalNamespace(xmlNodePtr node, xmlNodePtr top, xmlNsPtr ns)
{
    // libxml2 keeps the xml prefix in the document and does not let it be declared
    if (ns->prefix != NULL && xmlStrEqual(ns->prefix, (const xmlChar *)"xml"))
        return xmlSearchNs(NULL, node, ns->prefix);

    for (xmlNsPtr def = top->nsDef; def != NULL; def = def->next) {
        if (xmlStrEqual(def->prefix, ns->prefix) && xmlStrEqual(def->href, ns->href))
            return def;
    }

    xmlNsPtr added = xmlNewNs(top, ns->href, ns->prefix);

    return added != NULL ? added : xmlNewNs(node, ns->href, ns->prefix);
}

// a prefixed attribute on its own has nowhere to keep the declaration, so the prefix joins its name
static void _PDXMLQualifyName(xmlNodePtr attr)
{
    if (attr->ns == NULL)
        return;
    if (attr->ns->prefix != NULL) {
        xmlChar *name = xmlBuildQName(attr->name, attr->ns->prefix, NULL, 0);

        if (name != NULL) {
            xmlNodeSetName(attr, name);
            xmlFree(name);
        }
    }
    attr->ns = NULL;
}

// takes a node out of its tree, with the declarations it used, so that it can outlive that tree
static void _PDXMLUnlink(xmlNodePtr top)
{
    xmlUnlinkNode(top);
    if (top->type == XML_ATTRIBUTE_NODE)
        _PDXMLQualifyName(top);
    xmlSetTreeDoc(top, NULL);
    if (top->type != XML_ELEMENT_NODE)
        return;
    for (xmlNodePtr node = top; node != NULL; node = _PDXMLNextInTree(node, top)) {
        if (node->type != XML_ELEMENT_NODE)
            continue;
        if (node->ns != NULL && !_PDXMLDeclares(node, top, node->ns))
            node->ns = _PDXMLLocalNamespace(node, top, node->ns);
        for (xmlAttrPtr attr = node->properties; attr != NULL; attr = attr->next) {
            if (attr->ns != NULL && !_PDXMLDeclares(node, top, attr->ns))
                attr->ns = _PDXMLLocalNamespace(node, top, attr->ns);
        }
    }
}

// links by hand, as xmlAddChild and its relatives merge neighbouring text nodes and free one
static void _PDXMLLink(xmlNodePtr parent, xmlNodePtr node, xmlNodePtr before)
{
    xmlSetTreeDoc(node, parent->type == XML_DOCUMENT_NODE ? (xmlDocPtr)parent : parent->doc);
    node->parent = parent;
    node->next = before;
    node->prev = before != NULL ? before->prev : parent->last;
    if (node->prev != NULL)
        node->prev->next = node;
    else
        parent->children = node;
    if (before != NULL)
        before->prev = node;
    else
        parent->last = node;
}

@implementation NSXMLNode

+ (void)initialize
{
    if (self == [NSXMLNode class]) {
        pthread_mutexattr_t recursive;

        pthread_mutexattr_init(&recursive);
        pthread_mutexattr_settype(&recursive, PTHREAD_MUTEX_RECURSIVE);
        pthread_mutex_init(&_PDXMLLock, &recursive);
        pthread_mutexattr_destroy(&recursive);
        xmlInitParser();
    }
}

/* An owner keeps the tree alive, a node without one is the top of its tree and
 * frees it in -dealloc. */
- (instancetype)_initWithNode:(void *)node owner:(id)owner
{
    if (node == NULL) {
        [self release];
        return nil;
    }
    if ((self = [super init]) != nil) {
        _node = node;
        _owner = [owner retain];
        pthread_mutex_lock(&_PDXMLLock);
        objc_storeWeak((id *)&((xmlNodePtr)node)->_private, self);
        pthread_mutex_unlock(&_PDXMLLock);
    }
    return self;
}

+ (id)_wrap:(xmlNodePtr)node owner:(id)owner
{
    // a namespace from XPath is a different structure that dies with the XPath result
    if (node == NULL || node->type == XML_NAMESPACE_DECL) {
        return nil;
    }

    Class cls = [NSXMLNode class];

    if (node->type == XML_ELEMENT_NODE) {
        cls = [NSXMLElement class];
    } else if (node->type == XML_DOCUMENT_NODE) {
        cls = [NSXMLDocument class];
    }

    pthread_mutex_lock(&_PDXMLLock);

    id wrapper = objc_loadWeakRetained((id *)&node->_private);

    if (wrapper == nil)
        wrapper = [[cls alloc] _initWithNode:node owner:owner];
    pthread_mutex_unlock(&_PDXMLLock);
    return [wrapper autorelease];
}

- (void)dealloc
{
    xmlNodePtr node = (xmlNodePtr)_node;

    if (node != NULL) {
        pthread_mutex_lock(&_PDXMLLock);

        // another thread may have wrapped the node anew since the last release
        id other = objc_loadWeakRetained((id *)&node->_private);

        if (other == nil)
            objc_storeWeak((id *)&node->_private, nil);
        pthread_mutex_unlock(&_PDXMLLock);
        [other release];

        if (_owner == nil) {
            if (node->type == XML_DOCUMENT_NODE)
                xmlFreeDoc((xmlDocPtr)node);
            else
                xmlFreeNode(node);
        }
    }
    [_owner release];
    [super dealloc];
}

- (id)copyWithZone:(NSZone *)zone
{
    xmlNodePtr node = (xmlNodePtr)_node;
    xmlNodePtr copy = NULL;

    if (node == NULL)
        return [[[self class] allocWithZone:zone] init];
    if (node->type == XML_DOCUMENT_NODE) {
        copy = (xmlNodePtr)xmlCopyDoc((xmlDocPtr)node, 1);
    } else if (node->type == XML_ATTRIBUTE_NODE) {
        copy = (xmlNodePtr)xmlNewProp(NULL, (const xmlChar *)[[self name] UTF8String],
                                      (const xmlChar *)[[self stringValue] UTF8String]);
    } else {
        copy = xmlDocCopyNode(node, NULL, 1);
    }
    return [[[self class] allocWithZone:zone] _initWithNode:copy owner:nil];
}

- (void *)_node
{
    return _node;
}

- (id)_owner
{
    return _owner != nil ? _owner : self;
}

// after the subtree at top moved, its wrappers must keep the new tree alive and not the old one
static void _PDXMLSetOwner(xmlNodePtr top, NSXMLNode *owner)
{
    pthread_mutex_lock(&_PDXMLLock);
    for (xmlNodePtr node = top; node != NULL; node = _PDXMLNextInTree(node, top)) {
        xmlNodePtr each = node;
        xmlNodePtr attr = node->type == XML_ELEMENT_NODE ? (xmlNodePtr)node->properties : NULL;

        while (each != NULL) {
            NSXMLNode *wrapper = objc_loadWeakRetained((id *)&each->_private);

            if (wrapper != nil) {
                id old = wrapper->_owner;

                wrapper->_owner = wrapper != owner ? [owner retain] : nil;
                [old autorelease];
                [wrapper autorelease];
            }
            each = attr;
            attr = attr != NULL ? attr->next : NULL;
        }
    }
    pthread_mutex_unlock(&_PDXMLLock);
}

// checks everything first, so that a refused child leaves the tree as it was
- (void)_checkChildren:(NSArray *)children replacing:(xmlNodePtr)replaced
{
    xmlNodePtr node = (xmlNodePtr)_node;
    BOOL       isDocument = node->type == XML_DOCUMENT_NODE;
    xmlNodePtr root = isDocument ? xmlDocGetRootElement((xmlDocPtr)node) : NULL;
    BOOL       hasRoot = root != NULL && root != replaced;

    for (NSUInteger i = 0; i < [children count]; i++) {
        NSXMLNode    *child = [children objectAtIndex:i];
        NSXMLNodeKind kind = [child kind];

        if (kind != NSXMLElementKind && kind != NSXMLCommentKind && kind != NSXMLProcessingInstructionKind && (kind != NSXMLTextKind || isDocument))
            [NSException raise:NSInvalidArgumentException format:@"*** -[%@ insertChild:atIndex:]: a node of kind %lu cannot be a child here", [self class], (unsigned long)kind];
        if (((xmlNodePtr)[child _node])->parent != NULL || child == [self _owner] || [children indexOfObjectIdenticalTo:child] != i)
            [NSException raise:NSInvalidArgumentException format:@"*** -[%@ insertChild:atIndex:]: the child is already in a tree, detach or copy it first", [self class]];
        if (isDocument && kind == NSXMLElementKind) {
            if (hasRoot)
                [NSException raise:NSInvalidArgumentException format:@"*** -[%@ insertChild:atIndex:]: the document already has a root element", [self class]];
            hasRoot = YES;
        }
    }
}

- (void)_linkChildren:(NSArray *)children atIndex:(NSUInteger)index
{
    xmlNodePtr before = _PDXMLChildAtIndex((xmlNodePtr)_node, index);

    for (NSXMLNode *child in children) {
        _PDXMLLink((xmlNodePtr)_node, (xmlNodePtr)[child _node], before);
        _PDXMLSetOwner((xmlNodePtr)[child _node], [self _owner]);
    }
}

- (void)_insertChildren:(NSArray *)children atIndex:(NSUInteger)index
{
    NSUInteger count = [self childCount];

    if (!_PDXMLHasChildren((xmlNodePtr)_node))
        return;
    if (index > count)
        [NSException raise:NSRangeException format:@"*** -[%@ insertChild:atIndex:]: index %lu beyond the %lu children", [self class], (unsigned long)index, (unsigned long)count];
    [self _checkChildren:children replacing:NULL];
    [self _linkChildren:children atIndex:index];
}

- (void)_removeChildAtIndex:(NSUInteger)index
{
    xmlNodePtr child = _PDXMLChildAtIndex((xmlNodePtr)_node, index);

    if (child == NULL)
        [NSException raise:NSRangeException format:@"*** -[%@ removeChildAtIndex:]: index %lu beyond the %lu children", [self class], (unsigned long)index, (unsigned long)[self childCount]];
    [[NSXMLNode _wrap:child owner:[self _owner]] detach];
}

- (void)_removeAllChildren
{
    xmlNodePtr child;

    while ((child = _PDXMLFirstChild((xmlNodePtr)_node)) != NULL)
        [[NSXMLNode _wrap:child owner:[self _owner]] detach];
}

// the new children may include old ones, as in a sorted copy of -children
- (void)_setChildren:(NSArray *)children
{
    NSArray *wanted = [[children copy] autorelease];
    NSArray *old = [self children];

    if (!_PDXMLHasChildren((xmlNodePtr)_node))
        return;
    [self _removeAllChildren];
    @try {
        [self _checkChildren:wanted replacing:NULL];
    } @catch (NSException *exception) {
        [self _linkChildren:old atIndex:0];
        @throw;
    }
    [self _linkChildren:wanted atIndex:0];
}

- (void)_replaceChildAtIndex:(NSUInteger)index withNode:(NSXMLNode *)node
{
    xmlNodePtr old = _PDXMLChildAtIndex((xmlNodePtr)_node, index);
    NSArray   *children = [NSArray arrayWithObject:node];

    if (old != NULL && old == (xmlNodePtr)[node _node])
        return;
    if (old != NULL)
        [self _checkChildren:children replacing:old];
    [self _removeChildAtIndex:index];
    [self _linkChildren:children atIndex:index];
}

// a new attribute takes the place of one with the same name
- (void)_addAttribute:(NSXMLNode *)attribute replacing:(NSXMLNode *)old
{
    xmlNodePtr node = (xmlNodePtr)_node;
    xmlAttrPtr attr = (xmlAttrPtr)[attribute _node];

    if (attribute == old)
        return;
    if (attr->type != XML_ATTRIBUTE_NODE || attr->parent != NULL)
        [NSException raise:NSInvalidArgumentException format:@"*** -[%@ addAttribute:]: the node is not a standalone attribute", [self class]];

    xmlAttrPtr before = old != nil ? ((xmlAttrPtr)[old _node])->next : NULL;

    [old detach];

    NSString *prefix = [attribute prefix];
    xmlNsPtr  ns = [prefix length] > 0 ? xmlSearchNs(node->doc, node, (const xmlChar *)[prefix UTF8String]) : NULL;

    if (ns != NULL) {
        xmlNodeSetName((xmlNodePtr)attr, (const xmlChar *)[[attribute localName] UTF8String]);
        attr->ns = ns;
    }
    xmlSetTreeDoc((xmlNodePtr)attr, node->doc);

    xmlAttrPtr last = node->properties;

    while (last != NULL && last->next != before)
        last = last->next;
    attr->parent = node;
    attr->prev = last;
    attr->next = before;
    if (last != NULL)
        last->next = attr;
    else
        node->properties = attr;
    if (before != NULL)
        before->prev = attr;
    _PDXMLSetOwner((xmlNodePtr)attr, [self _owner]);
}

+ (id)document
{
    return [[[NSXMLDocument alloc] initWithKind:NSXMLDocumentXMLKind options:0] autorelease];
}

+ (id)documentWithRootElement:(NSXMLElement *)element
{
    return [[[NSXMLDocument alloc] initWithRootElement:element] autorelease];
}

+ (id)elementWithName:(NSString *)name
{
    return [[[NSXMLElement alloc] initWithName:name] autorelease];
}

+ (id)elementWithName:(NSString *)name stringValue:(NSString *)string
{
    return [[[NSXMLElement alloc] initWithName:name stringValue:string] autorelease];
}

+ (id)elementWithName:(NSString *)name children:(NSArray *)children attributes:(NSArray *)attributes
{
    NSXMLElement *element = [self elementWithName:name];

    [element setChildren:children];
    [element setAttributes:attributes];
    return element;
}

+ (id)attributeWithName:(NSString *)name stringValue:(NSString *)string
{
    if (name == nil) {
        return nil;
    }

    xmlAttrPtr attr = xmlNewProp(NULL, (const xmlChar *)[name UTF8String],
                                 (const xmlChar *)[(string != nil ? string : @"") UTF8String]);

    return [[[NSXMLNode alloc] _initWithNode:attr owner:nil] autorelease];
}

+ (id)textWithStringValue:(NSString *)string
{
    xmlNodePtr node = xmlNewText((const xmlChar *)[(string != nil ? string : @"") UTF8String]);

    return [[[NSXMLNode alloc] _initWithNode:node owner:nil] autorelease];
}

+ (id)processingInstructionWithName:(NSString *)name stringValue:(NSString *)string
{
    if (name == nil)
        return nil;

    xmlNodePtr node = xmlNewPI((const xmlChar *)[name UTF8String],
                               (const xmlChar *)[(string != nil ? string : @"") UTF8String]);

    return [[[NSXMLNode alloc] _initWithNode:node owner:nil] autorelease];
}

+ (id)commentWithStringValue:(NSString *)string
{
    xmlNodePtr node = xmlNewComment((const xmlChar *)[(string != nil ? string : @"") UTF8String]);

    return [[[NSXMLNode alloc] _initWithNode:node owner:nil] autorelease];
}

- (NSXMLNodeKind)kind
{
    if (_node == NULL) {
        return NSXMLInvalidKind;
    }

    switch (((xmlNodePtr)_node)->type) {
        case XML_ELEMENT_NODE:  return NSXMLElementKind;
        case XML_ATTRIBUTE_NODE: return NSXMLAttributeKind;
        case XML_CDATA_SECTION_NODE:
        case XML_TEXT_NODE:     return NSXMLTextKind;
        case XML_COMMENT_NODE:  return NSXMLCommentKind;
        case XML_DOCUMENT_NODE: return NSXMLDocumentKind;
        case XML_PI_NODE:       return NSXMLProcessingInstructionKind;
        case XML_DTD_NODE:      return NSXMLDTDKind;
        default:                return NSXMLInvalidKind;
    }
}

- (NSString *)name
{
    xmlNodePtr node = (xmlNodePtr)_node;

    if (node == NULL || node->name == NULL) {
        return nil;
    }

    NSString *local = [NSString stringWithUTF8String:(const char *)node->name];
    xmlNsPtr  ns = _PDXMLNamespace(node);

    if (ns == NULL || ns->prefix == NULL) {
        return local;
    }
    return [NSString stringWithFormat:@"%s:%@", (const char *)ns->prefix, local];
}

- (NSString *)URI
{
    xmlNsPtr ns = _PDXMLNamespace((xmlNodePtr)_node);

    return ns != NULL && ns->href != NULL ? [NSString stringWithUTF8String:(const char *)ns->href] : nil;
}

- (NSString *)localName
{
    NSString *name = [self name];

    return name != nil ? [NSXMLNode localNameForName:name] : nil;
}

// an empty string for a name without a prefix, nil for a node without a name
- (NSString *)prefix
{
    NSString *name = [self name];

    if (name == nil) {
        return nil;
    }

    NSString *prefix = [NSXMLNode prefixForName:name];

    return prefix != nil ? prefix : @"";
}

+ (NSString *)localNameForName:(NSString *)name
{
    NSRange colon = [name rangeOfString:@":"];

    return colon.location == NSNotFound ? name : [name substringFromIndex:NSMaxRange(colon)];
}

+ (NSString *)prefixForName:(NSString *)name
{
    NSRange colon = [name rangeOfString:@":"];

    return colon.location == NSNotFound ? nil : [name substringToIndex:colon.location];
}

- (void)setName:(NSString *)name
{
    if (_node == NULL) {
        return;
    }
    xmlNodeSetName((xmlNodePtr)_node, (const xmlChar *)[name UTF8String]);
}

- (NSString *)stringValue
{
    if (_node == NULL) {
        return nil;
    }

    xmlChar *content = xmlNodeGetContent((xmlNodePtr)_node);

    if (content == NULL) {
        return @"";
    }

    NSString *result = [NSString stringWithUTF8String:(const char *)content];

    xmlFree(content);
    return result != nil ? result : @"";
}

- (void)setStringValue:(NSString *)string
{
    xmlNodePtr     node = (xmlNodePtr)_node;
    const xmlChar *text = (const xmlChar *)[(string != nil ? string : @"") UTF8String];

    if (node == NULL || node->type == XML_DOCUMENT_NODE)
        return;
    if (node->type == XML_ELEMENT_NODE) {
        // xmlNodeSetContent would free children that have wrappers and read & as an entity
        [self _removeAllChildren];
        if ([string length] > 0)
            _PDXMLLink(node, xmlNewText(text), NULL);
    } else if (node->type == XML_ATTRIBUTE_NODE) {
        xmlFreeNodeList(node->children);
        node->children = node->last = NULL;
        _PDXMLLink(node, xmlNewText(text), NULL);
    } else {
        xmlNodeSetContent(node, text);
    }
}

- (NSUInteger)childCount
{
    NSUInteger count = 0;

    for (xmlNodePtr child = _PDXMLFirstChild((xmlNodePtr)_node); child != NULL; child = _PDXMLNextSibling(child))
        count++;
    return count;
}

- (NSArray *)children
{
    if (_node == NULL) {
        return nil;
    }

    NSMutableArray *result = [NSMutableArray array];

    for (xmlNodePtr child = _PDXMLFirstChild((xmlNodePtr)_node); child != NULL; child = _PDXMLNextSibling(child))
        [result addObject:[NSXMLNode _wrap:child owner:[self _owner]]];
    return result;
}

- (NSXMLNode *)childAtIndex:(NSUInteger)index
{
    xmlNodePtr child = _PDXMLChildAtIndex((xmlNodePtr)_node, index);

    if (child == NULL && _PDXMLFirstChild((xmlNodePtr)_node) != NULL)
        [NSException raise:NSRangeException format:@"*** -[%@ childAtIndex:]: index %lu beyond the %lu children", [self class], (unsigned long)index, (unsigned long)[self childCount]];
    return [NSXMLNode _wrap:child owner:[self _owner]];
}

- (NSXMLNode *)parent
{
    xmlNodePtr node = (xmlNodePtr)_node;

    if (node == NULL || node->parent == NULL) {
        return nil;
    }
    return [NSXMLNode _wrap:node->parent owner:[self _owner]];
}

- (NSXMLDocument *)rootDocument
{
    NSXMLNode *top = [self _owner];

    return [top kind] == NSXMLDocumentKind ? (NSXMLDocument *)top : nil;
}

- (NSUInteger)level
{
    NSUInteger level = 0;

    if (_node != NULL) {
        for (xmlNodePtr node = ((xmlNodePtr)_node)->parent; node != NULL; node = node->parent)
            level++;
    }
    return level;
}

- (NSUInteger)index
{
    NSUInteger index = 0;

    for (xmlNodePtr node = _PDXMLPreviousSibling((xmlNodePtr)_node); node != NULL; node = _PDXMLPreviousSibling(node))
        index++;
    return index;
}

- (NSXMLNode *)nextSibling
{
    return [NSXMLNode _wrap:_PDXMLNextSibling((xmlNodePtr)_node) owner:[self _owner]];
}

- (NSXMLNode *)previousSibling
{
    return [NSXMLNode _wrap:_PDXMLPreviousSibling((xmlNodePtr)_node) owner:[self _owner]];
}

- (NSXMLNode *)nextNode
{
    xmlNodePtr node = (xmlNodePtr)_node;

    if (node == NULL || node->type == XML_ATTRIBUTE_NODE)
        return nil;
    return [NSXMLNode _wrap:_PDXMLNextInTree(node, NULL) owner:[self _owner]];
}

- (NSXMLNode *)previousNode
{
    xmlNodePtr node = (xmlNodePtr)_node;

    if (!_PDXMLIsChild(node))
        return nil;

    xmlNodePtr previous = _PDXMLPreviousSibling(node);

    if (previous == NULL) {
        // the walk ends at the first node of the document, not at the document
        previous = node->parent->type != XML_DOCUMENT_NODE ? node->parent : NULL;
    } else {
        for (xmlNodePtr last = previous; last != NULL; last = _PDXMLLastChild(last))
            previous = last;
    }
    return [NSXMLNode _wrap:previous owner:[self _owner]];
}

- (void)detach
{
    xmlNodePtr node = (xmlNodePtr)_node;

    if (node == NULL || node->parent == NULL) {
        return;
    }
    _PDXMLUnlink(node);
    _PDXMLSetOwner(node, self);
}

- (NSString *)XMLString
{
    xmlNodePtr node = (xmlNodePtr)_node;

    if (node == NULL) {
        return @"";
    }

    xmlBufferPtr buffer = xmlBufferCreate();

    if (buffer == NULL) {
        return @"";
    }

    xmlNodeDump(buffer, node->doc, node, 0, 0);

    NSString *result = [NSString stringWithUTF8String:(const char *)xmlBufferContent(buffer)];

    xmlBufferFree(buffer);
    return result != nil ? result : @"";
}

- (NSString *)XMLStringWithOptions:(NSXMLNodeOptions)options
{
    xmlNodePtr node = (xmlNodePtr)_node;

    if (node == NULL)
        return @"";
    if (node->type == XML_DOCUMENT_NODE) {
        NSString *text = [[NSString alloc] initWithData:[(NSXMLDocument *)self XMLDataWithOptions:options] encoding:NSUTF8StringEncoding];

        return [text autorelease] ?: @"";
    }

    xmlBufferPtr buffer = xmlBufferCreate();

    if (buffer == NULL)
        return @"";
    xmlNodeDump(buffer, node->doc, node, 0, (options & NSXMLNodePrettyPrint) != 0 ? 1 : 0);

    NSString *result = [NSString stringWithUTF8String:(const char *)xmlBufferContent(buffer)];

    xmlBufferFree(buffer);
    return result != nil ? result : @"";
}

- (NSArray *)nodesForXPath:(NSString *)xpath error:(NSError **)error
{
    if (error != NULL) {
        *error = nil;
    }

    xmlNodePtr node = (xmlNodePtr)_node;

    if (node == NULL || xpath == nil) {
        return [NSArray array];
    }

    xmlDocPtr doc = (node->type == XML_DOCUMENT_NODE) ? (xmlDocPtr)node : node->doc;

    if (doc == NULL) {
        return [NSArray array];
    }

    xmlXPathContextPtr context = xmlXPathNewContext(doc);

    if (context == NULL) {
        return [NSArray array];
    }

    /* Relative expressions are evaluated against the receiver, which is what
     * -nodesForXPath: on a node means. */
    context->node = node;

    xmlXPathObjectPtr object = xmlXPathEvalExpression((const xmlChar *)[xpath UTF8String], context);

    if (object == NULL) {
        xmlXPathFreeContext(context);
        return [NSArray array];
    }

    NSMutableArray *result = [NSMutableArray array];

    if (object->nodesetval != NULL) {
        for (int i = 0; i < object->nodesetval->nodeNr; i++) {
            NSXMLNode *wrapped = [NSXMLNode _wrap:object->nodesetval->nodeTab[i]
                                            owner:[self _owner]];

            if (wrapped != nil) {
                [result addObject:wrapped];
            }
        }
    }

    xmlXPathFreeObject(object);
    xmlXPathFreeContext(context);
    return result;
}

@end
