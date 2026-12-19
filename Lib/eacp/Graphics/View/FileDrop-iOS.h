#pragma once

#import <UIKit/UIKit.h>

#include <eacp/Core/ObjC/ObjC.h>

// How drops behave on iOS: Docs/Architecture.md, "Graphics".

@class EacpFileDropDelegate;

namespace eacp::Graphics
{
class View;

class IOSFileDropReceiver
{
public:
    IOSFileDropReceiver(View& view, UIView* nativeView);
    ~IOSFileDropReceiver();

    IOSFileDropReceiver(const IOSFileDropReceiver&) = delete;
    IOSFileDropReceiver& operator=(const IOSFileDropReceiver&) = delete;

private:
    ObjC::Ptr<UIView> target;
    ObjC::Ptr<EacpFileDropDelegate> delegate;
    ObjC::Ptr<UIDropInteraction> interaction;
};
} // namespace eacp::Graphics
