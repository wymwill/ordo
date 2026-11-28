#include "journal/journal.hpp"

namespace lob::journal {

JournalWriter::JournalWriter(const std::filesystem::path& /*path*/) {
  // TODO
}

void JournalWriter::append(const matching::Command& /*command*/) {
  // TODO
}

void JournalWriter::flush() {
  // TODO
}

JournalReader::JournalReader(const std::filesystem::path& /*path*/) {
  // TODO
}

std::optional<matching::Command> JournalReader::next() {
  return std::nullopt;  // TODO
}

}  // namespace lob::journal
