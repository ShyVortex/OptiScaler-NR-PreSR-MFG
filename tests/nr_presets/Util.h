#pragma once
// Stand-in for OptiScaler's Util.h (tests/nr_presets_unit.cpp): the DLL sits in a folder the test chooses.
#include <filesystem>

namespace Util
{
std::filesystem::path DllPath();
}
