#include "SystemTextSize.h"

#include <eacp/Core/ObjC/ObjC.h>
#include <eacp/Core/Threads/ThreadUtils.h>

#import <UIKit/UIKit.h>

#include <cmath>
#include <utility>

namespace eacp::Graphics
{
namespace
{
UITraitCollection* currentTextSizeTraits()
{
    auto* category = UIApplication.sharedApplication.preferredContentSizeCategory;

    if (category == nil)
        category = UIContentSizeCategoryUnspecified;

    return [UITraitCollection traitCollectionWithTraitsFromCollections:@[
        [UITraitCollection traitCollectionWithPreferredContentSizeCategory:category],
        [UITraitCollection
            traitCollectionWithLegibilityWeight:UILegibilityWeightRegular]
    ]];
}

int cssWeightOf(UIFont* font)
{
    NSDictionary* traits =
        [font.fontDescriptor objectForKey:UIFontDescriptorTraitsAttribute];
    auto weight = [traits[UIFontWeightTrait] doubleValue];

    const std::pair<UIFontWeight, int> cssWeights[] = {
        {UIFontWeightUltraLight, 100},
        {UIFontWeightThin, 200},
        {UIFontWeightLight, 300},
        {UIFontWeightRegular, 400},
        {UIFontWeightMedium, 500},
        {UIFontWeightSemibold, 600},
        {UIFontWeightBold, 700},
        {UIFontWeightHeavy, 800},
        {UIFontWeightBlack, 900},
    };

    auto nearest = cssWeights[0];

    for (auto& candidate: cssWeights)
        if (std::abs(candidate.first - weight) < std::abs(nearest.first - weight))
            nearest = candidate;

    return nearest.second;
}
} // namespace

SystemTextFonts getSystemTextFonts()
{
    Threads::assertMainThread();

    auto* traits = currentTextSizeTraits();

    auto fontFor = [traits](UIFontTextStyle style) -> SystemTextFont
    {
        auto* font = [UIFont preferredFontForTextStyle:style
                         compatibleWithTraitCollection:traits];
        return {static_cast<float>(font.pointSize), cssWeightOf(font)};
    };

    return {.largeTitle = fontFor(UIFontTextStyleLargeTitle),
            .title1 = fontFor(UIFontTextStyleTitle1),
            .title2 = fontFor(UIFontTextStyleTitle2),
            .title3 = fontFor(UIFontTextStyleTitle3),
            .headline = fontFor(UIFontTextStyleHeadline),
            .body = fontFor(UIFontTextStyleBody),
            .callout = fontFor(UIFontTextStyleCallout),
            .subheadline = fontFor(UIFontTextStyleSubheadline),
            .footnote = fontFor(UIFontTextStyleFootnote),
            .caption1 = fontFor(UIFontTextStyleCaption1),
            .caption2 = fontFor(UIFontTextStyleCaption2)};
}

struct SystemTextSizeObserver::Native
{
    explicit Native(const ChangeCallback& onChangeToUse)
        : fonts(getSystemTextFonts())
        , onChange(onChangeToUse)
        , categoryChange(updateOn(UIContentSizeCategoryDidChangeNotification))
        , becomingActive(updateOn(UIApplicationDidBecomeActiveNotification))
    {
    }

    ~Native()
    {
        Threads::assertMainThread();

        auto* center = NSNotificationCenter.defaultCenter;
        [center removeObserver:categoryChange.get()];
        [center removeObserver:becomingActive.get()];
    }

    ObjC::Ptr<NSObject> updateOn(NSNotificationName name)
    {
        NSObject* token = [NSNotificationCenter.defaultCenter
            addObserverForName:name
                        object:nil
                         queue:nil
                    usingBlock:^(NSNotification*) {
                      update();
                    }];

        return ObjC::attachPtr(token);
    }

    void update()
    {
        auto current = getSystemTextFonts();

        if (std::exchange(fonts, current) != current)
            onChange(current);
    }

    SystemTextFonts fonts;
    ChangeCallback onChange;
    ObjC::Ptr<NSObject> categoryChange;
    ObjC::Ptr<NSObject> becomingActive;
};

SystemTextSizeObserver::SystemTextSizeObserver(const ChangeCallback& onChange)
    : impl(onChange)
{
}
} // namespace eacp::Graphics
