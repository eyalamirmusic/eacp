#pragma once

#import <UIKit/UIKit.h>

#include <eacp/Core/ObjC/ObjC.h>

// Files dragged onto a view on iOS and iPadOS, through a UIDropInteraction.
//
// A drag there carries item providers, not paths: the data is only handed over
// once the drop is performed, and asynchronously. So each item is given the
// path it will have before it exists - a fresh directory under the app's
// temporary directory per drag, and the item's suggested name with the
// extension of its type - and fileDragEnter and fileDragMove are called with
// those paths, which is what lets a FileDropTarget judge a drag by extension as
// it does on macOS. On the drop every item is copied to its path and
// filesDropped is called on the main thread once all of them have arrived, with
// the ones that did; one that fails is left out, and a drop where all of them
// failed is a fileDragExit instead. The files are the app's to move or delete,
// and the system clears the temporary directory between launches otherwise.
//
// A text selection or a link with no suggested name is not a file and is not
// offered; anything else with data or a folder is.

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
