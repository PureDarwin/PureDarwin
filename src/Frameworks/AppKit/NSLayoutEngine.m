// NSLayoutEngine.m - places the views of a tree so that its constraints hold
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <AppKit/AppKit.h>
#import <objc/runtime.h>
#include <math.h>
#import "NSLayoutPrivate.h"
#import "NSLayoutSolver.h"

// what a view's place in its superview is worth: more than anything but a constraint that must hold
static const float PlacePriority = 999.9;
// between hugging and compression resistance, so contents enlarge a window but do not shrink it
static const float WindowSizePriority = 500;
static const float FittingSizePriority = 50;
static const float StayPriority = 1;

enum { X, Y, W, H };

typedef struct {
    // a view or a layout guide
    id item;
    // the superview or the owning view, -1 for the root
    int parent;
    int first;
    // in the parent, measured from its top left corner
    double place[4];
    double top, left, bottom, right;
    double natural[2];
    // follows the parent as its autoresizing mask says
    BOOL masked;
    BOOL stacked;
} Node;

typedef struct {
    NSView *root;
    PDLayoutSolver *solver;
    Node *nodes;
    int count, room;
    CFMutableDictionaryRef index;
    // items keeps the nodes' views alive, an app may drop one while its frame changes
    NSMutableArray *constraints, *holders, *stacks, *items;
} Tree;

typedef struct {
    PDLayoutTerm terms[8];
    int count;
    double constant;
} Expression;

BOOL PDLayoutInUse;
// passes under way, and whether the frames that change are the solver's own
static int solving;
static BOOL applying;

#pragma mark the tree

static NSView *ThemeFrame(NSView *view)
{
    return [[[view window] _pdContentView] superview];
}

// a view that places its subviews itself: each of them is laid out on its own
static BOOL PlacesSubviews(NSView *view)
{
    return [view isKindOfClass:[NSTableView class]] || [view isKindOfClass:[NSTableRowView class]] ||
           [view isKindOfClass:[NSCollectionView class]] || [view isKindOfClass:[NSSplitView class]] ||
           [view isKindOfClass:[NSGridView class]] || view == ThemeFrame(view);
}

static BOOL IsWindowContent(NSView *view)
{
    return [view window] != nil && [[view window] _pdContentView] == view;
}

NSView *PDLayoutRoot(NSView *view)
{
    for (NSView *above; !IsWindowContent(view) && (above = [view superview]) != nil && !PlacesSubviews(above);)
        view = above;
    return view;
}

// the subviews that always fill what their superview has for them
static BOOL FillsSuperview(NSView *view)
{
    NSView *above = [view superview];

    return ([above isKindOfClass:[NSTabView class]] && [[(NSTabView *)above selectedTabViewItem] view] == view) ||
           ([above isKindOfClass:[NSBox class]] && [(NSBox *)above contentView] == view) ||
           ([above isKindOfClass:[NSScrollView class]] && [(NSScrollView *)above contentView] == view);
}

// a frame in the superview, from its top left corner. What a clip view has scrolled does not count
static void Measure(NSRect frame, NSView *in, double place[4])
{
    NSRect bounds = [in bounds];

    if ([in isKindOfClass:[NSClipView class]])
        bounds.origin = NSZeroPoint;
    place[X] = NSMinX(frame) - NSMinX(bounds);
    place[Y] = [in isFlipped] ? NSMinY(frame) - NSMinY(bounds) : NSMaxY(bounds) - NSMaxY(frame);
    place[W] = NSWidth(frame);
    place[H] = NSHeight(frame);
}

static NSSize NaturalSize(NSView *view)
{
    NSSize size = [view isKindOfClass:[NSGridView class]] ? [view fittingSize] : [view intrinsicContentSize];

    // cells that take any size say so with a very large one
    return NSMakeSize(size.width < 9999 ? size.width : -1, size.height < 9999 ? size.height : -1);
}

static int Find(Tree *tree, id item)
{
    const void *at;

    return CFDictionaryGetValueIfPresent(tree->index, item, &at) ? (int)(intptr_t)at : -1;
}

// the node of a view or guide and of everything above it, -1 when it is not part of this tree
static int Involve(Tree *tree, id item)
{
    BOOL isView = [item isKindOfClass:[NSView class]];
    int at = item != nil ? Find(tree, item) : -1, parent = -1;

    if (at >= 0 || item == nil)
        return at;
    if (item != tree->root) {
        NSView *above = isView ? [(NSView *)item superview] : [(NSLayoutGuide *)item owningView];

        if (above == nil || (isView && PlacesSubviews(above)) || (parent = Involve(tree, above)) < 0)
            return -1;
    }
    if (tree->count == tree->room) {
        tree->room = tree->room * 2 + 32;
        if ((tree->nodes = realloc(tree->nodes, tree->room * sizeof(Node))) == NULL)
            abort();
    }

    Node *node = &tree->nodes[tree->count];

    *node = (Node){ .item = item, .parent = parent, .natural = { -1, -1 } };
    if (isView) {
        NSEdgeInsets insets = [item alignmentRectInsets];
        NSSize natural = NaturalSize(item);

        node->top = insets.top, node->left = insets.left, node->bottom = insets.bottom, node->right = insets.right;
        node->natural[0] = natural.width, node->natural[1] = natural.height;
        node->masked = parent >= 0 && ([item translatesAutoresizingMaskIntoConstraints] || FillsSuperview(item));
    } else
        node->masked = [item _pdIsFixed];
    if (parent >= 0)
        Measure([item frame], tree->nodes[parent].item, node->place);
    else
        node->place[W] = NSWidth([item bounds]), node->place[H] = NSHeight([item bounds]);
    node->first = PDLayoutSolverAddVariable(tree->solver);
    for (int i = 1; i < 4; i++)
        PDLayoutSolverAddVariable(tree->solver);
    CFDictionarySetValue(tree->index, item, (void *)(intptr_t)tree->count);
    [tree->items addObject:item];
    return tree->count++;
}

static void Collect(Tree *tree, NSView *view)
{
    NSArray *held = [view _pdConstraints:NO];

    for (NSLayoutConstraint *constraint in held) {
        if (![constraint isActive])
            continue;
        [tree->constraints addObject:constraint];
        [tree->holders addObject:view];
    }
    if (view != tree->root && ![view translatesAutoresizingMaskIntoConstraints])
        Involve(tree, view);
    if ([view isKindOfClass:[NSStackView class]]) {
        [tree->stacks addObject:view];
        Involve(tree, view);
        for (NSView *arranged in [(NSStackView *)view _visibleArranged]) {
            int at = Involve(tree, arranged);

            if (at >= 0)
                tree->nodes[at].masked = NO, tree->nodes[at].stacked = YES;
        }
    }
    if (!PlacesSubviews(view))
        for (NSView *subview in [view subviews])
            Collect(tree, subview);
}

static BOOL Open(Tree *tree, NSView *root)
{
    *tree = (Tree){ .root = root, .solver = PDLayoutSolverCreate() };
    tree->index = CFDictionaryCreateMutable(NULL, 0, NULL, NULL);
    tree->constraints = [NSMutableArray new];
    tree->holders = [NSMutableArray new];
    tree->stacks = [NSMutableArray new];
    tree->items = [NSMutableArray new];
    Collect(tree, root);
    return tree->count > 0 || [tree->constraints count] > 0;
}

static void Close(Tree *tree)
{
    PDLayoutSolverFree(tree->solver);
    CFRelease(tree->index);
    [tree->constraints release];
    [tree->holders release];
    [tree->stacks release];
    [tree->items release];
    free(tree->nodes);
}

#pragma mark the equations

static void Add(Expression *e, int variable, double factor)
{
    e->terms[e->count++] = (PDLayoutTerm){ variable, factor };
}

// where the text of a view sits, asked for only here as it measures the text. A guide has none
static double Baseline(const Node *node, BOOL last)
{
    if (![node->item isKindOfClass:[NSView class]])
        return 0;
    return last ? [node->item baselineOffsetFromBottom] : [node->item firstBaselineOffsetFromTop];
}

// factor * what the attribute measures, from the top left corner of the root
static void AddAttribute(Expression *e, const Node *node, NSLayoutAttribute attribute, double factor)
{
    int first = node->first;

    switch (attribute) {
    case NSLayoutAttributeLeft: case NSLayoutAttributeLeading:
        Add(e, first + X, factor), e->constant += factor * node->left; break;
    case NSLayoutAttributeRight: case NSLayoutAttributeTrailing:
        Add(e, first + X, factor), Add(e, first + W, factor), e->constant -= factor * node->right; break;
    case NSLayoutAttributeTop:
        Add(e, first + Y, factor), e->constant += factor * node->top; break;
    case NSLayoutAttributeBottom:
        Add(e, first + Y, factor), Add(e, first + H, factor), e->constant -= factor * node->bottom; break;
    case NSLayoutAttributeWidth:
        Add(e, first + W, factor), e->constant -= factor * (node->left + node->right); break;
    case NSLayoutAttributeHeight:
        Add(e, first + H, factor), e->constant -= factor * (node->top + node->bottom); break;
    case NSLayoutAttributeCenterX:
        Add(e, first + X, factor), Add(e, first + W, factor / 2), e->constant += factor * (node->left - node->right) / 2; break;
    case NSLayoutAttributeCenterY:
        Add(e, first + Y, factor), Add(e, first + H, factor / 2), e->constant += factor * (node->top - node->bottom) / 2; break;
    case NSLayoutAttributeFirstBaseline:
        Add(e, first + Y, factor), e->constant += factor * (node->top + Baseline(node, NO)); break;
    case NSLayoutAttributeLastBaseline:
        Add(e, first + Y, factor), Add(e, first + H, factor), e->constant -= factor * (node->bottom + Baseline(node, YES)); break;
    default: break;
    }
}

static BOOL Require(Tree *tree, const Expression *e, PDLayoutRelation relation, float priority)
{
    return PDLayoutSolverAdd(tree->solver, e->terms, e->count, e->constant, relation, priority);
}

static void Relate(Tree *tree, int variable, PDLayoutRelation relation, double value, float priority)
{
    Expression e = { .constant = -value };

    Add(&e, variable, 1);
    Require(tree, &e, relation, priority);
}

// one attribute of a node against another's
static void Tie(Tree *tree, int one, NSLayoutAttribute attribute, PDLayoutRelation relation, int other, NSLayoutAttribute to, double constant, float priority)
{
    Expression e = { .constant = -constant };

    AddAttribute(&e, &tree->nodes[one], attribute, 1);
    AddAttribute(&e, &tree->nodes[other], to, -1);
    Require(tree, &e, relation, priority);
}

static void AddConstraint(Tree *tree, NSLayoutConstraint *constraint, NSView *holder)
{
    int first = Involve(tree, [constraint firstItem]), second = Involve(tree, [constraint secondItem]);
    NSLayoutAttribute a = [constraint firstAttribute], b = [constraint secondAttribute];
    double multiplier = [constraint multiplier];
    Expression e = { .constant = -[constraint constant] };

    // an item outside this tree, or one that is gone
    if (first < 0 || a == NSLayoutAttributeNotAnAttribute || (second < 0 && (b != NSLayoutAttributeNotAnAttribute || [constraint secondItem] != nil)))
        return;
    AddAttribute(&e, &tree->nodes[first], a, 1);
    if (second >= 0 && b != NSLayoutAttributeNotAnAttribute) {
        AddAttribute(&e, &tree->nodes[second], b, -multiplier);
        // positions are multiplied from the corner of the view that holds the constraint
        if (multiplier != 1 && b != NSLayoutAttributeWidth && b != NSLayoutAttributeHeight) {
            int origin = Find(tree, holder);

            if (origin >= 0)
                Add(&e, tree->nodes[origin].first + (PDLayoutAttributeIsHorizontal(b) ? X : Y), multiplier - 1);
        }
    }
    if (!Require(tree, &e, (PDLayoutRelation)[constraint relation], [constraint priority]) && getenv("PD_LAYOUT_TRACE") != NULL)
        NSLog(@"left out, others contradict it: %@", constraint);
}

// how a view shares in its superview's change of size: what is flexible takes equal parts
static void AddMask(Tree *tree, Node *node)
{
    const Node *parent = &tree->nodes[node->parent];
    BOOL isView = [node->item isKindOfClass:[NSView class]];
    NSUInteger mask = isView && !FillsSuperview(node->item) ? [node->item autoresizingMask] : NSViewWidthSizable | NSViewHeightSizable;
    BOOL flipped = [parent->item isFlipped];

    for (int axis = X; axis <= Y; axis++) {
        BOOL low = (mask & (axis == X ? NSViewMinXMargin : NSViewMinYMargin)) != 0, high = (mask & (axis == X ? NSViewMaxXMargin : NSViewMaxYMargin)) != 0;
        BOOL size = (mask & (axis == X ? NSViewWidthSizable : NSViewHeightSizable)) != 0;
        BOOL upward = axis == Y && !flipped, near = upward ? high : low, far = upward ? low : high;
        int parts = near + size + far;
        // with nothing flexible a view stays at the origin, which is the bottom of a view that is not flipped
        double nearShare = parts ? near / (double)parts : upward, sizeShare = parts ? size / (double)parts : 0;
        double was = parent->place[axis + 2];
        Expression e = { .constant = nearShare * was - node->place[axis] };

        Add(&e, node->first + axis, 1);
        Add(&e, parent->first + axis, -1);
        Add(&e, parent->first + axis + 2, -nearShare);
        Require(tree, &e, PDLayoutEqual, PlacePriority);
        e = (Expression){ .constant = sizeShare * was - node->place[axis + 2] };
        Add(&e, node->first + axis + 2, 1);
        Add(&e, parent->first + axis + 2, -sizeShare);
        Require(tree, &e, PDLayoutEqual, PlacePriority);
    }
}

static void AddNaturalSize(Tree *tree, const Node *node)
{
    for (int axis = 0; axis < 2; axis++) {
        double insets = axis ? node->top + node->bottom : node->left + node->right;

        if (node->natural[axis] < 0)
            continue;
        Relate(tree, node->first + W + axis, PDLayoutGreaterOrEqual, node->natural[axis] + insets,
               fmin([node->item contentCompressionResistancePriorityForOrientation:axis], PlacePriority));
        Relate(tree, node->first + W + axis, PDLayoutLessOrEqual, node->natural[axis] + insets,
               fmin([node->item contentHuggingPriorityForOrientation:axis], PlacePriority));
    }
}

// a stack view's arranged subviews one after the other, inside its edge insets
static void AddStack(Tree *tree, NSStackView *stack)
{
    BOOL vertical = [stack orientation] == NSUserInterfaceLayoutOrientationVertical;
    NSLayoutAttribute near = vertical ? NSLayoutAttributeTop : NSLayoutAttributeLeading, far = vertical ? NSLayoutAttributeBottom : NSLayoutAttributeTrailing;
    NSLayoutAttribute start = vertical ? NSLayoutAttributeLeading : NSLayoutAttributeTop, end = vertical ? NSLayoutAttributeTrailing : NSLayoutAttributeBottom;
    NSEdgeInsets insets = [stack edgeInsets];
    double before = vertical ? insets.top : insets.left, after = vertical ? insets.bottom : insets.right;
    double above = vertical ? insets.left : insets.top, below = vertical ? insets.right : insets.bottom;
    float hugging = fmin([stack huggingPriorityForOrientation:vertical], PlacePriority), across = fmin([stack huggingPriorityForOrientation:!vertical], PlacePriority);
    float clipping = fmin([stack clippingResistancePriorityForOrientation:vertical], PlacePriority);
    NSStackViewDistribution distribution = [stack distribution];
    NSLayoutAttribute alignment = [stack alignment];
    int own = Find(tree, stack), previous = -1, one = -1, gap = -1, centres = -1;
    NSView *last = nil;

    for (NSView *view in [stack _visibleArranged]) {
        int at = Find(tree, view);
        NSStackViewGravity gravity = [stack _gravityOf:view];

        if (at < 0)
            continue;
        if (previous < 0)
            Tie(tree, at, near, distribution == NSStackViewDistributionGravityAreas && gravity != NSStackViewGravityLeading ? PDLayoutGreaterOrEqual : PDLayoutEqual, own, near, before, PlacePriority);
        else {
            double spacing = [stack _spacingAfter:last];
            BOOL loose = distribution == NSStackViewDistributionEqualSpacing || distribution == NSStackViewDistributionEqualCentering ||
                         (distribution == NSStackViewDistributionGravityAreas && gravity != [stack _gravityOf:last]);

            Tie(tree, at, near, loose ? PDLayoutGreaterOrEqual : PDLayoutEqual, previous, far, spacing, PlacePriority);
            if (distribution == NSStackViewDistributionEqualSpacing || distribution == NSStackViewDistributionEqualCentering) {
                BOOL centred = distribution == NSStackViewDistributionEqualCentering;
                NSLayoutAttribute middle = vertical ? NSLayoutAttributeCenterY : NSLayoutAttributeCenterX;
                Expression e = { .constant = 0 };
                int *common = centred ? &centres : &gap;

                if (*common < 0)
                    *common = PDLayoutSolverAddVariable(tree->solver);
                AddAttribute(&e, &tree->nodes[at], centred ? middle : near, 1);
                AddAttribute(&e, &tree->nodes[previous], centred ? middle : far, -1);
                Add(&e, *common, -1);
                Require(tree, &e, PDLayoutEqual, 260);
            }
            if (distribution == NSStackViewDistributionFillEqually)
                Tie(tree, at, vertical ? NSLayoutAttributeHeight : NSLayoutAttributeWidth, PDLayoutEqual, one, vertical ? NSLayoutAttributeHeight : NSLayoutAttributeWidth, 0, PlacePriority);
            if (distribution == NSStackViewDistributionFillProportionally && tree->nodes[one].natural[vertical] > 0 && tree->nodes[at].natural[vertical] > 0) {
                Expression e = { .constant = 0 };

                Add(&e, tree->nodes[at].first + W + vertical, 1);
                Add(&e, tree->nodes[one].first + W + vertical, -tree->nodes[at].natural[vertical] / tree->nodes[one].natural[vertical]);
                Require(tree, &e, PDLayoutEqual, 260);
            }
        }
        // across, never outside the insets
        Tie(tree, at, start, PDLayoutGreaterOrEqual, own, start, above, PlacePriority);
        Tie(tree, at, end, PDLayoutLessOrEqual, own, end, -below, PlacePriority);
        if (alignment == NSLayoutAttributeWidth || alignment == NSLayoutAttributeHeight) {
            Tie(tree, at, start, PDLayoutEqual, own, start, above, PlacePriority);
            Tie(tree, at, end, PDLayoutEqual, own, end, -below, PlacePriority);
        } else if (alignment == NSLayoutAttributeFirstBaseline || alignment == NSLayoutAttributeLastBaseline) {
            if (one >= 0)
                Tie(tree, at, alignment, PDLayoutEqual, one, alignment, 0, PlacePriority);
            Tie(tree, at, start, PDLayoutEqual, own, start, above, 240);
        } else {
            BOOL atEnd = alignment == NSLayoutAttributeRight || alignment == NSLayoutAttributeTrailing || alignment == NSLayoutAttributeBottom;
            BOOL atStart = alignment == NSLayoutAttributeLeft || alignment == NSLayoutAttributeLeading || alignment == NSLayoutAttributeTop;
            NSLayoutAttribute centre = vertical ? NSLayoutAttributeCenterX : NSLayoutAttributeCenterY;

            if (atStart)
                Tie(tree, at, start, PDLayoutEqual, own, start, above, PlacePriority);
            else if (atEnd)
                Tie(tree, at, end, PDLayoutEqual, own, end, -below, PlacePriority);
            else
                Tie(tree, at, centre, PDLayoutEqual, own, centre, (above - below) / 2, PlacePriority);
        }
        Tie(tree, at, end, PDLayoutGreaterOrEqual, own, end, -below, across);
        // the middle area is centred when there is room
        if (distribution == NSStackViewDistributionGravityAreas && gravity == NSStackViewGravityCenter && [[stack viewsInGravity:gravity] count] == 1)
            Tie(tree, at, vertical ? NSLayoutAttributeCenterY : NSLayoutAttributeCenterX, PDLayoutEqual, own, vertical ? NSLayoutAttributeCenterY : NSLayoutAttributeCenterX, 0, 240);
        if (one < 0)
            one = at;
        previous = at;
        last = view;
    }
    if (previous < 0)
        return;
    Tie(tree, previous, far, PDLayoutLessOrEqual, own, far, -after, clipping);
    if (distribution != NSStackViewDistributionGravityAreas || [stack _gravityOf:last] == NSStackViewGravityTrailing)
        Tie(tree, previous, far, PDLayoutEqual, own, far, -after, clipping);
    else
        Tie(tree, previous, far, PDLayoutGreaterOrEqual, own, far, -after, hugging);
}

// a required size that is a number of its own
static BOOL IsPlainSize(NSLayoutConstraint *constraint)
{
    NSLayoutAttribute attribute = [constraint firstAttribute];

    return [constraint priority] >= 1000 && [constraint constant] >= 0 && [constraint secondItem] == nil &&
           [constraint secondAttribute] == NSLayoutAttributeNotAnAttribute && (attribute == NSLayoutAttributeWidth || attribute == NSLayoutAttributeHeight);
}

// everything but the size of the root. The solver replaces a variable everywhere once it learns what it is, so the
// sizes come before the constraints that make chains of them
static void AddAll(Tree *tree)
{
    NSUInteger i = 0;

    Involve(tree, tree->root);
    for (NSLayoutConstraint *constraint in tree->constraints)
        Involve(tree, [constraint firstItem]), Involve(tree, [constraint secondItem]);
    Relate(tree, tree->nodes[Find(tree, tree->root)].first + X, PDLayoutEqual, 0, 1000);
    Relate(tree, tree->nodes[Find(tree, tree->root)].first + Y, PDLayoutEqual, 0, 1000);
    for (NSLayoutConstraint *constraint in tree->constraints)
        if (IsPlainSize(constraint))
            AddConstraint(tree, constraint, nil);
    for (int n = 0; n < tree->count; n++) {
        Node *node = &tree->nodes[n];

        if (!(node->masked && !node->stacked) && [node->item isKindOfClass:[NSView class]])
            AddNaturalSize(tree, node);
        Relate(tree, node->first + W, PDLayoutGreaterOrEqual, 0, 1000);
        Relate(tree, node->first + H, PDLayoutGreaterOrEqual, 0, 1000);
    }
    for (NSLayoutConstraint *constraint in tree->constraints) {
        NSView *holder = [tree->holders objectAtIndex:i++];

        if (!IsPlainSize(constraint))
            AddConstraint(tree, constraint, holder);
    }
    for (int n = 0; n < tree->count; n++)
        if (tree->nodes[n].masked && !tree->nodes[n].stacked)
            AddMask(tree, &tree->nodes[n]);
    for (NSStackView *stack in tree->stacks)
        AddStack(tree, stack);
}

// what nothing else decides stays as it is
static void AddStays(Tree *tree)
{
    for (int n = 0; n < tree->count; n++) {
        const Node *node = &tree->nodes[n];

        if (node->parent < 0 || (node->masked && !node->stacked))
            continue;
        for (int i = X; i <= H; i++) {
            Expression e = { .constant = -node->place[i] };

            if (PDLayoutSolverIsSettled(tree->solver, node->first + i))
                continue;
            Add(&e, node->first + i, 1);
            if (i < W)
                Add(&e, tree->nodes[node->parent].first + i, -1);
            Require(tree, &e, PDLayoutEqual, StayPriority);
        }
    }
}

static double Value(Tree *tree, const Node *node, int which)
{
    return PDLayoutSolverValue(tree->solver, node->first + which);
}

#pragma mark layout

// wrapped text is as high as its width makes it. YES when a height differs from the one that was used
static BOOL WrapText(Tree *tree, NSMutableDictionary *heights)
{
    BOOL changed = NO;

    for (int n = 0; n < tree->count; n++) {
        const Node *node = &tree->nodes[n];
        NSCell *cell;
        NSValue *key;
        double height;

        if (![node->item isKindOfClass:[NSTextField class]] || (node->masked && !node->stacked) || node->natural[1] < 0)
            continue;
        if (![cell = [node->item cell] wraps] || [node->item preferredMaxLayoutWidth] > 0)
            continue;
        key = [NSValue valueWithNonretainedObject:node->item];
        height = ceil([cell cellSizeForBounds:NSMakeRect(0, 0, ceil(Value(tree, node, W)), 1e6)].height);
        if (fabs(height - ([heights objectForKey:key] ? [[heights objectForKey:key] doubleValue] : node->natural[1])) < 0.5)
            continue;
        [heights setObject:[NSNumber numberWithDouble:height] forKey:key];
        changed = YES;
    }
    return changed;
}

static BOOL Solve(Tree *tree, NSView *root, void (^size)(Tree *tree, const Node *root))
{
    NSMutableDictionary *heights = [NSMutableDictionary dictionary];

    if (!Open(tree, root)) {
        Close(tree);
        return NO;
    }
    for (int pass = 0;; pass++) {
        for (int n = 0; n < tree->count; n++) {
            NSNumber *height = [heights objectForKey:[NSValue valueWithNonretainedObject:tree->nodes[n].item]];

            if (height != nil)
                tree->nodes[n].natural[1] = [height doubleValue];
        }
        AddAll(tree);
        size(tree, &tree->nodes[Find(tree, root)]);
        AddStays(tree);
        PDLayoutSolverSolve(tree->solver);
        if (pass == 3 || !WrapText(tree, heights))
            return YES;
        Close(tree);
        Open(tree, root);
    }
}

static void Apply(Tree *tree)
{
    for (int n = 0; n < tree->count; n++) {
        Node *node = &tree->nodes[n];
        const Node *parent;
        double x = Value(tree, node, X), y = Value(tree, node, Y), right = x + Value(tree, node, W), bottom = y + Value(tree, node, H);
        double place[4];
        BOOL moved = NO;
        NSRect frame, bounds;

        if (node->parent < 0)
            continue;
        parent = &tree->nodes[node->parent];
        // edges fall on whole points, neighbours on the same one
        place[X] = round(x) - round(Value(tree, parent, X)), place[Y] = round(y) - round(Value(tree, parent, Y));
        place[W] = round(right) - round(x), place[H] = round(bottom) - round(y);
        Measure([node->item frame], parent->item, node->place);
        for (int i = X; i <= H; i++)
            moved = moved || fabs(place[i] - node->place[i]) > (node->masked ? 1 : 0.01);
        if (!moved || (node->masked && ![node->item isKindOfClass:[NSView class]]))
            continue;
        bounds = [parent->item bounds];
        if ([parent->item isKindOfClass:[NSClipView class]])
            bounds.origin = NSZeroPoint;
        frame.origin.x = NSMinX(bounds) + place[X];
        frame.origin.y = [parent->item isFlipped] ? NSMinY(bounds) + place[Y] : NSMaxY(bounds) - place[Y] - place[H];
        frame.size = NSMakeSize(place[W], place[H]);
        if ([node->item isKindOfClass:[NSView class]]) {
            [node->item setFrame:frame];
            [node->item setNeedsDisplay:YES];
        } else
            [node->item _pdSetFrame:frame];
    }
}

// the window takes the size its content needs, its top left corner stays
static void ResizeWindow(NSView *content, double width, double height)
{
    NSWindow *window = [content window];
    NSRect frame = [window frame];
    double wider = ceil(width - 0.01) - NSWidth([content bounds]), higher = ceil(height - 0.01) - NSHeight([content bounds]);

    if (fabs(wider) < 0.5 && fabs(higher) < 0.5)
        return;
    frame.size.width += wider;
    frame.size.height += higher;
    frame.origin.y -= higher;
    [window setFrame:frame display:NO];
}

static void LayOut(NSView *root)
{
    Tree tree;
    BOOL window = IsWindowContent(root);
    NSArray *subviews = [root subviews];
    // a stack view that is all a window holds gives the window its size
    BOOL filled = window && [subviews count] == 1 && [[subviews objectAtIndex:0] isKindOfClass:[NSStackView class]] &&
                  [[subviews objectAtIndex:0] translatesAutoresizingMaskIntoConstraints];
    BOOL found = Solve(&tree, root, ^(Tree *tree, const Node *node) {
        NSSize least = window ? [[root window] contentMinSize] : NSZeroSize, most = window ? [[root window] contentMaxSize] : NSZeroSize;

        if (filled) {
            int stack = Find(tree, [subviews objectAtIndex:0]), own = Find(tree, root);

            for (NSLayoutAttribute edge = NSLayoutAttributeLeft; edge <= NSLayoutAttributeBottom; edge++)
                Tie(tree, stack, edge, PDLayoutEqual, own, edge, 0, 1000);
        }
        if (window) {
            Relate(tree, node->first + W, PDLayoutGreaterOrEqual, least.width, PlacePriority);
            Relate(tree, node->first + H, PDLayoutGreaterOrEqual, least.height, PlacePriority);
            if (most.width > 0)
                Relate(tree, node->first + W, PDLayoutLessOrEqual, most.width, PlacePriority);
            if (most.height > 0)
                Relate(tree, node->first + H, PDLayoutLessOrEqual, most.height, PlacePriority);
        }
        Relate(tree, node->first + W, PDLayoutEqual, filled ? 0 : node->place[W], filled ? FittingSizePriority : window ? WindowSizePriority : PlacePriority);
        Relate(tree, node->first + H, PDLayoutEqual, filled ? 0 : node->place[H], filled ? FittingSizePriority : window ? WindowSizePriority : PlacePriority);
    });

    if (getenv("PD_LAYOUT_TRACE") != NULL)
        NSLog(@"laid out %@ %p: %d items, %lu constraints", [root class], root, tree.count, (unsigned long)(found ? [tree.constraints count] : 0));
    if (!found)
        return;
    applying = YES;
    @try {
        if (window)
            ResizeWindow(root, Value(&tree, &tree.nodes[Find(&tree, root)], W), Value(&tree, &tree.nodes[Find(&tree, root)], H));
        Apply(&tree);
    } @finally {
        applying = NO;
        Close(&tree);
    }
}

BOOL PDLayoutFit(NSView *view, CGFloat width, NSSize *fitting)
{
    Tree tree;

    if (!PDLayoutInUse || !Solve(&tree, view, ^(Tree *tree, const Node *node) {
        Relate(tree, node->first + W, PDLayoutEqual, MAX(width, 0), width >= 0 ? PlacePriority : FittingSizePriority);
        Relate(tree, node->first + H, PDLayoutEqual, 0, FittingSizePriority);
    }))
        return NO;
    const Node *node = &tree.nodes[Find(&tree, view)];
    *fitting = NSMakeSize(ceil(Value(&tree, node, W) - 0.01), ceil(Value(&tree, node, H) - 0.01));
    Close(&tree);
    return YES;
}

static BOOL IsIn(id item, NSView *view)
{
    if ([item isKindOfClass:[NSLayoutGuide class]])
        item = [(NSLayoutGuide *)item owningView];
    return [item isKindOfClass:[NSView class]] && [(NSView *)item isDescendantOf:view];
}

void PDLayoutForget(NSView *view)
{
    if (!PDLayoutInUse)
        return;
    for (NSView *above = [view superview]; above != nil; above = [above superview])
        for (NSLayoutConstraint *constraint in [above constraints])
            if (IsIn([constraint firstItem], view) || IsIn([constraint secondItem], view))
                [above removeConstraint:constraint];
}

#pragma mark passes

enum {
    NeedsLayout = 1,
    NeedsSolving = 2,
    BelowNeedsLayout = 4,
    BelowNeedsSolving = 8,
    Scheduled = 16,
};

void PDLayoutMark(NSView *view, BOOL solve)
{
    unsigned below = BelowNeedsLayout | (solve ? BelowNeedsSolving : 0);

    view->_layoutState |= NeedsLayout | (solve ? NeedsSolving : 0);
    for (NSView *above = view; above != nil; above = [above superview])
        above->_layoutState |= below;
    if (!solving)
        [view _pdScheduleLayout];
}

BOOL PDLayoutIsMarked(NSView *view)
{
    return !solving && (view->_layoutState & NeedsSolving);
}

// a new size asks for layout, one the solver gave does not ask it again
void PDLayoutSizeChanged(NSView *view)
{
    PDLayoutMark(view, PDLayoutInUse && !applying);
}

static void Gather(NSView *view, NSMutableArray *found)
{
    unsigned state = view->_layoutState;

    view->_layoutState &= Scheduled;
    if (state & NeedsLayout)
        [found addObject:view];
    if (state & BelowNeedsLayout)
        for (NSView *subview in [view subviews])
            Gather(subview, found);
}

// views that place their subviews have roots of their own below them
static void AddInnerRoots(NSView *view, NSMutableArray *roots)
{
    if (!(view->_layoutState & BelowNeedsLayout))
        return;
    for (NSView *subview in [NSArray arrayWithArray:[view subviews]]) {
        if (PlacesSubviews(view))
            [roots addObject:subview];
        else
            AddInnerRoots(subview, roots);
    }
}

void PDLayoutPass(NSView *root)
{
    // what runs in a pass may take views out of the window, the root too
    [[root retain] autorelease];
    // a layout method that asks for another layout gets it, but not for ever
    for (int pass = 0; pass < 4 && (root->_layoutState & BelowNeedsLayout); pass++) {
        NSMutableArray *views = [NSMutableArray array], *inner = [NSMutableArray array];

        solving++;
        @try {
            [root updateConstraintsForSubtreeIfNeeded];
            if (PDLayoutInUse && (root->_layoutState & BelowNeedsSolving))
                LayOut(root);
            AddInnerRoots(root, inner);
            for (NSView *view in inner)
                PDLayoutPass(view);
            Gather(root, views);
            for (NSView *view in views)
                [view _pdSendLayout];
        } @finally {
            solving--;
        }
    }
}
