"""Read fylgje-cli HDF5 output.

The file holds one group, ``/fylgje`` unless ``fylgje-cli`` was told otherwise, containing
``events/messages``: one row per readout. From v0.2.0 a row holds the readout's times exactly
as its packet gave them (event_high, event_low, pulse_high, pulse_low, prev_pulse_high,
prev_pulse_low: integer seconds and ticks of the 88.0525 MHz ESS clock) with a, b, fiber and
group; ``events`` adds the time since the event's pulse. v0.1 files instead hold (fiber, group,
a, b, time, high, low), may lack events entirely, and may have
``histograms/{everything,included,excluded}/arc{A}/triplet{T}/{kind}/signal`` (``-d``) and
``pixels/data`` (``-p``); ``histogram`` reads those, or bins the events.

Files written in SWMR mode are opened with ``swmr=True``, so they can be read while capture continues.
"""
import h5py
import numpy as np

# as bifrost::arcs and bifrost::triplets in Message.h, whose arc() and triplet() these mirror
ARCS = 5
TRIPLETS = 9
TUBES = 3
# the binning fylgje-cli v0.1 histograms used
BINS_1D = 1024
BINS_2D = 512
# ticks per second of the ESS clock counting the *_low times
TICKS = 88_052_500
# ESS source pulse period, seconds
PERIOD = 1 / 14
# axis ranges of the histogram kinds; a and b are 15-bit
# x is the EFU's charge-division position a/(a+b)
RANGES = {'A': (0, 1 << 15), 'B': (0, 1 << 15), 'p': (0, 1 << 16), 'x': (0, 1), 't': (0, PERIOD)}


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


def frame_time(messages):
    """Seconds since each event's pulse: the packet's pulse if the event is at or after it,
    else the packet's previous pulse if at or after that, else -1 (before both)

    :param messages: v0.2 event rows, with the raw event and pulse times
    """
    eh, el = messages['event_high'].astype('i8'), messages['event_low'].astype('i8')

    def since(high, low):
        high, low = messages[high].astype('i8'), messages[low].astype('i8')
        return (eh > high) | ((eh == high) & (el >= low)), (eh - high) + (el - low) / TICKS

    after_pulse, pulse = since('pulse_high', 'pulse_low')
    after_prev, prev = since('prev_pulse_high', 'prev_pulse_low')
    return np.where(after_pulse, pulse, np.where(after_prev, prev, -1.0))


def events(path, group='fylgje'):
    """All captured events as a numpy structured array with extra ``arc`` and ``triplet`` fields

    ``time`` is seconds since the event's pulse (see ``frame_time``); -1 marks an event earlier
    than both pulses in its packet header, which the histograms exclude. v0.1 files stored it.
    """
    with _open(path) as f:
        messages = f[group]['events']['messages'][()]
    return _derive(messages)


def _derive(messages):
    """messages, packed, with ``time`` (from v0.2 raw times), ``arc`` and ``triplet`` added"""
    extra = [('arc', 'i4'), ('triplet', 'i4')]
    if 'time' not in messages.dtype.names:
        extra = [('time', 'f8')] + extra
    out = np.empty(messages.shape, dtype=[(n, messages.dtype[n]) for n in messages.dtype.names] + extra)
    for name in messages.dtype.names:
        out[name] = messages[name]
    if 'event_high' in messages.dtype.names:
        out['time'] = frame_time(messages)
    # fiber and group are uint8 from v0.2: widen before arithmetic
    fiber, grp = messages['fiber'].astype('i4'), messages['group'].astype('i4')
    out['arc'] = arc(grp)
    out['triplet'] = triplet(fiber, grp)
    return out


def _coordinate(ev, name):
    a, b = ev['a'].astype('f8'), ev['b'].astype('f8')
    if name == 'A':
        return a
    if name == 'B':
        return b
    if name == 'p':
        return a + b
    if name == 'x':
        with np.errstate(divide='ignore', invalid='ignore'):
            return a / (a + b)  # as the EFU; NaN for a + b == 0: outside every bin
    if name == 't':
        # as v0.1, folded into one pulse period; -1 (before both pulses) stays out of range
        return np.where(ev['time'] < 0, -1.0, np.fmod(ev['time'], PERIOD))
    raise ValueError(f'unknown axis {name!r}')


def histogram(path, kind='x', arc=0, triplet=0, selection='everything', group='fylgje', calibration=None):
    """One histogram of a triplet's events, as ``fylgje-cli -d`` wrote before v0.2.0

    A v0.1 file's stored histogram is read when it has one; otherwise the events are binned,
    1024 bins per 1-D axis and 512 per 2-D axis as before.

    :param kind: one of A, B, x, p, t (1-D) or A_B, x_p, x_t, p_t (2-D); x is a/(a+b), as the EFU
    :param selection: 'everything', or the events the calibration 'included' or 'excluded'
        (see ``fylgje.pixels``); binning events needs ``calibration`` for those
    :returns: (signal, {axis name: axis values}); signal is 2-D for 2-D kinds, and
        binned events give bin edges as axis values

    v0.1 binned x' = (a-b)/(a+b) as int((x'+1)/2 * (n-1)) for n bins, so a stored bin k
    holds a/(a+b) in [k, k+1) / (n-1): its x axis is replaced by those edges.
    """
    with _open(path) as f:
        stored = 'histograms' in f[group]
        if stored:
            g = f[group]['histograms'][selection][f'arc{arc}'][f'triplet{triplet}'][kind]
            signal = g['signal'][()]
            names = list(g['signal'].attrs['axes'])
            axes = {name: g[name][()] for name in names}
            if 'x' in axes:
                n = signal.shape[names.index('x')]
                axes['x'] = np.arange(n + 1) / (n - 1)
    if stored:
        return signal, axes
    ev = events(path, group)
    if selection != 'everything':
        if calibration is None:
            raise ValueError(f'selecting {selection!r} events needs a calibration')
        from .calibration import pixels
        included = pixels(ev, calibration) > 0
        ev = ev[included if selection == 'included' else ~included]
    ev = ev[(ev['arc'] == arc) & (ev['triplet'] == triplet)]
    names = kind.split('_')
    bins = BINS_1D if len(names) == 1 else BINS_2D
    edges = [np.linspace(*RANGES[name], bins + 1) for name in names]
    signal, _ = np.histogramdd([_coordinate(ev, name) for name in names], bins=edges)
    return signal.astype('i8'), dict(zip(names, edges))


def position_histogram(path, arc, triplet, bins=BINS_1D, group='fylgje'):
    """Counts against charge-division position a/(a+b) for one triplet, the coordinate the calibration uses

    Uses the events when the file has them, else the stored 'everything' x histogram,
    whose binning is fixed (see ``histogram``), so ``bins`` is ignored.
    fylgje-cli v0.1.0 also counted events with a+b == 0 or pos outside [0, 1] in bin 0,
    which the events path drops.

    :returns: (counts, edges) with len(edges) == len(counts) + 1
    """
    with _open(path) as f:
        # v0.1 files captured without -e have no messages dataset
        has_events = 'messages' in f[group]['events'] and f[group]['events']['messages'].shape[0] > 0
    if has_events:
        ev = events(path, group)
        ev = ev[(ev['arc'] == arc) & (ev['triplet'] == triplet) & (ev['a'] + ev['b'] > 0)]
        return np.histogram(ev['a'] / (ev['a'] + ev['b']), bins=bins, range=(0, 1))
    counts, axes = histogram(path, 'x', arc, triplet, 'everything', group)
    return counts, axes['x']
