"""Histogram drawing helpers shared by campaign reports and notebooks."""

import itertools

import numpy as np


def filled_hist(ax, edges, values, bottoms=None, orientation='v',
                **kwargs):
    """Draw a filled histogram from precomputed bin edges and values."""
    if orientation not in ('h', 'v'):
        raise ValueError(f"orientation must be in {{'h', 'v'}} "
                         f"not {orientation}")

    kwargs.setdefault('step', 'post')
    kwargs.setdefault('alpha', 0.5)
    edges = np.asarray(edges)
    values = np.asarray(values)
    if len(edges) - 1 != len(values):
        raise ValueError(f'Must provide one more bin edge than value not: '
                         f'{len(edges)=} {len(values)=}')
    if len(values) == 0:
        raise ValueError('Must provide at least one histogram bin')

    if bottoms is None:
        bottoms = 0
    bottoms = np.broadcast_to(bottoms, values.shape)

    values = np.append(values, values[-1])
    bottoms = np.append(bottoms, bottoms[-1])
    if orientation == 'h':
        return ax.fill_betweenx(edges, values, bottoms,
                                **kwargs)
    return ax.fill_between(edges, values, bottoms, **kwargs)


def stack_hist(ax, stacked_data, sty_cycle, bottoms=None,
               hist_func=None, labels=None,
               plot_func=None, plot_kwargs=None):
    """Overlay histograms using independent copies of the supplied styles."""
    if hist_func is None:
        hist_func = np.histogram

    if plot_func is None:
        plot_func = filled_hist

    if plot_kwargs is None:
        plot_kwargs = {}
    try:
        l_keys = stacked_data.keys()
        label_data = True
        if labels is None:
            labels = l_keys

    except AttributeError:
        label_data = False
        if labels is None:
            labels = itertools.repeat(None)

    if label_data:
        loop_iter = enumerate((stacked_data[lab], lab, s)
                              for lab, s in zip(labels, sty_cycle))
    else:
        loop_iter = enumerate(zip(stacked_data, labels, sty_cycle))

    arts = {}
    for j, (data, label, sty) in loop_iter:
        if len(data) == 0:
            continue
        sty = dict(sty)
        if label is None:
            label = f'dflt set {j}'
        label = sty.pop('label', label)
        vals, edges = hist_func(data)
        if bottoms is None:
            bottoms = np.zeros_like(vals)
        top = bottoms + vals
        sty.update(plot_kwargs)
        ret = plot_func(ax, edges, top, bottoms=bottoms,
                        label=label, **sty)
        arts[label] = ret
    if arts:
        ax.legend(fontsize=10)
    return arts
