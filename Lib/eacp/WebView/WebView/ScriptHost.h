#pragma once

#include "../Common.h"

namespace eacp::Graphics
{
struct DraggableFile
{
    std::string path;
    std::string name;

    MIRO_REFLECT(path, name)
};

struct DraggableFileList
{
    Vector<DraggableFile> files;

    MIRO_REFLECT(files)
};

// What WebViewBridge needs from a page. Main thread only; the contract each
// member owes is in README.md, "ScriptHost".
class ScriptHost
{
public:
    using MessageFunc = std::function<void(const std::string& message)>;

    virtual ~ScriptHost();

    virtual void addUserScript(const std::string& source, bool atDocumentStart) = 0;

    virtual void addScriptMessageHandler(const std::string& name,
                                         const MessageFunc& handler) = 0;

    virtual void removeScriptMessageHandler(const std::string& name) = 0;

    virtual void evaluateJavaScript(const std::string& script) = 0;

    virtual void armFileDrag(const Vector<std::string>& paths);
};

} // namespace eacp::Graphics
