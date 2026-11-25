# Randomized differential tests (M1)

Drive the real engine and the `std::map` + `std::deque` reference model with the same random
operation stream, compare outputs after every op. Every run prints its seed; failing seeds get
recorded here as regression cases.
