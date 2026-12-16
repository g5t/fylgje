"""Checks for the fylgje Python package against a synthetic fylgje-cli file; run with pytest or directly"""
import json
import sys
import tempfile
from pathlib import Path

import h5py
import numpy as np

sys.path.insert(0, str(Path(__file__).parents[2] / 'python'))
import fylgje  # noqa: E402
from fylgje import calibration, data  # noqa: E402

# fylgje-cli v0.1 rows; the tests using it check old files still read
MESSAGE = np.dtype([('fiber', 'i4'), ('group', 'i4'), ('a', 'i4'), ('b', 'i4'),
                    ('time', 'f8'), ('high', 'u4'), ('low', 'u4')])
# from v0.2: raw times, as bifrost::message_file_type
RAW = np.dtype([('event_high', 'u4'), ('event_low', 'u4'), ('pulse_high', 'u4'), ('pulse_low', 'u4'),
                ('prev_pulse_high', 'u4'), ('prev_pulse_low', 'u4'), ('a', 'i2'), ('b', 'i2'),
                ('fiber', 'u1'), ('group', 'u1')])


def write_capture(path, rows, dtype=MESSAGE):
    with h5py.File(path, 'w') as f:
        f.create_group('fylgje/events').create_dataset('messages', data=np.array(rows, dtype=dtype))


def raw_row(a, b, fiber=3, group=7, event=(100, 5_000), pulse=(100, 5_000), prev=(99, 5_000)):
    """one v0.2 row; fiber 3 and group 7 are arc 2, triplet 4"""
    return (*event, *pulse, *prev, a, b, fiber, group)


def test_events_and_position(tmp):
    # fiber 3 -> module 1, group 7 -> arc 2, type 1: triplet 4
    rows = [(3, 7, 100, 300, 0.0, 0, 0)] * 5 + [(0, 0, 1, 1, 0.0, 0, 0)]
    path = tmp / 'capture.h5'
    write_capture(path, rows)
    ev = fylgje.events(path)
    assert list(ev['arc']) == [2] * 5 + [0] and list(ev['triplet']) == [4] * 5 + [0]
    counts, edges = fylgje.position_histogram(path, 2, 4, bins=4)
    assert list(counts) == [0, 5, 0, 0] and edges[0] == 0 and edges[-1] == 1  # a/(a+b) = 0.25
    assert data.calibration_group(2, 4) == 22


def test_position_from_histograms(tmp):
    path = tmp / 'hist.h5'
    write_capture(path, [])
    signal = np.zeros(data.BINS_1D, dtype='i4')
    signal[[0, 511, 1023]] = [1, 2, 3]
    with h5py.File(path, 'a') as f:
        g = f.create_group('fylgje/histograms/everything/arc0/triplet0/x')
        g['x'] = np.linspace(-1, 1, data.BINS_1D + 1)
        g.create_dataset('signal', data=signal).attrs['axes'] = ['x']
    counts, edges = fylgje.position_histogram(path, 0, 0)
    assert counts.sum() == 6 and len(edges) == data.BINS_1D + 1
    # hist_x bins int((x+1)/2 * 1023): pos 0.5 lands in bin 511
    assert edges[511] <= 0.5 < edges[512]
    signal, axes = fylgje.histogram(path, 'x', 0, 0)  # the stored axis, relabelled as a/(a+b)
    assert np.array_equal(axes['x'], edges) and axes['x'][1023] == 1


def test_raw_time_follows_the_efu_pulse_choice(tmp):
    half = data.TICKS // 2
    rows = [raw_row(1, 1, event=(100, 5_000)),         # at the header pulse: belongs to it, time 0
            raw_row(1, 1, event=(99, 5_000 + half)),   # between the pulses: the previous one
            raw_row(1, 1, event=(98, 0)),              # before both: marked -1
            raw_row(1, 1, event=(101, 4_000))]         # low below the pulse's: still after it
    path = tmp / 'raw.h5'
    write_capture(path, rows, RAW)
    ev = fylgje.events(path)
    assert np.allclose(ev['time'], [0.0, 0.5, -1.0, 1 - 1_000 / data.TICKS], rtol=0, atol=1e-12)
    assert list(ev['arc']) == [2] * 4 and list(ev['triplet']) == [4] * 4
    assert ev['event_low'][1] == 5_000 + half  # the raw fields are kept as stored


def test_pixels_as_the_efu(tmp):
    # tube 2 runs backwards, as BIFROST tubes can; tube 0 has a constant correction
    units = [calibration.Unit(0.0, 0.3, (0.1, 0, 0, 0)), calibration.Unit(0.35, 0.65), calibration.Unit(0.98, 0.70)]
    cal = fylgje.Calibration(groups=[units] * 45, pulse_height_upper=30_000)
    rows = [raw_row(1500, 8500),    # pos 0.15: tube 0, unit 0.5, corrected 0.4
            raw_row(5000, 5000),    # pos 0.5: tube 1, unit 0.5
            raw_row(8400, 1600),    # pos 0.84: tube 2, unit (0.84 - 0.98) / (0.70 - 0.98) = 0.5
            raw_row(3200, 6800),    # pos 0.32: between tubes
            raw_row(15000, 15001),  # pos ~0.5 but a + b above pulse_height_upper
            raw_row(0, 0),          # no charge
            raw_row(5000, 5000, fiber=8)]  # triplet 12: no such calibration group
    path = tmp / 'pixels.h5'
    write_capture(path, rows, RAW)
    p = fylgje.pixels(fylgje.events(path), cal)
    base = 1 + 2700 * 2 + 100 * 4  # arc 2, triplet 4
    assert list(p) == [base + 39, base + 900 + 49, base + 1800 + 49, 0, 0, 0, 0]


def test_histograms_from_events(tmp):
    rows = [raw_row(1500, 8500)] * 3 + [raw_row(3200, 6800)] * 2 + [raw_row(1, 1, fiber=0, group=0)]
    path = tmp / 'hist-events.h5'
    write_capture(path, rows, RAW)
    signal, axes = fylgje.histogram(path, 'x', 2, 4)
    assert signal.sum() == 5 and len(axes['x']) == data.BINS_1D + 1
    assert axes['x'][0] == 0 and axes['x'][-1] == 1
    assert signal[np.searchsorted(axes['x'], 0.15, side='right') - 1] == 3  # x = a/(a+b) = 0.15, as the EFU
    signal, axes = fylgje.histogram(path, 'x_p', 2, 4)
    assert signal.shape == (data.BINS_2D, data.BINS_2D) and signal.sum() == 5
    cal = fylgje.Calibration(groups=[[calibration.Unit(0.0, 0.3), calibration.Unit(0.35, 0.65),
                                      calibration.Unit(0.7, 1.0)]] * 45)
    included, _ = fylgje.histogram(path, 'A', 2, 4, 'included', calibration=cal)
    excluded, _ = fylgje.histogram(path, 'A', 2, 4, 'excluded', calibration=cal)
    assert included.sum() == 3 and excluded.sum() == 2  # pos 0.32 lies between tubes
    import matplotlib
    matplotlib.use('Agg')
    from fylgje.plot import plot_histogram
    ax = plot_histogram(path, 'A', 2, 4, 'included', calibration=cal)
    assert ax.lines[0].get_ydata().sum() == 3


def test_calibration_round_trip(tmp):
    groups = [[calibration.Unit(0.02, 0.30), calibration.Unit(0.35, 0.64), calibration.Unit(0.98, 0.70)]] * 45
    cal = fylgje.Calibration(groups=groups, pulse_height_upper=20000)
    path = tmp / 'cal.json'
    cal.save(path)
    raw = json.loads(path.read_text())['Calibration']
    # keys and shapes CDCalibration::consistencyCheck reads
    assert raw['instrument'] == 'bifrost' and raw['groups'] == 45 and raw['groupsize'] == 3
    assert [p['groupindex'] for p in raw['Parameters']] == list(range(45))
    assert raw['Parameters'][0]['intervals'][2] == [0.98, 0.70]
    back = fylgje.Calibration.load(path)
    assert back.groups == cal.groups and back.date.replace(microsecond=0) == cal.date.replace(microsecond=0)


def test_validation_matches_efu():
    def check(units):
        try:
            fylgje.Calibration(groups=[units]).validate()
            return True
        except ValueError:
            return False
    assert check([calibration.Unit(0, 0.3), calibration.Unit(0.31, 1)])
    assert not check([calibration.Unit(0, 0.3), calibration.Unit(0.3, 1)])  # touching
    assert not check([calibration.Unit(0, 0.5), calibration.Unit(0.6, 0.4)])  # reversed but overlapping
    assert not check([calibration.Unit(-0.1, 0.3)])


def test_efu_example_loads():
    # format sample from event-formation-unit src/modules/bifrost/configs/bifrostllbcalib.json
    sample = {'Calibration': {'version': 0, 'date': '2023 06 07 13:22', 'info': 'x', 'instrument': 'bifrost',
                              'groups': 1, 'groupsize': 3, 'Parameters': [
                                  {'groupindex': 0, 'intervals': [[0.02, 0.303], [0.353, 0.637], [0.697, 0.98]],
                                   'polynomials': [[0.0] * 4] * 3}]}}
    with tempfile.TemporaryDirectory() as d:
        path = Path(d) / 'efu.json'
        path.write_text(json.dumps(sample))
        cal = fylgje.Calibration.load(path)
    assert cal.groups[0][1] == calibration.Unit(0.353, 0.637, (0.0, 0.0, 0.0, 0.0))


def test_from_flat_illumination(tmp):
    path = tmp / 'flat.h5'
    write_capture(path, [(0, 0, 1, 1, 0.0, 0, 0)])
    fake = lambda counts, edges: [(0.0, 0.3), (0.35, 0.65), (0.7, 1.0)]  # noqa: E731
    original, calibration.tube_endpoints = calibration.tube_endpoints, fake
    try:
        cal = calibration.from_flat_illumination(path)
    finally:
        calibration.tube_endpoints = original
    assert len(cal.groups) == 45 and cal.groups[44][2] == calibration.Unit(0.7, 1.0)
    cal.validate()


try:
    import pytest

    @pytest.fixture
    def tmp(tmp_path):
        return tmp_path
except ImportError:
    pass


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as d:
        for name, test in list(globals().items()):
            if name.startswith('test_'):
                test(Path(d)) if 'tmp' in test.__code__.co_varnames[:test.__code__.co_argcount] else test()
                print('ok', name)
