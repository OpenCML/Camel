#include <array>
#include <cstdio>
#include <any>
#include "benchmark.h"
#include "queens.h"
#include "permute.h"
#include "sieve.h"
#include "mandelbrot.h"
int main() {
  printf("queens=%d\n", (int)std::any_cast<bool>(Queens().benchmark()));
  printf("permute=%d\n", std::any_cast<int32_t>(Permute().benchmark()));
  printf("sieve=%d\n", std::any_cast<int32_t>(Sieve().benchmark()));
  printf("mandelbrot400=%d\n", (int)Mandelbrot().inner_benchmark_loop(400));
  return 0;
}
