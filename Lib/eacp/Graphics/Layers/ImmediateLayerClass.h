#pragma once

#include <eacp/Core/ObjC/RuntimeClass.h>
#import <QuartzCore/QuartzCore.h>

namespace eacp::Graphics
{
id<CAAction> immediateActionForKey(id, SEL, NSString*);

// A CALayer subclass with implicit animations off.
template <typename LayerType>
Class makeImmediateLayerClass(const char* nameRoot)
{
    auto builder = new ObjC::RuntimeClass<LayerType>(nameRoot);
    builder->addMethod(@selector(actionForKey:), immediateActionForKey);
    builder->registerClass();
    return builder->get();
}
} // namespace eacp::Graphics
