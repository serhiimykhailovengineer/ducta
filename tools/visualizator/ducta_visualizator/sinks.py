import foxglove
from mcap.writer import Writer


class LiveSink:
    def __init__(self, name, host, port):
        self.context = foxglove.Context()
        self.server = foxglove.start_server(name=name, host=host, port=port, context=self.context)
        self.channels = {}

    def channel(self, name, topic):
        key = (name, topic)
        channel = self.channels.get(key)
        if channel is None:
            schema = foxglove.Schema(
                name=topic.schema_name, encoding=topic.schema_encoding, data=topic.schema_data
            )
            channel = foxglove.Channel(
                name, message_encoding=topic.message_encoding, schema=schema, context=self.context
            )
            self.channels[key] = channel
        return channel

    def message(self, name, topic, message, received):
        self.channel(name, topic).log(message.data, log_time=received)

    def close(self):
        self.server.stop()
        self.channels.clear()


class McapSink:
    def __init__(self, output):
        self.writer = Writer(output)
        self.writer.start(profile="ros2", library="ducta-visualizator")
        self.schemas = {}
        self.channels = {}

    def channel(self, name, topic):
        key = (name, topic)
        channel_id = self.channels.get(key)
        if channel_id is None:
            schema = (topic.schema_name, topic.schema_encoding, topic.schema_data)
            schema_id = self.schemas.get(schema)
            if schema_id is None:
                schema_id = self.writer.register_schema(*schema)
                self.schemas[schema] = schema_id
            channel_id = self.writer.register_channel(name, topic.message_encoding, schema_id)
            self.channels[key] = channel_id
        return channel_id

    def message(self, name, topic, message, received):
        self.writer.add_message(
            self.channel(name, topic), received, message.data, message.publish_time, message.sequence
        )

    def close(self):
        self.writer.finish()
