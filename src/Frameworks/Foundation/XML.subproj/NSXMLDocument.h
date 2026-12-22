#import <Foundation/NSXMLNode.h>
#import <Foundation/NSXMLElement.h>

NS_ASSUME_NONNULL_BEGIN


typedef NS_ENUM(NSUInteger, NSXMLDocumentContentKind) {
    NSXMLDocumentXMLKind = 0,
    NSXMLDocumentXHTMLKind,
    NSXMLDocumentHTMLKind,
    NSXMLDocumentTextKind,
};

@interface NSXMLDocument : NSXMLNode

- (instancetype)initWithKind:(NSXMLDocumentContentKind)kind options:(NSXMLNodeOptions)options;
- (nullable instancetype)initWithData:(NSData *)data options:(NSXMLNodeOptions)options error:(NSError * _Nullable * _Nullable)error;
- (nullable instancetype)initWithContentsOfURL:(NSURL *)url options:(NSXMLNodeOptions)options error:(NSError * _Nullable * _Nullable)error;
- (instancetype)initWithRootElement:(nullable NSXMLElement *)element;
- (nullable instancetype)initWithXMLString:(NSString *)string options:(NSXMLNodeOptions)options error:(NSError * _Nullable * _Nullable)error;

- (nullable NSXMLElement *)rootElement;
/* removes every other child of the document */
- (void)setRootElement:(NSXMLElement *)root;

/* comments, processing instructions and at most one element, anything else raises */
- (void)addChild:(NSXMLNode *)child;
- (void)insertChild:(NSXMLNode *)child atIndex:(NSUInteger)index;
- (void)insertChildren:(NSArray<NSXMLNode *> *)children atIndex:(NSUInteger)index;
- (void)removeChildAtIndex:(NSUInteger)index;
- (void)setChildren:(nullable NSArray<NSXMLNode *> *)children;
- (void)replaceChildAtIndex:(NSUInteger)index withNode:(NSXMLNode *)node;

- (NSData *)XMLData;
- (NSData *)XMLDataWithOptions:(NSXMLNodeOptions)options NS_SWIFT_NAME(xmlData(options:));

@end


NS_ASSUME_NONNULL_END
