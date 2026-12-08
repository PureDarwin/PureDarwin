#import <QuartzCore/CATransaction.h>
#include <dispatch/dispatch.h>
#import <QuartzCore/CALayerContext.h>
#import <Foundation/NSString.h>
#import <Foundation/NSNumber.h>
#import <Foundation/NSArray.h>
#import <Foundation/NSThread-Private.h>
#import "CATransactionGroup.h"


NSString * const kCATransactionAnimationDuration=@"kCATransactionAnimationDuration";
NSString * const kCATransactionDisableActions=@"kCATransactionDisableActions";
NSString * const kCATransactionAnimationTimingFunction=@"kCATransactionAnimationTimingFunction";
NSString * const kCATransactionCompletionBlock=@"kCATransactionCompletionBlock";

// methods this file sends that no header it imports declares, with their implementations' types: a guessed
// id return mismatches a void or floating point method, which wasm traps and other targets get away with
@interface NSObject (PDDeclaredHere)
- (id)objectForKey:(id)key; // Foundation/Collections.subproj/NSConstantCollections.m
- (void)setObject:(id)object forKey:(id)key; // Foundation/Collections.subproj/NSDictionary.m
@end

@implementation CATransaction

static NSMutableArray *transactionStack(){
   NSMutableDictionary *shared=[NSCurrentThread() sharedDictionary];
   id                   stack=[shared objectForKey:@"CATransactionStack"];
   
   if(stack==nil){
    stack=[NSMutableArray array];
    [shared setObject:stack forKey:@"CATransactionStack"];
   }
      
   return stack;
}

static CATransactionGroup *currentTransactionGroup(){
   id stack=transactionStack();
   
   CATransactionGroup *result=[stack lastObject];

   return result;
}

static CATransactionGroup *createImplicitTransactionGroupIfNeeded(){
   CATransactionGroup *check=currentTransactionGroup();
   
   if(check==nil){
    check=[[CATransactionGroup alloc] init];
   
    [transactionStack() addObject:check];
    dispatch_async(dispatch_get_main_queue(), ^{
     [CATransaction commit];
    });
   }
   
   return check;
}


+(BOOL)disableActions {
   return [[self valueForKey:kCATransactionDisableActions] boolValue];
}

+(CFTimeInterval)animationDuration {
   return [[self valueForKey:kCATransactionAnimationDuration] doubleValue];
}

+(CAMediaTimingFunction *)animationTimingFunction {
   return [self valueForKey:kCATransactionAnimationTimingFunction];
}

+(void (^)(void))completionBlock {
   return [self valueForKey:kCATransactionCompletionBlock];
}

+valueForKey:(NSString *)key {
   CATransactionGroup *group=createImplicitTransactionGroupIfNeeded();
   
   return [group valueForKey:key];
}

+(void)setAnimationDuration:(CFTimeInterval)value {
   [self setValue:[NSNumber numberWithDouble:value] forKey:kCATransactionAnimationDuration];
}

+(void)setAnimationTimingFunction:(CAMediaTimingFunction *)value {
   [self setValue:value forKey:kCATransactionAnimationTimingFunction];
}

+(void)setCompletionBlock:(void (^)(void))value {
   [self setValue:[[value copy] autorelease] forKey:kCATransactionCompletionBlock];
}

+(void)setDisableActions:(BOOL)value {
   [self setValue:[NSNumber numberWithBool:value] forKey:kCATransactionDisableActions];
}

+(void)setValue:value forKey:(NSString *)key {
   CATransactionGroup *group=createImplicitTransactionGroupIfNeeded();
   
   [group setValue:value forKey:key];
}

// commit handlers belong to the outermost transaction, one list per phase: 0 pre-layout, 1 pre-commit, 2 post-commit
static NSString *const PDCommitHandlerKeys[3]={ @"PDCommitHandlersPreLayout", @"PDCommitHandlersPreCommit", @"PDCommitHandlersPostCommit" };

+(BOOL)addCommitHandler:(void (^)(void))block forPhase:(int)phase {
   CATransactionGroup *outermost;
   NSMutableArray     *handlers;

   if(block==nil || phase<0 || phase>2)
    return NO;
   createImplicitTransactionGroupIfNeeded();
   outermost=[transactionStack() objectAtIndex:0];
   handlers=[outermost valueForKey:PDCommitHandlerKeys[phase]];
   if(handlers==nil){
    handlers=[NSMutableArray array];
    [outermost setValue:handlers forKey:PDCommitHandlerKeys[phase]];
   }
   [handlers addObject:[[block copy] autorelease]];
   return YES;
}

static void runCommitHandlers(CATransactionGroup *group,int phase){
   NSArray *handlers=[[[group valueForKey:PDCommitHandlerKeys[phase]] copy] autorelease];

   for(void (^handler)(void) in handlers)
    handler();
}

+(void)begin {
   CATransactionGroup *group=[[CATransactionGroup alloc] init];
   
   [transactionStack() addObject:group];
   [group release];
}

// nothing animates for long here, so the completion block runs once the changes are in
+(void)commit {
   CATransactionGroup *group=[[transactionStack() lastObject] retain];
   void (^completion)(void)=[[group valueForKey:kCATransactionCompletionBlock] retain];

   BOOL outermost=[transactionStack() count]==1;

   // layout happens as the tree is presented here, so the pre-layout and pre-commit handlers run back to back
   if(outermost){
    runCommitHandlers(group,0);
    runCommitHandlers(group,1);
   }
   [transactionStack() removeLastObject];
   // the outermost commit is when the changes go to whoever presents them
   if(outermost){
    [NSClassFromString(@"CALayerContext") performSelector:@selector(_transactionCommitted)];
    runCommitHandlers(group,2);
   }
   [group release];
   if(completion!=nil){
    dispatch_async(dispatch_get_main_queue(),^{
     completion();
     [completion release];
    });
   }
}

+(void)flush {
}

+(void)lock {
}

+(void)unlock {
}

@end
