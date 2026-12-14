#include "Common.h"

#include <eacp/Graphics/View/FileDropNames.h>

// The names an iOS drop saves its items under. Portable so it runs on every
// lane, though only iOS calls it: what a FileDropTarget is shown while a drag
// hovers is built from these, and it has to be the path the drop delivers.

using namespace nano;
using eacp::Graphics::fileDropFileName;

namespace FileDropNamesTests
{
namespace
{
using Names = eacp::Vector<std::string>;
} // namespace

auto tKeepsTheSuggestedName = test("FileDropNames/keepsTheSuggestedName") = []
{
    check(fileDropFileName("Kick One", "wav", {}) == "Kick One.wav");
    check(fileDropFileName("Kick One.wav", "wav", {}) == "Kick One.wav");
    check(fileDropFileName("Kick One.WAV", "wav", {}) == "Kick One.WAV");
};

auto tNoExtensionAddsNone = test("FileDropNames/noExtensionAddsNone") = []
{ check(fileDropFileName("README", "", {}) == "README"); };

auto tNoNameIsDroppedFile = test("FileDropNames/aMissingNameIsDroppedFile") = []
{
    check(fileDropFileName("", "jpeg", {}) == "Dropped File.jpeg");
    check(fileDropFileName("   ", "png", {}) == "Dropped File.png");
};

auto tStaysOneComponent = test("FileDropNames/staysOnePathComponent") = []
{
    check(fileDropFileName("a/b:c", "txt", {}) == "a-b-c.txt");
    check(fileDropFileName("..", "", {}) == "Dropped File");
    check(fileDropFileName(".hidden", "txt", {}) == "hidden.txt");
};

auto tNumbersADuplicate =
    test("FileDropNames/numbersADuplicateBeforeItsExtension") = []
{
    const auto taken = Names {"Take.wav", "take 2.WAV"};

    check(fileDropFileName("Take", "wav", taken) == "Take 3.wav");
    check(fileDropFileName("Other", "wav", taken) == "Other.wav");
    check(fileDropFileName("Notes", "", Names {"notes"}) == "Notes 2");
};
} // namespace FileDropNamesTests
