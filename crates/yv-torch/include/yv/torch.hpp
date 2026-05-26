#pragma once
#include <string>
#include <optional>
namespace yv::torch {
std::optional<std::string> detect_cuda_version();
std::optional<std::string> torch_index_url();
}