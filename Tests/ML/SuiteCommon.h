#pragma once

#include <eacp/Core/Utils/Files.h>
#include <eacp/Core/Utils/TemporaryFile.h>
#include <eacp/ML/ML.h>

#if EACP_HAS_COREML
#include <string>

namespace MLSuiteCommon
{
inline const eacp::FilePath& scratchRoot()
{
    static const auto root = eacp::TemporaryFile {"-ml-tests"};
    return root.path();
}

inline eacp::FilePath freshScratchDirectory(const std::string& name)
{
    auto directory = scratchRoot() / name;
    eacp::Files::removeAll(directory);
    return directory;
}

inline eacp::ML::MultiArray arrayOf(const eacp::Vector<float>& values,
                                    const eacp::ML::Shape& shape,
                                    eacp::ML::DType type)
{
    auto array = eacp::ML::MultiArray::create(shape, type);
    array.fromFloats(values);
    return array;
}
} // namespace MLSuiteCommon
#endif
