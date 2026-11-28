# Golden tests

Replay LOBSTER sample data and compare our top levels to LOBSTER's orderbook file after every
message. `run_golden.sh` replays every day in `data/lobster/` with `apps/replay`; ctest runs
it as `golden_lobster` and reports it skipped when there is no data (CI).

Data: request a sample on lobsterdata.com, then `tools/download_data.sh <zip>`. Never committed.
