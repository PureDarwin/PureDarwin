// MediaAccessibility.c - caption appearance at its defaults: white text on black, no user overrides
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>

const CFStringRef kMACaptionAppearanceSettingsChangedNotification = CFSTR("MACaptionAppearanceSettingsChangedNotification");

typedef CFIndex MACaptionAppearanceDomain;
typedef CFIndex MACaptionAppearanceBehavior;
enum { kMACaptionAppearanceBehaviorUseValue = 0 };

static void use_default(MACaptionAppearanceBehavior *b)
{
    if (b)
        *b = kMACaptionAppearanceBehaviorUseValue;
}

CGColorRef MACaptionAppearanceCopyForegroundColor(MACaptionAppearanceDomain d, MACaptionAppearanceBehavior *b)
{
    use_default(b);
    return CGColorCreateSRGB(1, 1, 1, 1);
}

CGColorRef MACaptionAppearanceCopyBackgroundColor(MACaptionAppearanceDomain d, MACaptionAppearanceBehavior *b)
{
    use_default(b);
    return CGColorCreateSRGB(0, 0, 0, 1);
}

CGColorRef MACaptionAppearanceCopyWindowColor(MACaptionAppearanceDomain d, MACaptionAppearanceBehavior *b)
{
    use_default(b);
    return CGColorCreateSRGB(0, 0, 0, 1);
}

CGFloat MACaptionAppearanceGetForegroundOpacity(MACaptionAppearanceDomain d, MACaptionAppearanceBehavior *b)
{
    use_default(b);
    return 1;
}

CGFloat MACaptionAppearanceGetBackgroundOpacity(MACaptionAppearanceDomain d, MACaptionAppearanceBehavior *b)
{
    use_default(b);
    return 0.8;
}

CGFloat MACaptionAppearanceGetWindowOpacity(MACaptionAppearanceDomain d, MACaptionAppearanceBehavior *b)
{
    use_default(b);
    return 0;
}

CGFloat MACaptionAppearanceGetWindowRoundedCornerRadius(MACaptionAppearanceDomain d, MACaptionAppearanceBehavior *b)
{
    use_default(b);
    return 0;
}

CGFloat MACaptionAppearanceGetRelativeCharacterSize(MACaptionAppearanceDomain d, MACaptionAppearanceBehavior *b)
{
    use_default(b);
    return 1;
}

// kMACaptionAppearanceTextEdgeStyleNone
CFIndex MACaptionAppearanceGetTextEdgeStyle(MACaptionAppearanceDomain d, MACaptionAppearanceBehavior *b)
{
    use_default(b);
    return 1;
}

CTFontDescriptorRef MACaptionAppearanceCopyFontDescriptorForStyle(MACaptionAppearanceDomain d, MACaptionAppearanceBehavior *b,
    CFIndex style)
{
    use_default(b);
    // the Helvetica stand-in
    return CTFontDescriptorCreateWithNameAndSize(CFSTR("Helvetica"), 0);
}
