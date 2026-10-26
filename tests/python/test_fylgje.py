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

MESSAGE = np.dtype([('fiber', 'i4'), ('group', 'i4'), ('a', 'i4'), ('b', 'i4'),
                    ('time', 'f8'), ('high', 'u4'), ('low', 'u4')])


def write_capture(path, rows):
    with h5py.File(path, 'w') as f:
        f.create_group('fylgje/events').create_dataset('messages', data=np.array(rows, dtype=MESSAGE))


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
