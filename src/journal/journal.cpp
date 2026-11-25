#include "journal/journal.hpp"

namespace lob::journal {

JournalWriter::JournalWriter(const std::filesystem::path& /*path*/) {
  // TODO(me) M5
}

void JournalWriter::append(const matching::Command& /*command*/) {
  // TODO(me) M5
}

void JournalWriter::flush() {
  // TODO(me) M5
}

JournalReader::JournalReader(const std::filesystem::path& /*path*/) {
  // TODO(me) M5
}

std::optional<matching::Command> JournalReader::next() {
  return std::nullopt;  // TODO(me) M5
}

}  // namespace lob::journal
