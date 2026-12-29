#include "yv/python_types/misc.hpp"

namespace yv::python {

std::variant<PythonArchitecture, platform::Error> PythonArchitecture::parse(std::string_view s) {
    auto res = platform::Arch::parse(s);
    if (std::holds_alternative<platform::Error>(res)) {
        return std::get<platform::Error>(res);
    }
    return PythonArchitecture(std::get<platform::Arch>(res));
}

} // namespace yv::python
