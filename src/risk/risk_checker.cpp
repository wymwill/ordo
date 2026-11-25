#include "risk/risk_checker.hpp"

namespace lob::risk {

RiskVerdict RiskChecker::check(const matching::NewOrder& /*order*/,
                               std::optional<Price> /*reference_price*/) const {
  return RiskVerdict::Accept;  // TODO(me) M6
}

void RiskChecker::on_fill(ClientId /*client*/, Side /*side*/, Qty /*qty*/) {
  // TODO(me) M6
}

std::int64_t RiskChecker::position(ClientId /*client*/) const {
  return 0;  // TODO(me) M6
}

}  // namespace lob::risk
