"""Events straight from Kafka, as numpy batches, without a file in between"""
from datetime import datetime, timezone

import numpy as np

from .data import _derive


def _ms(when):
    """Milliseconds since the epoch; naive datetimes and ISO strings without a zone are UTC, as fylgje-cli"""
    if isinstance(when, str):
        when = datetime.fromisoformat(when)
    if when.tzinfo is None:
        when = when.replace(tzinfo=timezone.utc)
    return round(when.timestamp() * 1000)


class Stream:
    """Consume ar51 CAEN readout from Kafka, as ``fylgje-cli`` does, yielding batches of events

    Each batch is the structured array ``fylgje.events`` returns for a file: the raw fields plus
    ``time``, ``arc`` and ``triplet``. Iterate for batches until the window closes, or stop early
    (break, Ctrl-C) when there is no ``stop``::

        with fylgje.Stream('localhost:9092', 'bifrost_detector_samples', start, stop) as stream:
            for batch in stream:
                ...

    :param start: first message time, a datetime or ISO string (UTC unless given a zone);
        default now
    :param stop: end of the window, exclusive, may lie in the future; without it the stream
        runs until the caller stops
    :param kafka: librdkafka settings, e.g. ``{'security.protocol': 'SASL_SSL', ...}``
    :param timestamp_lookup: False for brokers that cannot map times to offsets, such as
        librdkafka's mock cluster
    :param max_idle: seconds without messages after ``stop`` before giving up with an error
    """

    def __init__(self, broker, topic, start=None, stop=None, kafka=None, timestamp_lookup=True, max_idle=30.0):
        from . import _capture
        self._dtype = np.dtype({'names': [f[0] for f in _capture.fields],
                                'offsets': [f[1] for f in _capture.fields],
                                'formats': [f[2] for f in _capture.fields],
                                'itemsize': _capture.itemsize})
        start = _ms(datetime.now(timezone.utc) if start is None else start)
        self._consumer = _capture.Consumer(broker, topic, start, None if stop is None else _ms(stop),
                                           {k: str(v) for k, v in (kafka or {}).items()}, timestamp_lookup)
        self._consumer.set_maximum_idle(max_idle)

    def batches(self, max_events=1 << 16, timeout=1.0):
        """Yield batches of at least ``max_events`` events, or whatever arrived within ``timeout`` seconds

        A batch can be empty, so a live loop gets control back at least every ``timeout``.
        A message's events always share a batch, so one can exceed ``max_events``.

        :raises RuntimeError: when consumption stops on a Kafka error or the ``max_idle`` safety net
        """
        while (raw := self._consumer.next_batch(max_events, timeout)) is not None:
            yield _derive(raw.view(self._dtype))
        if self._consumer.error is not None:
            raise RuntimeError(self._consumer.error)

    def __iter__(self):
        return self.batches()

    @property
    def counts(self):
        """ar51 messages and CAEN readouts consumed so far, good and bad"""
        c = self._consumer
        return {'messages': c.messages, 'bad_messages': c.bad_messages,
                'events': c.events, 'bad_readouts': c.bad_readouts}

    def close(self):
        """Leave the Kafka group now, rather than when the Stream is collected"""
        self._consumer.close()

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()
