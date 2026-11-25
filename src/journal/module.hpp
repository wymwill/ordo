#pragma once
// Append-only input journal and crash recovery (M5).
// M0 placeholder: proves the target builds, links its dependencies and is tested.

#include <string_view>

namespace lob::journal {

/// Name of this module. Exists only so the skeleton has something to link and test.
[[nodiscard]] std::string_view module_name() noexcept;

}  // namespace lob::journal
