"""Temporary directories with bounded Windows sharing-violation cleanup."""

import os
import tempfile
import time


class TemporaryDirectory(tempfile.TemporaryDirectory):
    def __init__(self, *args, cleanup_timeout_seconds=5.0, **kwargs):
        self.cleanup_timeout_seconds = cleanup_timeout_seconds
        super().__init__(*args, **kwargs)

    def cleanup(self):
        deadline = time.monotonic() + self.cleanup_timeout_seconds
        while True:
            try:
                super().cleanup()
                return
            except PermissionError as error:
                if os.name != "nt" or getattr(error, "winerror", None) != 32:
                    raise
                remaining = deadline - time.monotonic()
                if remaining > 0:
                    time.sleep(min(0.05, remaining))
                    if time.monotonic() < deadline:
                        continue
                error.add_note(
                    f"Temporary directory cleanup exceeded the {self.cleanup_timeout_seconds:g}-second WinError 32 retry deadline."
                )
                raise
