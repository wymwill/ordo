#pragma once
// TCP order gateway and UDP multicast publisher (M7).
// M0 placeholder: proves the target builds, links its dependencies and is tested.

#include <string_view>

namespace lob::net {

/// Name of this module. Exists only so the skeleton has something to link and test.
[[nodiscard]] std::string_view module_name() noexcept;

}  // namespace lob::net
