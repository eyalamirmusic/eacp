#pragma once

#include <eacp/GPU/GPU.h>
#include <eacp/GPU/Windows/D3D12Context.h>

#include <d3d12sdklayers.h>

#include <cstddef>
#include <string>

// Null without the D3D12 debug layer, which only a debug build turns on.
inline winrt::com_ptr<ID3D12InfoQueue> debugLayerQueue()
{
    auto* device =
        eacp::GPU::getD3D12Context(eacp::GPU::Device::shared()).getDevice();
    auto queue = winrt::com_ptr<ID3D12InfoQueue> {};

    if (device != nullptr)
        device->QueryInterface(__uuidof(ID3D12InfoQueue), queue.put_void());

    return queue;
}

// The first error the queue holds, then forgets everything it held.
inline std::string takeFirstError(ID3D12InfoQueue* queue)
{
    if (queue == nullptr)
        return {};

    auto first = std::string {};
    auto stored = queue->GetNumStoredMessagesAllowedByRetrievalFilter();

    for (auto index = UINT64 {0}; index < stored && first.empty(); ++index)
    {
        auto bytes = SIZE_T {0};

        if (FAILED(queue->GetMessage(index, nullptr, &bytes)))
            continue;

        auto storage = eacp::Vector<std::byte> {};
        storage.resize((int) bytes);
        auto* message = reinterpret_cast<D3D12_MESSAGE*>(storage.data());

        if (SUCCEEDED(queue->GetMessage(index, message, &bytes))
            && message->Severity <= D3D12_MESSAGE_SEVERITY_ERROR)
            first = message->pDescription;
    }

    queue->ClearStoredMessages();
    return first;
}
