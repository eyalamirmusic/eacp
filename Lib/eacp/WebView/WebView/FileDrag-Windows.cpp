#include "FileDrag-Windows.h"

#include <cmath>
#include <utility>

namespace eacp::Graphics
{

WebView::FileDragPoint
    toFileDragPoint(POINT cursorInClient, const RECT& client, float dpiScale)
{
    WebView::FileDragPoint point;
    point.inside = PtInRect(&client, cursorInClient) != FALSE;

    auto scale = dpiScale > 0.f ? dpiScale : 1.f;
    point.x = cursorInClient.x / scale;
    point.y = cursorInClient.y / scale;
    return point;
}

WebView::FileDragPoint fileDragPointFromCursor(HWND hostHwnd, float dpiScale)
{
    POINT cursor {};
    if (!GetCursorPos(&cursor))
        return {};

    RECT client {};
    GetClientRect(hostHwnd, &client);
    ScreenToClient(hostHwnd, &cursor);
    return toFileDragPoint(cursor, client, dpiScale);
}

FileDragSource::FileDragSource(std::function<WebView::FileDragPoint()> readPoint,
                               std::function<void(WebView::FileDragPoint)> onMoved)
    : readPoint(std::move(readPoint))
    , onMoved(std::move(onMoved))
{
}

HRESULT STDMETHODCALLTYPE FileDragSource::QueryInterface(REFIID riid, void** object)
{
    if (riid == IID_IUnknown || riid == IID_IDropSource)
    {
        *object = static_cast<IDropSource*>(this);
        AddRef();
        return S_OK;
    }
    *object = nullptr;
    return E_NOINTERFACE;
}

ULONG STDMETHODCALLTYPE FileDragSource::AddRef()
{
    return ++refCount;
}

ULONG STDMETHODCALLTYPE FileDragSource::Release()
{
    auto remaining = --refCount;
    if (remaining == 0)
        delete this;
    return remaining;
}

HRESULT STDMETHODCALLTYPE FileDragSource::QueryContinueDrag(BOOL escapePressed,
                                                            DWORD keyState)
{
    auto cancelled = escapePressed || (keyState & MK_RBUTTON) != 0;
    auto released = (keyState & MK_LBUTTON) == 0;

    if (cancelled)
        return DRAGDROP_S_CANCEL;
    if (released)
        return DRAGDROP_S_DROP;

    onMoved(readPoint());
    return S_OK;
}

HRESULT STDMETHODCALLTYPE FileDragSource::GiveFeedback(DWORD)
{
    return DRAGDROP_S_USEDEFAULTCURSORS;
}

POINT toWebViewPixels(Point localPosition, float dpiScale)
{
    return {static_cast<LONG>(std::lround(localPosition.x * dpiScale)),
            static_cast<LONG>(std::lround(localPosition.y * dpiScale))};
}

bool webViewTakesFileDrag(DWORD pageEffect, bool ownDragOutInProgress)
{
    return pageEffect != DROPEFFECT_NONE || ownDragOutInProgress;
}

} // namespace eacp::Graphics
