#pragma once

#include <eacp/CameraView/CameraView.h>
#include <eacp/Core/App/App.h>
#include <NanoTest/NanoTest.h>

#include <string>

namespace CameraTests
{
struct SkippedTest
{
    std::string name;
    std::string reason;
};

inline eacp::Vector<SkippedTest>& skippedTests()
{
    static auto tests = eacp::Vector<SkippedTest> {};
    return tests;
}
} // namespace CameraTests
