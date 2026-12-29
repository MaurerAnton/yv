#include "yv/types.hpp"

#include <algorithm>

namespace yv::types {

// ============================================================================
// BuildIsolation
// ============================================================================

bool BuildIsolation::includes(const yv::PackageName& name) const noexcept {
    switch (kind) {
        case Kind::Isolated:
            return false;
        case Kind::Shared:
            return true;
        case Kind::SharedPackage:
            return std::find(packages.begin(), packages.end(), name) != packages.end();
    }
    return false;
}

std::string BuildIsolation::to_string() const {
    switch (kind) {
        case Kind::Isolated:
            return "isolated";
        case Kind::Shared:
            return "shared";
        case Kind::SharedPackage: {
            std::string out = "shared-packages(";
            for (std::size_t i = 0; i < packages.size(); ++i) {
                if (i > 0) out += ", ";
                out += packages[i].as_str();
            }
            out += ")";
            return out;
        }
    }
    return "isolated";
}

// ============================================================================
// HashStrategy
// ============================================================================

std::string_view hash_strategy_to_string(HashStrategy strategy) noexcept {
    switch (strategy) {
        case HashStrategy::None:
            return "none";
        case HashStrategy::Generate:
            return "generate";
        case HashStrategy::Validate:
            return "validate";
        case HashStrategy::ValidateArchive:
            return "validate-archive";
    }
    return "none";
}

bool hash_strategy_requires_hashes(HashStrategy strategy) noexcept {
    return strategy == HashStrategy::Validate || strategy == HashStrategy::ValidateArchive;
}

bool hash_strategy_generates_hashes(HashStrategy strategy) noexcept {
    return strategy == HashStrategy::Generate || strategy == HashStrategy::Validate ||
           strategy == HashStrategy::ValidateArchive;
}

// ============================================================================
// InFlight
// ============================================================================

bool InFlight::register_download(const yv::dist::DistributionId& id) {
    return downloads_.register_key(id);
}

void InFlight::complete_download(const yv::dist::DistributionId& id, InFlightResult result) {
    downloads_.done(id, std::move(result));
}

std::optional<InFlightResult> InFlight::get_download(const yv::dist::DistributionId& id) const {
    return downloads_.get(id);
}

InFlightResult InFlight::wait_download(const yv::dist::DistributionId& id) {
    return downloads_.wait(id);
}

bool InFlight::register_build(const yv::dist::DistributionId& id) {
    return builds_.register_key(id);
}

void InFlight::complete_build(const yv::dist::DistributionId& id, InFlightResult result) {
    builds_.done(id, std::move(result));
}

std::optional<InFlightResult> InFlight::get_build(const yv::dist::DistributionId& id) const {
    return builds_.get(id);
}

InFlightResult InFlight::wait_build(const yv::dist::DistributionId& id) {
    return builds_.wait(id);
}

void InFlight::clear() {
    downloads_ = Map{};
    builds_ = Map{};
}

// ============================================================================
// BuildStack
// ============================================================================

bool BuildStack::contains(const yv::dist::DistributionId& id) const {
    std::lock_guard<std::mutex> lk(mtx_);
    return stack_.find(id) != stack_.end();
}

bool BuildStack::push(const yv::dist::DistributionId& id) {
    std::lock_guard<std::mutex> lk(mtx_);
    auto [it, inserted] = stack_.insert(id);
    return inserted;
}

void BuildStack::pop(const yv::dist::DistributionId& id) {
    std::lock_guard<std::mutex> lk(mtx_);
    stack_.erase(id);
}

std::size_t BuildStack::size() const noexcept {
    std::lock_guard<std::mutex> lk(mtx_);
    return stack_.size();
}

void BuildStack::clear() {
    std::lock_guard<std::mutex> lk(mtx_);
    stack_.clear();
}

} // namespace yv::types
