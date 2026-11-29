"""Freeze untouched pinned script-language controls on an owned private desktop."""

from script_language_capture import capture_language_reference

fixtures = [
    (
        "complete.swift",
        "/* outer 界 /* nested */ end */\n#if DEBUG\n@available(iOS 17, *)\n"
        "struct Box<T: Equatable> {\n    let value: T\n    func show(_ name: String) {\n"
        '        let text = "hello ' + chr(92) + '(name) 界"\n'
        '        let raw = #"raw ' + chr(92) + '#(name)"#\n'
        '        let multi = """\nhello 界\n"""\n'
        "        let expr = /[a-z]+/\n        let rawExpr = #/a+b/#\n"
        "        print(text)\n    }\n}\n#endif\n",
        "/* nested",
    ),
    ("incomplete.swift", 'struct Sample {\n    let text = #"unfinished 界 ' + chr(92) + "#(name\n", '#"'),
    (
        "complete.zig",
        "//! top documentation 界\n/// function documentation\n"
        'const std = @import("std");\nconst Item = struct {\n    value: u32,\n'
        "    fn run() void {\n        const text = "
        + chr(92) * 2
        + "multiline 界\n            "
        + chr(92) * 2
        + "continued\n;\n"
        "        const letter = '" + chr(92) + "x41';\n        const n: u32 = 0xFF + 1_000;\n"
        '        std.debug.print("{s} {d:0>4} {{}}", .{text, n});\n    }\n};\n',
        "@import",
    ),
    ("incomplete.zig", 'fn run() void {\n    const text = "unfinished ' + chr(92) + "u{12\n界\n", '"unfinished'),
]
completions = [
    ("Swift Source", "swift", "prin", 0),
    ("Swift Source", "swift", "@avai", 0),
    ("Swift Source", "swift", "#avail", 0),
    ("Swift Source", "swift", "Equat", 0),
    ("Swift Source", "swift", "pri", ord("n")),
    ("Zig Source", "zig", "@impo", 0),
    ("Zig Source", "zig", "prin", 0),
    ("Zig Source", "zig", "compt", 0),
    ("Zig Source", "zig", "pri", ord("n")),
]
characters = [
    ("Swift Source", "swift", "let value = ", ord("(")),
    ("Swift Source", "swift", "let value = ", ord('"')),
    ("Swift Source", "swift", "let value: Array", ord("<")),
    ("Swift Source", "swift", 'let value = #"raw' + chr(92), ord('"')),
    ("Swift Source", "swift", "func run() {", 13),
    ("Swift Source", "swift", "/*", 13),
    ("Swift Source", "swift", "/* outer /* nested */", 13),
    ("Zig Source", "zig", "const value = ", ord("(")),
    ("Zig Source", "zig", "const value = ", ord('"')),
    ("Zig Source", "zig", "const value = ", ord("'")),
    ("Zig Source", "zig", "const value = " + chr(92) * 2 + "raw" + chr(92), ord('"')),
    ("Zig Source", "zig", "fn run() void {", 13),
    ("Zig Source", "zig", "// comment", 13),
]

if __name__ == "__main__":
    capture_language_reference(
        __file__,
        fixtures,
        completions,
        characters,
        [("Swift Source", "swift"), ("Zig Source", "zig")],
        desktop_name="wxnotepad-original-swift-zig-304",
        style_reference="swift_zig_reference.tsv",
        operations_reference="swift_zig_operations_reference.tsv",
        include_line_states=True,
    )
