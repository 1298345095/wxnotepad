"""Capture all original fold commands for Swift and Zig on an owned private desktop."""

import capture_fold_commands as capture

SWIFT = "struct Sample {\n    func run() {\n        print(42)\n    }\n}\n"
ZIG = "const Sample = struct {\n    fn run() void {\n        print(42);\n    }\n};\n"
actions = []
for command in capture.COMMANDS:
    caret = 2 if command in {"block", "current"} else 0
    actions.extend([(command, caret), (command, None)])
capture.FIXTURES = {
    "swift": ("swift", SWIFT, actions),
    "zig": ("zig", ZIG, actions),
}
if __name__ == "__main__":
    capture.main()
