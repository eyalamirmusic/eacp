#include <eacp/Core/App/App.h>
#include <eacp/Core/App/FilePicker.h>
#include <eacp/Core/Utils/FilePath.h>
#include <eacp/Core/Utils/Files.h>
#include <eacp/Graphics/Graphics.h>

#include <emscripten/emscripten.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <utility>

// Files a page hands over: dragged onto a window's canvas, and picked through
// the browser's chooser. Synthesised drag events carry a DataTransfer of File
// objects, and the chooser is the <input type=file> whose showPicker() the
// harness replaces, standing in for the user's dialog. Each must reach the
// view or the callback as paths of files stored in the in-memory file system.
// Under node there is no page: a chooser answers nothing, a turn later. Exits
// 0 when every check held.

using namespace eacp;
using namespace eacp::Graphics;

namespace
{
// clang-format off
EM_JS(int, filesHarnessHasDom, (), {
    return typeof document !== 'undefined' ? 1 : 0;
});

// A DataTransfer holding one File per line of `names` or of `types`, whichever
// has more, each with the matching line of the other and of `contents`.
EM_JS(void, filesHarnessInstallHelpers, (), {
    globalThis.filesHarnessData = (names, types, contents) => {
        const data = new DataTransfer();
        const nameList = names.split('\n');
        const typeList = types.split('\n');
        const contentList = contents.split('\n');
        const count = Math.max(nameList.length, typeList.length);
        for (let index = 0; index < count; ++index)
            data.items.add(new File([contentList[index] || ""], nameList[index] || "",
                                    {type: typeList[index] || ""}));
        return data;
    };
    globalThis.filesHarnessPickers = [];
});

// The canvas held at the viewport's top-left, so the page's output growing
// above it cannot move it between an event's position and its handling.
EM_JS(void, filesHarnessPinCanvas, (const char* selector), {
    const holder = document.querySelector(UTF8ToString(selector)).parentElement;
    holder.style.position = 'fixed';
    holder.style.left = '0px';
    holder.style.top = '0px';
});

// A drag event of `type` at (x, y) on the canvas: 0 when its default was left
// alone, 1 when it was prevented with no drop allowed, 2 when it was prevented
// and the drop is a copy. Chrome keeps no dropEffect on a DataTransfer outside
// a real drag, so the event's carries an own property the handler sets.
EM_JS(int, filesHarnessDrag, (const char* selector, const char* type, double x,
                              double y, const char* names, const char* types,
                              const char* contents), {
    const canvas = document.querySelector(UTF8ToString(selector));
    const rect = canvas.getBoundingClientRect();
    const data = filesHarnessData(UTF8ToString(names), UTF8ToString(types),
                                  UTF8ToString(contents));
    Object.defineProperty(data, 'dropEffect', {value: 'none', writable: true});
    const event = new DragEvent(UTF8ToString(type), {
        bubbles: true, cancelable: true, dataTransfer: data,
        clientX: rect.left + x, clientY: rect.top + y});
    canvas.dispatchEvent(event);
    if (!event.defaultPrevented) return 0;
    return data.dropEffect === 'copy' ? 2 : 1;
});

// showPicker() records the input it was asked of, or throws as a browser does
// outside a user gesture.
EM_JS(void, filesHarnessStubPicker, (int refuse), {
    HTMLInputElement.prototype.showPicker = function() {
        if (refuse) throw new DOMException('no user gesture', 'NotAllowedError');
        filesHarnessPickers.push(this);
    };
});

EM_JS(int, filesHarnessPickerIs, (const char* accept, int multiple), {
    const input = filesHarnessPickers[filesHarnessPickers.length - 1];
    return input && input.type === 'file' && input.isConnected &&
        input.accept === UTF8ToString(accept) && input.multiple === (multiple !== 0)
        ? 1 : 0;
});

EM_JS(void, filesHarnessPick, (const char* names, const char* contents), {
    const input = filesHarnessPickers.shift();
    input.files = filesHarnessData(UTF8ToString(names), "", UTF8ToString(contents)).files;
    input.dispatchEvent(new Event('change', {bubbles: true}));
});

EM_JS(void, filesHarnessCancelPick, (), {
    filesHarnessPickers.shift().dispatchEvent(new Event('cancel'));
});

EM_JS(int, filesHarnessFileInputs, (), {
    return document.querySelectorAll('input[type=file]').length;
});
// clang-format on

struct DropEvent
{
    std::string kind;
    Vector<std::string> files;
    Point position;
};

// Takes the files whose names end in `suffix`, every file when it is empty.
struct DropView : View
{
    DropView() { setAcceptsFileDrops(); }

    bool fileDragEnter(const Vector<std::string>& files, Point position) override
    {
        events.add({"enter", files, position});
        return takes(files);
    }

    bool fileDragMove(const Vector<std::string>& files, Point position) override
    {
        events.add({"move", files, position});
        return takes(files);
    }

    void fileDragExit() override { events.add({"exit", {}, {}}); }

    void filesDropped(const Vector<std::string>& files, Point position) override
    {
        events.add({"drop", files, position});

        auto notify = std::exchange(onDropped, [] {});
        notify();
    }

    bool takes(const Vector<std::string>& files) const
    {
        return std::ranges::all_of(files,
                                   [this](const std::string& file)
                                   {
                                       return suffix.empty()
                                              || Strings::endsWithCaseInsensitive(
                                                  file, suffix);
                                   });
    }

    const DropEvent& last() const
    {
        static const auto none = DropEvent {};

        if (events.empty())
            return none;

        return events[events.size() - 1];
    }

    std::string lastFile() const
    {
        return last().files.empty() ? std::string() : last().files[0];
    }

    bool lastIs(const char* kind) const
    {
        return !events.empty() && events.back().kind == kind;
    }

    std::string suffix;
    Vector<DropEvent> events;

    // Called once, for the next drop.
    std::function<void()> onDropped = [] {};
};

WindowOptions filesHarnessOptions()
{
    return {.title = "WebFilesHarness", .width = 400, .height = 300};
}

std::string folderOf(const std::string& path)
{
    auto slash = path.rfind('/');
    return slash == std::string::npos ? std::string() : path.substr(0, slash);
}

std::string nameOf(const std::string& path)
{
    return path.substr(path.rfind('/') + 1);
}

std::string underTemp(const char* kind)
{
    return (FilePath::tempDirectory() / kind).str() + "/";
}

bool samePoint(Point a, Point b)
{
    return a.x == b.x && a.y == b.y;
}
} // namespace

struct WebFilesHarness
{
    WebFilesHarness()
    {
        root.addSubview(blocker);
        root.addSubview(slot);
        blocker.setBounds({20.f, 200.f, 100.f, 80.f});
        slot.setBounds({200.f, 50.f, 150.f, 150.f});
        slot.suffix = ".txt";

        Threads::callAfter(Time::MS {10000}, [this] { finish("timed out"); });

        if (filesHarnessHasDom() == 0)
        {
            checkNoPage();
            return;
        }

        filesHarnessInstallHelpers();
        selector = static_cast<const char*>(window.getHandle());
        check(selector != nullptr, "the window has a canvas");

        if (selector == nullptr)
        {
            finish(nullptr);
            return;
        }

        filesHarnessPinCanvas(selector);
        checkDragging();
        checkDrop();
    }

    void check(bool condition, const char* what)
    {
        Console::print(Strings::concat(condition ? "ok   " : "FAIL ", what));

        if (!condition)
            ++failures;
    }

    void checkNoPage()
    {
        Console::print("no document: a chooser answers nothing");

        auto answered = std::make_shared<int>(0);
        Apps::chooseFilesAsync({},
                               [this, answered](const Vector<std::string>& paths)
                               {
                                   ++*answered;
                                   check(paths.empty(), "it answers no files");
                                   finish(nullptr);
                               });
        check(*answered == 0, "it answers a turn later, not at once");
    }

    int drag(const char* type, Point at, const char* types)
    {
        return filesHarnessDrag(selector, type, at.x, at.y, "", types, "");
    }

    void checkDragging()
    {
        check(drag("dragenter", {50.f, 50.f}, "text/plain") == 2,
              "a drag the view takes is prevented and copies");
        check(root.lastIs("enter") && root.last().files.size() == 1
                  && samePoint(root.last().position, {50.f, 50.f}),
              "the view under it is entered, at its position");

        auto placeholder = root.lastFile();
        dragFolder = folderOf(placeholder);
        check(nameOf(placeholder) == "Dropped File.txt",
              "a dragged item stands in as \"Dropped File\" with its type's "
              "extension");
        check(dragFolder.starts_with(underTemp("eacp-file-drops")),
              "in a folder under tempDirectory()/eacp-file-drops");

        check(drag("dragover", {60.f, 220.f}, "text/plain") == 2
                  && root.lastIs("move")
                  && samePoint(root.last().position, {60.f, 220.f}),
              "over a child that takes no drops, the drag moves over its parent");

        check(drag("dragover", {250.f, 100.f}, "text/plain") == 2
                  && root.lastIs("exit") && slot.lastIs("enter")
                  && samePoint(slot.last().position, {50.f, 50.f}),
              "into a child that takes drops: the parent is left, the child "
              "entered at its own position");

        check(drag("dragover", {250.f, 100.f}, "application/pdf") == 1
                  && slot.lastIs("move"),
              "files the view refuses, by a type the page knows, cannot drop");

        check(drag("dragover", {250.f, 100.f}, "") == 2,
              "a refusal of a file whose type says nothing lets the drop happen");

        drag("dragover", {250.f, 100.f}, "text/plain\ntext/plain");
        check(slot.last().files.size() == 2
                  && nameOf(slot.last().files[1]) == "Dropped File 2.txt"
                  && folderOf(slot.last().files[1]) == dragFolder,
              "two items stand in under two names in the drag's one folder");

        check(drag("dragleave", {390.f, 100.f}, "text/plain") == 0
                  && slot.lastIs("exit"),
              "a drag that leaves the canvas exits the view");

        root.setAcceptsFileDrops(false);
        check(drag("dragenter", {50.f, 50.f}, "text/plain") == 1,
              "where no view takes drops, the drag is prevented and cannot drop");
        drag("dragleave", {390.f, 100.f}, "text/plain");
        root.setAcceptsFileDrops(true);
    }

    void checkDrop()
    {
        drag("dragenter", {250.f, 100.f}, "text/plain");
        auto hoverFolder = folderOf(slot.lastFile());
        auto eventsBefore = slot.events.size();

        slot.onDropped = [this, hoverFolder, eventsBefore]
        { checkDropArrived(hoverFolder, eventsBefore); };

        auto dropped = filesHarnessDrag(selector,
                                        "drop",
                                        250.f,
                                        100.f,
                                        "notes.txt\nnotes.txt",
                                        "text/plain\ntext/plain",
                                        "hello\nworld");

        check(dropped != 0, "a file drop's default is prevented");
        check(slot.events.size() == eventsBefore,
              "the view hears of the drop only once its files are stored");
    }

    void checkDropArrived(const std::string& hoverFolder, int eventsBefore)
    {
        auto& drop = slot.last();

        check(slot.events.size() == eventsBefore + 1,
              "a dropped drag is not exited first");
        check(drop.kind == "drop" && drop.files.size() == 2
                  && samePoint(drop.position, {50.f, 50.f}),
              "the view under the drop gets both files, at its position");

        if (drop.files.size() == 2)
        {
            check(nameOf(drop.files[0]) == "notes.txt"
                      && nameOf(drop.files[1]) == "notes 2.txt",
                  "files keep their names, made unique within the drop");
            check(folderOf(drop.files[0]) == hoverFolder,
                  "in the folder the drag's stand-ins named");
            check(Files::readFile(drop.files[0]) == "hello"
                      && Files::readFile(drop.files[1]) == "world",
                  "and hold what was dropped");
        }

        root.onDropped = [this, hoverFolder]
        {
            check(root.last().files.size() == 1
                      && nameOf(root.last().files[0]) == "sample.wav"
                      && folderOf(root.last().files[0]) != hoverFolder
                      && root.last().files[0].starts_with(
                          underTemp("eacp-file-drops")),
                  "a drop with no drag before it gets a fresh folder of its own");
            checkPicking();
        };

        filesHarnessDrag(
            selector, "drop", 50.f, 50.f, "sample.wav", "audio/wav", "RIFF");
    }

    void checkPicking()
    {
        filesHarnessStubPicker(0);

        auto options = Apps::FilePickerOptions {};
        options.allowedExtensions = {"txt", ".md"};
        options.allowMultiple = true;

        auto answered = std::make_shared<int>(0);
        Apps::chooseFilesAsync(options,
                               [this, answered](const Vector<std::string>& paths)
                               {
                                   ++*answered;
                                   checkPicked(paths);
                               });

        check(*answered == 0, "a chooser answers later, not at once");
        check(filesHarnessPickerIs(".txt,.md", 1) == 1,
              "the chooser is an <input type=file> taking the extensions, "
              "multiple");

        filesHarnessPick("a.txt\nb.png\nC.MD", "alpha\nbeta\ngamma");
    }

    void checkPicked(const Vector<std::string>& paths)
    {
        check(paths.size() == 2, "the picked files the extensions allow come back");

        if (paths.size() == 2)
        {
            check(nameOf(paths[0]) == "a.txt" && nameOf(paths[1]) == "C.MD",
                  "under their own names, in the order picked");
            check(paths[0].starts_with(underTemp("eacp-picked-files")),
                  "in a folder under tempDirectory()/eacp-picked-files");
            check(Files::readFile(paths[0]) == "alpha"
                      && Files::readFile(paths[1]) == "gamma",
                  "holding what was picked");
        }

        check(filesHarnessFileInputs() == 0, "the input is gone once it answered");

        Apps::chooseFileAsync({},
                              [this](const std::optional<std::string>& path)
                              {
                                  check(!path.has_value(),
                                        "a cancelled chooser answers nothing");
                                  checkRefused();
                              });

        check(filesHarnessPickerIs("", 0) == 1,
              "a one-file chooser takes any file, one");
        filesHarnessCancelPick();
    }

    void checkRefused()
    {
        filesHarnessStubPicker(1);

        auto answered = std::make_shared<int>(0);
        Apps::chooseFilesAsync({},
                               [this, answered](const Vector<std::string>& paths)
                               {
                                   ++*answered;
                                   check(paths.empty(),
                                         "a chooser refused outside a user "
                                         "gesture answers nothing");
                               });

        check(*answered == 0, "and does so later, not at once");
        check(filesHarnessFileInputs() == 0, "leaving no input behind");

        Threads::callAfter(Time::MS {100},
                           [this, answered]
                           {
                               check(*answered == 1, "and exactly once");
                               finish(nullptr);
                           });
    }

    void finish(const char* reason)
    {
        if (finished)
            return;

        finished = true;

        if (reason != nullptr)
            check(false, reason);

        Console::print(failures == 0 ? "PASS" : "FAIL");
        Apps::quit(failures == 0 ? 0 : 1);
    }

    DropView root;
    View blocker;
    DropView slot;
    Window window {root, filesHarnessOptions()};

    const char* selector = nullptr;
    std::string dragFolder;
    int failures = 0;
    bool finished = false;
};

int main()
{
    return Apps::run<WebFilesHarness>();
}
