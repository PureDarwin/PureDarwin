#import <AppKit/NSWindowScripting.h>
#import <AppKit/NSApplication.h>

@implementation NSWindow(scripting)

-(NSInteger)orderedIndex {
    return [[NSApp _orderedWindowNumbers] indexOfObject:@([self windowNumber])];
}

-(void)setOrderedIndex:(NSInteger)index {
    NSMutableArray *ordered = [NSApp _orderedWindowNumbers];
    NSNumber *number = @([self windowNumber]);
    if (![ordered containsObject:number])
        return;
    [ordered removeObject:number];
    [ordered insertObject:number atIndex:MIN((NSUInteger)MAX(index, 0), [ordered count])];
}

@end
