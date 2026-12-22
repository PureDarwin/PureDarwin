/*
 * NSXMLNode and friends, backed by libxml2's tree - the same library Apple's
 * implementation uses, so parsing and XPath are real rather than an
 * approximation of them.
 *
 * The tree belongs to the document (or, for a node built standalone, to that
 * node until it is added to a parent). Wrappers are handed out around
 * xmlNodePtr and keep the owner alive, so a node outliving the variable that
 * produced it still points at live memory.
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

@interface NSXMLNode : NSObject {
    void     *_node;    /* xmlNodePtr / xmlAttrPtr / xmlDocPtr */
    id        _owner;   /* whoever frees the tree this node lives in */
    BOOL      _ownsNode;
}

+ (id)document NS_SWIFT_NAME(document());
+ (id)elementWithName:(NSString *)name;
+ (id)elementWithName:(NSString *)name stringValue:(NSString *)string;
+ (id)attributeWithName:(NSString *)name stringValue:(NSString *)string;
+ (id)textWithStringValue:(NSString *)string;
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
- (nullable NSXMLNode *)childAtIndex:(NSUInteger)index NS_SWIFT_NAME(child(at:));
- (nullable NSXMLNode *)parent;
- (nullable NSXMLDocument *)rootDocument;
- (void)detach;

- (NSString *)XMLString;
- (NSString *)XMLStringWithOptions:(NSXMLNodeOptions)options NS_SWIFT_NAME(xmlString(options:));
- (nullable NSArray<NSXMLNode *> *)nodesForXPath:(NSString *)xpath error:(NSError * _Nullable * _Nullable)error NS_SWIFT_NAME(nodes(forXPath:));

@end


NS_ASSUME_NONNULL_END
