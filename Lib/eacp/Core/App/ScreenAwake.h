#pragma once

namespace eacp::Apps
{
// The screen stays awake while any holder lives. Made and destroyed on any
// thread; a moved-from one holds nothing.
class KeepScreenAwake final
{
public:
    KeepScreenAwake();
    ~KeepScreenAwake();

    KeepScreenAwake(KeepScreenAwake&& other) noexcept;
    KeepScreenAwake& operator=(KeepScreenAwake&& other) noexcept;

    KeepScreenAwake(const KeepScreenAwake&) = delete;
    KeepScreenAwake& operator=(const KeepScreenAwake&) = delete;

private:
    bool holding = true;
};

bool canKeepScreenAwake();

// What was asked for, not whether the platform granted it.
bool isScreenKeptAwake();

namespace Detail
{
// The query is safe from any thread; the setter runs on the main thread, only
// when the answer changes.
bool platformCanKeepScreenAwake();
void setPlatformScreenAwake(bool awake);
} // namespace Detail
} // namespace eacp::Apps
