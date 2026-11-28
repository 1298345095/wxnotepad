"""Capture the pinned original's Windows ELS and NLS Chinese API paths.

This does not translate via an external service. ELS is restricted to the
original's two local Windows services. NLS data records factual API outputs.
"""

import argparse
import ctypes as c
import json
import platform
import uuid
from ctypes import wintypes as w
from pathlib import Path


class EnumOptions(c.Structure):
    _fields_ = (
        [("size", c.c_size_t)]
        + [
            (name, c.c_void_p)
            for name in (
                "category",
                "input_language",
                "output_language",
                "input_script",
                "output_script",
                "input_content",
                "output_content",
                "guid",
            )
        ]
        + [("flags", w.DWORD)]
    )


class DataRange(c.Structure):
    _fields_ = [
        ("start", w.DWORD),
        ("end", w.DWORD),
        ("description", c.c_void_p),
        ("description_length", w.DWORD),
        ("data", c.c_void_p),
        ("data_size", w.DWORD),
        ("content", c.c_void_p),
        ("actions", c.c_void_p),
        ("action_count", w.DWORD),
        ("action_names", c.c_void_p),
    ]


class PropertyBag(c.Structure):
    _fields_ = [
        ("size", c.c_size_t),
        ("ranges", c.POINTER(DataRange)),
        ("range_count", w.DWORD),
        ("service_data", c.c_void_p),
        ("service_size", w.DWORD),
        ("caller_data", c.c_void_p),
        ("caller_size", w.DWORD),
        ("context", c.c_void_p),
    ]


def windows_apis():
    kernel = c.WinDLL("kernel32", use_last_error=True)
    kernel.LCMapStringEx.argtypes = [
        c.c_wchar_p,
        w.DWORD,
        c.c_wchar_p,
        c.c_int,
        c.c_wchar_p,
        c.c_int,
        c.c_void_p,
        c.c_void_p,
        c.c_ssize_t,
    ]
    els = c.WinDLL("elscore", use_last_error=True)
    els.MappingGetServices.argtypes = [c.POINTER(EnumOptions), c.POINTER(c.c_void_p), c.POINTER(w.DWORD)]
    els.MappingRecognizeText.argtypes = [
        c.c_void_p,
        c.c_wchar_p,
        w.DWORD,
        w.DWORD,
        c.c_void_p,
        c.POINTER(PropertyBag),
    ]
    els.MappingFreePropertyBag.argtypes = [c.POINTER(PropertyBag)]
    els.MappingFreeServices.argtypes = [c.c_void_p]
    return kernel, els


def nls_map(kernel, text, simplified):
    units = len(text.encode("utf-16-le")) // 2
    flags = 0x02000000 if simplified else 0x04000000
    count = kernel.LCMapStringEx(None, flags, text, units, None, 0, None, None, 0)
    if not count:
        raise c.WinError(c.get_last_error())
    output = c.create_unicode_buffer(count)
    if not kernel.LCMapStringEx(None, flags, text, units, output, count, None, None, 0):
        raise c.WinError(c.get_last_error())
    return output[:count]


def els_map(els, text, simplified):
    guid = c.create_string_buffer(
        uuid.UUID(
            "a3a8333b-f4fc-42f6-a0c4-0462fe7317cb" if simplified else "3caccdc8-5590-42dc-9a7b-b5a6b5b3b63b"
        ).bytes_le
    )
    options = EnumOptions()
    options.size = c.sizeof(options)
    options.guid = c.addressof(guid)
    options.flags = 2  # OFFLINE_SERVICES
    services = c.c_void_p()
    count = w.DWORD()
    hr = els.MappingGetServices(c.byref(options), c.byref(services), c.byref(count))
    if hr < 0 or not count.value:
        return {"available": False, "get_services_hresult": hr}
    bag = PropertyBag()
    bag.size = c.sizeof(bag)
    try:
        hr = els.MappingRecognizeText(services, text, len(text.encode("utf-16-le")) // 2, 0, None, c.byref(bag))
        if hr < 0:
            return {"available": True, "recognize_hresult": hr}
        try:
            output = c.string_at(bag.ranges[0].data, bag.ranges[0].data_size).decode("utf-16-le")
            return {"available": True, "output": output}
        finally:
            els.MappingFreePropertyBag(c.byref(bag))
    finally:
        els.MappingFreeServices(services)


SAMPLES = [
    "汉语中文 龙马后发 台湾国学 头发发展 干燥干杯 干部干部",
    "漢語中文 龍馬後發 臺灣國學 頭髮發展 乾燥乾杯 幹部幹部",
    "头发 理发 发财 发展 后台 皇后 干净 干活 干杯 面条 里面 重庆 重复",
    "頭髮 理髮 發財 發展 後臺 皇后 乾淨 幹活 乾杯 麵條 裡面 重慶 重複",
    "鼠标 软件 网络 程序 内存 数据库 字节 打印机 鼠標 軟體 網路 程式 記憶體 資料庫 位元組 印表機",
    "发髮發 台臺檯 复復複 干乾幹 后後 面麵 里裏裡 只隻 鬱郁 钟鐘鍾",
    "A ASCII 123，。！？ 😀\r\n汉漢\r发發\n龙龍",
    "中 A123 😀\r\n",
    "汉\0龍",
    "A\0漢",
    "\0漢",
    "汉",
    "漢",
    "龙",
    "龍",
    "发",
    "發",
    "头发",
]


def main():
    import winreg

    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--data-header", type=Path)
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    kernel, els = windows_apis()
    locale = c.create_unicode_buffer(85)
    kernel.GetUserDefaultLocaleName(locale, len(locale))
    with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, r"SOFTWARE\Microsoft\Windows NT\CurrentVersion") as key:
        windows_ubr = winreg.QueryValueEx(key, "UBR")[0]
    rows = [
        dict(
            simplified=simplified,
            input=sample,
            nls=nls_map(kernel, sample, simplified),
            els=els_map(els, sample, simplified),
        )
        for simplified in (True, False)
        for sample in SAMPLES
    ]
    (args.output / "windows-api-paths.json").write_text(
        json.dumps(
            {
                "platform": platform.platform(),
                "windows_ubr": windows_ubr,
                "user_locale": locale.value,
                "fixtures": rows,
            },
            ensure_ascii=False,
            indent=2,
        )
        + "\n",
        encoding="utf-8",
    )
    if args.data_header:
        lines = [
            "// Generated factual Windows NLS outputs; see docs/chinese-conversion.md.",
            "// Regenerate with tests/reference_capture/capture_chinese_api.py on the recorded Windows host.",
            "#pragma once",
            "#include <array>",
            "#include <cstdint>",
            "namespace ChineseNlsData {",
            "struct Mapping { uint32_t source; uint32_t target; };",
        ]
        for simplified, name in ((True, "Simplified"), (False, "Traditional")):
            mappings = []
            for value in range(0x110000):
                if 0xD800 <= value <= 0xDFFF:
                    continue
                output = nls_map(kernel, chr(value), simplified)
                if output != chr(value):
                    if len(output) != 1:
                        raise ValueError((value, output))
                    mappings.append((value, ord(output)))
            lines.append(f"inline constexpr std::array<Mapping, {len(mappings)}> {name}{{{{")
            lines.extend(f"    {{0x{source:x}, 0x{target:x}}}," for source, target in mappings)
            lines.append("}};")
        lines.extend(["} // namespace ChineseNlsData", ""])
        args.data_header.write_text("\n".join(lines), encoding="utf-8", newline="\n")
    print(f"Captured {len(rows)} Windows ELS/NLS samples")


if __name__ == "__main__":
    main()
