// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The anchor of the performance ratio gate: a small native program that never changes.
 *
 * A performance reading is divided by the time this program takes on the same machine in the same
 * window, so a faster or slower machine moves both numbers alike and only the change in Camel is
 * left in the ratio. It must not follow Camel (no Camel code, no Camel library), so an
 * improvement of the interpreter cannot move the denominator. Do not edit it: a changed anchor is a
 * new baseline for every case.
 *
 * Build, once per machine (a binary is not kept in the repository):
 *
 *     cc -O2 -o anchor test/tools/perf-ratio/anchor.c
 *
 * With no argument it is compute-bound (dependent integer and floating-point chains that never
 * leave the core), about 0.3 s of CPU. With any argument it sweeps 16 MB forty times instead, which
 * is bound by the shared cache and memory; scripts/perf-run.mjs uses the first form, and the
 * experiment tool test/tools/perf-ratio/ratio-experiment.mjs reads both.
 */
#include <stdio.h>
#include <stdlib.h>

int main(int argc, char** argv) {
    int memory = argc > 1;
    if (!memory) {
        unsigned long x = 88172645463325252UL;
        double d = 1.0;
        for (long i = 0; i < 120000000L; i++) {
            x ^= x << 13;
            x ^= x >> 7;
            x ^= x << 17;
            d = d * 1.0000000001 + (double)(x & 7) * 1e-12;
        }
        printf("%lu %f\n", x, d);
    } else {
        long n = 1L << 21;
        double* a = malloc(n * sizeof(double));
        for (long i = 0; i < n; i++) a[i] = (double)i * 0.5;
        double s = 0;
        for (int r = 0; r < 40; r++)
            for (long i = 0; i < n; i++) {
                a[i] = a[i] * 1.0000001 + 0.5;
                s += a[i];
            }
        printf("%f\n", s);
    }
    return 0;
}
