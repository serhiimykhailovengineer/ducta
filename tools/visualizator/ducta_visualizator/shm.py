from ctypes import c_uint64
from multiprocessing.shared_memory import SharedMemory
from struct import Struct
from threading import Lock


HEADER_BYTES = 64
SESSION = 24
WRITE_POSITION = 32
WRITE_LIMIT = 40
WRAP = 0xFFFFFFFF
WORD = Struct("<I")
HEADER = Struct("<8sIII")


class ShmRing:
    def __init__(self, name):
        self.name = "ducta." + name
        self.segment = None
        self.session = 0
        self.capacity = 0
        self.position = 0
        self.losses = 0
        self.lock = Lock()
        self.lock.acquire()

    def barrier(self):
        # Release orders the preceding accesses. Acquire orders the next accesses.
        self.lock.release()
        self.lock.acquire()

    def counter(self, buffer, offset):
        # The mapping and the counters are aligned. The SDK uses a 64-bit Python build.
        value = c_uint64.__ctype_le__.from_buffer(buffer, offset).value
        self.barrier()
        return value

    def attach(self, segment):
        if segment.size < HEADER_BYTES:
            return False
        buffer = segment.buf
        session = self.counter(buffer, SESSION)
        if session == 0 or session == self.session:
            return False
        magic, version, header_bytes, capacity = HEADER.unpack_from(buffer)
        position = self.counter(buffer, WRITE_POSITION)
        if (
            magic != b"DUCTASHM" or version != 1 or header_bytes != HEADER_BYTES
            or capacity == 0 or capacity & (capacity - 1)
            or capacity > segment.size - HEADER_BYTES or position % 8
            or self.counter(buffer, SESSION) != session
        ):
            return False
        self.session = session
        self.capacity = capacity
        self.position = position
        return True

    def probe(self):
        try:
            candidate = SharedMemory(name=self.name, track=False)
        except (FileNotFoundError, ValueError):
            return
        if self.attach(candidate):
            self.close()
            self.segment = candidate
        else:
            candidate.close()

    def close(self):
        if self.segment is not None:
            self.segment.close()
            self.segment = None

    def lose(self, written):
        self.losses += 1
        self.position = written

    def can_copy(self, buffer):
        self.barrier()
        limit = self.counter(buffer, WRITE_LIMIT)
        written = self.counter(buffer, WRITE_POSITION)
        if self.counter(buffer, SESSION) != self.session:
            self.attach(self.segment)
            return False
        if max(limit, written) - self.position > self.capacity:
            self.lose(written)
            return False
        return True

    def copy(self, buffer, offset, size):
        return bytes(buffer[offset:offset + size])

    def read(self):
        if self.segment is None:
            return None
        buffer = self.segment.buf
        if self.counter(buffer, SESSION) != self.session:
            self.attach(self.segment)
            return None
        written = self.counter(buffer, WRITE_POSITION)
        if written - self.position > self.capacity:
            self.lose(written)
            return None

        # At most one wrap mark can precede an entry.
        for _ in range(2):
            if self.position >= written or not self.can_copy(buffer):
                return None
            offset = self.position & (self.capacity - 1)
            tail = self.capacity - offset
            if tail < WORD.size:
                self.lose(written)
                return None
            start = HEADER_BYTES + offset
            length, = WORD.unpack_from(buffer, start)
            if length == WRAP and offset != 0 and tail < written - self.position:
                if not self.can_copy(buffer):
                    return None
                self.position += tail
                continue
            size = (WORD.size + length + 7) & ~7
            if size > min(tail, self.capacity // 2, written - self.position):
                self.lose(written)
                return None
            packet = self.copy(buffer, start + WORD.size, length)
            if self.can_copy(buffer):
                self.position += size
                return packet
            return None
        return None
