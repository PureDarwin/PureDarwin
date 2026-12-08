// PDFoundationShims.h - empty: the clang module the 5.4.3 overlay files import for the shims PD does not need
#import <Foundation/Foundation.h>
// KVO registration with a NULL context, which PD's headers mark nonnull
void _PDKVOAddObserver(id object, id observer, NSString *path, NSUInteger options);
void _PDKVORemoveObserver(id object, id observer, NSString *path);
