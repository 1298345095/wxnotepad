# Cairo 1.18.6 FreeType face-cache synchronization

The four upstream port files come from the repository's vcpkg baseline
`d186940b2f0c4e8e5b4ff804af57d2a26fbfa091`. Version, source archive/hash,
features and build flags remain unchanged. The overlay adds only
`ft-face-cache-race.patch`.

The patch is based on [Cairo MR 81](https://gitlab.freedesktop.org/cairo/cairo/-/merge_requests/81)
for [issue 436](https://gitlab.freedesktop.org/cairo/cairo/-/work_items/436).
Cairo's process-wide FreeType cache can evict a face after another thread takes
it but before that thread observes the cache lock. Independent Pango font maps
still share this cache. The Mac CJK all-single/pair Open fixture exposed the
race in parallel editor layout: `FT_Face->glyph` became null while another
worker measured a glyph.

MR 81 extends the existing font-map mutex across face lookup/creation and the
open-face count. Its error-helper context is adapted to Cairo 1.18.6's
`_cairo_ft_to_cairo_error` spelling. The upstream discussion also identifies an
unfinished C memory-model race on `lock_count`. The local refinement moves its
increment/error decrement under that same map lock and acquires the map lock
for the unlock-side assertion/decrement. Every published `lock_count` access
therefore uses the same mutex, including the eviction predicate. Initialization
already occurs under the map lock before publication.

Nested acquisition order remains `unscaled->mutex` then the font-map mutex.
No map-held path acquires an unscaled mutex. Cache hits and face creation
release the map lock before glyph loading/shaping; the original cache limit,
eviction, per-font lock and parallel layout workers remain in use.

The regression is the existing original Mac CJK real file-workflow/native-key
cases, with every sample, assertion, worker count and deadline retained.
The frozen failing application/test objects were relinked with only the Cairo
archive changed for the isolated candidate. Existing native measurement worker
and metric assertions separately verify font behavior.

Diagnosis, official source/diff/discussion, original crash stack and controlled
candidate evidence are retained under
`F:/wxnotepad-evidence/cjk-multibyte-codecs-2026-12-01/320/linux-crash-followup/`.
