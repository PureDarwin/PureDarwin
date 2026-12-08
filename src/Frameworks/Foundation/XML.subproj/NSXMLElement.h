#import <Foundation/NSXMLNode.h>

NS_ASSUME_NONNULL_BEGIN


@interface NSXMLElement : NSXMLNode

- (instancetype)initWithName:(NSString *)name;
- (instancetype)initWithName:(NSString *)name stringValue:(nullable NSString *)string;

- (NSArray<NSXMLElement *> *)elementsForName:(NSString *)name NS_SWIFT_NAME(elements(forName:));
- (void)addChild:(NSXMLNode *)child;
- (void)insertChild:(NSXMLNode *)child atIndex:(NSUInteger)index;
- (void)removeChildAtIndex:(NSUInteger)index;

- (nullable NSArray<NSXMLNode *> *)attributes;
- (void)addAttribute:(NSXMLNode *)attribute;
- (nullable NSXMLNode *)attributeForName:(NSString *)name NS_SWIFT_NAME(attribute(forName:));
- (void)removeAttributeForName:(NSString *)name;

@end


NS_ASSUME_NONNULL_END
