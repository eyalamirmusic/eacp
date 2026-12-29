#pragma once

#include "Camera.h"

#include <eacp/Core/Utils/UniqueFd.h>

#include <linux/videodev2.h>

namespace eacp::Cameras::V4l2
{
struct Node
{
    std::string path;

    // Persistent names for `path`, the most stable first.
    Vector<std::string> links;
};

// The machine's video nodes. Failures are the system calls' own, with errno set.
struct System
{
    std::function<Vector<Node>()> nodes;
    std::function<int(const char* path)> open;
    std::function<int(int fd, unsigned long request, void* argument)> control;
    std::function<void*(int fd, std::uint32_t offset, std::uint32_t bytes)> map;
};

System machineSystem();

// Replace only while no camera is running.
System& system();

struct FrameSize
{
    bool operator==(const FrameSize&) const = default;

    int width = 0;
    int height = 0;
};

// maxFrameRate is 0 where the driver does not say.
struct Mode
{
    std::uint32_t fourcc = 0;
    FrameSize size;
    double maxFrameRate = 0.0;
};

// Retries an interrupted call; -1 with errno set on failure.
int control(int fd, unsigned long request, void* argument);

Posix::UniqueFd openNode(const std::string& path);

bool capturesVideo(const v4l2_capability& capability);
bool isCamera(int fd);

std::string readableName(std::string_view card);
const std::string& stableId(const Node& node);

Vector<CameraDevice> listDevices();
PermissionStatus accessStatus();

// The first camera where `deviceId` is unset.
std::optional<Node> findNode(const std::optional<std::string>& deviceId);

// `sizesOfInterest` are snapped into the ranges of a driver that lists ranges.
Vector<Mode> readModes(int fd, Span<const FrameSize> sizesOfInterest);

// The best mode first.
Vector<Mode> rankModes(const Vector<Mode>& modes, const CameraConfig& config);

Vector<CameraFormat> deliverableFormats(const Vector<Mode>& modes);
Vector<CameraFormat> listFormats(const std::string& deviceId);
} // namespace eacp::Cameras::V4l2
