#pragma once
// Order types, matching rules and trade / book-update events.
// M0 placeholder: proves the target builds, links its dependencies and is tested.

#include <string_view>

namespace lob::matching {

/// Name of this module. Exists only so the skeleton has something to link and test.
[[nodiscard]] std::string_view module_name() noexcept;

}  // namespace lob::matching
