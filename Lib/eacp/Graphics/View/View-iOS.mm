
#import <UIKit/UIKit.h>
#include "View.h"
#include "FileDrop-iOS.h"
#include "../Graphics/GraphicsContextImpl.h"
#include "../Graphics/Keyboard-iOS.h"
#include "../Image/Image.h"

#include <eacp/Core/ObjC/Strings.h>
#include <eacp/Core/Threads/Async.h>

#include <map>

namespace
{
constexpr auto carriageReturnCharacter = "\r";
constexpr auto deleteCharacter = "\x7f";
} // namespace

@interface NativeView : UIView <UIKeyInput>
{
@public
    eacp::Graphics::View* cppView;

    // Root view only.
    std::map<UITouch*, int> touchIds;
    int nextTouchId;
}
@end

@implementation NativeView

+ (Class)layerClass
{
    return [CALayer class];
}

- (instancetype)initWithFrame:(CGRect)frame
{
    self = [super initWithFrame:frame];
    if (self)
    {
        self.multipleTouchEnabled = YES;
        self.userInteractionEnabled = YES;

        // Transparent, as on macOS, so a view over a GPUView doesn't paint black.
        self.opaque = NO;
        self.backgroundColor = UIColor.clearColor;
        self.layer.opaque = NO;

        nextTouchId = 1;
    }
    return self;
}

- (UIView*)hitTest:(CGPoint)point withEvent:(UIEvent*)event
{
    if (cppView->getProperties().ignoresMouseEvents)
        return nil;

    return [super hitTest:point withEvent:event];
}

- (void)drawLayer:(CALayer*)layer inContext:(CGContextRef)ctx
{
    auto nativeContext = eacp::Graphics::MacOSContext(ctx);
    cppView->paint(nativeContext);
}

- (void)layoutSubviews
{
    [super layoutSubviews];
    [self reportSafeArea];
    cppView->resizeStarted();
    cppView->resized();
    cppView->resizeFinished();
}

// The iOS side of AppKit's viewDidChangeBackingProperties. createNativeView
// seeds the scale from the main screen, which is the right guess for a view
// going into a window of ours and only a guess for one going into somebody
// else's (an EmbeddedView's host) or onto another display, so the screen the
// view has actually landed on gets the last word. It is read off the trait
// collection rather than through UIApplication or a scene, which an app
// extension cannot reach.
- (void)didMoveToWindow
{
    [super didMoveToWindow];

    if (self.window == nil)
        return;

    auto scale = self.traitCollection.displayScale;

    if (scale <= 0.0 || scale == self.contentScaleFactor)
        return;

    self.contentScaleFactor = scale;
    self.layer.contentsScale = scale;
    [self.layer setNeedsDisplay];

    // Anything the C++ side sized in device pixels (a CAMetalLayer's
    // drawableSize, a glyph atlas) does not follow by itself.
    cppView->resizeStarted();
    cppView->backingScaleChanged();
    cppView->resizeFinished();
}

- (void)safeAreaInsetsDidChange
{
    [super safeAreaInsetsDidChange];
    [self reportSafeArea];
}

- (void)reportSafeArea
{
    if (cppView->getParent() != nullptr)
        return;

    auto insets = self.safeAreaInsets;
    cppView->setSafeAreaInsets({.top = (float) insets.top,
                                .left = (float) insets.left,
                                .bottom = (float) insets.bottom,
                                .right = (float) insets.right});
}

- (void)setFrame:(CGRect)newFrame
{
    CGRect oldFrame = self.frame;
    [super setFrame:newFrame];

    if (!CGSizeEqualToSize(oldFrame.size, newFrame.size))
    {
        [self setNeedsDisplay];
        [self.layer setNeedsDisplay];
    }
}

- (NativeView*)rootView
{
    NativeView* root = self;
    UIView* current = self.superview;

    while (current != nil)
    {
        if ([current isKindOfClass:[NativeView class]])
            root = (NativeView*) current;

        current = current.superview;
    }

    return root;
}

- (void)dispatchTouches:(NSSet<UITouch*>*)touches
                  phase:(eacp::Graphics::TouchPhase)phase
{
    using eacp::Graphics::TouchPhase;

    auto root = [self rootView];

    for (UITouch* touch in touches)
    {
        auto event = eacp::Graphics::TouchEvent {};

        if (phase == TouchPhase::Began)
        {
            event.id = root->nextTouchId++;
            root->touchIds[touch] = event.id;
        }
        else
        {
            auto found = root->touchIds.find(touch);

            if (found == root->touchIds.end())
                continue;

            event.id = found->second;

            if (phase != TouchPhase::Moved)
                root->touchIds.erase(found);
        }

        auto position = [touch locationInView:root];
        event.pos = {(float) position.x, (float) position.y};
        event.phase = phase;
        event.pressure = (float) touch.force;
        event.radius = (float) touch.majorRadius;
        event.tapCount = (int) touch.tapCount;
        event.timestamp = touch.timestamp;

        root->cppView->dispatchTouchEvent(event);
    }
}

- (BOOL)canBecomeFirstResponder
{
    return YES;
}

// The software keyboard comes up only for a view that wants text input. Any
// other focused view gets an empty input view in its place, which keeps the
// keyboard down while a hardware keyboard still reaches the view.
- (UIView*)inputView
{
    static UIView* noSoftwareKeyboard = [[UIView alloc] initWithFrame:CGRectZero];

    if (cppView->getProperties().wantsTextInput)
        return nil;

    return noSoftwareKeyboard;
}

// The view takes keys, not edits a document UIKit can see, so the keyboard's
// own rewriting has nothing to work on and only gets in the way: autocorrect,
// capitals, smart quotes and dashes are off.
- (UITextAutocorrectionType)autocorrectionType
{
    return UITextAutocorrectionTypeNo;
}

- (UITextAutocapitalizationType)autocapitalizationType
{
    return UITextAutocapitalizationTypeNone;
}

- (UITextSpellCheckingType)spellCheckingType
{
    return UITextSpellCheckingTypeNo;
}

- (UITextSmartQuotesType)smartQuotesType
{
    return UITextSmartQuotesTypeNo;
}

- (UITextSmartDashesType)smartDashesType
{
    return UITextSmartDashesTypeNo;
}

- (UITextSmartInsertDeleteType)smartInsertDeleteType
{
    return UITextSmartInsertDeleteTypeNo;
}

// Always, so the keyboard's delete key stays live with nothing typed yet: what
// it deletes is the app's business.
- (BOOL)hasText
{
    return YES;
}

- (void)typeKey:(uint16_t)keyCode characters:(const std::string&)characters
{
    auto event = eacp::Graphics::KeyEvent {};
    event.characters = characters;
    event.charactersIgnoringModifiers = characters;
    event.keyCode = keyCode;
    event.timestamp = [NSProcessInfo processInfo].systemUptime;

    cppView->dispatchKeyEvent(event);

    event.type = eacp::Graphics::KeyEventType::Up;
    cppView->dispatchKeyEvent(event);
}

// The keyboard's return key types a newline; it arrives as the Return key,
// with the carriage return a hardware Return types.
- (void)insertText:(NSString*)text
{
    using namespace eacp::Graphics;

    if ([text isEqualToString:@"\n"])
    {
        [self typeKey:KeyCode::Return characters:carriageReturnCharacter];
        return;
    }

    [self typeKey:KeyCode::Unknown characters:eacp::Strings::toStdString(text)];
}

// With the character a hardware backspace types (DEL), as on macOS.
- (void)deleteBackward
{
    [self typeKey:eacp::Graphics::KeyCode::Delete characters:deleteCharacter];
}

// Hands each hardware key to the view and returns the presses no view kept,
// which go on to UIKit: a key passed on still types through insertText.
- (NSSet<UIPress*>*)dispatchPresses:(NSSet<UIPress*>*)presses
                               type:(eacp::Graphics::KeyEventType)type
{
    auto* unkept = [NSMutableSet<UIPress*> set];

    for (UIPress* press in presses)
    {
        if (press.key == nil)
        {
            [unkept addObject:press];
            continue;
        }

        auto event = eacp::Graphics::iosKeyEventFromPress(press, type);
        eacp::Graphics::iosKeyboardEvent(event);

        if (!cppView->dispatchKeyEvent(event))
            [unkept addObject:press];
    }

    return unkept;
}

- (void)pressesBegan:(NSSet<UIPress*>*)presses withEvent:(UIPressesEvent*)event
{
    auto* unkept = [self dispatchPresses:presses
                                    type:eacp::Graphics::KeyEventType::Down];

    if (unkept.count > 0)
        [super pressesBegan:unkept withEvent:event];
}

- (void)pressesEnded:(NSSet<UIPress*>*)presses withEvent:(UIPressesEvent*)event
{
    [self dispatchPresses:presses type:eacp::Graphics::KeyEventType::Up];
    [super pressesEnded:presses withEvent:event];
}

- (void)pressesCancelled:(NSSet<UIPress*>*)presses withEvent:(UIPressesEvent*)event
{
    [self dispatchPresses:presses type:eacp::Graphics::KeyEventType::Up];
    [super pressesCancelled:presses withEvent:event];
}

- (void)touchesBegan:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event
{
    [self dispatchTouches:touches phase:eacp::Graphics::TouchPhase::Began];
}

- (void)touchesMoved:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event
{
    [self dispatchTouches:touches phase:eacp::Graphics::TouchPhase::Moved];
}

- (void)touchesEnded:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event
{
    [self dispatchTouches:touches phase:eacp::Graphics::TouchPhase::Ended];
}

- (void)touchesCancelled:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event
{
    [self dispatchTouches:touches phase:eacp::Graphics::TouchPhase::Cancelled];
}

@end

namespace eacp::Graphics
{

NativeView* createNativeView(View* view)
{
    auto rect = CGRectMake(0.f, 0.f, 100.f, 100.f);
    auto newView = [[NativeView alloc] initWithFrame:rect];

    newView.contentScaleFactor = [UIScreen mainScreen].scale;
    newView.layer.contentsScale = [UIScreen mainScreen].scale;
    newView.layer.delegate = newView;

    newView->cppView = view;
    return newView;
}

struct View::Native
{
    Native(View& view) { nativeView = createNativeView(&view); }

    void repaint() { [nativeView.get().layer setNeedsDisplay]; }

    void setOpacity(float opacity) { nativeView.get().alpha = opacity; }

    // UIKit propagates this to the subtree, nested WKWebView included, the same
    // way AppKit does on macOS.
    void setVisible(bool visible) { nativeView.get().hidden = !visible; }

    Rect getBounds() const { return toRect([nativeView.get() frame]); }
    void setBounds(const Rect& bounds)
    {
        auto frame = toCGRect(bounds);
        [nativeView.get() setFrame:frame];
    }

    float backingScale() const
    {
        return (float) nativeView.get().contentScaleFactor;
    }

    void addSubview(View& view)
    {
        auto* childNativeView = (NativeView*) view.getHandle();
        [nativeView.get() addSubview:childNativeView];
    }

    void removeSubview(View& view)
    {
        auto* childNativeView = (NativeView*) view.getHandle();
        [childNativeView removeFromSuperview];
    }

    CALayer* getLayer() { return nativeView.get().layer; }

    Point getMousePosition() const
    {
        // On iOS, we don't have a persistent mouse position
        // Return the last known touch position or center of view
        return {0.f, 0.f};
    }

    // Reloads the input views first, so a focused view that changed
    // wantsTextInput raises or puts away the software keyboard.
    void focus()
    {
        [nativeView.get() reloadInputViews];
        [nativeView.get() becomeFirstResponder];
    }

    bool hasFocus() const { return [nativeView.get() isFirstResponder]; }

    void setAcceptsFileDrops(View& view, bool value)
    {
        if (value)
            fileDrops.getOrCreate(view, nativeView.get());
        else
            fileDrops.reset();
    }

    ObjC::Ptr<NativeView> nativeView;
    OwningPointer<IOSFileDropReceiver> fileDrops;
};

View::View()
    : impl(*this)
{
}

View::~View()
{
    for (auto* layer: layers)
        layer->detachFromLayer();

    removeFromParent();
    detachSubviews();
}

void* View::getHandle()
{
    return impl->nativeView.get();
}

void View::repaint()
{
    impl->repaint();
}

void View::setOpacity(float opacityToUse)
{
    opacity = opacityToUse;
    impl->setOpacity(opacityToUse);
}

void View::setVisible(bool shouldBeVisible)
{
    if (visible == shouldBeVisible)
        return;

    visible = shouldBeVisible;
    impl->setVisible(shouldBeVisible);
    notifyVisibilityChanged(shouldBeVisible);
}

Rect View::getBounds() const
{
    return impl->getBounds();
}

Image View::renderToImage(float scale)
{
    auto resolvedScale = scale > 0.0f ? scale : impl->backingScale();
    return renderLayerToImage(*this, getLocalBounds(), resolvedScale);
}

Threads::Async<Image> View::renderToImageAsync(float scale)
{
    auto resolvedScale = scale > 0.0f ? scale : impl->backingScale();
    return renderViewToImageAsync(*this, getLocalBounds(), resolvedScale);
}

Point View::getMousePosition() const
{
    return impl->getMousePosition();
}

// Stored and never shown: iOS draws no pointer for a touch. Kept rather than
// ignored so portable code can set a shape unconditionally, and so an iPad with
// a trackpad has one obvious place to grow a real implementation.
void View::setMouseCursor(const MouseCursor& cursor)
{
    currentCursor = cursor;
}

View& View::setAcceptsFileDrops(bool value)
{
    properties.acceptsFileDrops = value;
    impl->setAcceptsFileDrops(*this, value);
    return *this;
}

bool View::startFileDrag(const Vector<std::string>&, const FileDragOptions&)
{
    return false;
}

void View::focus()
{
    impl->focus();
}

bool View::hasFocus() const
{
    return impl->hasFocus();
}

void View::setBounds(const Rect& bounds)
{
    impl->setBounds(bounds);
}

void View::viewAdded(View& view)
{
    impl->addSubview(view);
}

void View::viewRemoved(View& view )
{
    impl->removeSubview(view);
}

void* View::getNativeLayer()
{
    return impl->getLayer();
}
} // namespace eacp::Graphics
