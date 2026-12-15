"""Read fylgje-cli HDF5 output.

The file holds one group, ``/fylgje`` unless ``fylgje-cli`` was told otherwise, containing

- ``events/messages``: one row per readout (fiber, group, a, b, time, high, low), filled with ``-e``
- ``histograms/{everything,included,excluded}/arc{A}/triplet{T}/{kind}/signal``, written with ``-d``
- ``pixels/data``: EFU-style pixel counts, written with ``-p``

Files written in SWMR mode are opened with ``swmr=True``, so they can be read while capture continues.
"""
import h5py
import numpy as np

# as bifrost::arcs and bifrost::triplets in Message.h, whose arc() and triplet() these mirror
ARCS = 5
TRIPLETS = 9
TUBES = 3
# HistogramManager.h: BIN1D = (1 << 15) >> 5
BINS_1D = 1024


def arc(group):
    """Arc (analyser energy) index from the readout group, as Message.h"""
    return group // 3


def triplet(fiber, group):
    """Triplet index within an arc from the readout fiber and group, as Message.h"""
    return (fiber // 2) * 3 + group % 3


def calibration_group(arc, triplet):
    """EFU calibration ``groupindex`` for one triplet, as PixelManager::group"""
    return arc * TRIPLETS + triplet


def _open(path):
    try:
        return h5py.File(path, 'r', swmr=True)
    except OSError:
        # not written in SWMR mode
        return h5py.File(path, 'r')


def events(path, group='fylgje'):
    """All captured events as a numpy structured array with extra ``arc`` and ``triplet`` fields

    ``time`` is seconds since the event's pulse; -1 marks an event earlier than both pulses
    in its packet header, which the histograms exclude.
    """
    with _open(path) as f:
        messages = f[group]['events']['messages'][()]
    out = np.empty(messages.shape, dtype=messages.dtype.descr + [('arc', 'i4'), ('triplet', 'i4')])
    for name in messages.dtype.names:
        out[name] = messages[name]
    out['arc'] = arc(messages['group'])
    out['triplet'] = triplet(messages['fiber'], messages['group'])
    return out


def histogram(path, kind='x', arc=0, triplet=0, selection='everything', group='fylgje'):
    """One histogram written by ``fylgje-cli -d``

    :param kind: one of A, B, x, p, t (1-D) or A_B, x_p, x_t, p_t (2-D)
    :param selection: 'everything', or the events the calibration 'included' or 'excluded'
    :returns: (signal, {axis name: axis values}); signal is 2-D for 2-D kinds
    """
    with _open(path) as f:
        g = f[group]['histograms'][selection][f'arc{arc}'][f'triplet{triplet}'][kind]
        signal = g['signal'][()]
        axes = {name: g[name][()] for name in g['signal'].attrs['axes']}
    return signal, axes


def position_histogram(path, arc, triplet, bins=BINS_1D, group='fylgje'):
    """Counts against charge-division position a/(a+b) for one triplet, the coordinate the calibration uses

    Uses the events when the file has them, else the 'everything' x histogram.
    That histogram bins x = (a-b)/(a+b) = 2 pos - 1 as int((x+1)/2 * (BINS_1D-1)),
    so bin k covers pos in [k, k+1) / (BINS_1D-1) and ``bins`` is ignored.
    fylgje-cli v0.1.0 also counted events with a+b == 0 or pos outside [0, 1] in bin 0,
    which the events path drops.

    :returns: (counts, edges) with len(edges) == len(counts) + 1
    """
    with _open(path) as f:
        has_events = f[group]['events']['messages'].shape[0] > 0
    if has_events:
        ev = events(path, group)
        ev = ev[(ev['arc'] == arc) & (ev['triplet'] == triplet) & (ev['a'] + ev['b'] > 0)]
        return np.histogram(ev['a'] / (ev['a'] + ev['b']), bins=bins, range=(0, 1))
    counts, _ = histogram(path, 'x', arc, triplet, 'everything', group)
    return counts, np.arange(len(counts) + 1) / (len(counts) - 1)
