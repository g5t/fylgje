"""fylgje.Stream against fylgje_mock_broker; run with pytest or directly

Needs the compiled fylgje._capture (a wheel, or <build>/python on PYTHONPATH) and
FYLGJE_MOCK_BROKER naming the fylgje_mock_broker executable; skipped otherwise.
"""
import os
import subprocess
import sys
from contextlib import contextmanager
from datetime import datetime, timezone
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).parents[2] / 'python'))
import fylgje  # noqa: E402
from fylgje import data  # noqa: E402


def utc(ms):
    return datetime.fromtimestamp(ms / 1000, timezone.utc)


@contextmanager
def broker():
    """the mock cluster's address and its stream's first and end message times"""
    proc = subprocess.Popen([os.environ['FYLGJE_MOCK_BROKER']], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
    try:
        address, t0, t1 = proc.stdout.readline().split()
        yield address, int(t0), int(t1)
    finally:
        proc.stdin.close()
        proc.wait(timeout=30)


def check_events(ev):
    # SyntheticData: readout i of a packet has a = 100 + i, b = 200 + i, and is i + 1 ticks after its pulse
    i = ev['a'] - 100
    assert np.all((0 <= i) & (i < 10)) and np.all(ev['b'] == ev['a'] + 100)
    assert np.allclose(ev['time'], (i + 1) / data.TICKS, rtol=0, atol=1e-12)
    assert np.all(ev['arc'] == ev['group'] // 3)


def test_window():
    with broker() as (address, t0, t1):
        with fylgje.Stream(address, 'mocktopic', utc(t0 - 1000), utc(t1 + 1000), timestamp_lookup=False) as stream:
            batches = list(stream.batches(max_events=1000, timeout=0.5))
            counts = stream.counts
    ev = np.concatenate(batches)
    assert len(ev) == 3000 and counts == {'messages': 300, 'bad_messages': 0, 'events': 3000, 'bad_readouts': 0}
    # whole messages of 10 readouts, so a batch overshoots max_events by at most 9
    assert all(len(b) % 10 == 0 and len(b) < 1010 for b in batches)
    check_events(ev)


def test_live_until_the_caller_stops():
    with broker() as (address, t0, _):
        stream = fylgje.Stream(address, 'mocktopic', utc(t0 - 1000), timestamp_lookup=False)
        seen, empty = 0, 0
        for batch in stream.batches(timeout=0.2):
            seen += len(batch)
            empty += len(batch) == 0
            if seen == 3000 and empty:
                break
        stream.close()
    assert seen == 3000


def test_unknown_topic():
    with broker() as (address, _, _):
        try:
            fylgje.Stream(address, 'nosuch')
        except RuntimeError as e:
            assert 'nosuch' in str(e)
        else:
            raise AssertionError('no error for an unknown topic')


def available():
    try:
        from fylgje import _capture  # noqa: F401
    except ImportError:
        return 'no compiled fylgje._capture'
    return None if os.environ.get('FYLGJE_MOCK_BROKER') else 'FYLGJE_MOCK_BROKER not set'


try:
    import pytest
    pytestmark = pytest.mark.skipif(available() is not None, reason=str(available()))
except ImportError:
    pass


if __name__ == '__main__':
    if why := available():
        print('skipped:', why)
        sys.exit(0)
    for name, test in list(globals().items()):
        if name.startswith('test_'):
            test()
            print('ok', name)
