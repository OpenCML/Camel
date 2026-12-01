# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""Write the MOCK data of the evaluation floats (CC2027 paper).

Every number written here is invented to show the layout of the paper before the measurements exist
(eval/DESIGN.md sec. 2, 6, 8, 11). Each CSV says "mock" in its first line. Replace a CSV with measured
data of the same columns and rerun ../render_tables.py; the plots read the CSVs directly.

The values the text quotes are those of figures/content/mock-numbers.md (agreed with the text author);
the rest is derived so that the floats agree with each other:
  * prl at 16 threads = fvm x (speed-up of panel (c) at 16 cores); C2 computes what B1 computes, C4 what A1 computes;
  * panel (a) passes through the matrix's B1 times at the matrix's problem size (N = 3200);
  * panel (b) passes through D3 (n = 64) and D1 (n = 2048).
The line counts of rewrite-native.csv are the measured counts of the earlier evaluation (E3), not mock.
Run:  python make_mock.py   (writes the CSVs next to this file)
"""
import csv
import os
import statistics

HERE = os.path.dirname(os.path.abspath(__file__))
HEADER = "# mock data: invented to show the layout; not a measurement (eval/DESIGN.md)"


def write(name, cols, rows):
    with open(os.path.join(HERE, name), "w", newline="", encoding="utf-8") as f:
        f.write(HEADER + "\n")
        w = csv.writer(f)
        w.writerow(cols)
        for r in rows:
            w.writerow(["" if v is None else v for v in r])


def r2(x):
    return None if x is None else round(x, 2)


# ------------------------------------------------------------------------------------------------
# panel (c): prl speed-up over one core of fvm (+opt) on 1..16 cores, and the parallelism read from the graph
cores = [1, 2, 4, 8, 16]
scal = {
    "C0": [0.94, 0.93, 0.92, 0.91, 0.90],
    "C1": [0.93, 1.86, 3.70, 7.60, 13.5],
    "C2": [0.93, 1.84, 3.60, 7.00, 12.6],
    "C3": [0.95, 1.86, 3.50, 6.00, 7.40],
    "C4": [0.82, 1.50, 2.20, 2.80, 3.20],
}
bound = {"C0": 1.0, "C1": 16, "C2": 400, "C3": 10, "C4": 16}
write("perf-cores.csv", ["cores"] + list(scal),
      [[c] + [scal[p][i] for p in scal] for i, c in enumerate(cores)])
write("perf-bounds.csv", ["program", "bound"], [[p, b] for p, b in bound.items()])

# ------------------------------------------------------------------------------------------------
# panel (b) first (D rows of the matrix derive from it): MLP time against the matrix side n; D3 is n = 64,
# D1 is n = 2048. Kernels grow as n^3; the interpretive overhead per operator call does not.
ns = [32, 64, 128, 256, 512, 1024, 2048]
over = {"nvm": 0.30, "fvm": 0.15, "jit": 0.11, "cpp": 0.10, "pytorch": 0.16}   # seconds of overhead for the run
kern = 900.0                                                     # seconds of kernels at n = 2048
def mlp(b, n):
    return over[b] + kern * (n / 2048) ** 3
write("perf-e-size.csv", ["n", "nvm", "fvm", "jit", "cpp", "pytorch"],
      [[n] + [round(mlp(b, n), 4) for b in over] for n in ns])
e3 = {b: mlp("nvm", 64) / mlp(b, 64) for b in over}
e1 = {b: mlp("nvm", 2048) / mlp(b, 2048) for b in over}

# ------------------------------------------------------------------------------------------------
# the matrix: speed-up over nvm (steady state); every back end runs every program
# per row: nvm seconds, nvm +opt, fvm (-opt,+opt), jit (-,+), cpp (-,+), peers (py, js, cxx, tensor)
base = {
    "A1": ("fib",             "A", 12.4, 2.0,  (2.9, 4.8), (2.8, 4.6),  (48.1, 50.0), 5.0, 31.0, 58.0, None),
    "A2": ("binary-trees",    "A", 9.8,  2.1,  (3.1, 5.0), (2.9, 4.7),  (40.2, 42.0),  5.2, 26.0, 44.0, None),
    "A3": ("Queens",          "A", 7.1,  2.1,  (3.1, 5.0), (3.0, 4.8),  (36.1, 37.5),  5.2, 22.0, 39.0, None),
    "A4": ("Permute",         "A", 8.6,  2.3,  (3.3, 5.2), (3.1, 4.9),  (37.8, 39.4),  5.5, 24.0, 41.0, None),
    "B1": ("Mandelbrot",      "B", 88.0, 1.2,  (3.6, 4.2), (19.6, 22.0), (46.2, 48.0), 3.8, 24.0, 52.0, None),
    "B2": ("NBody",           "B", 61.3, 1.1,  (3.4, 3.9), (17.9, 20.0), (36.5, 38.0), 3.3, 23.0, 47.0, None),
    "B3": ("spectral-norm",   "B", 54.0, 1.1,  (3.2, 3.7), (18.8, 21.0), (40.4, 42.0), 3.0, 24.0, 52.0, None),
    "B4": ("Sieve",           "B", 21.7, 1.2,  (3.5, 4.1), (18.8, 21.0), (39.6, 41.2),  4.0, 26.0, 44.0, None),
    "C0": ("Markov chain",    "C", 30.2, 1.3,  (3.0, 3.9), (9.6, 10.8), (24.0, 25.1),          None, None, None, None),
    "C1": ("Monte Carlo",     "C", 47.5, 1.2,  (3.3, 3.8), (10.4, 11.5), (31.0, 32.4),          None, None, None, None),
    "C2": ("Mandelbrot rows", "C", 88.0, 1.2,  (3.6, 4.2), (19.6, 22.0), (46.2, 48.0), None, None, None, None),
    "C3": ("k-fold training", "C", 36.4, 1.1,  (2.2, 2.5), (2.4, 2.7),  (2.6, 2.9),          None, None, None, None),
    "C4": ("parallel fib",    "C", 24.8, 2.0,  (2.9, 4.8), (2.8, 4.6),  (48.1, 50.0), None, None, None, None),
    "D1": ("MLP, large",      "D", round(mlp("nvm", 2048), 1), 1.01, (round(e1["fvm"], 2), 1.01), (round(e1["jit"], 2), 1.01), (round(e1["cpp"], 2), 1.01), None, None, None, 1.04),
    "D2": ("image pipeline",  "D", 64.0, 1.01, (1.08, 1.09), (1.07, 1.08), (1.09, 1.10),        None, None, None, 1.06),
    "D3": ("MLP, small",      "D", round(mlp("nvm", 64), 2), 1.05, (round(e3["fvm"], 2), round(e3["fvm"] * 1.01, 2)), (round(e3["jit"], 2), round(e3["jit"] * 1.01, 2)), (round(e3["cpp"], 2), round(e3["cpp"] * 1.01, 2)), None, None, None, round(e3["pytorch"], 2)),
}
prl_par = {"A": 0.32, "B": 0.95}      # A: task overhead on fine-grained calls; B: one sequential loop
prl_d = {"D1": (1.02, 1.03), "D2": (1.14, 1.15), "D3": (1.4, 1.42)}
expected = {"A1": "fvm", "A2": "fvm", "A3": "fvm", "A4": "fvm",
            "B1": "jit", "B2": "jit", "B3": "jit", "B4": "jit",
            "C0": "", "C1": "prl", "C2": "prl", "C3": "prl", "C4": "prl",
            "D1": "", "D2": "", "D3": ""}
tensor_peer = {"D1": "PyTorch", "D2": "NumPy", "D3": "PyTorch"}
rows = []
for pid, (name, cls, nvm, nvmopt, fvm, jit, cpp, py, js, cxx, tens) in base.items():
    if cls == "C":
        s16 = scal[pid][-1]
        prl = (fvm[0] * s16, fvm[1] * s16)
    elif cls == "D":
        prl = prl_d[pid]
    else:
        prl = (fvm[0] * prl_par[cls], fvm[1] * prl_par[cls])
    rows.append([pid, name, cls, nvm, nvmopt, fvm[0], fvm[1], jit[0], jit[1], r2(prl[0]), r2(prl[1]),
                 cpp[0], cpp[1], py, js, cxx, tens, tensor_peer.get(pid, ""), expected[pid]])
write("perf-matrix.csv",
      ["id", "name", "class", "nvm_s", "nvm_opt", "fvm", "fvm_opt", "jit", "jit_opt", "prl", "prl_opt",
       "cpp", "cpp_opt", "cpython", "node", "gxx", "tensor", "tensor_peer", "expected"], rows)
# start-up: median ms from launch to the first result (front end, stages, commits; cpp includes g++)
startup = [["nvm", 38, 60], ["fvm", 41, 63], ["jit", 95, 117], ["prl", 47, 69], ["cpp", 2900, 3120],
           ["cpython", 22, ""], ["node", 41, ""], ["gxx", 640, ""], ["tensor", 1450, ""]]
write("perf-startup.csv", ["column", "ms", "ms_opt"], startup)

# ------------------------------------------------------------------------------------------------
# panel (a): B1 total time (start-up + compile + run, with std::opt) against the image side N; the matrix
# runs B1 at N = 3200
B1 = base["B1"]
sizes = [50, 100, 200, 400, 800, 1600, 3200, 6400, 12800]
sp = {"nvm": B1[3], "fvm": B1[4][1], "jit": B1[5][1], "cpp": B1[6][1]}
st = {"nvm": 0.060, "fvm": 0.063, "jit": 0.117, "cpp": 3.12}
write("perf-b1-size.csv", ["n", "nvm", "fvm", "jit", "cpp"],
      [[n] + [round(st[b] + B1[2] * (n / 3200) ** 2 / sp[b], 4) for b in sp] for n in sizes])

# ------------------------------------------------------------------------------------------------
# H2: cumulative local rewriting (seconds per part); row = the bar's position (training 5..1, HotSpot 15..11,
# top to bottom C0, C1, C2, C3, std::jit by call count)
parts = ["read", "scalar", "tensor", "infer", "handoff"]
lr = [
    ["training", "C0", 5, 12, 96, 251, 38, 0.0],
    ["training", "C1", 4, 12, 11, 251, 38, 0.0],
    ["training", "C2", 3, 12, 11, 19, 38, 2.4],
    ["training", "C3", 2, 12, 11, 19, 9, 2.6],
    ["training", "Rjit", 1, 12, 41, 251, 38, 0.0],
    ["HotSpot", "C0", 15, 6, 22, 160, 0, 0.0],
    ["HotSpot", "C1", 14, 6, 4, 160, 0, 0.0],
    ["HotSpot", "C2", 13, 6, 4, 14, 0, 3.0],
    ["HotSpot", "C3", 12, "nan", "nan", "nan", "nan", "nan"],
    ["HotSpot", "Rjit", 11, 6, 10, 160, 0, 0.0],
]
write("local-rewrite.csv", ["program", "config", "row"] + parts, lr)

# ------------------------------------------------------------------------------------------------
# RQ3: libraries written as rule sets
lib = [
    ["differentiation", 410, 96, "reinterp, split, transpose", "finite differences and JAX", "gradient / forward", "2.4--3.8x", "residuals / forward", "1.9x"],
    ["quantization", 24, 3, "rewrite", "accuracy bound of 1 point", "accuracy loss", "0.4 pt", "", ""],
    ["ONNX export", 520, 88, "reinterp", "ONNX Runtime against nvm", "largest error", "2.4e-7", "", ""],
    ["eqsat optimizer", 140, 61, "saturate, extract", "same graph as the native passes", "saturation time", "0.8 s", "", ""],
    ["batching", 230, 54, "reinterp", "equal to the per-example loop", "speed-up over the loop", "6.4x", "", ""],
]
write("libraries.csv", ["library", "lines", "rules", "operators", "contract", "metric", "value", "metric2", "value2"], lib)

# eqsat against greedy on the class-E programs, relative to the unoptimized program; saturation time in
# seconds and as a share of the unoptimized run of the matrix
runs = {"D1": base["D1"][2], "D2": base["D2"][2], "D3": base["D3"][2]}
sat_s = {"D1": 1.2, "D2": 0.8, "D3": 0.4}
eq = [
    ["D1", 0.84, 0.75, 0.95, 0.88, round(sat_s["D1"] / runs["D1"], 4), sat_s["D1"]],
    ["D2", 0.79, 0.70, 0.93, 0.86, round(sat_s["D2"] / runs["D2"], 4), sat_s["D2"]],
    ["D3", 0.82, 0.73, 0.943, 0.877, round(sat_s["D3"] / runs["D3"], 4), sat_s["D3"]],
]
write("rewrite-eqsat.csv", ["program", "cost_greedy", "cost_eqsat", "time_greedy", "time_eqsat",
                            "time_saturation", "saturation_s"], eq)
# optimizers written in Lang against their C++ native counterparts. lines and same_graph_pct are the measured
# counts of the earlier evaluation (E3); time_ratio (optimizer time, Lang / C++) and run_ratio (run time of the
# optimized program, Lang-optimized / C++-optimized) are mock
nat = [
    ["fold", 47, 423, 87.7, 7.4, 1.02],
    ["cse", 57, 102, 95.2, 6.5, 1.01],
    ["dce", 26, 81, 99.8, 4.1, 1.00],
]
write("rewrite-native.csv", ["stage", "lines_lang", "lines_cxx", "same_graph_pct", "time_ratio", "run_ratio"], nat)

# ------------------------------------------------------------------------------------------------
# stage faults: root causes found on the pinned version, and injected faults
roots = [
    ["std::opt", "fold", "wrong value", "two calls that print run in swapped order", 1, "difftest"],
    ["std::opt", "fold", "rejected at commit", "a read across regions", 2, "commit"],
    ["std::opt", "inline", "wrong value", "a line printed twice", 1, "difftest"],
    ["std::opt", "cse", "wrong value", "two reads merged across a write", 1, "difftest"],
    ["std::opt", "dce", "wrong value", "a call that prints is dropped", 1, "difftest"],
    ["std::opt", "algebra", "rejected at commit", "a region port its graph lacks", 1, "commit"],
    ["std::opt", "fixpoint", "crash", "assertion in the fixpoint driver", 1, "difftest"],
    ["other", "std::macro", "wrong value", "a call with an effect evaluated twice", 1, "difftest"],
    ["back end", "std::prl", "wrong value", "printing calls run out of order", 1, "difftest"],
    ["back end", "std::cpp", "failed build", "generated C++ does not compile", 1, "difftest"],
]
write("stage-faults-roots.csv", ["group", "where", "symptom", "cause", "root_causes", "caught_by"], roots)
inj = [
    ["invalid graph", "edge to a port that does not exist", 10, 10, ""],
    ["invalid graph", "node referenced across graphs", 10, 10, ""],
    ["invalid graph", "node outside its region's owner", 10, 10, ""],
    ["invalid graph", "port type mismatch", 10, 10, ""],
    ["invalid graph", "effect outside the signature", 10, 10, ""],
    ["invalid graph", "conflicting accesses left unordered", 10, 10, ""],
    ["valid graph, wrong meaning", "changed operator (+ for -)", 20, 0, 20],
    ["valid graph, wrong meaning", "reversed effect-order edge", 20, 0, 20],
]
write("stage-faults-injected.csv", ["kind", "fault", "injected", "caught_commit", "caught_difftest"], inj)

# ------------------------------------------------------------------------------------------------
# summary of the numbers the text quotes, recomputed from the rows above
def med(ids, col):
    i = {"nvm_opt": 4, "fvm": 5, "fvm_opt": 6, "jit": 7, "jit_opt": 8, "cpp": 11, "cpp_opt": 12,
         "cpython": 13, "node": 14, "gxx": 15}[col]
    return statistics.median(r[i] for r in rows if r[0] in ids and r[i] is not None)
A = ["A1", "A2", "A3", "A4"]; B = ["B1", "B2", "B3", "B4"]; D = ["A1", "A2", "A3", "A4", "B1", "B2", "B3", "B4"]
print("A: fvm %.2f/%.2f  CPython %.2f  nvm+opt %.2f" % (med(A, "fvm"), med(A, "fvm_opt"), med(A, "cpython"), med(A, "nvm_opt")))
print("B: jit %.2f/%.2f  Node %.2f" % (med(B, "jit"), med(B, "jit_opt"), med(B, "node")))
print("D: cpp %.2f/%.2f  g++ %.2f" % (med(D, "cpp"), med(D, "cpp_opt"), med(D, "gxx")))
print("D3: fvm %.2f jit %.2f pytorch %.2f; D1 nvm %.1f s" % (e3["fvm"], e3["jit"], e3["pytorch"], mlp("nvm", 2048)))
# crossovers of panel (a)
T = B1[2]
x1 = (st["jit"] - st["fvm"]) / (T * (1 / sp["fvm"] - 1 / sp["jit"]))
x2 = (st["cpp"] - st["jit"]) / (T * (1 / sp["jit"] - 1 / sp["cpp"]))
print("panel (a): jit passes fvm at N = %.0f, cpp passes jit at N = %.0f" % (3200 * x1 ** 0.5, 3200 * x2 ** 0.5))
print("mock CSVs written to", HERE)
