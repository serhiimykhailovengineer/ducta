from contextlib import contextmanager
from multiprocessing.shared_memory import SharedMemory
import os
from struct import pack_into
from uuid import uuid4

from ducta_visualizator.shm import HEADER_BYTES, SESSION, WRITE_LIMIT, WRITE_POSITION, WRAP, ShmRing


CAPACITY = 128


class Writer:
    def __init__(self, segment, session):
        self.buffer = segment.buf
        self.position = 0
        self.buffer[:HEADER_BYTES] = bytes(HEADER_BYTES)
        pack_into("<8sIII", self.buffer, 0, b"DUCTASHM", 1, HEADER_BYTES, CAPACITY)
        pack_into("<Q", self.buffer, SESSION, session)

    def write(self, payload, commit=True):
        size = (len(payload) + 11) & ~7
        offset = self.position % CAPACITY
        tail = CAPACITY - offset
        wrap = tail < size
        end = self.position + size + (tail if wrap else 0)
        pack_into("<Q", self.buffer, WRITE_LIMIT, end)
        if wrap:
            pack_into("<I", self.buffer, HEADER_BYTES + offset, WRAP)
            offset = 0
        start = HEADER_BYTES + offset
        pack_into("<I", self.buffer, start, len(payload))
        self.buffer[start + 4:start + 4 + len(payload)] = payload
        self.position = end
        if commit:
            self.commit()

    def commit(self):
        pack_into("<Q", self.buffer, WRITE_POSITION, self.position)


@contextmanager
def segment_for(name):
    segment = SharedMemory(name=f"ducta.{name}", create=True, size=HEADER_BYTES + CAPACITY, track=False)
    try:
        yield segment
    finally:
        segment.unlink()
        segment.close()


@contextmanager
def make_ring():
    name = uuid4().hex[:16]
    with segment_for(name) as segment:
        writer = Writer(segment, 1)
        ring = ShmRing(name)
        ring.probe()
        assert ring.session == 1
        try:
            yield ring, writer
        finally:
            ring.close()


def test_entries_cross_the_ring_end():
    with make_ring() as (ring, writer):
        for value in range(5):
            payload = bytes([value]) * 36
            writer.write(payload)
            assert ring.read() == payload
        assert ring.read() is None
        assert ring.losses == 0


def test_reader_skips_entries_after_overrun():
    with make_ring() as (ring, writer):
        for _ in range(4):
            writer.write(b"x" * 36)
        assert ring.read() is None
        assert ring.losses == 1
        writer.write(b"next")
        assert ring.read() == b"next"


def test_reader_drops_copy_from_an_entry_under_overwrite(monkeypatch):
    with make_ring() as (ring, writer):
        for _ in range(3):
            writer.write(b"x" * 36)

        original = ring.copy

        def overwrite_then_copy(buffer, offset, size):
            writer.write(b"y" * 36, commit=False)
            monkeypatch.setattr(ring, "copy", original)
            return original(buffer, offset, size)

        monkeypatch.setattr(ring, "copy", overwrite_then_copy)
        assert ring.read() is None
        assert ring.losses == 1
        writer.commit()
        assert ring.read() == b"y" * 36


def test_new_writer_session_starts_at_its_current_position():
    name = uuid4().hex[:16]
    ring = ShmRing(name)
    try:
        with segment_for(name) as segment:
            writer = Writer(segment, 1)
            ring.probe()
            writer.write(b"old")
            assert ring.read() == b"old"
            if os.name == "nt":
                writer = Writer(segment, 2)
                writer.write(b"skip")
                assert ring.read() is None
                writer.write(b"new")
                assert ring.read() == b"new"
                return

        with segment_for(name) as segment:
            writer = Writer(segment, 2)
            writer.write(b"skip")
            ring.probe()
            assert ring.session == 2
            assert ring.read() is None
            writer.write(b"new")
            assert ring.read() == b"new"
    finally:
        ring.close()
