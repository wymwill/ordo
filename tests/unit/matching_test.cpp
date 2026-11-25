#include <doctest/doctest.h>

#include <variant>

#include "matching/matching_engine.hpp"

using namespace lob::matching;

TEST_CASE("matching: a new engine has an empty book and has emitted nothing") {
  RecordingSink sink;
  const MatchingEngine engine{sink};
  CHECK(engine.book().empty());
  CHECK(sink.events.empty());
}

TEST_CASE("matching: RecordingSink keeps events in order") {
  RecordingSink sink;
  EventSink& as_base = sink;
  as_base.on_event(OrderAccepted{.id = 1});
  as_base.on_event(OrderRejected{.id = 2, .reason = RejectReason::DuplicateId});
  REQUIRE(sink.events.size() == 2);
  CHECK(std::get<OrderAccepted>(sink.events[0]).id == 1);
  CHECK(std::get<OrderRejected>(sink.events[1]).reason == RejectReason::DuplicateId);
}
