#pragma once

#include "Coff.h"

#include <eacp/Core/Utils/FilePath.h>

namespace eacp::ExportList
{
bool isArchive(Bytes bytes);

// bytes lives only for the call it is handed to.
struct ArchiveMember
{
    std::string_view name;
    Bytes bytes;
};

using MemberVisitor = std::function<void(const ArchiveMember&)>;

// Object members only, in archive order. Throws Error for a corrupt header or
// an unreadable thin member.
void forEachArchiveMember(Bytes bytes,
                          const FilePath& archivePath,
                          const MemberVisitor& visit);
} // namespace eacp::ExportList
