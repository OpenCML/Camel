// The pinned CLBG spectral-norm program keeps its own main; this file is the shape the peer
// runner's C++ driver expects (one file, one callable entry), so the published program is
// included verbatim under a renamed main and called with the row's size. The algorithm is not
// changed: the four loops, the ten iterations and the checksum are the program's own.
#define main clbg_spectralnorm_main
#include "spectralnorm.c"
#undef main

double run_spectralnorm(int n)
{
  char size[32];
  char* argv[2];
  snprintf(size, sizeof size, "%d", n);
  argv[0] = const_cast<char*>("spectralnorm");
  argv[1] = size;
  return static_cast<double>(clbg_spectralnorm_main(2, argv));
}