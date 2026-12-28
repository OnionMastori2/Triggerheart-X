# tools/sh4

- `sh4dis.py`: SH-4 decoder (full integer + FPU + SH-4 extensions). `python sh4dis.py <bin> <hex addr> [count]` prints a listing.
- `analyze.py`: function discovery and call graph (README §5.1). See `docs/analysis-m1.md`.
- `name_functions.py`: names library functions from their error and version strings (README §5.2).
- `hwmap.py`: tags functions by the hardware registers they touch and their vector-FPU use (README §5.2 step 4).
- `fninfo.py`: one-screen summary of a function (hardware, strings, constants, callees, listing) for naming by hand.
- `../recomp/`: the recompiler (`recomp.py`, `lift.py`); see `docs/recompiler.md`.
