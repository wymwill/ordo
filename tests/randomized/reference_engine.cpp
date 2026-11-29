#include "reference_engine.hpp"

namespace lob::testing {

void ReferenceEngine::apply(const matching::Command& /*command*/) {
  // TODO: implement every rule in matching_engine.hpp, the dumb way.
}

std::size_t ReferenceEngine::depth(Side /*side*/, std::span<book::LevelView> /*out*/) const {
  return 0;  // TODO
}

std::size_t ReferenceEngine::order_count() const {
  return 0;  // TODO
}

}  // namespace lob::testing
