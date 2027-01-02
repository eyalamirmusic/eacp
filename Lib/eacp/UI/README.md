# UI

A component tier drawn on the GPU: a whole tree of `Component`s — widgets,
paths, text, images, layers — inside one `ComponentHost`, which is a single
`GPU::GPUView` and so one swapchain, one display link and one `Frame` a
refresh, whatever the tree holds. This file is the implementation side of it:
how a frame is built, and `GPUComponent`, which puts custom GPU rendering —
a `GPUView`'s `render(Frame&)` — inside that tree as an ordinary component.

## A host that owns its root

`ComponentHost` is a `GPU::GPUView`, so a tree can fill a window, be one
leaf of a native layout, or be embedded through `Graphics::EmbeddedView`. It
sizes its root to fill the view, inside the safe area (status bar, cutout,
gesture bar, on-screen keyboard) unless `setRespectsSafeArea(false)`; the
background colour fills the whole view either way, and events reach
components in their own coordinates.

`ComponentHost::setRootComponent` takes a component it does not own, so a
tree filling one view would otherwise need a struct of its own: a host subclass with
the root as a member, set up in its constructor. `UI::HostFor<Root>`
(`Host/HostFor.h`) is that struct. Its `root` is built from the constructor's
arguments after a `UI::HostOptions` — `background`, `fontPointSize`, each
left at the host's default when unset, and `focusRoot`, which hands the root
the tree's keyboard focus once it is in — and is the host's root from then
on. It is a view built from its arguments, so it is what
`Graphics::runWindowedApp` and `ViewWindow` take:

```cpp
return Graphics::runWindowedApp<UI::HostFor<MyRoot>>(
    windowOptions, UI::HostOptions {.fontPointSize = 13.f}, rootArgs...);
```

A host that does more — an `update()` for `setContinuous`, a `render()` that
times the frame — derives from `HostFor<Root>` and passes its options up.
`focusRoot` is the tree's focus only: the native view still has to be the
window's key view for a key to reach the tree, which is the window's to give
it or the caller's, by `focus()` once the window exists.

## Component

A `Component` is not a native view: a whole tree lives in one
`ComponentHost` and draws in one pass. Bounds are logical points relative to
the parent, and `paint()` gets a `Graphics` translated to the component's
origin and clipped to its bounds.

**Repainting.** A component's drawing is recorded once and replayed every
frame until `repaint()` marks it stale; nothing else makes `paint()` run.
Moving a component replays what it has; `setBounds` repaints on a resize.
Setting the host's font repaints the tree, and calls `hostFontChanged()` on each
component for one that keeps something measured in it.
`repaint()` called inside `paint()` marks the next frame but does not request
it, so a component with no other reason to redraw posts the call with
`Threads::callAsync`.

**Touch interception.** A touch press on a child of something that scrolls may
become a scroll. `interceptsTouch` is asked of each ancestor of the pressed
component, nearest first, on the press and on every move until the gesture is
settled; the first to answer true takes it, and the pressed component gets
`mouseCancel`. A true answer at the press, such as from a list still coasting,
makes the press one that stops it and moves no focus. `claimsTouchDrag` is
asked of the pressed component first on every move, and true keeps the gesture
where it is. A mouse press always stays with what it landed on.

## How a frame is built

`ComponentHost::render` is the whole of it, and the order of its steps is the
point, because every step has to be finished before the one that reads it
begins and nothing can begin while a pass is open.

1. **Paths.** Every `PathShape` whose geometry changed since the last frame is
   rasterized into the shared coverage atlas by one compute dispatch on the
   frame's own command buffer (`rasterizePaths`, a `GPUWidgets::CoverageBatch`
   kept across frames so a canvas whose paths all move allocates nothing). A
   walk that had to grow or compact the atlas is thrown away and run again, and
   every recording that named a uv in it is marked stale.
2. **Layers.** `renderLayers` walks the tree and renders every `Layer` whose
   content is stale into a pass of its own: an `onPaint` or `setContent` layer
   has its components recorded and played into its texture, an `onRender` layer
   is handed a pass the host opens, and a `GPUComponent`'s layer is filled by
   the component's whole `render()` through the redirected frame (below). The
   walk visits a component's children before the component's own layers, and
   siblings in tree order, so whatever a layer samples that sits below or
   before it in the tree is already this frame's. It also tracks where each
   component sits and what its ancestors' clips leave of it, exactly as the
   main pass will, which is how a `GPUComponent` the frame would not draw is
   not rendered either. A captured subtree starts again unclipped, being drawn
   into its layer rather than where it sits.
3. **Record.** `recordTree` re-runs `paint()` on every component that asked to
   be repainted, into its draw list. It comes after the layers on purpose: a
   component draws a layer as a quad of its texture, and a layer with no
   texture yet draws as nothing, so a tree recorded first would record nothing
   for a layer that was about to arrive and never look again. A `PathShape`
   whose path a `paint()` set is caught here
   (`rasterizePathsSetWhilePainting`): it tells the host rather than
   repainting its owner, the host rasterizes every such shape in a second
   dispatch of its own batch once the walk is over — with the atlas forbidden
   to move, since uvs have already been recorded — and the walk runs once more
   to record those components against their new masks. So a path set in
   `paint()` is drawn on the frame that set it, at the cost of a second paint
   of its component, and asks for no frame after it. A path set while a layer
   is being filled — its captured subtree or its `onPaint`, both in step 2 —
   is rasterized the same way but reaches the layer on the next frame, which
   is asked for; so does one the atlas could only hold by moving.
4. **One main pass.** The frame's own pass opens, cleared to the background,
   and the shape, mesh and image batchers begin on it.
5. **Replay.** `playComponent` walks the tree once more and plays every
   recording, in tree order, through the batchers and the glyph renderer, each
   layer a quad drawn by `LayerRenderer` under its ancestors' clip with its
   opacity and transform applied there. The batches are drained before the
   pass closes, so the last run of quads does not land on top of the last run
   of glyphs.

Everything before step 4 is passes and dispatches on one command buffer, ordered
by the queue, so nothing needs a fence. A tree that changed nothing records
nothing: a frame with no stale component and no stale layer is step 5 alone.
`paint()` runs only where `repaint()` was called, so an animation costs the
paint of the one component that moves; `getLastPaintedComponentCount()` is
that figure, zero for a settled tree. `paintDirtyComponents()` is step 3 on
its own, to warm a tree up before it is shown.

The coverage atlas grows to 4096 square and then compacts. A tree whose masks
do not fit at once loses the ones that arrive last: they draw as nothing,
`getLastDroppedPathCount()` counts them and `onPathsDropped` fires on the way
up and on the way back down. A dropped shape returns the next time the atlas
is rebuilt (a resize, a display change, or a later compaction). Shapes too
large for a mask draw as triangles instead (`getLastMeshedPathCount()`).

After a device loss the host makes its renderers, atlas, glyph and image
textures and every layer's texture again, repaints the tree, and tells each
`GPUComponent` through `onDeviceRestored`.

## Painting

`Graphics` (`Graphics/Graphics.h`) is the painter `Component::paint` gets. It
records into the component's `DrawList` in logical points of the component's
own space, touching no render pass, so a test can paint with no GPU and read
the list back; a component that moves replays its list without painting
again. State (colour, gradient, font, origin, clip) stacks through
`saveState`/`restoreState` or `ScopedState`; the only transform is
`translate`, the clip being a scissor rect.

Costs:

- Rects, rounded rects, borders, lines, shadows and paths are one
  distance-field primitive, so a run of them is one instanced draw; rounding,
  a shadow or a mask-backed `PathShape` costs what a square fill does. A large
  path is meshed and joins the mesh batch instead.
- `setGradient` resolves the gradient once, in the space in force at the call,
  so twenty fills from it cost one lookup. A gradient the ramps had no room
  for, or a degenerate one, falls back to the current colour.
- Faces share one glyph atlas, so mixed fonts and sizes are one draw. Text is
  queued apart from the fills and drawn after them: a caption over its own
  background is free, while a fill, image, mesh or layer landing on text
  queued before it costs a batch break. `paintOver` takes that break up front
  for a component that is an opaque object over other content.
- A run of `drawImage` from one image is one draw; a change of image costs a
  clip change. The `RoundedRect` overload cuts in the image batch itself, so a
  row of tiles under one box stays one draw.
- `ImageCache::get(image)` hashes the pixels, builds the mip levels and uploads
  them on the calling thread: about 2 ms for 1536x2048, up to twice that where a
  side is odd. Make a `PreparedImage` on the worker that decoded the picture and
  `get(prepared)` is left with the upload, 1.4 ms of it. Both find the same
  texture for the same content. Drop the `PreparedImage` afterwards: it holds the
  pixels and the levels.
- `drawLayer` is one quad of a texture rendered before the pass; its opacity
  is a uniform, so animating it re-renders nothing.

`ComponentHost::measureTextWithFaces` is `measureText` with the family and
metrics of each face the text is drawn in, for a line that has to hold a
fallback face's ascent and descent as well as the font's own
(`Lib/eacp/Text/README.md`, "Fallback faces").

Clips intersect with every clip in force and never widen. A rounded
`reduceClipRegion` cuts by the distance field and costs a clip change; at most
two rounded clips cut at once, a third narrowing to its rect only.
`reduceClipToShape` multiplies everything after it, text included, by a
mask-backed shape's coverage; two shaped clips can be in force, and a meshed
shape or a third one narrows to its bounds only, so content never escapes an
outer clip. A shape the atlas could not hold has no bounds and narrows
nothing: reduce to the region's rectangle first. `isClipEmpty` answers for
this painting's own clip; an ancestor's clip applies at replay, and a subtree
scrolled out of view is not painted at all.

## Layer

A `Layer` renders a run of drawing into a texture of its own and composites it
as one quad. Fading a layer fades the group: overlaps inside it stay as solid
as they were drawn. It is a member of the component that draws it:

```cpp
struct Group final : Component
{
    Group() : layer(*this)
    {
        layer.onPaint = [this](Graphics& g) { paintContent(g); };
    }

    void resized() override { layer.setBounds(getLocalBounds()); }
    void paint(Graphics& g) override { g.drawLayer(layer); }

    Layer layer;
};
```

It costs a texture the size of its bounds in device pixels, a pass each time it
is rendered again, and one draw where it is composited. Content that does not
change is rendered once; `setDirty` asks for it again. Setting the bounds or the
content marks it dirty; a change to what `onPaint` draws does not. Opacity and
transform are applied where it is composited, so animating them costs a frame
and no pass. Past 4096 device pixels a side (8192 for a `GPUComponent`) a layer
draws nothing and logs once.

Changing the opacity or transform of a layer that is outside the host both
before and after the change asks for no frame, so an animation scrolled out of
view keeps its ticks and draws nothing; the frame that brings the layer back
shows its current values. A layer inside a captured subtree is judged by where
the capturing layer lands. A frame is still asked for when the owner's
position does not say where the layer shows: it is drawn by another component
or in another layer's `onPaint`, it is not drawn by its owner's `paint()`, or
its `getTexture()` has been called. `ComponentHost::getFrameRequestCount()`
counts what the tree has asked for.

Layers render in the order they registered, so a layer that draws or samples
another must be constructed after it. A layer rendered again in a frame brings
the later layers of the same component with it.

What fills it is the first of these that is set:

- `onRender`: a pass of the caller's own, cleared to transparent (depth too,
  with `setDepth`), its viewport the content area. Pipelines drawn there match
  the texture (`getColorFormat()`, `hasDepth()`, `getSampleCount()`) and blend
  with `GPU::BlendMode::AlphaBlendOntoTransparent` when not opaque. A sample
  count above 1 is resolved into the texture as the pass ends;
  `GPU::Device::supportsSampleCount` says which counts work.
- `setContent`: a subtree of the owner drawn into the layer instead of the
  frame. It stays an ordinary part of the tree (laid out, hit-tested, its own
  layers rendered first) and is rendered again whenever it changes what the
  frame would have drawn. Its position in the owner, less the bounds' corner,
  is its position in the texture; ancestors between owner and content do not
  clip it.
- `onPaint`: drawn with the origin at the layer's top-left.

The texture lands one texel to one device pixel on whole pixels, wherever the
bounds fall, unless the transform rotates, scales or skews it. It is kept
across a shrink, so `getContentUV()` is the part the content occupies.

## Gestures

`Gestures/Gesture.h` and `Gestures/Gestures.h`: `TapGesture` (with the tap
count, or only a given count), `LongPressGesture`, `PanGesture` (translation,
delta, velocity, a pointer range), `PinchGesture` (scale, step, centre) and
`RotationGesture` (angle, step, centre). Each is a member of the component it
watches, registered in its constructor as a `PathShape` is, and reports through
one callback whose event carries a `GesturePhase`: `began`, `changed`, then
`ended` or `cancelled`. A tap is over when it is recognised and reports nothing
but the tap.

```cpp
struct Canvas : UI::Component
{
    Canvas()
    {
        pan.onPan = [this](const UI::PanEvent& e) { offset = offset + e.delta; };
        pinch.onPinch = [this](const UI::PinchEvent& e) { zoom *= e.scaleStep; };
        doubleTap.setTapsRequired(2);
        doubleTap.onTap = [this](const UI::TapEvent&) { zoom = 1.f; };
    }

    UI::PanGesture pan {*this};
    UI::PinchGesture pinch {*this};
    UI::TapGesture doubleTap {*this};
};
```

### One recogniser layer, fed from the tree's input

The recognisers are plain C++ over `GesturePointer`s — an id, a position, a
time and the platform's tap count — with no clock and nothing per platform:
the same code decides a pinch on an iPad, on Android, in a browser and under a
test. A `GestureArena`, one per `ComponentHost`, settles which of them a press
belongs to. The host feeds it from the events it already has: the mouse (and
the first finger, which is the tree's mouse) from `mouseDown`/`mouseDragged`/
`mouseUp`, every other finger from `touchBegan`/`touchMoved`/`touchEnded`,
time from the events' own timestamps and, while a long press waits with
nothing moving, from the host's animation clock — so a test steps it with
`advanceAnimations` as it steps an animation.

UIKit's recognisers were the alternative on iOS. They were left alone because
they would decide gestures there differently from everywhere else, would see
UIKit's touches rather than the component tree's, and could not be tested
headless; the platforms' own pinch and rotation are not the ones the system
draws anything with, so nothing is lost by measuring them here.

### Fingers

A host takes touches itself (`setHandlesTouchEvents`) once its tree holds a
gesture — when one is made in a component already in it, or a subtree holding
one joins it. Until then nothing changes: a finger reaches the host as the
mouse, as it reaches any view, and only the first finger does. Once it takes
them, the first finger down is still the tree's mouse, converted exactly as
`View` converts it (`fromTouch`, the tap count as the click count, the window's
focus on the press), and every other finger reaches the gestures alone.
Components have no multi-touch callbacks of their own; a component that wants
raw fingers is still a native `View` with `handlesTouchEvents`.

Touch reaches eacp on iOS, Android and the web; on a desktop a gesture sees
the mouse, so a one-pointer gesture works everywhere and pinch and rotation
need a touch screen there — except that a trackpad's pinch (macOS, and
Windows' precision touchpads), which arrives as `mouseMagnify`, is offered to
a `PinchGesture` on the component under the pointer or an ancestor of it once
that component's own `mouseMagnify` has turned it down, and stays with that
gesture until it ends. A trackpad's rotation reaches no eacp view yet.

### Sharing a press

- A pointer is offered to the gestures of the component it lands on and of
  every ancestor of it, nearest first.
- The first to be recognised wins the press. Every gesture that cannot run
  alongside it is cancelled for the rest of the press, and none is recognised
  while it runs. A pan, a pinch and a rotation on one component run together
  (`Gesture::runsAlongside`); gestures on different components never do. So a
  long press takes the press from a tap, and a pan on a card from a pan on the
  board under it.
- The pressed component's own handlers get everything until a gesture is
  recognised. If that happens while the press is down — a pan past the slop, a
  long press's time — the component is sent `mouseCancel` and nothing more. A
  tap is recognised on the release, after the component's `mouseUp`, and takes
  nothing: a button with a double-tap gesture above it still clicks.
- A gesture on an ancestor of the pressed component is not recognised while
  the pressed component claims the drag (`Component::claimsTouchDrag`), asked
  for the mouse as well as for fingers: a slider in a panned board keeps drags
  along it, and dragged across, the board pans and the slider is put back.
- Gestures are offered a move before the host decides on a scroll, so a pan
  inside a `ScrollPanel` takes the finger from it; one that should only take
  horizontal drags says so in `shouldBegin`. When the panel scrolls first, the
  gestures of everything inside it are cancelled.
- A gesture with `setTouchOnly(true)` is never offered the mouse.
- `shouldBegin` is asked at the moment of recognition with the gesture's own
  getters current; `setEnabled(false)` cancels a running gesture and ignores
  presses until it is enabled again.

### Times and thresholds

The slop is `touchSlop` (8 points) for a tap, the start of a pan
(`setMinimumDistance`), a long press's wander and a pinch's change of
distance; a rotation begins past 0.1 radians (`setMinimumAngle`) and a long
press after 0.5 s (`setMinimumDuration`). A pan's velocity is measured over
the last tenth of a second, so a finger that stopped before lifting flings
nothing. Time is the events' own: a platform that stamps its mouse events with
none — Windows today — gets no pan velocity from the mouse, and its long
presses run on the host's clock alone.

### Tests and the example

`Tests/UI/GestureTests.cpp` drives each recogniser by hand (`Gestures/`), the
arena with several at once (`GestureArena/`), and a host with mouse and touch
events (`GestureHost/`): taps and double taps, long-press timing, pan slop,
velocity and fingers coming and going, two-finger pinch and rotation, the
trackpad pinch, cancellation, components leaving mid-gesture, and the sharing
rules above against real widgets. `Apps/UI/Gestures` (`Gallery --demo
Gestures`) is a card on a board to pan, pinch, rotate, double-tap and
long-press, beside a slider that keeps its own drags.

## Drag and drop

`DragAndDrop/DragAndDrop.h` moves items between components of one tree. A
drag carries a `DragInfo`: a `type` both ends agree on and an `itemId` to look
the item up by, never a pointer to it, since a drop routinely destroys the
component the drag started from (`source` turns null when it goes). A
`DragAndDropContainer`, held by the ancestor of every source and target, runs
the drag: `startDragging` from a source's mouse handler, then `dragTo`, `drop`
or `cancelDrag` with the pointer in root coordinates. The image that follows
the pointer is the container's own front-most child and takes no input.

A `DragAndDropTarget` is a member of the component that takes drops. The
container finds one by walking from the front-most component under the pointer
up the tree, skipping components with no target and targets whose
`isInterestedIn` says no, so a column that refuses a file still lets the board
behind it take one. Taking a drop is separate from taking clicks. Enter and
exit are matched, and a drop exits its target before `itemDropped`, after the
drag image is gone.

`FileDropTarget` is a mixin for files dragged in from the OS. The host asks
each component on the path a click would take (visible, `hitTest` holding the
point, front-most sibling first, regardless of `setInterceptsMouseClicks`); the
deepest one interested wins, so a slot inside a panel that also takes files
gets the drop over the slot. A component that should let drops through
overrides `hitTest`. A dropped drag is not exited first. On iOS and iPadOS the
files arrive as data: while the drag hovers, the paths name where each item
will be saved in the app's temporary directory, and they exist once
`filesDropped` is called (`Graphics/View/FileDrop-iOS.h`).

## Widgets

`Widgets/` holds the stock controls: `Label`, `Button`, `Checkbox`,
`TextEditor`, `Slider`, `Knob`, `ScrollPanel`, `Viewport`, `ListBox`,
`ComboBox`, `PopupMenu`, `TabBar`, `TabbedComponent` and `MenuBarComponent`.

**Themes.** Every widget draws in its host's `Theme`
(`ComponentHost::setTheme`, read through `Component::getHostTheme`) under the
keys in `ThemeKeys.h`. A colour given to the widget itself (`setColour`,
`setAccentColour`) wins over the theme's. A key is declared once, `constexpr`,
beside the code that draws with it, so a misspelt name does not compile; names
are dotted by owner (`"comboBox.highlight"`). Reading a key falls back from the
theme to `defaultTheme()` and then to the value the caller passes, so a theme
holds only what it changes.

**Values.** `setValue`, `setChecked`, `setText`, `setSelectedIndex` and the
other setters are silent unless passed `notify = true`, so a value pushed in
from a model does not come back out as a change. `Slider` and `Knob` call
`onDragEnd` once for every `onDragStart`; a double-click back to the default
value is a pair of its own.

**Text editing.** `TextEditor` reports a user's edit with `onTextChange`, the
Return and Escape keys with `onReturnKey` and `onEscapeKey`, and focus with
`onFocusChange`. Two callbacks come first and can stop what follows:

- `onKeyDown(event)` gets every key before the editor does. Returning true
  consumes it: the editor does nothing and no parent sees it.
- `onBeforeEdit(kind, text)` is called before each edit a user makes, with a
  `TextEditor::EditKind` and the text going in, empty for a cut, a delete, an
  undo or a redo. Returning false leaves the text, selection, caret and undo
  history as they were. An edit that is allowed applies to the text, selection
  and history as the callback left them. A refused cut has already copied the
  selection to the clipboard. A read-only editor, and a delete or cut with
  nothing to remove, do not call it; nor do the app's own calls to `setText`,
  `applyEdit`, `undo` and `redo`, which are safe to make from inside it.

Either may delete the editor, which counts as consuming the key.

**Edit menu.** On iOS a touch opens the system's menu of Cut, Copy, Paste and
Select All over an editor:

- A tap on an editor without focus gives it focus and places the caret, no more.
- A tap on a focused editor places the caret and opens the menu there. A tap on
  the selection keeps it and opens the menu; if the menu was already open, the
  tap closes it and places the caret instead.
- A double tap or a long press selects the word under the finger, focusing the
  editor if need be, and opens the menu. Without a word there it selects the run
  of spaces and punctuation, and with a password character all the text.

The menu holds only what applies: Cut and Copy with a selection, and never for a
password; Paste when the clipboard has text; Select All while some text is not
selected, after which the menu opens again. A read-only editor offers no Cut or
Paste. Any change to the text, selection or scroll position, an app's own
included, closes the menu, as do a press, the wheel and losing focus. `cut`,
`copy` and `paste` do what the menu and the clipboard keys do, `onBeforeEdit`
included; the menu does not go through `onKeyDown`.

Touch selects words the same way on Android and the web, where no menu shows.
A subclass that overrides `mouseUp` finds the caret placed once
`TextEditor::mouseUp` returns.

A `GPUComponent` or a component of your own opens the menu with
`getHost()->showEditMenu(menu)` (`Graphics/View/EditMenu.h`) while it has focus;
`getEditMenu()` says what is open on every platform, for a test to read.

**Selection.** A selection runs from an anchor to the caret.
`setSelection(anchor, caret)` sets both, in bytes, each clamped and moved back to
the start of a character. An anchor after the caret selects backwards, and equal
ends leave only a caret. `getSelectionAnchor` and `getCaretPosition` read them,
and Shift with a movement key keeps the anchor.

- `setSelection` works on a read-only editor and without focus, which it does not
  take. It leaves the text and undo history alone and ends the run of typing that
  undoes in one step. It scrolls to the caret as `setCaretPosition` does; to keep
  the view, put `getScrollPosition` back with `setScrollPosition`.
- `onSelectionChange()` is called once for each change of either position,
  whatever made it, `setText` and the app's other calls included. It is not
  called when both positions stay as they were, even if the text changes.
- An edit calls `onScroll`, then `onSelectionChange`, then `onTextChange`, all of
  them with the text, caret and selection already in place.
- `onSelectionChange` may change the selection, which calls it again, but must
  not delete the editor.
- The selection and caret are drawn only while the editor has focus. Losing focus
  drops the selection and leaves the caret, before `onFocusChange(false)`.

Three setters place the text in the editor's bounds, and the caret, selection,
placeholder, mouse and scrolling follow:

- `setPadding(insets)` is the space from the edges to the text, 6 points left
  and right by default. Text that scrolls is clipped halfway into the left and
  right padding.
- `setLineMetrics({height, baseline})` gives the line a height, and a baseline
  measured from its top. The line is centred between the top and bottom
  padding, and the caret and selection are as tall as it. Unset, the default,
  the font's own metrics place the text, and the caret and selection fill the
  height between the paddings, less a small margin.
- `setJustification` puts the text at the left, the centre or the right. Text
  too wide for the space scrolls with the caret whatever the justification.

**Several lines.** `setMultiLine(true)` makes the editor hold lines separated by
LFs:

- Return, with or without Shift, asks `onBeforeEdit` with `EditKind::LineBreak`
  and `"\n"`, then inserts the newline as an undo step of its own. It never
  calls `onReturnKey`. With Command or Control it passes on, and a read-only
  editor takes it and does nothing.
- CRLFs and CRs in `setText`, `applyEdit` and a paste become LFs. So do those in
  a text the editor already holds when it is made multi-line, which keeps the
  caret and selection on their characters and does not call `onTextChange`.
- Lines run from the top of the padded area, each as tall as `setLineMetrics`
  or the font says, and `setJustification` places each on its own.
- Text wraps at the padded width, and spaces at a wrap hang past the edge.
  `setWrapsLines(false)` ends lines only at newlines, and all of them scroll
  sideways with the caret. `setLineBreaker` replaces the rule for where a line
  may wrap, `EditorLines::defaultLineBreaks`: it is given one paragraph at a
  time and returns ascending byte offsets.
- A click picks the line under it, or the first or last beyond the text.
- Up and Down keep the caret's horizontal place through shorter lines, until it
  moves another way or the text changes. Up on the first line goes to the start
  of the text, and Down on the last to its end. Without Shift they leave a
  selection from its start and end.
- The line keys go to the ends of the line as it is drawn. The end of a wrapped
  line is also the start of the next: End draws the caret on the upper line, and
  Home on the lower.
- A line delete stops at the ends of the drawn line, and there takes the
  character or newline beyond. A word delete stops at a newline, and takes it
  when the caret is beside it.
- Page Up and Down move the caret by the whole lines the box shows, less one,
  and scroll by as many. They keep the caret's horizontal place as Up and Down
  do, and past the first or last line go to that end of the text. A single line
  passes them on.

**Scrolling text.** `getScrollPosition` is how far the text has moved, in points
from its top-left: x for text that does not wrap, y for several lines.
`setScrollPosition` stops at zero and at `getMaximumScrollPosition`.
`onScroll(position)` is called once for each change whatever made it, the app's
own `setScrollPosition` included, and never when nothing moved.

- Every caret move and edit, undo and paste included, scrolls the least that
  shows the caret. Dragging a selection past the top or bottom scrolls each time
  the pointer moves.
- With several lines, a change of size, font (the host's included), line metrics,
  padding or wrapping keeps the position as far as the text still allows, without
  going to the caret. Wrapped text keeps its lines while the editor has no width.
- `setText` goes back to the top-left, though the caret goes to the end.
- The wheel scrolls a multi-line editor and leaves the caret alone. Once the text
  can move no further that way, the wheel goes to the parent. Touch does not
  scroll it.
- A multi-line editor whose text is taller than its box draws the bar a
  `ScrollPanel` does, which shows the position and takes no clicks.

An app that scrolls the editor itself turns the last two off with
`setScrollsByWheel(false)` and `setDrawsScrollbar(false)`, then calls
`setScrollPosition` and draws from `onScroll`.

A password character makes the editor a single line again, Return included.

`TextEditor::KeyMap` picks the keys, by default the platform's own;
`setKeyMap` overrides it. Shift with a movement key extends the selection, and
Backspace or Delete over a selection takes only the selection.

| Action | `KeyMap::Apple` | `KeyMap::Standard` | `EditKind` |
| --- | --- | --- | --- |
| Line start, end | Command-Left, Right; Home, End | Home, End | |
| Line above, below (several lines) | Up, Down | Up, Down | |
| Text start, end (several lines) | Command-Up, Down | Control-Home, End | |
| Previous word start, next word end | Option-Left, Right | Control-Left, Right | |
| Delete a character | Backspace; Delete | Backspace; Delete | `DeleteBackwards`; `DeleteForwards` |
| Delete to the word's start | Option-Backspace | Control-Backspace | `DeleteWordBackwards` |
| Delete to the line's start | Command-Backspace | | `DeleteLineBackwards` |
| Delete to the line's end | Command-Delete | | `DeleteLineForwards` |
| Undo | Command-Z | Control-Z | `Undo` |
| Redo | Shift-Command-Z | Control-Y, Shift-Control-Z | `Redo` |

Delete here is the forward delete key. A word is a run of ASCII letters and
digits and any non-ASCII characters. With a password character set, the word
keys go to the ends of the line.

**Undo.** A run of typing, or of deleting a character at a time, is one step;
moving the caret, typing the start of a word, or any other edit begins the
next. Undo and redo restore the caret and selection and report `onTextChange`.
With nothing to undo or redo, the key passes on to the parent. Losing focus,
`setText` and a single line's Return clear the history; an app that commits a value some other
way calls `clearUndo`. `applyEdit(text, caret)` is an edit the app makes, such
as a completion: one undoable step, silent unless passed `notify = true`. A step
holds only the text it changed. Past 16 MB of steps the oldest are dropped, but
never the latest.

**Popups.** An open `ComboBox` list or `PopupMenu` is a component over the
whole root, not a native window, so it stays inside the tree's surface (a list
near the bottom opens upward). A click outside it closes it and is consumed.

**Touch.** `ScrollPanel`, `ListBox` and `Viewport` scroll by touch through
`TouchScrolling`: a press that moves past `touchSlop` becomes a scroll and
cancels the press on the content, a release while moving flings, and a press
during a fling stops it without clicking. A flick the same way soon after that
press adds the stopped fling's speed to its own, up to the fastest a fling
goes; a finger that rests first, or flicks the other way, adds nothing. Where
the content scrolls both ways, a drag that starts within 25 degrees of vertical
or horizontal moves and flings along that axis alone until the finger lifts; one
that starts between them moves both. An owner that calls `press` only once a
drag is recognised calls `catchFling` as each finger lands, and `stop` for
anything else that ends a scroll. `Slider` and `Knob` claim a touch moving along
their own axis.

**Overscroll.** A `TouchScrolling` bounces at the edges its owner names, and at
none by default; no widget here asks for it. `setOverscroll(edges,
viewportSize)`, called before a gesture and whenever either changes, turns it on:
`OverscrollEdges::along(TouchScrolling::axesWithRoom(maximum))` is every edge
the content scrolls toward. The offsets answered by `drag` and `advance`, given
the maximum, stay between 0 and that maximum; `getOverscroll` is how far past an
edge the content is, and it is drawn as if scrolled to the offset plus that.
A drag past an edge meets growing resistance and never reaches the viewport's
size, and dragging back undoes it before anything scrolls. Let go, it springs
back without oscillating; a fling that reaches an edge overshoots it first.
`isFlinging` stays true, and the owner's animation runs, until the content is
back. A finger landing meanwhile holds it there, so an owner that uses
`catchFling` follows every landing with `release` or `cancel`, whether or not it
became a drag. `cancel` springs back, for a gesture taken away; `stop` drops the
overscroll at once.

**Menu bar.** `MenuBarComponent` is what `setApplicationMenuBar` shows on
Linux, and any tree can hold one. A click on a title opens its menu; while one
is open, crossing another title or pressing Left or Right switches menus. Each
item's `isEnabled` and `isChecked` are read as its menu opens. A menu opens
over the whole tree, so a tree only as tall as the bar grows in
`onOpenMenuChanged`, which is called before the menu is placed.

## GPUComponent

`UI::GPUComponent` (`Component/GPUComponent.{h,cpp}`) is custom GPU rendering
inside the tree. A subclass overrides `render(GPU::Frame&)`, and `update` if it
animates, exactly as it would on a `GPUView`; what it draws lands in a texture
of the component's own, which the host composites in step 5 like any other
layer — clipped by its ancestors, under the siblings after it and over the ones
before it, faded and transformed through the layer, captured with a group that
is faded as one. A popup, a tooltip or a `ComboBox` list opens over it as it
would over anything else. A `GPUView` subclass ports by changing its base
class.

It is built on a `Layer` by composition — `layer.frameComponent` names the
component, which is what marks the layer as one filled by a whole redirected
frame rather than by a pass the host opens — and its `paint()` is `final` and
only draws that layer. Its layer's bounds follow the component's local bounds on
their own (`Layer::syncFrameBounds`, set by the walk while the frame is being
built, so a resize asks for no second frame).

### The redirect, and what the frame answers for

The frame `render()` is handed is not a frame of its own. It is the host's,
pointed at the component's texture for the length of the call by a
`GPU::Frame::Redirect` (`Lib/eacp/GPU/README.md`, "Redirecting a frame"). While
it is in force the calls that a `GPUView`'s code uses to find its target answer
for the component:

| Call | Answers |
| --- | --- |
| `beginPass(descriptor)` | `beginPass(texture, descriptor)`: the component's texture, its depth and stencil attached, its samples resolved into it as the pass ends |
| `pixelSize()` | the texture's size, which is exactly the component's bounds times the scale, rounded up |
| `backingScale()` | the host's scale, or the snapshot's under `renderToImage` |
| `logicalSize()` | the two above divided, so the component's own size in points |
| `drawableFormat()` | the texture's format, `BGRA8Unorm` |
| `copyDrawable(texture)` | a copy of the component's texture, which is always copyable — no `setReadableDrawable` |
| `isValid()` | the recording is open and the texture is a valid render target |

Everything else is the host frame's, unchanged: `beginCompute`, `beginPass`
on a texture or several targets, copies, mipmaps, `flush()`, the device's frame
index and its timings. All of it records onto the host's one command buffer, in
order with the path atlas, every layer and every component rendered before this
one, and ahead of the main pass that composites the result — so a compute pass
feeding a draw in one `render()` needs nothing more than it did in a `GPUView`.

The rules that come with sharing the frame:

- **No pass is open across the boundary.** The host begins the redirect with
  none open and expects none open when `render()` returns; a `RenderPass` or
  `ComputePass` scoped inside `render()` is all this asks.
- **`flush()` flushes the host's frame.** It submits everything recorded so far
  — the atlas, earlier layers, earlier components — and carries on, which is
  what a mid-frame read-back of the component's own texture needs and costs
  what it always costs (on Metal the frame's total GPU time then measures only
  the part after it). It is not something to call per component per frame.
- **Nothing presents.** The component has no drawable and no swapchain; the
  host presents once, after step 5.

### `targetChanged`

`protected: virtual void targetChanged(GPU::Frame&)` is called under the
redirect, right before `render()`, on the first render and whenever the
texture's sample count, depth, stencil or colour format is not what the last
`render()` drew into, and again after a device restore — not on a resize or a
scale change, which remake the texture at the same description. It is where a
component builds the pipelines that have to agree with the target
(`sampleCount()`, `hasDepth()`, `hasStencil()`, `colorFormat()`), so `render()`
never has to compare, and since a restore calls it too, pipelines built there
are rebuilt on the new device with nothing else to write. A ported `GPUView`
that builds its pipelines lazily in `render()` keeps working without it.
Every tile in `Apps/UI/GPUComponents` builds its pipelines here.

### On demand and continuous

On demand is the default: `render()` runs on the host's frame when the
component was repainted (`repaint()`), resized, or moved to another backing
scale. A move, `setOpacity` and `setTransform` are applied as the texture is
composited and render nothing. `renderNow()` renders the host's whole frame
immediately rather than at the next refresh, for a component driven by
something other than the clock — a camera frame arriving; where the host has
nothing to present into (no drawable yet, or its own frame already open) the
render is left to the next frame.

`setContinuous(true)` ticks off the host's one display link, not a link of its
own: each tick paces (`setMaxFps`), calls `update(FrameTime)` — whose delta
spans any ticks the pacing skipped — marks the layer stale and asks the host
for a frame. A tick re-records no `paint()` anywhere; the frame it brings is a
render of the stale layers and a replay of the recordings already held. A
continuous component removed from the tree stops, and one re-added,
reparented, or made continuous before it had a host starts again
(`ComponentHost::subtreeAttached`).

### Off screen: culled and hidden

The two are disjoint:

- **Culled** — showing, but nothing of it survives its ancestors' clips:
  scrolled out of a `Viewport`, clipped away, or of zero size.
  `wasCulledLastFrame()`.
- **Hidden** — not showing: it or an ancestor is invisible (a tab page that is
  not current), or the tree is in no host. `wasHiddenLastFrame()`.
  `wasCulledLastFrame()` is false for a hidden component.

`isOnScreen()` is false for both, and `getVisibleBounds()` is the part of the
component's local bounds its ancestors left visible in the last frame — empty
when either. `ComponentHost::getLastRenderedGPUComponentCount()`,
`getLastCulledGPUComponentCount()` and `getLastHiddenGPUComponentCount()` are
those states counted over the tree as the last frame found them, and disjoint:
rendered is a component whose `render()` ran, and one on screen with nothing new
to render is in none of the three. Hidden subtrees are still walked every frame
(`markGPUComponentsHidden`), which is what keeps the hidden count and each
component's state current rather than whatever it was when it was hidden.

What happens off screen:

- **`render()` is skipped.** The component renders the frame it comes back on
  if anything changed while it was away, which a continuous one always has.
- **`update()` keeps running** for a continuous component as long as it is in
  a host, so its state does not stall and a simulation picks up where it
  would have been. Such a tick marks the layer stale and **asks nothing of the
  host**: a grid of a hundred animated tiles with three on screen costs a
  hundred `update()`s and a frame that renders three, not a frame per
  off-screen tile. The host's animation clock keeps running while any
  continuous component is attached, on screen or not.
- **`isOnScreen()` is the early return.** An `update()` whose only work is for
  the picture — rebuilding a vertex buffer, uploading a texture — checks it and
  returns, and `getVisibleBounds()` lets one that draws a huge canvas prepare
  only the part on screen.
- **The texture is kept.** A hidden or culled component keeps its texture and
  its pipelines; nothing is released until the component is destroyed (or the
  device is lost). Showing a tab again is a composite, not a rebuild.

A component inside a captured subtree is never culled by the clips outside the
capture: it is drawn into the capture's layer, which is what is clipped.

### Opaque and transparent

Opaque is the default, as on a `GPUView`: the alpha a pass leaves is ignored and
the component composites as a solid rectangle (`Layer::opaque`, an `opaque`
uniform in `LayerRenderer` that takes the colour as it stands at full
coverage). `setTransparent(true)` composites by the texture's alpha, taking the
colour as premultiplied — what the tier's own layers already are — so a
pipeline that is not opaque blends with
`GPU::BlendMode::AlphaBlendOntoTransparent`, and a pass cleared to alpha 0
shows the components beneath. Neither is a re-render.

### Sample count, depth and stencil

`sampleCount()` defaults to **1**, where a `GPUView`'s is 4. A view is one
swapchain; a component is a texture each, and they add up: at 4 samples with a
depth buffer, a grid of 64 retina-sized tiles runs past a gigabyte, since the
multisampled colour and depth are kept beside the resolved texture
(`Lib/eacp/GPU/README.md`, "Multisampling a target"). `setSampleCount(4)` is
one call for the component that wants smooth edges. Every pipeline drawing
there sets `sampleCount = sampleCount()`, as on a view.

`setDepth` and `setStencil` are a `GPUView`'s: the stencil plane brings the
depth buffer with it, and turning depth off drops the stencil. Any of the three
remakes the texture, and `targetChanged` follows.

### Texture size

The texture is exactly the component's pixels — `ceil(bounds × scale)` — and is
remade on every change of size, shrink included, because the code filling it
sizes itself off `pixelSize()`. (A plain layer keeps a larger texture and draws
from a corner of it; a frame layer cannot.) So a live resize reallocates per
frame. The ceiling is 8192 pixels a side, against 4096 for an ordinary layer:
the texture is a display rather than a drawing, and 8192 covers a full-screen
component on a 5K panel. Over it, or where the device refuses a texture that
large (Vulkan guarantees only 4096), the component draws nothing and says so
once in the log. A zero-size component gets no texture and no `render()`.

### Frame rate

`setMaxFps(n)` caps one component: the host's clock still ticks every refresh,
and the component updates and renders on at most `n` of those a second.
`ComponentHost::setAnimationMaxFps(n)` caps the clock itself, and so every
animation in the tree with it. Both are `Threads::FramePacer`
(`Lib/eacp/Graphics/Helpers/FramePacer.h`), the divider `DisplayLink::setMaxFps`
is built on: it fires on the tick that lands closest to due, so 60 on a 120 Hz
panel is every other tick rather than 40 by float dust, carries the remainder
so an uneven cap holds as an average, and caps what it banks at half an
interval so a stall buys one prompt tick rather than a burst. On-demand renders
are never throttled.

### Input

A `GPUComponent` is an ordinary component for input: `interceptsMouseClicks` is
on by default, and it gets the `UI::MouseEvent` callbacks, keys when focused,
the wheel and magnify. `UI::MouseEvent` carries what a 3D view wants beside
`delta`: `rawDelta`, the device's own movement with no acceleration curve (what
an orbit or a mouse-look follows, in device units rather than points),
`pressure` (0 to 1, 1 where the device has none) and `scrollPhase` for wheel
and magnify gestures.

Hit testing ignores layer transforms: a component turned with `setTransform`
still takes its events in its untransformed bounds.

### Backing scale

`backingScale()` is the host's, or the snapshot's while
`renderToImage(scale)` runs. The texture is in device pixels, so a change of
scale renders again, and `onBackingScaleChanged(scale)` fires first — before
the first `render()` at the new scale, not for the very first — for a component
holding anything sized in pixels (a glyph atlas, a framebuffer of its own).

### Device loss

Windows only, as the restore is. `GPUView` has a protected virtual
`deviceRestored()`, called just before `onDeviceRestored` so a view built on
`GPUView` can rebuild itself and leave the hook to the app. `ComponentHost`
overrides it: its batchers, the coverage atlas, the glyph, ramp and image
textures and every layer's texture are made again, the whole tree is marked to
repaint, and every `GPUComponent` in the tree — hidden ones included — has its
recorded target forgotten and is told through its `onDeviceRestored`, which is
where it recreates the buffers and textures it made on the old device. A render
follows, and `targetChanged` runs before it as it did before the first, so
pipelines built there need nothing in `onDeviceRestored`; one that built
pipelines anywhere else rebuilds them in the hook.

### GPU timing

`setGpuTiming(true)` (off by default) times every pass the component's
`render()` begins — compute and texture passes included, labelled or not —
through the redirect's timing label: in `Device::lastFrameTimings()` they
appear as `GPUComponent#n`, or `GPUComponent#n/label` for a pass with a label
of its own, `n` a process-wide serial given the first time timing is turned on.
The label is `Frame::Redirect`'s fourth argument and the renaming is
`FrameTimer::beginPass`'s, under the scope `FrameTimer::setScope` sets; a
redirect with no label turns the scope off for the passes under it and the
outer one's comes back as it ends. `lastGpuMilliseconds()` is their total in
the latest timed frame that rendered the component — a frame that did not keeps
the last figure — and zero while timing is off, before any figure arrives, or
where the device cannot time passes. The figures come off the GPU once a frame
has finished there, so they arrive a frame or more late — an on-demand
component's once the host has drawn again — and the host reads them on every
walk, hidden components included, since the device keeps only the latest
frame's. The device times at most 128 passes a frame
(`GpuTimestamps::maxTimedPasses`), shared by the whole host frame, so in a grid
of many timed components the passes past that run as they would have and are
simply not timed; that is why it is off by default.

### Ordering, and sampling another component

Components render children first and siblings in tree order — the walk in step
2 — so a component can sample the texture of one rendered before it
(`other.getLayer().getTexture()`), and a parent the textures of its children.
The dependency is not tracked across components: within one component a layer
rendering again re-renders the layers after it, but a component sampling
another must repaint itself when the other does (or be continuous). The texture
is remade on a resize or a change of samples, so bind it in `render()` rather
than once.

### What it costs

- A texture of exactly its pixels, plus a multisampled twin above one sample
  and a depth buffer when asked, kept while hidden.
- Per render: its own passes (each a load and store of its target — bandwidth
  on a tiled GPU) and the redirect, which swaps a few fields on the frame.
- Per frame it is drawn in: one quad in the main pass.
- A continuous component on screen brings a host frame every tick, and a host
  frame replays the whole tree's recordings (it re-records none of them). One
  continuous tile makes the whole interface a 60 Hz replay; that is cheap for a
  tree of widgets, and `setAnimationMaxFps` is the knob where it is not.
- Off screen: its `update()` and nothing else.

### GPUView and GPUComponent side by side

| | `GPU::GPUView` | `UI::GPUComponent` |
| --- | --- | --- |
| `render(Frame&)`, `update(FrameTime)` | the view's own frame | the host's frame, redirected; `update` runs off screen too |
| Where it composites | a native view, over its parent | in the tree: clipped, ordered, faded, transformed, captured |
| `sampleCount()` default | 4 | 1 |
| `setDepth`, `setStencil` | yes | yes, the same rules |
| `setTransparent` | alpha reaches the window beneath | alpha reaches the components beneath |
| `setContinuous` | a display link of its own | the host's one display link |
| `setMaxFps` | yes (`FramePacer`) | yes (`FramePacer`), under the host's `setAnimationMaxFps` |
| `renderNow()` | renders the view now | renders the host's frame now |
| `backingScale()`, `onBackingScaleChanged` | the display's | the host's, or a snapshot's |
| `onDeviceRestored` | yes, plus the protected `deviceRestored()` | yes, after the host has rebuilt |
| `copyDrawable` | needs `setReadableDrawable` | always |
| `setFramesInFlight`, `renderFrame` | yes | the host's |
| `setOpacity`, `setTransform` | — | composite-time, not a re-render |
| `targetChanged(Frame&)` | — | before the first render, on a new target description and after a device restore |
| `isOnScreen`, `getVisibleBounds`, culled/hidden | — | yes |
| `setGpuTiming`, `lastGpuMilliseconds` | `Device::lastFrameTimings` by label | per component, every pass under its own label |
| Input | `Graphics::MouseEvent` | `UI::MouseEvent`, with `rawDelta`, `pressure`, `scrollPhase` |

### Why not a native child GPUView

A `GPUView` added as a child of the host is the obvious alternative, and it is
the wrong one everywhere, for reasons each platform states differently:

- **macOS and iOS.** A child `GPUView` is an `NSView`/`UIView` with a
  `CAMetalLayer` of its own above the host's: every widget the host draws is
  beneath it, so no popup, tooltip or `ComboBox` list can cover it, a
  `Viewport` scrolling it is not clipped, and no ancestor's opacity, transform
  or capture reaches it.
- **Windows.** A child window with its own swapchain has the airspace problem:
  it is above everything its parent draws, sibling z-order among child windows
  is fragile, and nothing the host's tree clips applies to it.
- **Linux.** Each presenting view is a `wl_subsurface` or a child xcb window
  above the host's surface — on top, unclipped by the tree, ordered by the
  window system rather than by the tree.
- **Android.** A window has one presenting surface, the activity's
  `ANativeWindow`, so a second `GPUView` cannot present at all.
- **The web.** Each presenting view is a canvas of its own placed over the
  window's — on top, unclipped by the tree, ordered by the page rather than by
  the tree.

And on all of them it is a swapchain, a present and a frame per view, each
paced and submitted on its own. A component is one more set of passes on the
frame that was being built anyway. GPU rendering inside a component tree goes
through `GPUComponent`; `Layer::onRender` stays the lighter tool for a single
pass the host opens and sizes, with no frame, no `update` and no clock.

### Tests and the example

`Tests/UI/GPUComponentTests.cpp` (`GPUComponent/`) covers rendering and
compositing, the frame's answers, clipping, opaque and transparent, compute
feeding a draw, multisampled depth, stencil, exact resizing, culling and the
visible bounds, hidden components keeping their texture, captures, scale
changes, continuous mode on and off screen, reparenting, `setMaxFps`,
`renderNow`, device restore (and that it is a target change), `targetChanged`
firing only when the target does, the disjoint rendered, culled and hidden
counts, GPU timing off and on, `copyDrawable`, tree-order sampling and the new
`MouseEvent` fields; the GPU cases self-skip without a device and the
multisampled ones without 4-sample support, and the targets are small enough
to run on lavapipe. `Tests/GPU/FrameRedirectTests.cpp` (`FrameRedirect/`) is
the redirect on its own, and `Tests/Graphics/FramePacerTests.cpp`
(`FramePacer/`) the divider.

`Apps/UI/GPUComponents` is the stress test: six kinds of tile — a lit,
depth-tested mesh orbited with `rawDelta`, compute particles, multisampled
lines toggled between 1 and 4 samples, a transparent plasma, a feedback loop
over app-owned textures with a `copyDrawable` thumbnail, and an on-demand tile
counting its renders — in a scrolling grid of up to 64 (the culling test),
stacked with widgets, a popup, a captured fading group and a transformed tile,
and added, deleted and reparented while they animate. The footer reads the
host's own figures — frame rate, CPU and GPU time, components rendered, culled
and hidden,
layers rendered, components painted — and its second line is the proof that a
culled continuous tile keeps updating while it stops rendering.
`Gallery --demo GPUComponents out.png [tab]` renders one tab headless into an
image.

## RemoteView

`UI::RemoteView` (`Remote/`, target `eacp-ui-network`) shows a component tree
that another process draws. It is a `GPUComponent`, so it is placed, clipped,
covered, faded and captured like any other. Desktop only, and so far only where
`GPU::SharedTexture` is supported, which is macOS: elsewhere
`RemoteView::isSupported()` is false and the view starts `Ended`. The mouse, the
keyboard, the focus and the cursor cross to the other process and back.

The process that shows the view starts the other one:

```cpp
auto view = UI::RemoteView {{.executable = childPath, .arguments = {"--panel"}}};
view.onStateChanged = [](UI::RemoteView::State state) { report(state); };
panel.addAndMakeVisible(view);
```

The other one is an app with no window and no Dock icon:

```cpp
int main(int argc, char* argv[])
{
    return UI::runRemoteView<Panel>(argc, argv);
}
```

`runRemoteView` holds a `RemoteViewClient`; make one yourself, inside
`Apps::run`, to set the host's theme or font (`getHost()`). In an executable that
is both processes, `RemoteViewClient::isRequested()` says which one this is.
`Gallery --demo RemoteViewDemo` (`Apps/UI/RemoteViewDemo`) is one: the same panel
from each process, side by side.

- **State.** `Starting` until the child greets, `Running`, then `Ended`. An
  `Ended` view keeps its last frame and never restarts; make another. A child
  that leaves too much input unanswered makes it `Unresponsive`, and `Running`
  again once it has caught up. Nothing the child does or fails to do blocks the
  host, and destroying the view is as quick with a hung child.
- **Lifetime.** Destroying the view kills the child, and `killProcess()` does so
  while keeping the view and its last frame. A child whose view is gone quits;
  `RemoteViewClient::onDisconnected` replaces that.
- **Child output** is captured and kept, as `ProcessOptions` has it by default:
  set `captureOutput = false` for a child that prints for long.
- **Transparency.** The child's `ComponentHost` paints its background, opaque by
  default. Make that transparent and what is under the view shows through.
- **Size.** Until a frame of a new size arrives, the last one stays at its own
  size in the top-left corner, clipped or with what is under the view beside it.
- **Pace.** A still child sends nothing and the view then renders nothing. An
  animating one runs on its own display link and is held to the frames the host
  draws. While the view is hidden or culled, the child stops drawing and its
  animation clock stops.

### Input, focus and the cursor

The child's `ComponentHost` gets the events a window would hand it, so hit
testing, hover, click counts, gestures and drags that leave the view work as they
do in one process. While the view is not `Running` it takes no input: wheel
events and keys go to its parents.

- **Focus.** The view is one focusable component of the host. When it loses the
  focus the child's focused component gets `focusLost` and is remembered, and
  gets it back with the view. A child component that calls `grabKeyboardFocus()`
  brings the host's focus to the view.
- **Keys.** The view consumes every key at first. One that no component of the
  child keeps comes back and is offered, once, to the view's parents, then to Tab,
  then to the native views above the host. That happens from the event loop, so
  keys the host's own components were given meanwhile can come first, and code
  that asks `dispatchKeyEvent` whether the key was kept was told yes. A key in
  flight when the child ends is lost.
- **Tab** enters the child at its first component, or at its last going
  backwards, and past the other end moves on in the host.
- **Cursor.** The named shapes; an image cursor shows as the arrow.
- **Hidden or removed mid-drag.** The pressed component gets `mouseCancel` and the
  hover ends. The same happens before `RemoteViewClient::onDisconnected`.

Wheel and pinch events always stop at the view, also when nothing in the child
used them, so a scrolling parent does not move under the pointer. File drops, text
composition (IME) and popups that reach outside the view are not carried over.

Three parts of `ComponentHost` serve a host fed this way: `setTabWraps(false)`,
`focusByTab(forwards)` and `cancelMouse()`. `passKeyOnFrom(component, event)`
serves any component that learns too late that a key was not its own.

### What the two processes say

The child finds two names in its environment, `EACP_REMOTE_VIEW_CHANNEL` and
`EACP_REMOTE_VIEW_TEXTURES`, and clears them. The first is an `IPC::Messenger`
channel, the second a `GPU::SharedTextureReceiver` that accepts only the child's
process id. The messages are the structs of `Remote/RemoteViewMessages.h` as JSON,
`{"type": ..., "body": ...}`:

| Message | From | Says |
|---|---|---|
| `hello` | child | its protocol version; another one than the host's ends the view |
| `resize` | host | a new generation: its number, size in points and backing scale |
| `frameReady` | child | the GPU has finished this buffer |
| `release` | host | this buffer may be drawn into again |
| `visibility` | host | whether the view is on screen |
| `pointer` | host | a mouse, wheel or pinch event, in the child's root coordinates |
| `key` | host | a key going down or up |
| `focus` | host | whether the view has the host's focus |
| `tabInto` | host | Tab brought the focus, and in which direction |
| `inputDone` | child | the answer to each of those four, and whether a key was kept |
| `cursor` | child | the cursor's shape changed |
| `wantsFocus` | child | a component there asked for the focus |

The host has at most 16 inputs unanswered at a time and holds up to 256 more
back (`RemoteInputQueue`). Among those held back, neighbouring moves and drags
merge into the latest, and wheel and pinch steps add up; nothing else merges, and
one input more makes the view `Unresponsive`. When the child has answered
everything, it is sent a cancelled pointer and the current focus in place of what
was turned away. All messages leave through a thread (`RemoteMessageWriter`),
because `IPC::Messenger::send` waits for a peer that does not read.

A generation has up to three buffers, made as they are needed and numbered from
zero. A buffer is the child's until `frameReady` and the host's until `release`,
which waits for the host's GPU to finish the frames that sampled it. With all
three away, the child draws its latest state when one comes back. The child skips
to the newest size asked for, and textures and `frameReady` may arrive in either
order. The host ignores whatever does not fit: unknown messages, buffers it never
asked for, textures of the wrong size.

### Drawing a host without a window

`ComponentHost::setFrameDriver(callback)` sends every `repaint()` to the callback
in place of the window system, and `GPUView::renderOffscreen(target, scale)` draws
the frame it asked for:

```cpp
host.setFrameDriver([&] { scheduleFrame(); });   // coalesce; never draw in here
host.setBounds({0.f, 0.f, width, height});
host.resized();
host.renderOffscreen({texture.nativeTexture()}, scale);
```

Call `repaint()` on the `ComponentHost`: through a `View&` it is `View::repaint()`,
which does not reach the callback.

`Tests/UI/RemoteViewTests.cpp` and `RemoteViewInputTests.cpp` (`RemoteView/`,
`RemoteViewClient/`) run `RemoteViewHarness` as the child.
