#pragma once

#import <UIKit/UIKit.h>

#include "EditMenu.h"

#include <eacp/Core/ObjC/ObjC.h>

#include <optional>

@class EacpEditMenuDelegate;

namespace eacp::Graphics
{
class View;

std::optional<EditAction> editActionFor(SEL action);

// The items are the ones the first responder's canPerformAction allows, and UIKit
// calls the responder's cut:, copy:, paste: or selectAll: for the one picked.
class IOSEditMenu
{
public:
    IOSEditMenu(View& view, UIView* nativeView);
    ~IOSEditMenu();

    IOSEditMenu(const IOSEditMenu&) = delete;
    IOSEditMenu& operator=(const IOSEditMenu&) = delete;

    void present();
    void dismiss();
    void reposition();

private:
    ObjC::Ptr<UIView> target;
    ObjC::Ptr<EacpEditMenuDelegate> delegate;
    ObjC::Ptr<NSObject> interaction;
};
} // namespace eacp::Graphics
