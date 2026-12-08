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
- (void)setRootElement:(NSXMLElement *)root;

- (NSData *)XMLData;
- (NSData *)XMLDataWithOptions:(NSXMLNodeOptions)options NS_SWIFT_NAME(xmlData(options:));

@end


NS_ASSUME_NONNULL_END
