# CP20000 generator input

`cp20000.json` is an independent Windows NLS inventory, captured by
`tests/reference_capture/capture_chinese_cns_api.py`. It contains all single-byte mappings, all
lead/trail mappings, their strict-validity results, and all representable BMP
scalars with both original Save flag choices. Regenerate the portable header:

```text
python -X utf8 tests/reference_capture/generate_chinese_cns_mappings.py tests/fixtures/chinese_cns_generator src/document/encoding/chinese_cns_mappings.h
```

The generated header records the exact input SHA-256. See
`tests/fixtures/encoding_321/README.md` for independent original application
provenance, malformed data and platform comparisons.
