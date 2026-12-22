#import <Foundation/NSXMLNode.h>
#import <Foundation/NSDictionary.h>

NS_ASSUME_NONNULL_BEGIN


@interface NSXMLElement : NSXMLNode

- (instancetype)initWithName:(NSString *)name;
- (instancetype)initWithName:(NSString *)name stringValue:(nullable NSString *)string;

- (nullable instancetype)initWithXMLString:(NSString *)string error:(NSError * _Nullable * _Nullable)error;

- (NSArray<NSXMLElement *> *)elementsForName:(NSString *)name NS_SWIFT_NAME(elements(forName:));
- (NSArray<NSXMLElement *> *)elementsForLocalName:(NSString *)localName URI:(nullable NSString *)URI NS_SWIFT_NAME(elements(forLocalName:uri:));

/* a child must not be in a tree already, an index out of bounds raises NSRangeException */
- (void)addChild:(NSXMLNode *)child;
- (void)insertChild:(NSXMLNode *)child atIndex:(NSUInteger)index;
- (void)insertChildren:(NSArray<NSXMLNode *> *)children atIndex:(NSUInteger)index;
- (void)removeChildAtIndex:(NSUInteger)index;
- (void)setChildren:(nullable NSArray<NSXMLNode *> *)children;
- (void)replaceChildAtIndex:(NSUInteger)index withNode:(NSXMLNode *)node;

- (nullable NSArray<NSXMLNode *> *)attributes;
- (void)setAttributes:(nullable NSArray<NSXMLNode *> *)attributes;
- (void)setAttributesWithDictionary:(NSDictionary<NSString *, NSString *> *)attributes;
- (void)addAttribute:(NSXMLNode *)attribute;
- (nullable NSXMLNode *)attributeForName:(NSString *)name NS_SWIFT_NAME(attribute(forName:));
- (nullable NSXMLNode *)attributeForLocalName:(NSString *)localName URI:(nullable NSString *)URI NS_SWIFT_NAME(attribute(forLocalName:uri:));
- (void)removeAttributeForName:(NSString *)name;

@end


NS_ASSUME_NONNULL_END
