// Реализация ToolEntrypoint (порт uv-tool/src/tool.rs).
#include "yv/tool/tool_entrypoint.hpp"

#include <sstream>

namespace yv::tool {

ToolEntrypoint::ToolEntrypoint(std::string name_,
                               std::filesystem::path install_path_,
                               std::optional<std::string> from_)
    : name(std::move(name_)),
      install_path(std::move(install_path_)),
      from(std::move(from_)) {}

ToolEntrypoint ToolEntrypoint::create(std::string_view name,
                                      std::filesystem::path install_path,
                                      std::string from) {
    std::string cleaned(name);
    // На Windows uv отрезает суффикс исполняемого файла `.exe`; на Unix это no-op.
#ifdef _WIN32
    if (cleaned.size() > 4 && cleaned.substr(cleaned.size() - 4) == ".exe") {
        cleaned.erase(cleaned.size() - 4);
    }
#endif
    return ToolEntrypoint(std::move(cleaned), std::move(install_path), std::move(from));
}

std::string ToolEntrypoint::display_path() const {
    return install_path.lexically_normal().string();
}

std::string ToolEntrypoint::to_string() const {
    std::ostringstream oss;
    oss << name << " (" << display_path() << ")";
    return oss.str();
}

} // namespace yv::tool
