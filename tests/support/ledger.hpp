#pragma once
// The event ledger: an independent check of the engine, built ONLY from the commands sent in
// and the events that came out. It knows nothing about how the book is stored.
//
// After every command it verifies:
//  * validation: a command is rejected iff the rules say so, with the right reason
//  * every Trade is legal: resting order exists on the other side, priced at the resting
//    price, acceptable to the aggressor, qty within both orders' open qty
//  * volume conservation: every accepted share ends up traded, cancelled or resting
//  * remainders: IOC/Market/FOK never rest; Limit remainders rest; nothing stopped early
//  * LevelUpdates agree with the final level totals and cover every level that changed
//  * the book's public view (find, depth, best_price, front, order_count) equals the ledger,
//    the book is not crossed, levels are strictly ordered and never empty
//
// It does NOT check time priority within a level (it keeps no queues): the differential test
// against the reference model catches that.

#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "book/order_book.hpp"
#include "core/types.hpp"
#include "matching/commands.hpp"
#include "matching/events.hpp"

namespace lob::testing {

struct LedgerOrder {
  OrderId id{};
  ClientId client{};
  Side side{};
  Price price{};
  Qty qty{};  ///< open qty
};

struct LedgerStats {
  std::uint64_t commands{};
  std::uint64_t accepted{};
  std::uint64_t rejected{};
  std::uint64_t trades{};
  std::uint64_t traded_qty{};
  std::uint64_t cancelled_qty{};
  std::uint64_t modifies{};
  std::uint64_t rested{};  ///< commands that left a new resting order
};

class Ledger {
 public:
  /// Applies one command's events to the ledger, then cross-checks `book`.
  /// Returns "" if consistent, otherwise a description of the first problem found.
  std::string check(const matching::Command& command, std::span<const matching::Event> events,
                    const book::OrderBook& book);

  /// Open orders according to the events. Used by the order-flow generator.
  [[nodiscard]] std::size_t live_count() const { return ids_.size(); }
  [[nodiscard]] OrderId live_id_at(std::size_t index) const { return ids_.at(index); }
  [[nodiscard]] const LedgerOrder* find(OrderId id) const;

  [[nodiscard]] const LedgerStats& stats() const { return stats_; }

 private:
  struct LevelTotal {
    std::uint64_t qty{};
    std::uint32_t count{};
    bool operator==(const LevelTotal&) const = default;
  };
  using LevelKey = std::pair<Side, Price>;
  using LevelTotals = std::map<LevelKey, LevelTotal>;

  struct Aggressor {
    OrderId id{};
    ClientId client{};
    Side side{};
    matching::OrderType type{};
    Price price{};
    Qty original{};
    Qty remaining{};
  };

  std::string process(const matching::Command& command, std::span<const matching::Event> events);
  std::string process_new(const matching::NewOrder& order, std::span<const matching::Event> ev);
  std::string process_cancel(const matching::CancelOrder& c, std::span<const matching::Event> ev);
  std::string process_modify(const matching::ModifyOrder& m, std::span<const matching::Event> ev);
  std::string process_aggressor(Aggressor aggressor, std::span<const matching::Event> events);

  std::string check_level_updates(std::span<const matching::Event> events,
                                  const LevelTotals& before, const LevelTotals& after) const;
  std::string check_book(const book::OrderBook& book, const LevelTotals& totals) const;

  [[nodiscard]] LevelTotals level_totals() const;
  [[nodiscard]] bool acceptable(const Aggressor& aggressor, Price resting_price) const;
  [[nodiscard]] std::uint64_t acceptable_qty(const Aggressor& aggressor) const;

  void insert(const LedgerOrder& order);
  void erase(OrderId id);

  std::unordered_map<OrderId, LedgerOrder> live_;
  std::vector<OrderId> ids_;                           // live ids, any order
  std::unordered_map<OrderId, std::size_t> position_;  // id -> index in ids_
  LedgerStats stats_;
};

}  // namespace lob::testing
