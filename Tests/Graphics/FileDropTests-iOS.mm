#import <UIKit/UIKit.h>

#include "Common.h"
#include "CommonApple.h"

#include <eacp/Core/ObjC/Strings.h>
#include <eacp/Core/Threads/EventLoop.h>
#include <eacp/Core/Utils/Files.h>
#include <eacp/Core/Utils/TemporaryFile.h>

// The UIKit half of OS file drops: a view that accepts them carries a
// UIDropInteraction, and its delegate hands the View the paths each item will
// be saved under, then the files themselves once the drop has copied them. The
// drag needs a finger; a stand-in session carrying real item providers is the
// closest a test gets, as a stand-in NSDraggingInfo is on macOS.

using namespace nano;
using namespace eacp::Graphics;

@interface EacpTestDropSession : NSObject
@property(nonatomic, retain) NSArray<UIDragItem*>* items;
@property(nonatomic) CGPoint location;
@end

@implementation EacpTestDropSession
- (void)dealloc
{
    [_items release];
    [super dealloc];
}

- (CGPoint)locationInView:(UIView*)view
{
    return self.location;
}
@end

namespace IOSFileDropTests
{
namespace
{
// Point alone is MacTypes' as well.
using DropPosition = eacp::Graphics::Point;

struct DropView final : View
{
    bool fileDragEnter(const eacp::Vector<std::string>& files,
                       DropPosition position) override
    {
        ++enters;
        lastFiles = files;
        lastPosition = position;
        return wants;
    }

    bool fileDragMove(const eacp::Vector<std::string>& files,
                      DropPosition position) override
    {
        ++moves;
        lastFiles = files;
        lastPosition = position;
        return wants;
    }

    void fileDragExit() override { ++exits; }

    void filesDropped(const eacp::Vector<std::string>& files,
                      DropPosition position) override
    {
        ++drops;
        dropped = files;
        lastPosition = position;
    }

    bool wants = true;
    int enters = 0;
    int moves = 0;
    int exits = 0;
    int drops = 0;
    eacp::Vector<std::string> lastFiles;
    eacp::Vector<std::string> dropped;
    DropPosition lastPosition;
};

UIDropInteraction* dropInteractionOf(View& view)
{
    for (id<UIInteraction> interaction in uiViewOf(view).interactions)
        if ([(NSObject*) interaction isKindOfClass:[UIDropInteraction class]])
            return (UIDropInteraction*) interaction;

    return nil;
}

UIDragItem* fileItem(NSString* name, NSString* type, const eacp::FilePath& source)
{
    auto* url = [NSURL fileURLWithPath:eacp::Strings::toNSString(source.str())];
    auto* provider = [[[NSItemProvider alloc] init] autorelease];
    provider.suggestedName = name;

    [provider
        registerFileRepresentationForTypeIdentifier:type
                                        fileOptions:0
                                         visibility:
                                             NSItemProviderRepresentationVisibilityAll
                                        loadHandler:^NSProgress*(
                                            void (^completion)(NSURL*, BOOL, NSError*)) {
                                          completion(url, NO, nil);
                                          return nil;
                                        }];

    return [[[UIDragItem alloc] initWithItemProvider:provider] autorelease];
}

UIDragItem* textItem()
{
    auto* provider =
        [[[NSItemProvider alloc] initWithObject:@"just some words"] autorelease];
    return [[[UIDragItem alloc] initWithItemProvider:provider] autorelease];
}

id<UIDropSession> sessionOf(NSArray<UIDragItem*>* items, CGPoint location)
{
    auto* session = [[[EacpTestDropSession alloc] init] autorelease];
    session.items = items;
    session.location = location;
    return (id<UIDropSession>) session;
}

id<UIDropInteractionDelegate> delegateOf(UIDropInteraction* interaction)
{
    return interaction.delegate;
}
} // namespace

auto tAcceptingAddsTheInteraction =
    test("FileDrop/acceptingFileDropsAddsADropInteraction") = []
{
    auto view = View {};

    check(dropInteractionOf(view) == nil);

    view.setAcceptsFileDrops();
    check(view.getProperties().acceptsFileDrops);
    check(dropInteractionOf(view) != nil);

    view.setAcceptsFileDrops();
    auto count = 0;

    for (id<UIInteraction> interaction in uiViewOf(view).interactions)
        if ([(NSObject*) interaction isKindOfClass:[UIDropInteraction class]])
            ++count;

    check(count == 1, "accepting twice added a second interaction");

    view.setAcceptsFileDrops(false);
    check(dropInteractionOf(view) == nil);
};

auto tHoverSeesTheFuturePaths =
    test("FileDrop/aHoveringDragSeesThePathsItWillBeSavedUnder") = []
{
    const auto source = eacp::TemporaryFile {".wav"};
    eacp::Files::writeFile(source.path(), std::string_view {"RIFF"});

    auto view = DropView {};
    view.setBounds({0.f, 0.f, 200.f, 100.f});
    view.setAcceptsFileDrops();

    auto* interaction = dropInteractionOf(view);
    auto delegate = delegateOf(interaction);
    auto* items = @[
        fileItem(@"Kick One", @"com.microsoft.waveform-audio", source.path()),
        textItem()
    ];
    auto session = sessionOf(items, CGPointMake(30, 40));

    check([delegate dropInteraction:interaction canHandleSession:session]);
    check(![delegate dropInteraction:interaction
                    canHandleSession:sessionOf(@[ textItem() ], CGPointZero)]);

    [delegate dropInteraction:interaction sessionDidEnter:session];

    check(view.enters == 1);
    check(view.lastFiles.size() == 1, "the text was offered as a file");
    check(eacp::FilePath {view.lastFiles[0]}.fileName() == "Kick One.wav");
    check(view.lastPosition.x == 30.f && view.lastPosition.y == 40.f);

    auto proposal = [delegate dropInteraction:interaction sessionDidUpdate:session];
    check(proposal.operation == UIDropOperationCopy);
    check(view.moves == 0, "the update that follows the enter read as a move");

    view.wants = false;
    proposal = [delegate dropInteraction:interaction sessionDidUpdate:session];
    check(proposal.operation == UIDropOperationForbidden);
    check(view.moves == 1);

    [delegate dropInteraction:interaction sessionDidExit:session];
    [delegate dropInteraction:interaction sessionDidEnd:session];
    check(view.exits == 1);
    check(view.drops == 0);
};

auto tDropDeliversTheFiles = test("FileDrop/aDropCopiesTheFilesAndDeliversThem") = []
{
    const auto source = eacp::TemporaryFile {".wav"};
    eacp::Files::writeFile(source.path(), std::string_view {"RIFF-data"});

    auto view = DropView {};
    view.setBounds({0.f, 0.f, 200.f, 100.f});
    view.setAcceptsFileDrops();

    auto* interaction = dropInteractionOf(view);
    auto delegate = delegateOf(interaction);
    auto* items = @[
        fileItem(@"Take", @"com.microsoft.waveform-audio", source.path()),
        fileItem(@"Take", @"com.microsoft.waveform-audio", source.path())
    ];
    auto session = sessionOf(items, CGPointMake(12, 34));

    [delegate dropInteraction:interaction sessionDidEnter:session];
    const auto hovered = view.lastFiles;

    [delegate dropInteraction:interaction performDrop:session];
    [delegate dropInteraction:interaction sessionDidEnd:session];

    eacp::Threads::runEventLoopUntil([&] { return view.drops > 0; },
                                     eacp::Time::MS {5000});

    check(view.drops == 1);
    check(view.exits == 0, "a drop was exited first");
    check(view.dropped == hovered, "the drop delivered other paths than it showed");
    check(view.dropped.size() == 2);

    if (view.dropped.size() == 2)
    {
        check(eacp::FilePath {view.dropped[1]}.fileName() == "Take 2.wav");
        check(eacp::Files::readFile(eacp::FilePath {view.dropped[0]}) == "RIFF-data");
    }

    check(view.lastPosition.x == 12.f && view.lastPosition.y == 34.f);
};
} // namespace IOSFileDropTests
