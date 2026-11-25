#include "matching/matching_engine.hpp"

#include <cassert>
#include <type_traits>

namespace lob::matching {

void MatchingEngine::apply(const Command& command) {
  std::visit(
      [this](const auto& cmd) {
        using T = std::decay_t<decltype(cmd)>;
        if constexpr (std::is_same_v<T, NewOrder>) {
          on_new(cmd);
        } else if constexpr (std::is_same_v<T, CancelOrder>) {
          on_cancel(cmd);
        } else {
          static_assert(std::is_same_v<T, ModifyOrder>);
          on_modify(cmd);
        }
      },
      command);

  // Debug builds check the whole book after every command; Release compiles this away.
  assert(book_.check_invariants());
  assert(!is_crossed());
}

bool MatchingEngine::is_crossed() const {
  const auto bid = book_.best_price(Side::Buy);
  const auto ask = book_.best_price(Side::Sell);
  return bid && ask && *bid >= *ask;
}

void MatchingEngine::on_new(const NewOrder& /*order*/) {
  // TODO(me): follow the rules in matching_engine.hpp exactly. Emit with sink_.on_event(...).
}

void MatchingEngine::on_cancel(const CancelOrder& /*cancel*/) {
  // TODO(me)
}

void MatchingEngine::on_modify(const ModifyOrder& /*modify*/) {
  // TODO(me)
}

}  // namespace lob::matching
