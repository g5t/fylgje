"""Matplotlib views of fylgje-cli output"""
import matplotlib.pyplot as plt
import numpy as np
from matplotlib.colors import LogNorm

from .data import ARCS, TRIPLETS, calibration_group, histogram, position_histogram


def plot_histogram(path, kind='x', arc=0, triplet=0, selection='everything', ax=None, log=True, group='fylgje',
                   calibration=None):
    """Draw one fylgje-cli histogram, 1-D as steps or 2-D as an image

    The 'included' and 'excluded' selections need ``calibration``, unless the file stores them (v0.1)
    """
    signal, axes = histogram(path, kind, arc, triplet, selection, group, calibration)
    if ax is None:
        _, ax = plt.subplots()
    names = list(axes)
    if signal.ndim == 1:
        x = axes[names[0]]
        ax.step(x[:len(signal)], signal, where='post')
        ax.set_xlabel(names[0])
        ax.set_ylabel('counts')
        if log:
            ax.set_yscale('log')
    else:
        y, x = (axes[n] for n in names)
        # the first axis is the dataset's rows
        mesh = ax.pcolormesh(x[:signal.shape[1] + 1], y[:signal.shape[0] + 1], signal,
                             norm=LogNorm() if log and signal.max() > 0 else None)
        ax.set_xlabel(names[1])
        ax.set_ylabel(names[0])
        ax.figure.colorbar(mesh, ax=ax, label='counts')
    ax.set_title(f'{selection} arc{arc} triplet{triplet} {kind}')
    return ax


def plot_positions(path, calibration=None, log=False, group='fylgje'):
    """Position a/(a+b) histograms for every triplet, arcs as rows, with any calibration intervals shaded"""
    fig, axs = plt.subplots(ARCS, TRIPLETS, sharex=True, figsize=(2 * TRIPLETS, 1.6 * ARCS), squeeze=False)
    for a in range(ARCS):
        for t in range(TRIPLETS):
            ax = axs[a, t]
            counts, edges = position_histogram(path, a, t, group=group)
            ax.stairs(counts, edges)
            if log and np.any(counts > 0):
                ax.set_yscale('log')
            if calibration is not None:
                for unit in calibration.groups[calibration_group(a, t)]:
                    ax.axvspan(unit.left, unit.right, alpha=0.2, color='C1')
            ax.set_title(f'arc{a} triplet{t}', fontsize='small')
            ax.tick_params(labelsize='x-small')
    for ax in axs[-1]:
        ax.set_xlabel('a/(a+b)')
    fig.tight_layout()
    return fig
