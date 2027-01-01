# Headless fuzz testing

The optional Linux Clang 21 build uses libFuzzer, AddressSanitizer and
UndefinedBehaviorSanitizer. It instruments the production encoding and
file-variable implementations and the pinned `UniConversion.cxx`; the existing
wxWidgets binary dependency is reused without sanitizer instrumentation. The
application and its runtime dependencies are unchanged.

Six targets cover:

| Target | Inputs and checks |
| --- | --- |
| `fuzz_codecs` | Arbitrary bytes through UTF-8 validation, UTF-16LE/BE, UTF-7, HZ, ISO-2022, GBK, GB18030, Big5, CNS 11643, Shift-JIS, Windows-949, EUC-JP/KR, Johab, Mac CJK and all single-byte codecs, plus `DecodeLoadedDocument`/`EncodeDocument` and `NativeByteRanges` bounds; valid UTF-8 through encoders; strict/lenient consistency and Unicode equality when an encoder reports no loss |
| `fuzz_detection` | Six control bytes select original detection options, default encoding catalog/code-page settings, strong/weak choices across all supported encodings, file extension, weak BOM/native ANSI/OEM identity and simulated native code-page profiles; remaining bytes are file content and alias slices; checks `DetectEncoding`, `DetectAnsiSourceEncoding`, `DetectQuickReloadEncoding`, `MatchSourceEncoding`, `DecodeLoadedDocument`, explicit-choice precedence, `utf8Validated` soundness, deterministic detection and settings normalization |
| `fuzz_file_variables` | Arbitrary bytes through original file-variable and encoding-tag parsing with each disable-option combination; checks original bounds and suppression rules |
| `fuzz_syntax_detection` | Four control bytes select syntax-detection options, path, default/custom language and auxiliary slices; remaining bytes are file content; checks `DetectMarkupDocType`, `LanguageForPath` and `DetectLanguage` determinism, catalog bounds and disable-option rules |
| `fuzz_window_request` | Arbitrary bytes through `WindowRequestProtocol::DecodeText` and `Decode`, plus structured `WindowRequest` construction through `Encode`/`Decode`; checks embedded-NUL rejection, field bounds and lossless wire roundtrips |
| `fuzz_text_transforms` | Arbitrary bytes through `OriginalLogicalKey` collation, `OriginalExtensionOffset`, `OriginalNlsUppercase`, C/HTML escape/unescape, `CharacterToHex`/`HexToCharacter`, `MapCustomCase` (case, width/kana, Chinese conversion) and `GetLaTeXInputUnicodeCharacter`; checks strict weak ordering, escape/hex roundtrips, determinism and UTF-8 preservation |

Legacy encoders require valid UTF-8. The harness respects that caller contract;
malformed bytes go through decoders and the validator. Lossy legacy conversions,
UTF-16BE replacement/truncation, and duplicate legacy mappings do not imply a
byte-for-byte roundtrip. Existing independently captured Notepad4 fixtures remain
the behavioral oracle; fuzz assertions do not replace them or change tolerance
rules. This suite targets input handling, while native GUI tests still cover
focus, clipboard ownership, IME and window lifetime.

## Local build

Use the existing wxWidgets 3.4.0 dependency and prepared original source. On
Ubuntu 26.04 the test tools are `clang-21`, `llvm-21` and `libclang-rt-21-dev`.
Prepare the source with the existing `tools/build.py --prepare-only` entry point,
then configure a separate build directory:

```sh
cmake -S . -B .ci/build/fuzz -G Ninja \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_CXX_COMPILER=clang++-21 \
  -DCMAKE_EXPORT_COMPILE_COMMANDS=ON -DWXNOTEPAD_FUZZ_ONLY=ON \
  -DNOTEPAD4_SOURCE="$PWD/.ci/build/original-core" \
  -DCMAKE_TOOLCHAIN_FILE="$HOME/vcpkg/scripts/buildsystems/vcpkg.cmake" \
  -DVCPKG_MANIFEST_MODE=OFF
cmake --build .ci/build/fuzz --parallel 4
ctest --test-dir .ci/build/fuzz --output-on-failure --parallel 3
python3 tests/fuzz/run.py fuzz --bin-dir .ci/build/fuzz/tests/fuzz \
  --corpus .ci/fuzz/corpus --output .ci/reports/fuzz --seconds 60
```

`WXNOTEPAD_FUZZ_ONLY` builds only these headless tests and requires Linux/Clang.
Ordinary Windows/MSVC and Linux/GCC test builds compile the same harnesses with
a small replay driver and register six fixed-corpus CTest tests. No display,
clipboard, Google Test or fuzz runtime is required for ordinary replay. This
also keeps harnesses in the normal clang-tidy compilation database.

## Corpus, deadlines and failures

`tests/fuzz/corpus.json` stores named seed bytes as UTF-8 text, hexadecimal or
references to existing fixtures. Optional `prefix` and space `padding` fields
construct detection headers and the original 512-byte scanning boundaries.
The runner materializes binary inputs outside the tracked source tree and
preserves accumulated libFuzzer inputs when refreshing checked-in seeds.

Each PR/main CI session mutates each target for 60 seconds. Manual workflow
runs offer 60, 300 or 900 seconds per target. Each input has a 10-second limit,
64 KiB mutation length limit and 2048 MiB RSS limit. The runner adds a 30-second
process grace period and propagates sanitizer, invariant and timeout failures.
These are fuzz budgets, not application file-size limits.

The Fuzz workflow reuses dependency caches, skips the GUI/compositor build,
restores the accumulated corpus and saves new corpus snapshots on successful
main runs. Its evidence artifact retains logs, exact commands, statuses,
crash/timeout inputs, corpus, compilation database and matching debug binaries.
Raw original-source archives and preparation records are retained too.

To reproduce a saved input, use the matching executable:

```sh
ASAN_SYMBOLIZER_PATH="$(command -v llvm-symbolizer-21)" \
  .ci/build/fuzz/tests/fuzz/fuzz_codecs path/to/crash-input
```

Use libFuzzer's `-minimize_crash=1 -exact_artifact_path=...` mode to reduce a
confirmed failure, keeping the original input and logs. After fixing a defect,
add its reduced input to `corpus.json` so ordinary Windows/Linux CI replays it.
