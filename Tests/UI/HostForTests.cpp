#include "Common.h"

#include <NanoTest/NanoTest.h>

#include <string>

// HostFor: a host that owns its root and sets itself up from HostOptions. No GPU
// needed for the setup; the background is checked by rendering when there is one.

using namespace nano;
using namespace eacp;
using namespace eacp::UI;

namespace
{
struct NamedRoot final : Component
{
    NamedRoot() = default;

    NamedRoot(std::string nameToUse, int countToUse)
        : name(std::move(nameToUse))
        , count(countToUse)
    {
    }

    std::string name;
    int count = 0;
};

struct FocusableRoot final : Component
{
    FocusableRoot() { setWantsKeyboardFocus(true); }
};

struct UpdatingHost final : HostFor<NamedRoot>
{
    UpdatingHost()
        : HostFor({.fontPointSize = 21.f}, "derived", 3)
    {
    }
};
} // namespace

auto tHostForOwnsItsRoot = test("HostFor/theRootIsAMemberSetAsTheHostsRoot") = []
{
    auto host = HostFor<NamedRoot> {};

    check(host.getRootComponent() == &host.root);
    check(host.root.getHost() == &host, "so the tree finds its host");
};

auto tHostForForwardsRootArguments =
    test("HostFor/argumentsAfterTheOptionsBuildTheRoot") = []
{
    auto host = HostFor<NamedRoot> {{}, "strips", 48};

    check(host.root.name == "strips");
    check(host.root.count == 48);
};

auto tHostForDefaultsAreTheHosts =
    test("HostFor/unsetOptionsLeaveTheHostsDefaults") = []
{
    auto plain = ComponentHost {};
    auto host = HostFor<FocusableRoot> {};

    check(isNear(host.getFont().pointSize, plain.getFont().pointSize));
    check(host.getFocusedComponent() == nullptr, "nothing focused unless asked");
};

auto tHostForSetsFontSize = test("HostFor/aFontPointSizeIsSetOnTheHost") = []
{
    auto host = HostFor<NamedRoot> {{.fontPointSize = 13.f}};

    check(isNear(host.getFont().pointSize, 13.f));
};

auto tHostForFocusesRoot = test("HostFor/focusRootGivesTheRootTheTreesFocus") = []
{
    auto host = HostFor<FocusableRoot> {{.focusRoot = true}};

    check(host.getFocusedComponent() == &host.root);
    check(host.root.hasKeyboardFocus());
};

auto tHostForDerives = test("HostFor/aDerivedHostPassesItsOptionsUp") = []
{
    auto host = UpdatingHost {};

    check(host.root.name == "derived");
    check(host.root.count == 3);
    check(isNear(host.getFont().pointSize, 21.f));
};

auto tHostForClearsToBackground =
    test("HostFor/theBackgroundIsWhatAFrameIsClearedTo") = []
{
    if (!hasDevice())
        return;

    auto host = HostFor<NamedRoot> {{.background = red}};
    host.setBounds({0.f, 0.f, 32.f, 32.f});
    host.resized();

    auto image = host.renderToImage(1.f);

    check(image.isValid());

    auto pixel = image.at(16, 16);

    check(isNear(pixel.r, 1.f) && isNear(pixel.g, 0.f) && isNear(pixel.b, 0.f));
};
