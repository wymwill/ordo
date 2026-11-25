#pragma once
// Append-only input journal (M5). Every Command is written BEFORE the engine applies it.
// After a crash, replaying the journal into a fresh engine must rebuild identical state.

#include <filesystem>
#include <optional>

#include "matching/commands.hpp"

namespace lob::journal {

class JournalWriter {
 public:
  /// Opens `path` for appending, creating it if needed. Existing records are kept.
  explicit JournalWriter(const std::filesystem::path& path);

  /// Appends one record: [sequence number][command][checksum]. Sequence numbers start at 1
  /// for a new file and continue from the last valid record of an existing one.
  void append(const matching::Command& command);

  /// Makes every appended record durable (survives kill -9 and power loss) before returning.
  void flush();
};

class JournalReader {
 public:
  explicit JournalReader(const std::filesystem::path& path);

  /// Returns the next command, or nullopt at end of file. A torn or corrupt LAST record
  /// (crash mid-write) is treated as end of file; corruption anywhere earlier is an error.
  std::optional<matching::Command> next();
};

}  // namespace lob::journal
