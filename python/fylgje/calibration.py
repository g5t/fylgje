"""Charge-division calibration in the EFU (CDCalibration) JSON format, as read by fylgje-cli -c

Each triplet is one calibration group of three tube units. A unit owns the interval (left, right)
of the global charge-division position a/(a+b); the EFU maps
pos -> (pos - left) / (right - left) -> pos - (c0 + c1 pos + c2 pos^2 + c3 pos^3).
"""
from dataclasses import dataclass, field
from datetime import datetime, timezone
import json

import numpy as np

from .data import ARCS, TRIPLETS, TUBES, calibration_group, position_histogram

# pixels along each tube, as the EFU's BIFROST geometry
PIXELS_PER_TUBE = 100


@dataclass
class Unit:
    left: float = 0.0
    right: float = 1.0
    polynomial: tuple = (0.0, 0.0, 0.0, 0.0)


@dataclass
class Calibration:
    groups: list  # [[Unit, ...], ...] indexed by groupindex
    instrument: str = 'bifrost'
    info: str = ''
    version: int = 0
    date: datetime = field(default_factory=lambda: datetime.now(timezone.utc))
    pulse_height_upper: int | None = None

    def validate(self):
        """Raise ValueError on anything the EFU's CDCalibration::consistencyCheck rejects"""
        size = len(self.groups[0]) if self.groups else 0
        for index, units in enumerate(self.groups):
            if len(units) != size:
                raise ValueError(f'group {index} has {len(units)} units, expected {size}')
            spans = sorted((min(u.left, u.right), max(u.left, u.right)) for u in units)
            if any(lo < 0 or hi > 1 for lo, hi in spans):
                raise ValueError(f'group {index} has an interval outside [0, 1]: {spans}')
            # Interval::overlaps: touching (within EPSILON = 1e-5) counts as overlapping
            if any(spans[i][1] - spans[i + 1][0] > -1e-5 for i in range(len(spans) - 1)):
                raise ValueError(f'group {index} has overlapping intervals: {spans}')
            if any(len(u.polynomial) != 4 for u in units):
                raise ValueError(f'group {index} needs four polynomial coefficients per unit')

    def to_json(self):
        self.validate()
        cal = {
            'version': self.version,
            # fylgje-cli parses %Y-%m-%dT%H:%M:%S; the EFU ignores the date
            'date': self.date.astimezone(timezone.utc).strftime('%Y-%m-%dT%H:%M:%SZ'),
            'info': self.info,
            'instrument': self.instrument,
            'groups': len(self.groups),
            'groupsize': len(self.groups[0]) if self.groups else 0,
            'Parameters': [
                {'groupindex': i,
                 'intervals': [[u.left, u.right] for u in units],
                 'polynomials': [list(u.polynomial) for u in units]}
                for i, units in enumerate(self.groups)
            ],
        }
        if self.pulse_height_upper is not None:
            cal['pulse_height_upper'] = self.pulse_height_upper
        return {'Calibration': cal}

    def save(self, path):
        with open(path, 'w') as f:
            json.dump(self.to_json(), f, indent=2)

    @classmethod
    def load(cls, path):
        with open(path) as f:
            cal = json.load(f)['Calibration']
        params = sorted(cal['Parameters'], key=lambda p: p['groupindex'])
        out = cls(
            groups=[[Unit(l, r, tuple(c)) for (l, r), c in zip(p['intervals'], p['polynomials'])] for p in params],
            instrument=cal['instrument'], info=cal.get('info', ''), version=cal.get('version', 0),
            date=_parse_date(cal.get('date')), pulse_height_upper=cal.get('pulse_height_upper'),
        )
        out.validate()
        return out


def _parse_date(text):
    try:
        return datetime.strptime(text.rstrip('Z'), '%Y-%m-%dT%H:%M:%S').replace(tzinfo=timezone.utc)
    except (AttributeError, ValueError):
        # older files use other formats, e.g. '2023 06 07 13:22'; the date is informational only
        return datetime.now(timezone.utc)


def pixels(ev, calibration, pixels_per_tube=PIXELS_PER_TUBE):
    """EFU pixel number of each event, 0 for events the calibration excludes

    As the EFU (and fylgje-cli -p before v0.2.0): the charge-division position a/(a+b) picks
    the first tube of the triplet's group whose interval holds it; the position within that
    tube, clamped to [0, 1] and corrected by its polynomial, then picks one of
    ``pixels_per_tube`` pixels, numbered from 1 across arcs, tubes and triplets. An event in no
    interval, with a+b above ``calibration.pulse_height_upper``, or from a fiber or group
    outside BIFROST's 5 arcs x 9 triplets, is excluded.

    :param ev: events with ``a``, ``b``, ``arc`` and ``triplet`` fields, as ``fylgje.events``
    :returns: integer array; ``np.bincount(p, minlength=N + 1)[1:]`` gives per-pixel counts
    """
    a, b = ev['a'].astype('f8'), ev['b'].astype('f8')
    with np.errstate(divide='ignore', invalid='ignore'):
        position = a / (a + b)  # NaN for a + b == 0: in no interval
    # out-of-range arcs or triplets (fibers past 5, groups past 14) must not alias another
    # triplet's group: fylgje-cli -p before v0.2.0 counted them into its pixels
    valid = (ev['arc'] < ARCS) & (ev['triplet'] < TRIPLETS)
    group = np.where(valid, calibration_group(ev['arc'], ev['triplet']), -1)
    tube = np.full(len(ev), -1)
    corrected = np.zeros(len(ev))
    for index, units in enumerate(calibration.groups):
        unassigned = group == index
        for number, unit in enumerate(units):
            # the first unit in index order holding the position wins, as CDCalibration
            hit = unassigned & (min(unit.left, unit.right) <= position) & (position <= max(unit.left, unit.right))
            x = np.clip((position[hit] - unit.left) / (unit.right - unit.left), 0, 1)
            c0, c1, c2, c3 = unit.polynomial
            corrected[hit] = np.clip(x - (c0 + x * (c1 + x * (c2 + x * c3))), 0, 1)
            tube[hit] = number
            unassigned &= ~hit
    keep = tube >= 0
    if calibration.pulse_height_upper is not None:
        keep &= a + b <= calibration.pulse_height_upper
    tubes = len(calibration.groups[0]) if calibration.groups else TUBES
    per_tube_arc = TRIPLETS * pixels_per_tube
    pixel = (1 + tubes * per_tube_arc * ev['arc'].astype('i8') + per_tube_arc * tube
             + pixels_per_tube * ev['triplet'].astype('i8') + ((pixels_per_tube - 1) * corrected).astype('i8'))
    return np.where(keep, pixel, 0)


def tube_endpoints(counts, edges, tubes=TUBES):
    """Find each tube's (left, right) charge-division interval in a flat-illumination position histogram

    :param counts: counts per bin for one triplet, against global position a/(a+b)
    :param edges: bin edges, len(counts) + 1, spanning [0, 1]
    :param tubes: number of tubes sharing the charge division
    :returns: ``tubes`` (left, right) pairs in tube order, inside [0, 1] and not overlapping
    """
    raise NotImplementedError('paste the notebook implementation here')


def from_flat_illumination(path, info='', group='fylgje', **kwargs):
    """Calibrate every triplet's tube endpoints from a fylgje-cli capture of a flat illumination

    Polynomials are left zero; ``kwargs`` go to ``tube_endpoints``.
    """
    groups = [None] * (ARCS * TRIPLETS)
    for a in range(ARCS):
        for t in range(TRIPLETS):
            counts, edges = position_histogram(path, a, t, group=group)
            endpoints = tube_endpoints(np.asarray(counts), np.asarray(edges), **kwargs)
            groups[calibration_group(a, t)] = [Unit(float(l), float(r)) for l, r in endpoints]
    return Calibration(groups=groups, info=info or f'flat illumination from {path}')
