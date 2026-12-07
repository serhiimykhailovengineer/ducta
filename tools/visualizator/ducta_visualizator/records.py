from dataclasses import dataclass
from struct import Struct


HEADER = Struct("<BQ")
MESSAGE = Struct("<HIQQ")
MAX_RECORD_BYTES = (1 << 32) - 1
MIN_CONTENT_BYTES = {3: 21, 4: 19, 5: MESSAGE.size}


class BadRecord(ValueError):
    pass


@dataclass(frozen=True)
class Schema:
    id: int
    name: str
    encoding: str
    data: bytes


@dataclass(frozen=True)
class Channel:
    id: int
    schema_id: int
    topic: str
    message_encoding: str


@dataclass(frozen=True)
class Message:
    channel_id: int
    sequence: int
    log_time: int
    publish_time: int
    data: bytes


class Fields:
    def __init__(self, data):
        self.data = data
        self.position = 0

    def take(self, length):
        end = self.position + length
        if end > len(self.data):
            raise BadRecord("A field exceeds the record length")
        result = self.data[self.position:end]
        self.position = end
        return result

    def number(self, length):
        return int.from_bytes(self.take(length), "little")

    def identifier(self):
        value = self.number(2)
        if value == 0:
            raise BadRecord("A record ID is zero")
        return value

    def string(self):
        try:
            return self.take(self.number(4)).decode("utf-8")
        except UnicodeDecodeError as error:
            raise BadRecord("A string contains invalid UTF-8") from error

    def finish(self):
        if self.position != len(self.data):
            raise BadRecord("Bytes remain after the last field")


def decode(opcode, data):
    fields = Fields(data)
    if opcode == 3:
        identifier, name, encoding = fields.identifier(), fields.string(), fields.string()
        if encoding != "ros2msg":
            raise BadRecord("The schema encoding must be ros2msg")
        schema = Schema(identifier, name, encoding, fields.take(fields.number(4)))
        fields.finish()
        return schema
    if opcode == 4:
        identifier, schema_id = fields.identifier(), fields.identifier()
        topic, encoding = fields.string(), fields.string()
        if encoding != "cdr" or fields.number(4) != 0:
            raise BadRecord("A channel must use cdr and have empty metadata")
        fields.finish()
        return Channel(identifier, schema_id, topic, encoding)

    channel_id, sequence, log_time, publish_time = MESSAGE.unpack_from(data)
    if channel_id == 0:
        raise BadRecord("The message channel ID is zero")
    return Message(channel_id, sequence, log_time, publish_time, data[MESSAGE.size:])


def header_at(data, offset):
    opcode, length = HEADER.unpack_from(data, offset)
    minimum = MIN_CONTENT_BYTES.get(opcode)
    if minimum is None:
        raise BadRecord("The record opcode is unknown")
    if length < minimum or length > MAX_RECORD_BYTES - HEADER.size:
        raise BadRecord("The record length is invalid")
    return opcode, length


def packet_records(data):
    offset = 0
    while offset < len(data):
        if len(data) - offset < HEADER.size:
            raise BadRecord("The packet ends in a record header")
        opcode, length = header_at(data, offset)
        start = offset + HEADER.size
        offset = start + length
        if offset > len(data):
            raise BadRecord("The packet ends in a record")
        yield decode(opcode, bytes(data[start:offset]))


class StreamParser:
    def __init__(self):
        self.pending = bytearray()

    def feed(self, data):
        self.pending.extend(data)
        offset = 0
        while len(self.pending) - offset >= HEADER.size:
            opcode, length = header_at(self.pending, offset)
            start = offset + HEADER.size
            end = start + length
            if end > len(self.pending):
                break
            yield decode(opcode, bytes(self.pending[start:end]))
            offset = end
        del self.pending[:offset]

    def finish(self):
        if self.pending:
            raise BadRecord("The stream ends in a record")
