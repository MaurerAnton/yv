#include "yv/distribution_types/id.hpp"
#include "yv/extract.hpp"

#include <sstream>

namespace yv::dist {

std::string DistributionId::digest() const {
    // Детерминированный sha256 по канонической строке: package + разделитель + resource.
    std::ostringstream oss;
    oss << package_.name() << '\0' << package_.version() << '\0'
        << static_cast<int>(resource_.kind()) << '\0' << resource_.value();
    return yv::extract::sha256_hex(oss.str());
}

std::string DistributionId::short_hash() const {
    auto hex = digest();
    return hex.substr(0, 16);
}

} // namespace yv::dist
