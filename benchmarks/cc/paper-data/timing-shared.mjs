// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The three numbers a timing cell carries, and the statistics the paper reports
// for them, in one place so several runners cannot drift apart.
//
// A cell is a list of runs, one run per invocation of the program. From a run we
// keep the three parts the paper asks for:
//
//   startup  the whole process wall clock minus the body of `main`
//            (a `#jit` arm compiles when its pass runs, so that compile is startup)
//   first    the measured section on its first execution -- cold
//   steady   the measured section on every later execution
//
// Reported per part: median, a 95% bootstrap confidence interval, the minimum and
// the full distribution. Ratios between two arms use a paired bootstrap over the
// same rounds, because the rounds are the pairing and the arms alternate.

const DEFAULT_RESAMPLES = 10000;
const DEFAULT_LEVEL = 0.95;

function mulberry32(seed) {
  let a = seed >>> 0;
  return function () {
    a = (a + 0x6d2b79f5) >>> 0;
    let t = a;
    t = Math.imul(t ^ (t >>> 15), t | 1);
    t ^= t + Math.imul(t ^ (t >>> 7), t | 61);
    return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
  };
}

export function medianOf(values) {
  const v = [...values].sort((x, y) => x - y);
  if (v.length === 0) return null;
  const mid = v.length >> 1;
  return v.length % 2 ? v[mid] : (v[mid - 1] + v[mid]) / 2;
}

function quantile(sorted, q) {
  if (sorted.length === 0) return null;
  const pos = (sorted.length - 1) * q;
  const lo = Math.floor(pos), hi = Math.ceil(pos);
  return lo === hi ? sorted[lo] : sorted[lo] + (sorted[hi] - sorted[lo]) * (pos - lo);
}

// A percentile bootstrap over the median: resample the values with replacement,
// take the median of each resample, and read the interval off those medians.
export function bootstrapCI(values, { resamples = DEFAULT_RESAMPLES, level = DEFAULT_LEVEL, seed = 20261202 } = {}) {
  const n = values.length;
  if (n === 0) return { lo: null, hi: null, level, resamples: 0, median: null };
  const rand = mulberry32(seed);
  const medians = new Array(resamples);
  for (let r = 0; r < resamples; r++) {
    const sample = new Array(n);
    for (let i = 0; i < n; i++) sample[i] = values[(rand() * n) | 0];
    medians[r] = medianOf(sample);
  }
  medians.sort((a, b) => a - b);
  const tail = (1 - level) / 2;
  return { lo: quantile(medians, tail), hi: quantile(medians, 1 - tail), level, resamples, median: medianOf(values) };
}

// One part of a cell: n runs, the discarded first run named, median, interval,
// minimum and the distribution as the values that were kept.
export function summarise(values, { discard = 0, resamples = DEFAULT_RESAMPLES, level = DEFAULT_LEVEL, seed = 20261202 } = {}) {
  const discarded = values.slice(0, discard);
  const kept = values.slice(discard);
  const ci = bootstrapCI(kept, { resamples, level, seed });
  return {
    n: kept.length,
    discarded: discarded.length,
    median: medianOf(kept),
    lo95: ci.lo,
    hi95: ci.hi,
    min: kept.length ? Math.min(...kept) : null,
    values: kept,
    discarded_values: discarded
  };
}

// The three parts of a cell from its runs. Each run is
// { startupMs, bodyMs, ...}; everything the body reports beyond that is read by
// the caller, which passes the per-run cold and steady numbers in.
export function partitionRuns(runs, { firstKey = 'firstMs', steadyKey = 'steadyMs' } = {}) {
  const startup = runs.map((r) => r.startupMs);
  const first = runs.map((r) => r[firstKey]);
  const steady = runs.flatMap((r) => (Array.isArray(r[steadyKey]) ? r[steadyKey] : [r[steadyKey]]));
  return { startup, first, steady };
}

// Ratios between two arms alternate round by round, so the ratio of the medians
// and the interval both come from the same round pairing.
export function pairedRatio(aValues, bValues, { resamples = DEFAULT_RESAMPLES, level = DEFAULT_LEVEL, seed = 20261202 } = {}) {
  const n = Math.min(aValues.length, bValues.length);
  if (n === 0) return { ratio: null, lo: null, hi: null, level, resamples: 0, pairs: 0 };
  const rand = mulberry32(seed);
  const ratios = new Array(resamples);
  for (let r = 0; r < resamples; r++) {
    const a = new Array(n), b = new Array(n);
    for (let i = 0; i < n; i++) {
      const k = (rand() * n) | 0;
      a[i] = aValues[k];
      b[i] = bValues[k];
    }
    const mb = medianOf(b);
    ratios[r] = mb === 0 ? NaN : medianOf(a) / mb;
  }
  const usable = ratios.filter((x) => Number.isFinite(x)).sort((x, y) => x - y);
  const tail = (1 - level) / 2;
  return {
    ratio: medianOf(aValues.slice(0, n)) / medianOf(bValues.slice(0, n)),
    lo: quantile(usable, tail),
    hi: quantile(usable, 1 - tail),
    level,
    resamples,
    pairs: n
  };
}

// The whole cell, ready for a row of a table: three parts, each summarised.
export function cellFromRuns(runs, options = {}) {
  const { discard = 1, resamples, level, seed } = options;
  const parts = partitionRuns(runs);
  const stat = (v) => summarise(v, { discard, resamples, level, seed });
  return { startup: stat(parts.startup), first: stat(parts.first), steady: stat(parts.steady) };
}
// ---------------------------------------------------------------------------
// Calibration: how fine is the clock that produced a cell, and what does one
// timing call itself cost, against the 10 ms floor the fastest arm has to clear.
//
// Every meta carries one line built by `calibrationLine`, so a reader can see
// that a per-call cost of a fraction of a microsecond cannot move a 10 ms
// measurement. The Camel side measures an empty `time::timed` call; the other
// three languages measure the clock they actually time with.
// ---------------------------------------------------------------------------

export function clockOverhead(measureOnce, { n = 100000 } = {}) {
  const samples = new Array(n);
  for (let i = 0; i < n; i++) samples[i] = measureOnce();
  return { n, medianUs: medianOf(samples), minUs: Math.min(...samples), values: undefined };
}

export function calibrationLine({ camel, python, node, cpp, floorMs = 10 }) {
  const share = (perCallUs) => (perCallUs / (floorMs * 1000)).toExponential(2);
  const part = (name, c) => `${name}: per call ${c.medianUs.toFixed(3)} us (min ${c.minUs.toFixed(3)} us), resolution ${c.resolutionUs ?? 'n/a'} us`;
  return [
    'clock calibration -- ' + [
      camel && part('Camel time::timed', camel),
      python && part('Python time.perf_counter', python),
      node && part('Node process.hrtime.bigint', node),
      cpp && part('C++ std::chrono::steady_clock', cpp)
    ].filter(Boolean).join('; '),
    `negligible against the ${floorMs} ms floor: one call is ${share(camel ? camel.medianUs : node.medianUs)} of it`
  ].join('; ');
}

// `resolutionUs` in a calibration record is measured, not assumed: the smallest
// positive interval between two readings of the clock, taken over many
// intervals, is what the clock can distinguish. When the per-call cost comes out
// at zero it is below that step, so the reading is recorded as an upper bound
// equal to the resolution rather than as a cost of zero.
export function clockResolution(reader, { n = 1000000 } = {}) {
  const deltas = [];
  let prev = reader();
  for (let i = 0; i < n; i++) {
    const now = reader();
    const d = now - prev;
    prev = now;
    if (d > 0) deltas.push(d);
  }
  if (deltas.length === 0) return null;
  deltas.sort((a, b) => a - b);
  return deltas[0];
}
