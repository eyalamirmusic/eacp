#pragma once

#include "Protobuf.h"

#include <eacp/Core/Utils/FilePath.h>

namespace eacp::ML
{
struct Package
{
    Bytes model;
    Bytes weights;
    std::string manifest;

    bool isEmpty() const;

    // Replaces what is at the path; refuses an existing path not ending in
    // .mlpackage.
    bool write(const FilePath& mlpackageDirectory) const;

    static std::string standardManifest();
};
} // namespace eacp::ML
