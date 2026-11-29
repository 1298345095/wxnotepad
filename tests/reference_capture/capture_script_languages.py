"""Freeze untouched pinned script-language controls on an owned private desktop."""

from script_language_capture import capture_language_reference

fixtures = [
    (
        "complete.bat",
        "@echo off\n:label\nsetlocal enabledelayedexpansion\n"
        'if exist file (\n  for %%i in (one two) do echo "%%i %PATH% !value! 界" ^\n'
        "continued\n)\n:: comment\ngoto :label\n",
        "^\n",
    ),
    (
        "incomplete.cmd",
        ':label\nif exist file (\n  echo "unterminated %PATH%\n  rem comment 界\n  echo later\n',
        '"unterminated',
    ),
    (
        "complete.ps1",
        "<# .SYNOPSIS\ncomment 界\n#>\nfunction Test-Value {\n"
        '  param([string] $Name)\n  $text = @"\nhello $Name $(1 + 2) 界\n"@\n'
        "  $raw = @'\nraw $literal\n'@\n  Write-Host $text -ForegroundColor Green `\n"
        "    -NoNewline\n}\n",
        '"@',
    ),
    ("incomplete.psm1", 'function Test {\n<# unfinished 界\n$value = "${name}\nWrite-Host later\n', "<#"),
    (
        "complete.ahk",
        "#Requires AutoHotkey v2.0\n; @Ahk2Exe-SetName sample\n"
        'class Sample {\n  Run() {\n    text := "\n(Join`n\nhello 界\n)"\n'
        '    MsgBox(text)\n  }\n}\n^j::MsgBox("hotkey")\n::btw::by the way\n'
        "/* block\ncomment */\n",
        ')"',
    ),
    ("incomplete.ahk", '#Requires AutoHotkey v2.0\n/* unfinished 界\nRun() {\n  text := "open\n  MsgBox(text)\n', "/*"),
]
completions = [
    ("Batch File", "bat", "ech", 0),
    ("Batch File", "bat", "Ech", 0),
    ("Batch File", "bat", "%APP", 0),
    ("Batch File", "bat", "ec", ord("h")),
    ("PowerShell Script", "ps1", "Write-Ho", 0),
    ("PowerShell Script", "ps1", "$PSS", 0),
    ("PowerShell Script", "ps1", "@PSS", 0),
    ("PowerShell Script", "ps1", "Write-H", ord("o")),
    ("AutoHotkey Script", "ahk", "MsgBo", 0),
    ("AutoHotkey Script", "ahk", "#Req", 0),
    ("AutoHotkey Script", "ahk", "; @Ahk2Exe-Se| ", 0),
    ("AutoHotkey Script", "ahk", "MsgB", ord("o")),
    ("AutoHotkey Script", "ahk", "#Req| ", 0),
    ("AutoHotkey Script", "ahk", "; @Ahk| ", 0),
]
characters = [
    ("Batch File", "bat", "if exist file ", ord("(")),
    ("Batch File", "bat", "echo ", ord('"')),
    ("Batch File", "bat", 'echo "escape^', ord('"')),
    ("Batch File", "bat", "if exist file (", 13),
    ("Batch File", "bat", "  echo hello ^", 13),
    ("PowerShell Script", "ps1", "function Test ", ord("{")),
    ("PowerShell Script", "ps1", "$value = ", ord('"')),
    ("PowerShell Script", "ps1", "$value = 'raw`", ord("'")),
    ("PowerShell Script", "ps1", "function Test {", 13),
    ("PowerShell Script", "ps1", "  Write-Host value `", 13),
    ("AutoHotkey Script", "ahk", "Run() ", ord("{")),
    ("AutoHotkey Script", "ahk", "value := ", ord('"')),
    ("AutoHotkey Script", "ahk", 'value := "escape`', ord('"')),
    ("AutoHotkey Script", "ahk", "Run() {", 13),
    ("AutoHotkey Script", "ahk", "  value := 1", 13),
]

if __name__ == "__main__":
    capture_language_reference(
        __file__,
        fixtures,
        completions,
        characters,
        [("Batch File", "bat"), ("PowerShell Script", "ps1"), ("AutoHotkey Script", "ahk")],
        desktop_name="wxnotepad-original-scripts-267",
        style_reference="script_languages_reference.tsv",
        operations_reference="script_operations_reference.tsv",
        include_line_states=False,
    )
