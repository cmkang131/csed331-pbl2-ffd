CXX      := g++
CXXFLAGS := -std=c++17 -O2 -Wall -Wextra -Wpedantic

.PHONY: all test run bench clean

all: ffd_scheduler test_ffd

ffd_scheduler: ffd.cpp main.cpp scheduler.hpp
	$(CXX) $(CXXFLAGS) ffd.cpp main.cpp -o ffd_scheduler

test_ffd: ffd.cpp test_ffd.cpp scheduler.hpp
	$(CXX) $(CXXFLAGS) ffd.cpp test_ffd.cpp -o test_ffd

test: test_ffd
	./test_ffd

run: ffd_scheduler
	./ffd_scheduler --case12 --json-out case12_plan.json

bench: ffd_scheduler
	./ffd_scheduler --bench

clean:
	rm -f ffd_scheduler test_ffd case12_plan.json heuristic_scale.csv
