#pragma once
#include <string>
#include <vector>
#include <memory>
namespace yv::types {
struct SourceTreeEditablePolicy { bool editable{false}; bool is_virtual{false}; };
struct InstalledPackagesProvider { virtual ~InstalledPackagesProvider()=default; };
}