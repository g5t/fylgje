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
