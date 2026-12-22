/*
 * NSXMLNode and friends, backed by libxml2's tree - the same library Apple's
 * implementation uses, so parsing and XPath are real rather than an
 * approximation of them.
 *
 * There is one wrapper per libxml2 node while anyone holds it, found through
 * the node's _private field. The wrapper of the topmost node, a document or a
 * standalone node, owns the tree, and every other wrapper retains that one.
 */

#import <Foundation/NSObject.h>
#import <Foundation/NSString.h>
#import <Foundation/NSArray.h>
#import <Foundation/NSData.h>
#import <Foundation/NSError.h>
#import <Foundation/NSURL.h>

NS_ASSUME_NONNULL_BEGIN


typedef NS_ENUM(NSUInteger, NSXMLNodeKind) {
    NSXMLInvalidKind = 0,
    NSXMLDocumentKind,
    NSXMLElementKind,
    NSXMLAttributeKind,
    NSXMLNamespaceKind,
    NSXMLProcessingInstructionKind,
    NSXMLCommentKind,
    NSXMLTextKind,
    NSXMLDTDKind,
    NSXMLEntityDeclarationKind,
    NSXMLAttributeDeclarationKind,
    NSXMLElementDeclarationKind,
    NSXMLNotationDeclarationKind,
};

/* Input/output options. Parsing acts on whitespace handling, writing on pretty printing,
 * the rest are accepted and ignored, as they are hints. */
typedef NS_OPTIONS(NSUInteger, NSXMLNodeOptions) {
    NSXMLNodeOptionsNone                   = 0,
    NSXMLNodeIsCDATA NS_SWIFT_NAME(nodeIsCDATA)                       = 1 << 0,
    NSXMLNodeExpandEmptyElement NS_SWIFT_NAME(nodeExpandEmptyElement)            = 1 << 1,
    NSXMLNodeCompactEmptyElement NS_SWIFT_NAME(nodeCompactEmptyElement)           = 1 << 2,
    NSXMLNodeUseSingleQuotes NS_SWIFT_NAME(nodeUseSingleQuotes)               = 1 << 3,
    NSXMLNodeUseDoubleQuotes NS_SWIFT_NAME(nodeUseDoubleQuotes)               = 1 << 4,
    NSXMLNodePreserveWhitespace NS_SWIFT_NAME(nodePreserveWhitespace)            = 1 << 20,
    NSXMLNodePreserveCharacterReferences NS_SWIFT_NAME(nodePreserveCharacterReferences)   = 1 << 27,
    NSXMLNodePrettyPrint NS_SWIFT_NAME(nodePrettyPrint)                   = 1 << 17,
    NSXMLDocumentTidyXML NS_SWIFT_NAME(documentTidyXML)                   = 1 << 9,
} NS_SWIFT_NAME(XMLNode.Options);

@class NSXMLElement, NSXMLDocument;

@interface NSXMLNode : NSObject <NSCopying> {
    void     *_node;    /* xmlNodePtr / xmlAttrPtr / xmlDocPtr */
    id        _owner;   /* the topmost node's wrapper, nil in that wrapper itself */
}

+ (id)document NS_SWIFT_NAME(document());
+ (id)documentWithRootElement:(NSXMLElement *)element;
+ (id)elementWithName:(NSString *)name;
+ (id)elementWithName:(NSString *)name stringValue:(NSString *)string;
+ (id)elementWithName:(NSString *)name children:(nullable NSArray<NSXMLNode *> *)children attributes:(nullable NSArray<NSXMLNode *> *)attributes;
+ (id)attributeWithName:(NSString *)name stringValue:(NSString *)string;
+ (id)textWithStringValue:(NSString *)string;
+ (id)processingInstructionWithName:(NSString *)name stringValue:(NSString *)string;
+ (id)commentWithStringValue:(NSString *)string;

- (NSXMLNodeKind)kind;
- (nullable NSString *)name;
- (void)setName:(nullable NSString *)name;
- (nullable NSString *)URI;
- (nullable NSString *)localName;
- (nullable NSString *)prefix;
+ (NSString *)localNameForName:(NSString *)name NS_SWIFT_NAME(localName(forName:));
+ (nullable NSString *)prefixForName:(NSString *)name NS_SWIFT_NAME(prefix(forName:));
- (nullable NSString *)stringValue;
- (void)setStringValue:(nullable NSString *)string;
- (NSUInteger)childCount;
- (nullable NSArray<NSXMLNode *> *)children;
/* nil without children, raises NSRangeException for an index past the last child */
- (nullable NSXMLNode *)childAtIndex:(NSUInteger)index NS_SWIFT_NAME(child(at:));
- (NSUInteger)index;
- (NSUInteger)level;
- (nullable NSXMLNode *)parent;
- (nullable NSXMLDocument *)rootDocument;
- (nullable NSXMLNode *)nextSibling;
- (nullable NSXMLNode *)previousSibling;
/* document order, attributes and namespaces are not visited */
- (nullable NSXMLNode *)nextNode NS_SWIFT_NAME(next());
- (nullable NSXMLNode *)previousNode NS_SWIFT_NAME(previous());
- (void)detach;

- (NSString *)XMLString;
- (NSString *)XMLStringWithOptions:(NSXMLNodeOptions)options NS_SWIFT_NAME(xmlString(options:));
- (nullable NSArray<NSXMLNode *> *)nodesForXPath:(NSString *)xpath error:(NSError * _Nullable * _Nullable)error NS_SWIFT_NAME(nodes(forXPath:));

@end


NS_ASSUME_NONNULL_END
