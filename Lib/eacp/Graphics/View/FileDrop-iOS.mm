#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#include "FileDrop-iOS.h"
#include "FileDropNames.h"
#include "View.h"

#include <eacp/Core/ObjC/Strings.h>

#include <memory>

namespace eacp::Graphics
{
namespace
{
std::string fileDropString(NSString* string)
{
    return string != nil ? Strings::toStdString(string) : std::string {};
}

// A link or a text selection is data too, but not a file: without a name of
// its own only a picture or a recording is taken as one.
bool looksLikeAFile(NSItemProvider* provider, UTType* type)
{
    if (provider.suggestedName.length > 0)
        return true;

    return [type conformsToType:UTTypeImage]
           || [type conformsToType:UTTypeAudiovisualContent];
}

// The first type the item can be loaded as a file in, as registered: the
// richest representation comes first.
NSString* fileTypeOf(NSItemProvider* provider)
{
    for (NSString* identifier in provider.registeredTypeIdentifiers)
    {
        auto* type = [UTType typeWithIdentifier:identifier];

        if (type == nil || [type conformsToType:UTTypeURL])
            continue;

        const auto isFile =
            [type conformsToType:UTTypeData] || [type conformsToType:UTTypeDirectory];

        if (isFile && looksLikeAFile(provider, type))
            return identifier;
    }

    return nil;
}

// Which of the session's items are files, and the path each will have.
struct FileDropPlan
{
    Vector<int> items;
    Vector<std::string> types;
    Vector<std::string> paths;
};

FileDropPlan planFileDrop(id<UIDropSession> session, const std::string& directory)
{
    auto plan = FileDropPlan {};
    auto names = Vector<std::string> {};
    auto index = 0;

    for (UIDragItem* item in session.items)
    {
        auto* provider = item.itemProvider;

        if (auto* identifier = fileTypeOf(provider))
        {
            auto* type = [UTType typeWithIdentifier:identifier];
            auto name =
                fileDropFileName(fileDropString(provider.suggestedName),
                                 fileDropString(type.preferredFilenameExtension),
                                 names);

            plan.items.add(index);
            plan.types.add(fileDropString(identifier));
            plan.paths.add(directory + "/" + name);
            names.add(std::move(name));
        }

        ++index;
    }

    return plan;
}

std::string newDropDirectory()
{
    auto* base = [NSTemporaryDirectory() stringByAppendingPathComponent:@"eacp-file-drops"];
    return fileDropString(
        [base stringByAppendingPathComponent:[NSUUID UUID].UUIDString]);
}

// The files of one drop, filled in on the main thread as each copy finishes.
struct FileDropLoad
{
    Vector<std::string> paths;
    Vector<char> arrived;
    int remaining = 0;
    Point position;
};
} // namespace
} // namespace eacp::Graphics

// Point alone is MacTypes' as well, so eacp's is named in full.
using eacp::Graphics::FileDropLoad;
using eacp::Graphics::View;
using DropPoint = eacp::Graphics::Point;

@interface EacpFileDropDelegate : NSObject <UIDropInteractionDelegate>
{
@public
    // Cleared when the View goes, so a drop still loading lands nowhere.
    View* view;

    // Per drag, so the paths a target sees while it hovers are the paths the
    // drop delivers.
    std::string directory;

    bool inside;
    bool updatedSinceEnter;
    bool accepted;
}
@end

@implementation EacpFileDropDelegate

- (eacp::Vector<std::string>)pathsFor:(id<UIDropSession>)session
{
    return eacp::Graphics::planFileDrop(session, directory).paths;
}

- (DropPoint)positionOf:(id<UIDropSession>)session in:(UIDropInteraction*)interaction
{
    auto location = [session locationInView:interaction.view];
    return {(float) location.x, (float) location.y};
}

- (BOOL)dropInteraction:(UIDropInteraction*)interaction
       canHandleSession:(id<UIDropSession>)session
{
    return view != nullptr && !eacp::Graphics::planFileDrop(session, {}).items.empty();
}

- (void)dropInteraction:(UIDropInteraction*)interaction
        sessionDidEnter:(id<UIDropSession>)session
{
    if (view == nullptr)
        return;

    directory = eacp::Graphics::newDropDirectory();
    inside = true;
    updatedSinceEnter = false;
    accepted = view->fileDragEnter([self pathsFor:session],
                                   [self positionOf:session in:interaction]);
}

// UIKit sends an update straight after the enter, at the same place, which
// would read as a move that never happened.
- (UIDropProposal*)dropInteraction:(UIDropInteraction*)interaction
                  sessionDidUpdate:(id<UIDropSession>)session
{
    if (view != nullptr && inside && updatedSinceEnter)
        accepted = view->fileDragMove([self pathsFor:session],
                                      [self positionOf:session in:interaction]);

    updatedSinceEnter = true;

    const auto operation =
        view != nullptr && inside && accepted ? UIDropOperationCopy
                                              : UIDropOperationForbidden;

    return [[[UIDropProposal alloc] initWithDropOperation:operation] autorelease];
}

- (void)dropInteraction:(UIDropInteraction*)interaction
         sessionDidExit:(id<UIDropSession>)session
{
    [self leave];
}

- (void)dropInteraction:(UIDropInteraction*)interaction
         sessionDidEnd:(id<UIDropSession>)session
{
    [self leave];
}

- (void)leave
{
    if (!inside)
        return;

    inside = false;

    if (view != nullptr)
        view->fileDragExit();
}

- (void)dropInteraction:(UIDropInteraction*)interaction
            performDrop:(id<UIDropSession>)session
{
    inside = false;

    if (view == nullptr)
        return;

    const auto plan = eacp::Graphics::planFileDrop(session, directory);
    const auto count = plan.items.size();

    auto load = std::make_shared<FileDropLoad>();
    load->paths = plan.paths;
    load->arrived = eacp::Vector<char>(count);
    load->remaining = count;
    load->position = [self positionOf:session in:interaction];

    if (count == 0)
    {
        view->fileDragExit();
        return;
    }

    [[NSFileManager defaultManager]
              createDirectoryAtPath:eacp::Strings::toNSString(directory)
        withIntermediateDirectories:YES
                         attributes:nil
                              error:nil];

    auto* items = session.items;

    for (auto file = 0; file < count; ++file)
    {
        auto* provider = items[(NSUInteger) plan.items[file]].itemProvider;
        auto* type = eacp::Strings::toNSString(plan.types[file]);
        auto* destination =
            [NSURL fileURLWithPath:eacp::Strings::toNSString(plan.paths[file])];

        // The URL is the provider's and goes away when this handler returns,
        // so the copy happens here, off the main thread.
        [provider loadFileRepresentationForTypeIdentifier:type
                                        completionHandler:^(NSURL* url, NSError*) {
                                          const auto copied =
                                              url != nil &&
                                              [[NSFileManager defaultManager]
                                                  copyItemAtURL:url
                                                          toURL:destination
                                                          error:nil];

                                          dispatch_async(dispatch_get_main_queue(), ^{
                                            [self file:file arrived:copied in:load];
                                          });
                                        }];
    }
}

- (void)file:(int)file
     arrived:(bool)copied
          in:(std::shared_ptr<FileDropLoad>)load
{
    load->arrived[file] = copied ? 1 : 0;

    if (--load->remaining > 0 || view == nullptr)
        return;

    auto delivered = eacp::Vector<std::string> {};

    for (auto index = 0; index < load->paths.size(); ++index)
        if (load->arrived[index] != 0)
            delivered.add(load->paths[index]);

    if (delivered.empty())
        view->fileDragExit();
    else
        view->filesDropped(delivered, load->position);
}

@end

namespace eacp::Graphics
{
IOSFileDropReceiver::IOSFileDropReceiver(View& view, UIView* nativeView)
    : target(nativeView, ObjC::RetainMode {})
    , delegate([[EacpFileDropDelegate alloc] init])
{
    delegate.get()->view = &view;
    interaction = [[UIDropInteraction alloc] initWithDelegate:delegate.get()];
    [target.get() addInteraction:interaction.get()];
}

IOSFileDropReceiver::~IOSFileDropReceiver()
{
    delegate.get()->view = nullptr;
    [target.get() removeInteraction:interaction.get()];
}
} // namespace eacp::Graphics
