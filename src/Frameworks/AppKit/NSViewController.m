#import <AppKit/NSViewController.h>
#import <AppKit/NSNibLoading.h>
#import <AppKit/NSNib.h>
#import <AppKit/NSRaise.h>
#import <AppKit/NSWindow.h>
#import <AppKit/NSStoryboard.h>
#import <objc/message.h>
#import <objc/runtime.h>

@interface NSStoryboard(private)
-(NSString *)_pathForNibNamed:(NSString *)name;
@end

static char PDControllerKey, PDAppearedKey;

// the controller whose view this is, so appearing in a visible window reaches it
NSViewController *PDViewControllerForView(NSView *view) {
   return objc_getAssociatedObject(view,&PDControllerKey);
}

static void PDTellController(NSView *view, BOOL appear) {
   NSViewController *controller=PDViewControllerForView(view);

   if(controller==nil || [objc_getAssociatedObject(controller,&PDAppearedKey) boolValue]==appear)
    return;
   objc_setAssociatedObject(controller,&PDAppearedKey,[NSNumber numberWithBool:appear],OBJC_ASSOCIATION_RETAIN);
   if(appear){
    [controller viewWillAppear];
    [controller viewDidAppear];
   }
   else {
    [controller viewWillDisappear];
    [controller viewDidDisappear];
   }
}

// tells the controllers of a view and, with recurse, of its subviews that they appeared or disappeared
void PDViewControllersAppear(NSView *view, BOOL appear, BOOL recurse) {
   PDTellController(view,appear);
   if(recurse)
    for(NSView *subview in [view subviews])
     PDViewControllersAppear(subview,appear,YES);
}

@implementation NSViewController

-init {
   return [self initWithNibName:nil bundle:nil];
}

-initWithNibName:(NSString *)name bundle:(NSBundle *)bundle {
   _nibName=[name copy];
   _nibBundle=[bundle retain];
   return self;
}

-initWithCoder:(NSCoder *)coder {
   if([coder allowsKeyedCoding]){
    _nibName=[[coder decodeObjectForKey:@"NSNibName"] copy];
    _title=[[coder decodeObjectForKey:@"NSTitle"] copy];
    NSString *bundleIdentifier=[coder decodeObjectForKey:@"NSNibBundleIdentifier"];
    if(bundleIdentifier!=nil)
     _nibBundle=[[NSBundle bundleWithIdentifier:bundleIdentifier] retain];
   }

   return self;
}

// a child can outlive its parent, and a view its controller
-(void)dealloc {
   for(NSViewController *child in _childViewControllers)
    child->_parentViewController=nil;
   if(_view!=nil && PDViewControllerForView(_view)==self)
    objc_setAssociatedObject(_view,&PDControllerKey,nil,OBJC_ASSOCIATION_ASSIGN);
   [_childViewControllers release];
   [_presentations release];
   [_editors release];
   [_autounbinder release];
   [_view release];
   [_representedObject release];
   [_title release];
   [_nibBundle release];
   [_nibName release];
   [super dealloc];
}

-(NSString *)nibName {
   return _nibName;
}

-(NSBundle *)nibBundle {
   return _nibBundle;
}

-(BOOL)isViewLoaded {
   return _view!=nil;
}

-(NSView *)view {
   if(_view==nil){
    [self loadView];
    if(_view!=nil)
     [self viewDidLoad];
   }

   return _view;
}

-(void)viewDidLoad {
}

-(void)viewWillAppear {
}

// around the layout of the controller's view
-(void)viewWillLayout {
}

-(void)viewDidLayout {
}

-(void)updateViewConstraints {
   [[self view] updateConstraints];
}

-(void)viewDidAppear {
}

-(void)viewWillDisappear {
}

-(void)viewDidDisappear {
}

-(NSString *)title {
   return _title;
}

-representedObject {
   return _representedObject;
}

-(void)setRepresentedObject:object {
   object=[object retain];
   [_representedObject release];
   _representedObject=object;
}

-(void)setTitle:(NSString *)value {
   value=[value retain];
   [_title release];
   _title=value;
}

-(void)setView:(NSView *)value {
   value=[value retain];
   if(_view!=nil && PDViewControllerForView(_view)==self)
    objc_setAssociatedObject(_view,&PDControllerKey,nil,OBJC_ASSOCIATION_ASSIGN);
   [_view release];
   [_autounbinder release];
   _autounbinder=nil;
   _view=value;
   if(_view!=nil)
    objc_setAssociatedObject(_view,&PDControllerKey,self,OBJC_ASSOCIATION_ASSIGN);
}

-(void)loadView {
   NSString *name=[self nibName];
   NSBundle *bundle=[self nibBundle];

   if(bundle==nil)
    bundle=[NSBundle mainBundle];

   // without a nib name the nib named after the class is used, and without that an empty view, as on macOS
   if(name==nil){
    NSString *own=NSStringFromClass([self class]);
    NSRange dot=[own rangeOfString:@"." options:NSBackwardsSearch];

    if(dot.location!=NSNotFound)
     own=[own substringFromIndex:dot.location+1];
    if([bundle pathForResource:own ofType:@"nib"]!=nil)
     name=own;
    else {
     [self setView:[[[NSView alloc] initWithFrame:NSZeroRect] autorelease]];
     return;
    }
   }

   // a storyboard's view controller loads its view from the compiled storyboard's nibs
   NSString     *path=[self storyboard] ? [[self storyboard] _pathForNibNamed:name] : [bundle pathForResource:name ofType:@"nib"];
   NSDictionary *nameTable=[NSDictionary dictionaryWithObject:self forKey:NSNibOwner];

   if(path==nil)
    NSLog(@"NSViewController unable to find nib named %@, bundle=%@",name,bundle);

   [bundle loadNibFile:path externalNameTable:nameTable withZone:NULL];
}

// bindings tell the controller which controls are being edited
-(void)objectDidBeginEditing:editor {
   if(_editors==nil)
    _editors=[[NSMutableArray alloc] init];
   [_editors addObject:editor];
}

-(void)objectDidEndEditing:editor {
   [_editors removeObjectIdenticalTo:editor];
}

-(void)discardEditing {
   for(id editor in [[_editors copy] autorelease])
    [editor discardEditing];
}

-(BOOL)commitEditing {
   for(id editor in [[_editors copy] autorelease])
    if(![editor commitEditing])
     return NO;
   return YES;
}

-(void)commitEditingWithDelegate:delegate didCommitSelector:(SEL)didCommitSelector contextInfo:(void *)contextInfo {
   BOOL committed=[self commitEditing];

   // the selector is -editor:didCommit:contextInfo:
   if(delegate!=nil && didCommitSelector!=NULL)
    ((void (*)(id,SEL,id,BOOL,void *))objc_msgSend)(delegate,didCommitSelector,self,committed,contextInfo);
}

@end

@implementation NSWindow (NSViewController)

+ (instancetype)windowWithContentViewController:(NSViewController *)contentViewController
{
    NSWindow *window = [[[self alloc] initWithContentRect:NSMakeRect(0, 0, 100, 100)
                                                styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable
                                                  backing:NSBackingStoreBuffered
                                                    defer:YES] autorelease];

    [window setContentViewController:contentViewController];
    return window;
}


static char NSWindowContentViewControllerKey;

-(NSViewController *)contentViewController {
   return objc_getAssociatedObject(self,&NSWindowContentViewControllerKey);
}

-(void)setContentViewController:(NSViewController *)controller {
   NSView *view=[controller view];

   objc_setAssociatedObject(self,&NSWindowContentViewControllerKey,controller,OBJC_ASSOCIATION_RETAIN_NONATOMIC);
   if(view==nil)
    return;
   NSSize size=[controller preferredContentSize];
   [self setContentSize:size.width>0 && size.height>0?size:[view frame].size];
   [self setContentView:view];
}

@end
