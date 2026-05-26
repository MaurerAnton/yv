#pragma once
#include <string>
#include <filesystem>
namespace yv::dirs { std::filesystem::path home(); std::filesystem::path cache(); std::filesystem::path config(); }