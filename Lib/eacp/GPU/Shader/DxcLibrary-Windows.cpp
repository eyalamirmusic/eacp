#include "DxcLibrary-Windows.h"

#include <eacp/Core/Utils/Files.h>
#include <eacp/Core/Utils/Format.h>
#include <eacp/Core/Utils/Logging.h>
#include <eacp/Core/Utils/Strings.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <utility>
#include <vector>

namespace eacp::GPU::Dxc::Detail
{
namespace
{
std::string dxcFailure(std::string_view what, HRESULT hr)
{
    return Strings::format("{} failed (0x{:08X})", what, static_cast<unsigned>(hr));
}

std::string dxcText(IDxcBlobUtf8* blob)
{
    if (blob == nullptr || blob->GetStringLength() == 0)
        return {};

    return {blob->GetStringPointer(), blob->GetStringLength()};
}

// D3D12 refuses DXIL a validator has not signed, and an unsigned container's
// digest - the 16 bytes after "DXBC" - is all zeros.
bool dxcIsSigned(const void* bytes, std::size_t size)
{
    constexpr auto digestBegin = std::size_t {4};
    constexpr auto digestEnd = digestBegin + 16;

    const auto* data = static_cast<const std::uint8_t*>(bytes);

    if (size < digestEnd || std::memcmp(data, "DXBC", 4) != 0)
        return false;

    return std::any_of(data + digestBegin,
                       data + digestEnd,
                       [](std::uint8_t byte) { return byte != 0; });
}
} // namespace

Compiler::Compiler(const FilePath& directory, Vector<std::string> arguments)
    : extraArguments(std::move(arguments))
{
    const auto validatorPath = directory / "dxil.dll";

    if (Files::exists(validatorPath) && !validator.open(validatorPath))
    {
        loadError = "dxil.dll: " + validator.lastError();
        return;
    }

    if (!library.open(directory / "dxcompiler.dll"))
    {
        loadError = "dxcompiler.dll: " + library.lastError();
        return;
    }

    auto create = library.findFunction<DxcCreateInstanceProc>("DxcCreateInstance");

    if (create == nullptr)
    {
        loadError = "dxcompiler.dll exports no DxcCreateInstance";
        return;
    }

    auto hr =
        create(CLSID_DxcCompiler, __uuidof(IDxcCompiler3), compiler.put_void());

    if (FAILED(hr))
    {
        compiler = nullptr;
        loadError = dxcFailure("DxcCreateInstance", hr);
    }
}

bool Compiler::isValid() const
{
    return compiler != nullptr;
}

const std::string& Compiler::error() const
{
    return loadError;
}

std::string Compiler::version() const
{
    winrt::com_ptr<IDxcVersionInfo> info;

    if (!isValid()
        || FAILED(
            compiler->QueryInterface(__uuidof(IDxcVersionInfo), info.put_void())))
        return {};

    auto major = UINT32 {0};
    auto minor = UINT32 {0};
    info->GetVersion(&major, &minor);

    auto result = Strings::concat(major, ".", minor);

    winrt::com_ptr<IDxcVersionInfo2> commitInfo;

    if (FAILED(
            info->QueryInterface(__uuidof(IDxcVersionInfo2), commitInfo.put_void())))
        return result;

    auto commitCount = UINT32 {0};
    char* hash = nullptr;

    if (SUCCEEDED(commitInfo->GetCommitInfo(&commitCount, &hash)))
    {
        result += Strings::concat(".", commitCount, " (", hash, ")");
        CoTaskMemFree(hash);
    }

    return result;
}

winrt::com_ptr<IDxcBlob> Compiler::compile(const std::string& source,
                                           const std::string& entry,
                                           std::string_view profile,
                                           ShaderStage stage,
                                           const Vector<ShaderDefine>& defines,
                                           CompilationInfo& messages) const
{
    auto arguments = std::vector<std::wstring> {
        L"-E", Strings::widen(entry), L"-T", Strings::widen(profile), L"-Ges"};

    for (const auto& argument: extraArguments)
        arguments.push_back(Strings::widen(argument));

    for (const auto& define: defines)
    {
        arguments.push_back(L"-D");
        arguments.push_back(Strings::widen(define.name + "=" + define.value));
    }

    auto argumentPointers = std::vector<LPCWSTR>(arguments.size());
    std::transform(arguments.begin(),
                   arguments.end(),
                   argumentPointers.begin(),
                   [](const std::wstring& argument) { return argument.c_str(); });

    auto sourceBuffer = DxcBuffer {source.data(), source.size(), DXC_CP_UTF8};
    winrt::com_ptr<IDxcResult> output;

    auto lock = Threads::ScopedLock {compiling};
    auto hr = compiler->Compile(&sourceBuffer,
                                argumentPointers.data(),
                                static_cast<UINT32>(argumentPointers.size()),
                                nullptr,
                                __uuidof(IDxcResult),
                                output.put_void());

    if (FAILED(hr))
    {
        const auto failure = dxcFailure("IDxcCompiler3::Compile", hr);
        LOG("DXC: ", failure);
        messages.add(CompilationMessageType::Error, failure, stage);
        return nullptr;
    }

    winrt::com_ptr<IDxcBlobUtf8> errors;
    output->GetOutput(
        DXC_OUT_ERRORS, __uuidof(IDxcBlobUtf8), errors.put_void(), nullptr);

    auto status = E_FAIL;
    output->GetStatus(&status);

    winrt::com_ptr<IDxcBlob> object;

    const auto failed =
        FAILED(status)
        || FAILED(output->GetOutput(
            DXC_OUT_OBJECT, __uuidof(IDxcBlob), object.put_void(), nullptr))
        || object == nullptr || object->GetBufferSize() == 0;

    const auto log = dxcText(errors.get());
    messages.append(parseDxcLog({log, stage, failed}));

    if (failed)
    {
        LOG("DXC: ", entry, " (", profile, "): ", log);

        if (!messages.hasErrors())
            messages.add(
                CompilationMessageType::Error, "DXC compiled nothing", stage);

        return nullptr;
    }

    if (!dxcIsSigned(object->GetBufferPointer(), object->GetBufferSize()))
    {
        const auto unsignedOutput =
            std::string {"compiled to unsigned DXIL, which D3D12 refuses; the "
                         "release needs the dxil.dll it shipped beside "
                         "dxcompiler.dll"};
        LOG("DXC: ", entry, " ", unsignedOutput);
        messages.add(CompilationMessageType::Error, unsignedOutput, stage);
        return nullptr;
    }

    return object;
}
} // namespace eacp::GPU::Dxc::Detail
