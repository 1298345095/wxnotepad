"""ISO/KOI8 legacy current encoding reinterprets an independently UTF-8 source."""

from pathlib import Path

from iso_koi8_encoding_process import CODECS, arguments
from remaining_windows_current_process import run

if __name__ == "__main__":
    args = arguments()
    run(
        args,
        codecs=CODECS[args.group * 4 : (args.group + 1) * 4],
        fixtures=Path(__file__).parent / "fixtures/encoding_315",
    )
