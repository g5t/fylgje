# fylgje

Headless capture of ESS raw detector readout (`ar51` flatbuffers on Kafka) — the data
*before* the Event Formation Unit — for 3He position-sensitive-detector instruments such as
BIFROST. `fylgje-cli` consumes a time window (or runs until Ctrl-C), decodes CAEN readouts,
and writes every one to an HDF5 file with its times exactly as the packet gave them, in a
compressed dataset of about 5-7 bytes per readout. With incremental writing enabled the file is
written in SWMR mode, so it can be inspected while capture continues. Pixels, histograms and
calibration are left to the `fylgje` Python package, so a capture can be re-analysed with any
calibration.

Extracted, with history, from ECDC's
[daqlite](https://gitlab.esss.lu.se/ecdc/ess-dmsc/daqlite) `src/fylgje`; the Qt GUI was
left behind.

## Build

Dependencies: a C++17 compiler, CMake, librdkafka, HighFive (HDF5), fmt, nlohmann_json,
flatbuffers (`flatc` generates the ar51 header from `schemas/`), and GTest for the tests.
All are on conda-forge:

```sh
micromamba create -p ./env -c conda-forge cmake ninja cxx-compiler librdkafka highfive zlib fmt nlohmann_json flatbuffers gtest
cmake -S . -B build -G Ninja -DCMAKE_PREFIX_PATH=$PWD/env
cmake --build build
```

`cmake --install build --prefix $PWD/env` then puts `fylgje-cli` on that environment's `PATH`.

`pip install .` instead builds the dependencies from source with Conan (see `conanfile.py`)
and links them statically, which is how the PyPI wheels are made; release wheels are built by
cibuildwheel in `.github/workflows/wheels.yml`.

## Use

```sh
fylgje-cli -b HOST:PORT -t bifrost_detector_samples --duration 90m -o run.h5
fylgje-cli -h   # every option, time and duration formats
```

`examples/fylgje.json` is a BIFROST configuration for `-f`.

## Python

The wheel also installs a `fylgje` package for reading captures, computing pixels and
histograms, plotting them, and making an EFU calibration from a flat illumination:

```python
import numpy as np
import fylgje
from fylgje.plot import plot_histogram, plot_positions

ev = fylgje.events('run.h5')                   # adds time since the pulse, arc and triplet
cal = fylgje.Calibration.load('bifrost-calibration.json')
pixel = fylgje.pixels(ev, cal)                 # EFU pixel numbers, 0 where excluded
counts = np.bincount(pixel, minlength=13501)[1:]
signal, axes = fylgje.histogram('run.h5', 'x_p', arc=0, triplet=4)   # binned from the events
plot_histogram('run.h5', 'x_p', arc=0, triplet=4)

cal = fylgje.from_flat_illumination('flat.h5')
plot_positions('flat.h5', cal)                 # every triplet, with tube intervals shaded
cal.save('bifrost-calibration.json')           # for fylgje.pixels and the EFU
```

Files from fylgje-cli v0.1, with their stored histograms, still read. `python
tests/python/test_fylgje.py` (or pytest) checks the package against synthetic files.

Events can also come straight from Kafka, without a file, in batches shaped like
`fylgje.events`:

```python
from datetime import datetime, timedelta, timezone
start = datetime.now(timezone.utc)
with fylgje.Stream('localhost:9092', 'bifrost_detector_samples', start, start + timedelta(minutes=5)) as stream:
    for batch in stream:                       # an empty batch at least every second while waiting
        pixel = fylgje.pixels(batch, cal)
```

Without a stop time the stream runs until you break out of the loop. `kafka={...}` passes
librdkafka settings. This needs the compiled `fylgje._capture` module, which the wheel
includes; a development build puts it in `<build>/python`, for `PYTHONPATH`.

## Test

```sh
ctest --test-dir build -L mock          # in-process mock Kafka cluster
ctest --test-dir build -L integration   # ephemeral podman Kafka; needs click and python-on-whales
```
