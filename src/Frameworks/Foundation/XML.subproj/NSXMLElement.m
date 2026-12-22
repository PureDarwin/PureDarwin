#import <Foundation/NSXMLElement.h>
#import <Foundation/NSXMLDocument.h>

#include <libxml/tree.h>

@interface NSXMLNode (PDInternal)
- (instancetype)_initWithNode:(void *)node owner:(id)owner;
+ (id)_wrap:(xmlNodePtr)node owner:(id)owner;
- (void *)_node;
- (id)_owner;
- (void)_insertChildren:(NSArray *)children atIndex:(NSUInteger)index;
- (void)_removeChildAtIndex:(NSUInteger)index;
- (void)_setChildren:(NSArray *)children;
- (void)_replaceChildAtIndex:(NSUInteger)index withNode:(NSXMLNode *)node;
- (void)_addAttribute:(NSXMLNode *)attribute replacing:(NSXMLNode *)old;
@end

@implementation NSXMLElement

- (instancetype)initWithName:(NSString *)name
{
    if (name == nil) {
        [self release];
        return nil;
    }

    xmlNodePtr node = xmlNewNode(NULL, (const xmlChar *)[name UTF8String]);

    return [self _initWithNode:node owner:nil];
}

- (instancetype)initWithName:(NSString *)name stringValue:(NSString *)string
{
    self = [self initWithName:name];

    if (self != nil && string != nil) {
        [self setStringValue:string];
    }
    return self;
}

- (instancetype)initWithXMLString:(NSString *)string error:(NSError **)error
{
    NSXMLDocument *document = [[NSXMLDocument alloc] initWithXMLString:string options:0 error:error];
    NSXMLElement  *root = [document rootElement];
    xmlNodePtr     node = root != nil ? xmlDocCopyNode((xmlNodePtr)[root _node], NULL, 1) : NULL;

    [document release];
    return [self _initWithNode:node owner:nil];
}

- (NSArray *)elementsForName:(NSString *)name
{
    xmlNodePtr node = (xmlNodePtr)[self _node];

    if (node == NULL || name == nil) {
        return [NSArray array];
    }

    const xmlChar  *wanted = (const xmlChar *)[name UTF8String];
    NSMutableArray *result = [NSMutableArray array];

    for (xmlNodePtr child = node->children; child != NULL; child = child->next) {
        if (child->type != XML_ELEMENT_NODE || child->name == NULL) {
            continue;
        }

        NSXMLNode *wrapped = [NSXMLNode _wrap:child owner:[self _owner]];

        // name may be the local name or have the prefix, as in sparkle:version
        if (wrapped != nil && (xmlStrcmp(child->name, wanted) == 0 || [[wrapped name] isEqualToString:name])) {
            [result addObject:wrapped];
        }
    }
    return result;
}

- (NSArray *)elementsForLocalName:(NSString *)localName URI:(NSString *)URI
{
    NSMutableArray *result = [NSMutableArray array];

    for (NSXMLNode *child in [self children]) {
        NSString *found = [child URI];

        if ([child kind] == NSXMLElementKind && [[child localName] isEqualToString:localName] && (found == URI || [found isEqualToString:URI]))
            [result addObject:child];
    }
    return result;
}

- (void)addChild:(NSXMLNode *)child
{
    [self insertChild:child atIndex:[self childCount]];
}

- (void)insertChild:(NSXMLNode *)child atIndex:(NSUInteger)index
{
    if (child != nil)
        [self _insertChildren:[NSArray arrayWithObject:child] atIndex:index];
}

- (void)insertChildren:(NSArray *)children atIndex:(NSUInteger)index
{
    [self _insertChildren:children atIndex:index];
}

- (void)removeChildAtIndex:(NSUInteger)index
{
    [self _removeChildAtIndex:index];
}

- (void)setChildren:(NSArray *)children
{
    [self _setChildren:children];
}

- (void)replaceChildAtIndex:(NSUInteger)index withNode:(NSXMLNode *)node
{
    if (node != nil)
        [self _replaceChildAtIndex:index withNode:node];
}

- (NSArray *)attributes
{
    xmlNodePtr node = (xmlNodePtr)[self _node];

    if (node == NULL) {
        return [NSArray array];
    }

    NSMutableArray *result = [NSMutableArray array];

    for (xmlAttrPtr attr = node->properties; attr != NULL; attr = attr->next) {
        NSXMLNode *wrapped = [NSXMLNode _wrap:(xmlNodePtr)attr owner:[self _owner]];

        if (wrapped != nil) {
            [result addObject:wrapped];
        }
    }
    return result;
}

- (void)addAttribute:(NSXMLNode *)attribute
{
    NSString *name = [attribute name];

    if ([self _node] != NULL && name != nil)
        [self _addAttribute:attribute replacing:[self attributeForName:name]];
}

- (void)setAttributes:(NSArray *)attributes
{
    // copied first, the old attributes may be among the new ones
    NSArray *wanted = [[attributes copy] autorelease];

    for (NSXMLNode *attribute in [self attributes])
        [attribute detach];
    // the first of several with the same name counts
    for (NSXMLNode *attribute in wanted) {
        if ([self attributeForName:[attribute name]] == nil)
            [self addAttribute:attribute];
    }
}

- (void)setAttributesWithDictionary:(NSDictionary *)attributes
{
    NSMutableArray *nodes = [NSMutableArray array];

    for (NSString *name in attributes)
        [nodes addObject:[NSXMLNode attributeWithName:name stringValue:[[attributes objectForKey:name] description]]];
    [self setAttributes:nodes];
}

- (NSXMLNode *)attributeForLocalName:(NSString *)localName URI:(NSString *)URI
{
    for (NSXMLNode *attribute in [self attributes]) {
        NSString *found = [attribute URI];

        if ([[attribute localName] isEqualToString:localName] && (found == URI || [found isEqualToString:URI]))
            return attribute;
    }
    return nil;
}

// libxml2 keeps the prefix of an attribute apart from its name
static xmlAttrPtr _PDXMLAttribute(xmlNodePtr node, NSString *name)
{
    NSString  *prefix = [NSXMLNode prefixForName:name];
    xmlNsPtr   ns = prefix != nil ? xmlSearchNs(node->doc, node, (const xmlChar *)[prefix UTF8String]) : NULL;
    xmlAttrPtr attr = NULL;

    if (ns != NULL) {
        attr = xmlHasNsProp(node, (const xmlChar *)[[NSXMLNode localNameForName:name] UTF8String], ns->href);
    }
    return attr != NULL ? attr : xmlHasProp(node, (const xmlChar *)[name UTF8String]);
}

- (NSXMLNode *)attributeForName:(NSString *)name
{
    xmlNodePtr node = (xmlNodePtr)[self _node];

    if (node == NULL || name == nil) {
        return nil;
    }

    xmlAttrPtr attr = _PDXMLAttribute(node, name);

    return attr != NULL ? [NSXMLNode _wrap:(xmlNodePtr)attr owner:[self _owner]] : nil;
}

- (void)removeAttributeForName:(NSString *)name
{
    [[self attributeForName:name] detach];
}

@end
