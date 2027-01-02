# Locked wxWidgets stock catalogs

These PO files are verbatim copies from wxWidgets 3.4.0, the application's locked
deps version, distributed under the wxWidgets package license. The original
copyright and translator notices remain in each PO. The package license is
included in [licenses/wxWidgets.txt](../../licenses/wxWidgets.txt), and the artifact
bundler retains that notice.

Canonical source: `locale/` at tag `v3.4.0` in `E:/NewNotepad4/wxWidgets`.
Upstream release: https://github.com/wxWidgets/wxWidgets/releases/tag/v3.4.0

| File | SHA-256 of imported bytes |
| --- | --- |
| zh_CN.po | 23dbd88208b2c45ea5d5969d2fa8178b23fdc57556a80624f112d64721eb7015 |
| zh_TW.po | 9f46de63bb8c960b080831cf7e6dcf78c82f623785b2f1fc081882f1fe39cebd |

Compile these sources with the application's host msgfmt step as `wxstd.mo`.
Do not depend on optional deps-installed locale files or merge application messages
into these stock catalogs. Updating the locked toolkit requires reviewing these
sources and notices together.
