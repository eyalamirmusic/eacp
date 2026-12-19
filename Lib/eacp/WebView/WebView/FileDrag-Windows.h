#pragma once

#include "WebView.h"

#include <eacp/Core/Utils/WinInclude.h>
#include <ole2.h>

#include <atomic>
#include <functional>

namespace eacp::Graphics
{

// Physical client pixels in, page CSS pixels (clientX/clientY) out.
WebView::FileDragPoint
    toFileDragPoint(POINT cursorInClient, const RECT& client, float dpiScale);

WebView::FileDragPoint fileDragPointFromCursor(HWND hostHwnd, float dpiScale);

// Born with one reference. Calls onMoved inside SHDoDragDrop's modal loop.
class FileDragSource final : public IDropSource
{
public:
    FileDragSource(std::function<WebView::FileDragPoint()> readPoint,
                   std::function<void(WebView::FileDragPoint)> onMoved);

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** object) override;
    ULONG STDMETHODCALLTYPE AddRef() override;
    ULONG STDMETHODCALLTYPE Release() override;

    HRESULT STDMETHODCALLTYPE QueryContinueDrag(BOOL escapePressed,
                                                DWORD keyState) override;
    HRESULT STDMETHODCALLTYPE GiveFeedback(DWORD effect) override;

private:
    std::function<WebView::FileDragPoint()> readPoint;
    std::function<void(WebView::FileDragPoint)> onMoved;
    std::atomic<ULONG> refCount {1};
};

// Points in, physical pixels out.
POINT toWebViewPixels(Point localPosition, float dpiScale);

bool webViewTakesFileDrag(DWORD pageEffect, bool ownDragOutInProgress);

} // namespace eacp::Graphics
