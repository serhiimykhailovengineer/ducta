from dataclasses import dataclass, field
import logging

from .records import BadRecord, Channel, Schema, packet_records


LOG = logging.getLogger(__name__)


@dataclass(frozen=True)
class Topic:
    name: str
    schema_name: str
    schema_encoding: str
    schema_data: bytes
    message_encoding: str


@dataclass
class Source:
    name: str
    schemas: dict = field(default_factory=dict)
    channels: dict = field(default_factory=dict)
    published: dict = field(default_factory=dict)
    packets: int = 0
    messages: int = 0
    unknown_channel: int = 0
    bad_record: int = 0
    shm_loss: int = 0
    closed: bool = False


class Channels:
    def __init__(self, sinks):
        self.sinks = sinks
        self.topics = {}
        self.sources = []
        self.conflicts = {}

    def new_source(self, name):
        source = Source(name)
        self.sources.append(source)
        return source

    def packet(self, source, data, received):
        try:
            self.receive(source, packet_records(data), received)
        except BadRecord as error:
            self.bad_record(source, error)

    def bad_record(self, source, error):
        source.bad_record += 1
        LOG.debug("%s dropped a record. %s", source.name, error)

    def receive(self, source, records, received):
        source.packets += 1
        for record in records:
            if isinstance(record, Schema):
                if source.schemas.get(record.id) != record:
                    source.schemas[record.id] = record
                    for channel in source.channels.values():
                        if channel.schema_id == record.id:
                            self.publish(source, channel)
            elif isinstance(record, Channel):
                if source.channels.get(record.id) != record:
                    source.channels[record.id] = record
                    self.publish(source, record)
            else:
                self.message(source, record, received)

    def publish(self, source, channel):
        schema = source.schemas.get(channel.schema_id)
        if schema is None:
            source.published.pop(channel.id, None)
            return

        topic = Topic(channel.topic, schema.name, schema.encoding, schema.data, channel.message_encoding)
        name = topic.name
        current = self.topics.get(name)
        if current is not None and current != topic:
            key = (source.name, topic)
            if key not in self.conflicts:
                new_name = f"/{source.name}/{name.lstrip('/')}"
                self.conflicts[key] = new_name
                LOG.warning("Source %s sends a different schema for %s. Use %s.",
                            source.name, name, new_name)
            name = self.conflicts[key]

        self.topics[name] = topic
        source.published[channel.id] = (name, topic)
        for sink in self.sinks:
            sink.channel(name, topic)

    def message(self, source, message, received):
        target = source.published.get(message.channel_id)
        if target is None:
            source.unknown_channel += 1
            return
        name, topic = target
        for sink in self.sinks:
            sink.message(name, topic, message, received)
        source.messages += 1

    def report_statistics(self):
        for source in self.sources:
            LOG.info(
                "%s packets=%d messages=%d unknown_channel=%d bad_record=%d shm_loss=%d",
                source.name, source.packets, source.messages,
                source.unknown_channel, source.bad_record, source.shm_loss,
            )
        self.sources[:] = [source for source in self.sources if not source.closed]
