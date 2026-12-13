// One scenario per rule in matching_engine.hpp, checking the exact event sequence.

#include <doctest/doctest.h>

#include "scenario.hpp"

using namespace lob;
using namespace lob::matching;
using namespace lob::testing;

namespace {
constexpr Side Buy = Side::Buy;
constexpr Side Sell = Side::Sell;
}  // namespace

TEST_SUITE("matching: validation") {
  TEST_CASE("zero qty is rejected") {
    Exchange ex;
    CHECK_EVENTS(ex.run(limit(1, Buy, 0, 100)), rejected(1, RejectReason::InvalidQty));
    CHECK(ex.book().empty());
  }

  TEST_CASE("non-positive price is rejected for priced order types") {
    Exchange ex;
    CHECK_EVENTS(ex.run(limit(1, Buy, 10, 0)), rejected(1, RejectReason::InvalidPrice));
    CHECK_EVENTS(ex.run(limit(2, Sell, 10, -5)), rejected(2, RejectReason::InvalidPrice));
    CHECK_EVENTS(ex.run(ioc(3, Buy, 10, 0)), rejected(3, RejectReason::InvalidPrice));
    CHECK_EVENTS(ex.run(fok(4, Buy, 10, 0)), rejected(4, RejectReason::InvalidPrice));
    CHECK(ex.book().empty());
  }

  TEST_CASE("qty is validated before price") {
    Exchange ex;
    CHECK_EVENTS(ex.run(limit(1, Buy, 0, 0)), rejected(1, RejectReason::InvalidQty));
  }

  TEST_CASE("a market order ignores its price") {
    Exchange ex;
    ex.setup({limit(1, Sell, 5, 100)});
    CHECK_EVENTS(ex.run(market(2, Buy, 5)), accepted(2), trade(2, 1, Buy, 5, 100),
                 level(Sell, 100, 0));
  }

  TEST_CASE("an id that is resting is a duplicate") {
    Exchange ex;
    ex.setup({limit(1, Buy, 10, 100)});
    CHECK_EVENTS(ex.run(limit(1, Sell, 5, 200)), rejected(1, RejectReason::DuplicateId));
    REQUIRE(ex.book().find(1) != nullptr);
    CHECK(ex.book().find(1)->side == Buy);  // the original is untouched
  }

  TEST_CASE("an id may be reused once its order is gone") {
    Exchange ex;
    ex.setup({limit(1, Buy, 10, 100), cancel(1)});
    CHECK_EVENTS(ex.run(limit(1, Sell, 5, 200)), accepted(1), level(Sell, 200, 5));
  }
}

TEST_SUITE("matching: limit orders") {
  TEST_CASE("a limit order into an empty book rests") {
    Exchange ex;
    CHECK_EVENTS(ex.run(limit(1, Buy, 10, 100)), accepted(1), level(Buy, 100, 10));
    CHECK(ex.book().best_price(Buy) == 100);
    REQUIRE(ex.book().front(Buy) != nullptr);
    CHECK(ex.book().front(Buy)->id == 1);
  }

  TEST_CASE("orders that do not cross both rest") {
    Exchange ex;
    ex.setup({limit(1, Buy, 10, 100)});
    CHECK_EVENTS(ex.run(limit(2, Sell, 10, 101)), accepted(2), level(Sell, 101, 10));
    CHECK(ex.book().order_count() == 2);
    CHECK_FALSE(ex.engine.is_crossed());
  }

  TEST_CASE("full fill trades at the RESTING price") {
    Exchange ex;
    ex.setup({limit(1, Sell, 5, 100)});
    CHECK_EVENTS(ex.run(limit(2, Buy, 5, 105)), accepted(2), trade(2, 1, Buy, 5, 100),
                 level(Sell, 100, 0));
    CHECK(ex.book().empty());
  }

  TEST_CASE("partial fill of the resting order keeps the rest in place") {
    Exchange ex;
    ex.setup({limit(1, Sell, 10, 100)});
    CHECK_EVENTS(ex.run(limit(2, Buy, 4, 100)), accepted(2), trade(2, 1, Buy, 4, 100),
                 level(Sell, 100, 6));
    REQUIRE(ex.book().find(1) != nullptr);
    CHECK(ex.book().find(1)->qty == 6);
  }

  TEST_CASE("the aggressor's remainder rests at its own price") {
    Exchange ex;
    ex.setup({limit(1, Sell, 4, 100)});
    CHECK_EVENTS(ex.run(limit(2, Buy, 10, 101)), accepted(2), trade(2, 1, Buy, 4, 100),
                 level(Sell, 100, 0), level(Buy, 101, 6));
    CHECK(ex.book().best_price(Buy) == 101);
    CHECK_FALSE(ex.book().best_price(Sell).has_value());
  }

  TEST_CASE("price priority: the better price trades first") {
    Exchange ex;
    ex.setup({limit(1, Sell, 5, 102), limit(2, Sell, 5, 101)});
    CHECK_EVENTS(ex.run(limit(3, Buy, 6, 102)), accepted(3), trade(3, 2, Buy, 5, 101),
                 level(Sell, 101, 0), trade(3, 1, Buy, 1, 102), level(Sell, 102, 4));
  }

  TEST_CASE("time priority: at one price the older order trades first") {
    Exchange ex;
    ex.setup({limit(1, Sell, 5, 100), limit(2, Sell, 5, 100)});
    CHECK_EVENTS(ex.run(limit(3, Buy, 7, 100)), accepted(3), trade(3, 1, Buy, 5, 100),
                 level(Sell, 100, 5), trade(3, 2, Buy, 2, 100), level(Sell, 100, 3));
  }

  TEST_CASE("a limit order stops at its limit and rests the remainder") {
    Exchange ex;
    ex.setup({limit(1, Sell, 5, 100), limit(2, Sell, 5, 101)});
    CHECK_EVENTS(ex.run(limit(3, Buy, 8, 100)), accepted(3), trade(3, 1, Buy, 5, 100),
                 level(Sell, 100, 0), level(Buy, 100, 3));
    CHECK(ex.book().best_price(Buy) == 100);
    CHECK(ex.book().best_price(Sell) == 101);
  }

  TEST_CASE("sell aggressor walks the bids from the highest") {
    Exchange ex;
    ex.setup({limit(1, Buy, 5, 100), limit(2, Buy, 5, 99)});
    CHECK_EVENTS(ex.run(limit(3, Sell, 7, 99)), accepted(3), trade(3, 1, Sell, 5, 100),
                 level(Buy, 100, 0), trade(3, 2, Sell, 2, 99), level(Buy, 99, 3));
  }

  TEST_CASE("self-trades are allowed (no prevention yet)") {
    Exchange ex;
    ex.setup({limit(1, Sell, 5, 100, /*client=*/7)});
    CHECK_EVENTS(ex.run(limit(2, Buy, 5, 100, /*client=*/7)), accepted(2), trade(2, 1, Buy, 5, 100),
                 level(Sell, 100, 0));
  }
}

TEST_SUITE("matching: market, IOC, FOK") {
  TEST_CASE("market order sweeps levels and cancels what is left") {
    Exchange ex;
    ex.setup({limit(1, Sell, 3, 100), limit(2, Sell, 3, 101)});
    CHECK_EVENTS(ex.run(market(3, Buy, 10)), accepted(3), trade(3, 1, Buy, 3, 100),
                 level(Sell, 100, 0), trade(3, 2, Buy, 3, 101), level(Sell, 101, 0),
                 cancelled(3, 4, CancelReason::MarketNoLiquidity));
    CHECK(ex.book().empty());
  }

  TEST_CASE("market order into an empty side is cancelled whole") {
    Exchange ex;
    CHECK_EVENTS(ex.run(market(1, Sell, 10)), accepted(1),
                 cancelled(1, 10, CancelReason::MarketNoLiquidity));
  }

  TEST_CASE("a fully filled market order emits no cancel") {
    Exchange ex;
    ex.setup({limit(1, Buy, 10, 100)});
    CHECK_EVENTS(ex.run(market(2, Sell, 4)), accepted(2), trade(2, 1, Sell, 4, 100),
                 level(Buy, 100, 6));
  }

  TEST_CASE("IOC trades what crosses and cancels the rest instead of resting") {
    Exchange ex;
    ex.setup({limit(1, Sell, 3, 100), limit(2, Sell, 3, 102)});
    CHECK_EVENTS(ex.run(ioc(3, Buy, 10, 101)), accepted(3), trade(3, 1, Buy, 3, 100),
                 level(Sell, 100, 0), cancelled(3, 7, CancelReason::IocRemainder));
    CHECK(ex.book().best_price(Sell) == 102);
    CHECK_FALSE(ex.book().best_price(Buy).has_value());
  }

  TEST_CASE("IOC that crosses nothing is cancelled whole") {
    Exchange ex;
    ex.setup({limit(1, Sell, 3, 105)});
    CHECK_EVENTS(ex.run(ioc(2, Buy, 10, 100)), accepted(2),
                 cancelled(2, 10, CancelReason::IocRemainder));
  }

  TEST_CASE("FOK that cannot fill completely does nothing") {
    Exchange ex;
    ex.setup({limit(1, Sell, 3, 100), limit(2, Sell, 3, 102)});
    // Only 3 is available at <= 101, the 102 level is not acceptable.
    CHECK_EVENTS(ex.run(fok(3, Buy, 5, 101)), accepted(3),
                 cancelled(3, 5, CancelReason::FokNotFillable));
    CHECK(ex.book().order_count() == 2);
    REQUIRE(ex.book().find(1) != nullptr);
    CHECK(ex.book().find(1)->qty == 3);
  }

  TEST_CASE("FOK fills across several levels when enough is available") {
    Exchange ex;
    ex.setup({limit(1, Sell, 3, 100), limit(2, Sell, 3, 101)});
    CHECK_EVENTS(ex.run(fok(3, Buy, 5, 101)), accepted(3), trade(3, 1, Buy, 3, 100),
                 level(Sell, 100, 0), trade(3, 2, Buy, 2, 101), level(Sell, 101, 1));
  }

  TEST_CASE("FOK for exactly the available qty fills") {
    Exchange ex;
    ex.setup({limit(1, Buy, 4, 100)});
    CHECK_EVENTS(ex.run(fok(2, Sell, 4, 100)), accepted(2), trade(2, 1, Sell, 4, 100),
                 level(Buy, 100, 0));
  }
}

TEST_SUITE("matching: cancel") {
  TEST_CASE("cancel removes the order and reports its open qty") {
    Exchange ex;
    ex.setup({limit(1, Buy, 10, 100), limit(2, Buy, 5, 100)});
    CHECK_EVENTS(ex.run(cancel(1)), cancelled(1, 10, CancelReason::UserRequested),
                 level(Buy, 100, 5));
    CHECK(ex.book().find(1) == nullptr);
  }

  TEST_CASE("cancel of a partially filled order cancels only what is open") {
    Exchange ex;
    ex.setup({limit(1, Sell, 10, 100), limit(2, Buy, 4, 100)});
    CHECK_EVENTS(ex.run(cancel(1)), cancelled(1, 6, CancelReason::UserRequested),
                 level(Sell, 100, 0));
    CHECK(ex.book().empty());
  }

  TEST_CASE("cancel of an unknown or finished order is rejected") {
    Exchange ex;
    CHECK_EVENTS(ex.run(cancel(9)), rejected(9, RejectReason::UnknownId));
    ex.setup({limit(1, Sell, 5, 100), limit(2, Buy, 5, 100)});  // 1 fully filled
    CHECK_EVENTS(ex.run(cancel(1)), rejected(1, RejectReason::UnknownId));
  }
}

TEST_SUITE("matching: modify") {
  TEST_CASE("qty down at the same price keeps priority") {
    Exchange ex;
    ex.setup({limit(1, Buy, 10, 100), limit(2, Buy, 10, 100)});
    CHECK_EVENTS(ex.run(modify(1, 4, 100)), modified(1, 4, 100, true), level(Buy, 100, 14));
    REQUIRE(ex.book().front(Buy) != nullptr);
    CHECK(ex.book().front(Buy)->id == 1);
    // Order 1 is still first in the queue.
    CHECK_EVENTS(ex.run(limit(3, Sell, 5, 100)), accepted(3), trade(3, 1, Sell, 4, 100),
                 level(Buy, 100, 10), trade(3, 2, Sell, 1, 100), level(Buy, 100, 9));
  }

  TEST_CASE("unchanged qty and price keeps priority and changes no level") {
    Exchange ex;
    ex.setup({limit(1, Buy, 10, 100)});
    CHECK_EVENTS(ex.run(modify(1, 10, 100)), modified(1, 10, 100, true));
  }

  TEST_CASE("qty up loses priority") {
    Exchange ex;
    ex.setup({limit(1, Buy, 5, 100), limit(2, Buy, 5, 100)});
    CHECK_EVENTS(ex.run(modify(1, 6, 100)), modified(1, 6, 100, false), level(Buy, 100, 5),
                 level(Buy, 100, 11));
    REQUIRE(ex.book().front(Buy) != nullptr);
    CHECK(ex.book().front(Buy)->id == 2);
  }

  TEST_CASE("price change loses priority even with less qty") {
    Exchange ex;
    ex.setup({limit(1, Buy, 5, 99), limit(2, Buy, 5, 100)});
    CHECK_EVENTS(ex.run(modify(1, 3, 100)), modified(1, 3, 100, false), level(Buy, 99, 0),
                 level(Buy, 100, 8));
    REQUIRE(ex.book().front(Buy) != nullptr);
    CHECK(ex.book().front(Buy)->id == 2);
  }

  TEST_CASE("a re-priced order can trade immediately, without a second Accepted") {
    Exchange ex;
    ex.setup({limit(1, Buy, 5, 99), limit(2, Sell, 3, 101)});
    CHECK_EVENTS(ex.run(modify(1, 5, 101)), modified(1, 5, 101, false), level(Buy, 99, 0),
                 trade(1, 2, Buy, 3, 101), level(Sell, 101, 0), level(Buy, 101, 2));
  }

  TEST_CASE("invalid modifies are rejected and change nothing") {
    Exchange ex;
    CHECK_EVENTS(ex.run(modify(9, 5, 100)), rejected(9, RejectReason::UnknownId));
    ex.setup({limit(1, Buy, 10, 100)});
    CHECK_EVENTS(ex.run(modify(1, 0, 100)), rejected(1, RejectReason::InvalidQty));
    CHECK_EVENTS(ex.run(modify(1, 5, 0)), rejected(1, RejectReason::InvalidPrice));
    CHECK_EVENTS(ex.run(modify(9, 0, 0)), rejected(9, RejectReason::UnknownId));
    REQUIRE(ex.book().find(1) != nullptr);
    CHECK(ex.book().find(1)->qty == 10);
  }
}

TEST_CASE("matching: RecordingSink keeps events in order") {
  RecordingSink sink;
  EventSink& as_base = sink;
  as_base.on_event(OrderAccepted{.id = 1});
  as_base.on_event(OrderRejected{.id = 2, .reason = RejectReason::DuplicateId});
  REQUIRE(sink.events.size() == 2);
  CHECK(sink.events[0] == accepted(1));
  CHECK(sink.events[1] == rejected(2, RejectReason::DuplicateId));
}

namespace {

/// A non-virtual sink: receives each concrete event type and records it.
struct DirectSink {
  template <class E>
  void on_event(const E& event) {
    events.emplace_back(event);
  }
  std::vector<Event> events;
};

}  // namespace

TEST_CASE("matching: an engine with a concrete sink emits the same events as MatchingEngine") {
  const std::vector<Command> commands = {
      limit(1, Sell, 5, 101),
      limit(2, Sell, 5, 102),
      limit(3, Buy, 4, 100),
      limit(4, Buy, 8, 102),
      ioc(5, Sell, 9, 99),
      modify(3, 2, 100),
      cancel(3),
      fok(6, Buy, 100, 200),
      market(7, Sell, 1),
      cancel(42),
  };
  RecordingSink recording;
  MatchingEngine virtual_engine{recording};
  DirectSink direct;
  BasicMatchingEngine<DirectSink> direct_engine{direct};
  for (const Command& command : commands) {
    virtual_engine.apply(command);
    direct_engine.apply(command);
  }
  CHECK(direct.events.size() > commands.size());
  CHECK(direct.events == recording.events);
  CHECK(direct_engine.book().order_count() == virtual_engine.book().order_count());
}
