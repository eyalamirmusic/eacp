#import <AppKit/AppKit.h>

#include "Common.h"
#include "CommonApple.h"

// The platform half of View::setVisible. ViewVisibilityTests.cpp covers the
// bookkeeping; what cannot be reached from there is whether AppKit was told.
//
// The second test is the one the feature rests on. Hiding a view is only worth
// anything to an embedded web view if AppKit carries it down to the nested
// native surface — that is what sends WKWebView viewDidHide, which is what
// takes its page out of the visible state and lets WebKit reclaim it. Nothing
// in portable code can see that happen, and if it did not, every portable test
// would still pass while the page stayed live and expensive.

using namespace nano;
using namespace eacp::Graphics;

auto tSetVisibleReachesAppKit = test("ViewVisibility/setVisibleReachesAppKit") = []
{
    auto view = View {};

    check(!nsViewOf(view).hidden);

    view.setVisible(false);
    check(nsViewOf(view).hidden);

    view.setVisible(true);
    check(!nsViewOf(view).hidden);
};

// A hidden ancestor hides the native view nested under it, without that view's
// own hidden flag ever being set. This is the propagation a WebView depends on.
auto tHiddenAncestorHidesNestedNativeView =
    test("ViewVisibility/hiddenAncestorHidesNestedNativeView") = []
{
    auto parent = View {};
    auto child = View {};

    parent.addSubview(child);

    check(!nsViewOf(child).isHiddenOrHasHiddenAncestor);

    parent.setVisible(false);

    check(nsViewOf(child).isHiddenOrHasHiddenAncestor);

    // The child was never hidden in its own right — only by where it sits.
    check(!nsViewOf(child).hidden);

    parent.setVisible(true);
    check(!nsViewOf(child).isHiddenOrHasHiddenAncestor);
};
