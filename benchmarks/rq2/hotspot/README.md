# Rodinia HotSpot

This port computes the 2D transient chip temperature for a fixed power grid.
Each step reads the prior temperature, applies the Rodinia north/south and
east/west diffusion terms and exchanges heat with the 80 °C ambient. A neighbor
beyond a global edge is clamped to the edge cell. Both grids are row-major and
the power values are in watts per cell.

[Rodinia's CUDA implementation](https://github.com/socal-ucr/Rodinia/blob/761c16c62c8dc20aac6814ae63f6f7095de754b4/cuda/hotspot/hotspot.cu#L174-L245)
defines the recurrence and the physical constants. It uses a 0.016 m × 0.016 m
chip, thickness 0.0005 m, conductivity 100 W/(m·K), specific heat 1.75×10⁶
J/(m³·K), capacitance factor 0.5, maximum power density 3.0×10⁶ W/m², and a
0.001 °C precision setting for deriving the time increment. The published
[run script](https://github.com/socal-ucr/Rodinia/blob/761c16c62c8dc20aac6814ae63f6f7095de754b4/cuda/hotspot/run)
uses a square 512×512 grid, two total steps, and pyramid height two.

The links are pinned to Rodinia commit `761c16c62c8d` (socal-ucr/Rodinia, 2017-11-14), distributed under
the University of Virginia BSD-style license in that repository's `LICENSE`. No Rodinia source or data file is
copied here: the port is written from the recurrence and the constants, the default data is synthetic,
and Rodinia's own inputs are read only when given with `--rodinia-inputs`.

Camel runs the same grid recurrence with one device stencil invocation per
step. The first stencil passes its resident power grid, neighbor indices and
coefficients to the host loop as ordinary arrays. Each subsequent stencil
consumes those arrays and the previous device temperature. Saving the result
reads the final grid back to the host. Rodinia groups steps within a
shared-memory CUDA block according to the pyramid height. Camel accepts
rectangular grids and zero steps, which writes the input unchanged. It keeps the
tensor recurrence in FP32. The scalar reference follows the CUDA source's
mixed-width expression where its unsuffixed literals widen intermediate values.
The small checks allow four FP32 ULP or 2×10⁻⁵ °C, whichever is larger.

## Run against Rodinia inputs

The input files contain one temperature or power value per cell. Python 3 and
NumPy are required to write NPY files. The reference recurrence itself is a
plain scalar loop.

```powershell
python benchmarks/rq2/hotspot/reference.py 512 512 2 path/to/temp_512 path/to/power_512 tmp/hotspot
camel --devices 0 --arg temperature=tmp/hotspot/temperature.npy --arg power=tmp/hotspot/power.npy --arg output=tmp/hotspot/result.npy --arg steps=2 --arg stats=false benchmarks/rq2/hotspot/hotspot.cml tiles::compile std::fvm
```

The Camel entry accepts `temperature`, `power`, and `output` NPY paths and
a nonnegative integer `steps`. The input grids must have the same nonempty
rank-two shape. The output is an FP32 grid of that shape. Pass `--arg stats=true` to print CUDA pool statistics after saving the output.

## Check small grids

```powershell
python benchmarks/rq2/hotspot/check.py --camel out/latest/bin/camel.exe --device cpu
python benchmarks/rq2/hotspot/check.py --camel out/latest/bin/camel.exe --device 0
```

The CUDA check requires a profiling build and confirms kernel launches in
addition to comparing every temperature. It checks that the rectangular,
single-row, single-column and single-cell grids use the same device transfers
as the number of steps increases. Zero steps leave the device unused.

The [preliminary timing procedure](PERFORMANCE.md) covers a 512×512 grid over two steps.
