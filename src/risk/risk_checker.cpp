#include "risk/risk_checker.hpp"

namespace lob::risk {

RiskVerdict RiskChecker::check(const matching::NewOrder& /*order*/,
                               std::optional<Price> /*reference_price*/) const {
  return RiskVerdict::Accept;  // TODO
}

void RiskChecker::on_fill(ClientId /*client*/, Side /*side*/, Qty /*qty*/) {
  // TODO
}

std::int64_t RiskChecker::position(ClientId /*client*/) const {
  return 0;  // TODO
}

}  // namespace lob::risk
