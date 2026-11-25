#pragma once
// Price levels, order storage and top-of-book / depth queries.
// M0 placeholder: proves the target builds, links its dependencies and is tested.

#include <string_view>

namespace lob::book {

/// Name of this module. Exists only so the skeleton has something to link and test.
[[nodiscard]] std::string_view module_name() noexcept;

}  // namespace lob::book
