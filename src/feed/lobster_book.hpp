#pragma once
// Rebuilds NASDAQ's visible book from a LOBSTER message file that starts mid-session.
//
// A LOBSTER file starts at the open, when the book already holds orders from before the file
// (pre-market and the opening cross). Their ids never appear in a type 1 message. The only
// record of them is the first orderbook row, which is the visible book after message 1.
//
// LobsterBook seeds one placeholder order per visible level from that row. Pre-file orders
// are older than anything in the file, so placeholders sit at the front of their queue.
// A later reduce or delete that the named order cannot cover (an order we never saw, or one
// whose quantity was attributed to another order at the same price) is taken from the rest
// of that price level, placeholder first. Level totals stay exact; only which order at a
// level left while it was out of view can be misattributed, and the next message about that
// order corrects it.
//
// The message file only contains events inside the requested window of N levels, so changes
// deeper in the book are never seen. When a level rises into the window from beyond it (for
// example after the best level trades away), sync_revealed() resets it, and only it, to the
// snapshot, and counts it. Levels that were already inside the window are never touched, so
// comparing them with the snapshot is a real check.

#include <cstdint>
#include <span>

#include "book/order_book.hpp"
#include "feed/feed_event.hpp"

namespace lob::feed {

/// One level of one side of a LOBSTER orderbook row. size == 0 means "no level".
struct SnapshotLevel {
  Price price{};
  std::uint64_t size{};
};

class LobsterBook {
 public:
  /// Seeds placeholders from the first orderbook row and accounts for the first message,
  /// which that row already includes. `first` is null if message 1 changes nothing visible.
  /// Returns false if message 1 cannot be reconciled with the row.
  bool start(std::span<const SnapshotLevel> asks, std::span<const SnapshotLevel> bids,
             const FeedEvent* first);

  /// Applies one message after the first. Returns false only for events that are
  /// inconsistent with the book (for example a duplicate add or an over-reduction of a
  /// known order).
  bool apply(const FeedEvent& event);

  /// Resets levels that entered the window from beyond it to the snapshot `cur`, given the
  /// previous snapshot `prev`. A level entered from beyond if its price is worse than the
  /// last level of a full previous window. Our levels in that region that the snapshot does
  /// not show are removed. Call after apply() and before comparing. Returns the number of
  /// levels changed.
  std::size_t sync_revealed(std::span<const SnapshotLevel> prev_asks,
                            std::span<const SnapshotLevel> prev_bids,
                            std::span<const SnapshotLevel> cur_asks,
                            std::span<const SnapshotLevel> cur_bids);

  [[nodiscard]] const book::OrderBook& book() const noexcept { return book_; }

  /// Levels reset by sync_revealed() so far.
  [[nodiscard]] std::uint64_t revealed_levels() const noexcept { return revealed_levels_; }

  /// Messages for pre-file orders that were deeper than the seeded levels.
  [[nodiscard]] std::uint64_t untracked() const noexcept { return untracked_; }

  /// Messages applied to a placeholder.
  [[nodiscard]] std::uint64_t placeholder_hits() const noexcept { return placeholder_hits_; }

  /// Id used for the placeholder at (side, price). Never collides with LOBSTER ids, which
  /// are below 2^63.
  [[nodiscard]] static OrderId placeholder_id(Side side, Price price) noexcept;

 private:
  /// Removes `qty` from order `id`; whatever that order cannot cover comes from the rest of
  /// its level (see take_from_level). Counts the remainder as untracked if the level is short.
  bool remove_qty(OrderId id, Side side, Price price, Qty qty);
  /// Takes `qty` from the level at (side, price), placeholder first, then other orders
  /// (except `skip`) newest first. Returns what could not be taken.
  std::uint64_t take_from_level(Side side, Price price, std::uint64_t qty, OrderId skip);
  std::size_t sync_side(Side side, std::span<const SnapshotLevel> prev,
                        std::span<const SnapshotLevel> cur);
  void set_level(Side side, Price price, std::uint64_t qty);

  book::OrderBook book_;
  std::uint64_t untracked_ = 0;
  std::uint64_t placeholder_hits_ = 0;
  std::uint64_t revealed_levels_ = 0;
};

}  // namespace lob::feed
