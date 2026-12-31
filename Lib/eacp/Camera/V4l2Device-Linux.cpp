#include "V4l2Device-Linux.h"

#include "V4l2Frames-Linux.h"

#include <eacp/Core/Utils/Strings.h>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <tuple>

namespace eacp::Cameras::V4l2
{
namespace
{
constexpr auto mostFormatsRead = 64u;
constexpr auto mostSizesRead = 256u;
constexpr auto mostIntervalsRead = 64u;
constexpr auto rateTolerance = 0.98;

constexpr FrameSize commonSizes[] = {
    {640, 480}, {1280, 720}, {1920, 1080}, {3840, 2160}};

std::optional<int> videoNodeNumber(const std::string& fileName)
{
    constexpr auto prefix = std::string_view {"video"};

    if (!fileName.starts_with(prefix))
        return std::nullopt;

    auto digits = std::string_view {fileName}.substr(prefix.size());
    auto isDigit = [](char c) { return c >= '0' && c <= '9'; };

    if (digits.empty() || !std::all_of(digits.begin(), digits.end(), isDigit))
        return std::nullopt;

    return Strings::parseOr(digits, 0);
}

Vector<std::filesystem::path> entriesOf(const char* directory)
{
    auto result = Vector<std::filesystem::path> {};
    auto error = std::error_code {};
    auto entry = std::filesystem::directory_iterator {directory, error};

    while (!error && entry != std::filesystem::directory_iterator {})
    {
        result.add(entry->path());
        entry.increment(error);
    }

    std::sort(result.begin(), result.end());
    return result;
}

void addLinks(Vector<Node>& nodes, const char* directory)
{
    for (const auto& link: entriesOf(directory))
    {
        auto error = std::error_code {};
        auto target = std::filesystem::canonical(link, error);

        if (error)
            continue;

        for (auto& node: nodes)
            if (node.path == target.string())
                node.links.add(link.string());
    }
}

Vector<Node> machineNodes()
{
    auto numbered = Vector<std::pair<int, std::string>> {};

    for (const auto& path: entriesOf("/dev"))
        if (auto number = videoNodeNumber(path.filename().string()))
            numbered.add({*number, path.string()});

    std::sort(numbered.begin(), numbered.end());

    auto nodes = Vector<Node> {};

    for (const auto& [number, path]: numbered)
        nodes.add(Node {path, {}});

    addLinks(nodes, "/dev/v4l/by-id");
    addLinks(nodes, "/dev/v4l/by-path");
    return nodes;
}

bool isAccessRefusal(int error)
{
    return error == EACCES || error == EPERM;
}

std::string cardOf(int fd)
{
    auto capability = v4l2_capability {};

    if (control(fd, VIDIOC_QUERYCAP, &capability) != 0)
        return {};

    const auto* card = reinterpret_cast<const char*>(capability.card);
    return {card, ::strnlen(card, sizeof(capability.card))};
}

double rateOf(const v4l2_fract& interval)
{
    if (interval.numerator == 0)
        return 0.0;

    return (double) interval.denominator / (double) interval.numerator;
}

double readMaxFrameRate(int fd, std::uint32_t fourcc, FrameSize size)
{
    auto best = 0.0;

    for (auto index = 0u; index < mostIntervalsRead; ++index)
    {
        auto interval = v4l2_frmivalenum {};
        interval.index = index;
        interval.pixel_format = fourcc;
        interval.width = (std::uint32_t) size.width;
        interval.height = (std::uint32_t) size.height;

        if (control(fd, VIDIOC_ENUM_FRAMEINTERVALS, &interval) != 0)
            break;

        if (interval.type != V4L2_FRMIVAL_TYPE_DISCRETE)
            return rateOf(interval.stepwise.min);

        best = std::max(best, rateOf(interval.discrete));
    }

    return best;
}

int snapToRange(int wanted,
                std::uint32_t smallest,
                std::uint32_t largest,
                std::uint32_t step)
{
    auto limit = (std::uint32_t) maxFrameDimension;
    auto low = std::min(smallest, limit);
    auto high = std::clamp(largest, low, limit);
    auto clamped = std::clamp((std::uint32_t) std::max(wanted, 0), low, high);
    auto usedStep = std::max(step, 1u);

    return (int) (low + (clamped - low) / usedStep * usedStep);
}

FrameSize snapToRange(FrameSize wanted, const v4l2_frmsize_stepwise& range)
{
    return {
        snapToRange(
            wanted.width, range.min_width, range.max_width, range.step_width),
        snapToRange(
            wanted.height, range.min_height, range.max_height, range.step_height)};
}

Vector<FrameSize>
    readSizes(int fd, std::uint32_t fourcc, Span<const FrameSize> sizesOfInterest)
{
    auto sizes = Vector<FrameSize> {};

    for (auto index = 0u; index < mostSizesRead; ++index)
    {
        auto entry = v4l2_frmsizeenum {};
        entry.index = index;
        entry.pixel_format = fourcc;

        if (control(fd, VIDIOC_ENUM_FRAMESIZES, &entry) != 0)
            break;

        if (entry.type == V4L2_FRMSIZE_TYPE_DISCRETE)
        {
            if (entry.discrete.width <= (std::uint32_t) maxFrameDimension
                && entry.discrete.height <= (std::uint32_t) maxFrameDimension)
                sizes.addIfNotThere(
                    {(int) entry.discrete.width, (int) entry.discrete.height});

            continue;
        }

        for (const auto& wanted: sizesOfInterest)
            sizes.addIfNotThere(snapToRange(wanted, entry.stepwise));

        sizes.addIfNotThere(
            snapToRange({maxFrameDimension, maxFrameDimension}, entry.stepwise));
        break;
    }

    return sizes;
}

Vector<std::uint32_t> readFourccs(int fd)
{
    auto result = Vector<std::uint32_t> {};

    for (auto index = 0u; index < mostFormatsRead; ++index)
    {
        auto description = v4l2_fmtdesc {};
        description.index = index;
        description.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;

        if (control(fd, VIDIOC_ENUM_FMT, &description) != 0)
            break;

        if (isDeliverable(description.pixelformat))
            result.addIfNotThere(description.pixelformat);
    }

    return result;
}

int conversionCost(std::uint32_t fourcc)
{
    switch (fourcc)
    {
        case V4L2_PIX_FMT_NV12:
            return 0;
        case V4L2_PIX_FMT_YUYV:
        case V4L2_PIX_FMT_UYVY:
            return 1;
        case V4L2_PIX_FMT_MJPEG:
        case V4L2_PIX_FMT_JPEG:
            return 3;
        default:
            return 2;
    }
}
} // namespace

System machineSystem()
{
    return {.nodes = machineNodes,
            .open =
                [](const char* path)
            {
                return Posix::retryOnEintr(
                    [path]
                    { return ::open(path, O_RDWR | O_NONBLOCK | O_CLOEXEC); });
            },
            .control = [](int fd, unsigned long request, void* argument)
            { return ::ioctl(fd, request, argument); },
            .map = [](int fd, std::uint32_t offset, std::uint32_t bytes)
            { return ::mmap(nullptr, bytes, PROT_READ, MAP_SHARED, fd, offset); }};
}

System& system()
{
    static auto current = machineSystem();
    return current;
}

int control(int fd, unsigned long request, void* argument)
{
    return Posix::retryOnEintr([&]
                               { return system().control(fd, request, argument); });
}

Posix::UniqueFd openNode(const std::string& path)
{
    return Posix::UniqueFd {system().open(path.c_str())};
}

bool capturesVideo(const v4l2_capability& capability)
{
    constexpr auto needed = V4L2_CAP_VIDEO_CAPTURE | V4L2_CAP_STREAMING;
    constexpr auto otherRoles = V4L2_CAP_VIDEO_OUTPUT | V4L2_CAP_VIDEO_OUTPUT_MPLANE
                                | V4L2_CAP_VIDEO_M2M | V4L2_CAP_VIDEO_M2M_MPLANE;

    auto describesNode = (capability.capabilities & V4L2_CAP_DEVICE_CAPS) != 0;
    auto abilities =
        describesNode ? capability.device_caps : capability.capabilities;

    return (abilities & needed) == needed && (abilities & otherRoles) == 0;
}

bool isCamera(int fd)
{
    auto capability = v4l2_capability {};

    return control(fd, VIDIOC_QUERYCAP, &capability) == 0
           && capturesVideo(capability) && !readFourccs(fd).empty();
}

std::string readableName(std::string_view card)
{
    auto separator = card.find(": ");

    if (separator == std::string_view::npos || separator == 0)
        return std::string {card};

    auto name = card.substr(0, separator);
    auto detail = card.substr(separator + 2);

    return std::string {name.starts_with(detail) ? name : card};
}

const std::string& stableId(const Node& node)
{
    return node.links.empty() ? node.path : node.links[0];
}

Vector<CameraDevice> listDevices()
{
    auto result = Vector<CameraDevice> {};

    for (const auto& node: system().nodes())
    {
        auto fd = openNode(node.path);

        if (!fd || !isCamera(fd.get()))
            continue;

        auto name = readableName(cardOf(fd.get()));

        if (name.empty())
            name = node.path;

        auto unique = name;
        auto isTaken = [&](const CameraDevice& device)
        { return device.name == unique; };

        for (auto copy = 2; std::any_of(result.begin(), result.end(), isTaken);
             ++copy)
            unique = name + " (" + std::to_string(copy) + ")";

        result.add({.id = stableId(node), .name = unique, .isFrontFacing = false});
    }

    return result;
}

PermissionStatus accessStatus()
{
    auto wasRefused = false;

    for (const auto& node: system().nodes())
    {
        auto fd = openNode(node.path);

        if (!fd)
            wasRefused = wasRefused || isAccessRefusal(errno);
        else if (isCamera(fd.get()))
            return PermissionStatus::Granted;
    }

    return wasRefused ? PermissionStatus::Denied : PermissionStatus::Granted;
}

std::optional<Node> findNode(const std::optional<std::string>& deviceId)
{
    for (const auto& node: system().nodes())
    {
        if (deviceId.has_value())
        {
            if (node.path == *deviceId || node.links.contains(*deviceId))
                return node;

            continue;
        }

        auto fd = openNode(node.path);

        if (fd && isCamera(fd.get()))
            return node;
    }

    return std::nullopt;
}

Vector<Mode> readModes(int fd, Span<const FrameSize> sizesOfInterest)
{
    auto modes = Vector<Mode> {};

    for (auto fourcc: readFourccs(fd))
        for (const auto& size: readSizes(fd, fourcc, sizesOfInterest))
            if (size.width >= 2 && size.height >= 2)
                modes.add({fourcc, size, readMaxFrameRate(fd, fourcc, size)});

    return modes;
}

Vector<Mode> rankModes(const Vector<Mode>& modes, const CameraConfig& config)
{
    auto rank = [&config](const Mode& mode)
    {
        auto distance = std::abs(mode.size.width - config.width)
                        + std::abs(mode.size.height - config.height);

        auto reachesRate = mode.maxFrameRate <= 0.0
                           || mode.maxFrameRate >= config.frameRate * rateTolerance;
        auto shortfall = reachesRate ? 0.0 : config.frameRate - mode.maxFrameRate;

        return std::tuple {distance, shortfall, conversionCost(mode.fourcc)};
    };

    auto ranked = modes;
    std::stable_sort(ranked.begin(),
                     ranked.end(),
                     [&rank](const Mode& a, const Mode& b)
                     { return rank(a) < rank(b); });
    return ranked;
}

Vector<CameraFormat> deliverableFormats(const Vector<Mode>& modes)
{
    auto fastest = Vector<Mode> {};

    for (const auto& mode: modes)
    {
        auto known = std::find_if(fastest.begin(),
                                  fastest.end(),
                                  [&mode](const Mode& other)
                                  { return other.size == mode.size; });

        if (known == fastest.end())
            fastest.add(mode);
        else
            known->maxFrameRate = std::max(known->maxFrameRate, mode.maxFrameRate);
    }

    auto formats = Vector<CameraFormat> {};

    for (const auto& mode: fastest)
        for (auto pixelFormat: {PixelFormat::BGRA8, PixelFormat::NV12})
            formats.add(
                {mode.size.width, mode.size.height, mode.maxFrameRate, pixelFormat});

    return formats;
}

Vector<CameraFormat> listFormats(const std::string& deviceId)
{
    auto node = findNode(deviceId);

    if (!node.has_value())
        return {};

    auto fd = openNode(node->path);

    if (!fd || !isCamera(fd.get()))
        return {};

    return deliverableFormats(readModes(fd.get(), commonSizes));
}
} // namespace eacp::Cameras::V4l2
