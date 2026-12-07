FROM python:3.13-slim AS visualizator
ENV PYTHONDONTWRITEBYTECODE=1 PYTHONUNBUFFERED=1
WORKDIR /app
COPY tools/visualizator/requirements.txt .
RUN pip install --no-cache-dir -r requirements.txt \
    && useradd --create-home visualizator
COPY tools/visualizator/ducta_visualizator ducta_visualizator
USER visualizator
ENTRYPOINT ["python", "-m", "ducta_visualizator"]

FROM visualizator AS test
USER root
COPY tools/visualizator/requirements-dev.txt .
RUN pip install --no-cache-dir -r requirements-dev.txt
COPY tools/visualizator/tests tests
COPY tests/data/mcap_stream.bin data/mcap_stream.bin
USER visualizator
ENTRYPOINT ["python", "-m", "pytest", "-p", "no:cacheprovider", "tests"]

FROM visualizator AS release
