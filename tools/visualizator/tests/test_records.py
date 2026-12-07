from struct import pack

import pytest

from ducta_visualizator.channels import Channels
from ducta_visualizator.records import BadRecord, Channel, Message, Schema, StreamParser, packet_records


def test_golden_records(golden):
    assert list(packet_records(golden)) == [
        Schema(1, "test/msg/X", "ros2msg", b"int32 x\n"),
        Channel(1, 1, "/x", "cdr"),
        Message(1, 7, 1_000_000, 1_000_000, b"\x00\x01\x00\x00\x17\x00\x00\x00"),
    ]


def test_stream_joins_record_parts(golden):
    parser = StreamParser()
    actual = []
    for byte in golden:
        actual.extend(parser.feed(bytes([byte])))
    parser.finish()
    assert actual == list(packet_records(golden))


@pytest.mark.parametrize("bad", [
    b"\x03",
    pack("<BQ", 3, 5),
    pack("<BQ", 3, 1 << 60),
    pack("<BQ", 5, 100) + bytes(22),
    pack("<BQ", 6, 0),
    pack("<BQ", 5, 22) + bytes(22),
    pack("<BQI", 3, 21, 0xFFFF0001) + bytes(17),
])
def test_invalid_records_stop_the_packet(golden, bad):
    records = packet_records(golden + bad)
    for expected in packet_records(golden):
        assert next(records) == expected
    with pytest.raises(BadRecord):
        next(records)


def test_stream_rejects_a_cut_record_at_end(golden):
    parser = StreamParser()
    assert len(list(parser.feed(golden[:-1]))) == 2
    with pytest.raises(BadRecord):
        parser.finish()


class Sink:
    def __init__(self):
        self.channels = []
        self.messages = []

    def channel(self, name, topic):
        self.channels.append((name, topic))

    def message(self, name, topic, message, received):
        self.messages.append((name, message, received))


def test_sources_have_separate_ids_and_share_matching_topics(golden, caplog):
    sink = Sink()
    channels = Channels([sink])
    first = channels.new_source("127.0.0.1:5001")
    second = channels.new_source("127.0.0.1:5002")
    third = channels.new_source("127.0.0.1:5003")
    channels.packet(first, golden, 100)
    channels.packet(second, golden[-39:], 101)
    channels.packet(second, golden, 102)
    different = golden.replace(b"int32 x\n", b"int32 y\n")
    channels.packet(third, different, 103)
    channels.packet(third, different, 104)
    channels.packet(first, b"\x05", 105)

    assert first.bad_record == 1
    assert second.unknown_channel == 1
    assert [entry[0] for entry in sink.messages] == [
        "/x", "/x", "/127.0.0.1:5003/x", "/127.0.0.1:5003/x",
    ]
    assert len(sink.channels) == 3
    assert len(caplog.records) == 1
