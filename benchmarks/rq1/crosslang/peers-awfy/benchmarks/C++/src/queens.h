#pragma once

#include <algorithm>
#include <any>

#include "benchmark.h"

class Queens : public Benchmark {
 private:
  bool* free_maxs{nullptr};
  bool* free_rows{nullptr};
  bool* free_mins{nullptr};
  int32_t* queen_rows{nullptr};

  int32_t queens() {
    free_rows = new bool[12];
    std::fill_n(free_rows, 12, true);
    free_maxs = new bool[24];
    std::fill_n(free_maxs, 24, true);
    free_mins = new bool[24];
    std::fill_n(free_mins, 24, true);
    queen_rows = new int32_t[12];
    std::fill_n(queen_rows, 12, -1);

    const int32_t result = place_queen(0);

    delete[] free_rows;
    delete[] free_maxs;
    delete[] free_mins;
    delete[] queen_rows;

    return result;
  }

  int32_t place_queen(int32_t c) {
    int32_t total = 0;
    for (int32_t r = 0; r < 12; r += 1) {
      if (get_row_column(r, c)) {
        queen_rows[r] = c;
        set_row_column(r, c, false);

        if (c == 11) {
          total += 1;
        } else {
          total += place_queen(c + 1);
        }

        set_row_column(r, c, true);
      }
    }
    return total;
  }

  bool get_row_column(int32_t r, int32_t c) {
    return free_rows[r] && free_maxs[c + r] && free_mins[c - r + 11];
  }

  void set_row_column(int32_t r, int32_t c, bool v) {
    free_rows[r] = v;
    free_maxs[c + r] = v;
    free_mins[c - r + 11] = v;
  }

 public:
  std::any benchmark() override {
    return queens();
  }

  bool verify_result(std::any result) override {
    return 14200 == std::any_cast<int32_t>(result);
  }
};
