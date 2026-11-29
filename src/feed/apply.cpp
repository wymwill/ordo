#include <type_traits>

#include "feed/feed_event.hpp"

namespace lob::feed {

bool apply(const FeedEvent& event, book::OrderBook& book) {
  return std::visit(
      [&book](const auto& e) -> bool {
        using T = std::decay_t<decltype(e)>;
        if constexpr (std::is_same_v<T, FeedAdd>) {
          return book.add(book::RestingOrder{
              .id = e.id, .client = 0, .side = e.side, .price = e.price, .qty = e.qty});
        } else if constexpr (std::is_same_v<T, FeedReduce>) {
          return book.reduce(e.id, e.qty);
        } else if constexpr (std::is_same_v<T, FeedDelete>) {
          return book.remove(e.id);
        } else {
          static_assert(std::is_same_v<T, FeedReplace>);
          const book::RestingOrder* old = book.find(e.old_id);
          if (old == nullptr || e.qty == 0) return false;
          if (e.new_id != e.old_id && book.find(e.new_id) != nullptr) return false;
          const Side side = old->side;
          book.remove(e.old_id);
          return book.add(book::RestingOrder{
              .id = e.new_id, .client = 0, .side = side, .price = e.price, .qty = e.qty});
        }
      },
      event);
}

}  // namespace lob::feed
