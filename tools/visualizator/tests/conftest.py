from pathlib import Path

import pytest


@pytest.fixture
def golden():
    test_dir = Path(__file__).resolve().parent
    path = test_dir.parent / "data" / "mcap_stream.bin"
    if not path.exists():
        path = test_dir.parents[2] / "tests" / "data" / "mcap_stream.bin"
    return path.read_bytes()
