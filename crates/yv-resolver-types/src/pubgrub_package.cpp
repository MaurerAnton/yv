// Реализация PubGrubPackage::to_string и вспомогательных методов

#include "yv/resolver_types/pubgrub_package.hpp"

#include <sstream>

namespace yv::resolver {

PubGrubPackage PubGrubPackage::with_extra(std::optional<yv::ExtraName> extra,
                                          std::optional<yv::GroupName> group,
                                          yv::MarkerTree marker) const {
    if (!is_package()) return *this;
    return PubGrubPackage::package(as_package().name, std::move(extra),
                                   std::move(group), std::move(marker));
}

std::string PubGrubPackage::to_string() const {
    if (is_root()) {
        return "<root>";
    }
    if (is_python()) {
        return "python";
    }
    const auto& d = as_package();
    std::ostringstream os;
    os << d.name.as_str();
    if (d.extra.has_value()) {
        os << "[" << d.extra->as_str() << "]";
    }
    if (d.group.has_value()) {
        os << " (group:" << d.group->as_str() << ")";
    }
    if (!d.marker.is_true()) {
        if (auto ms = d.marker.try_to_string()) {
            os << " ; " << *ms;
        }
    }
    return os.str();
}

} // namespace yv::resolver
