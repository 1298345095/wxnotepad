#include "diagnostics/print.h"
#include "settings/settings_store.h"
#include "settings/recent_files.h"
#include "file_helpers.h"
#include "turkish_ctype.h"
#include <wx/wx.h>
#include <wx/ffile.h>
#include <array>
#include <cstdio>
#include <limits>
#include <new>
#include <print>
#include <stdexcept>
#ifdef __WXMSW__
#include <windows.h>
#else
#include <sys/stat.h>
#endif

namespace {
void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void WriteSettings(const wxString& path, const wxString& text) {
    wxFFile output(path, "wb");
    Require(output.IsOpened() && output.Write(wxString(wxUniChar(0xfeff)) + text, wxMBConvUTF16LE()) && output.Close(),
            "write settings fixture");
}

wxString ReadSettings(const wxString& path) {
    wxFFile input(path, "rb");
    wxString text;
    Require(input.IsOpened() && input.ReadAll(&text, wxMBConvUTF16LE()), "read saved settings");
    return text;
}

void CheckSettingsReplacement() {
    namespace fs = std::filesystem;
    const auto folder = TestFiles::TemporaryDirectory("replace");
    fs::create_directory(folder);
    const auto target = folder / "settings.ini";
    const auto path = TestFiles::Filename(target);
    WriteSettings(path, "[Unrelated]\nKeep=original\n");
    const wxLogNull quiet;
#ifdef __WXMSW__
    SettingsStore settings(path);
    const auto before = TestFiles::Bytes(target);
    const auto reader = CreateFileW(target.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                    OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    Require(reader != INVALID_HANDLE_VALUE, "hold INI open without delete sharing");
    const bool saved = settings.SuppressMessage("Test");
    CloseHandle(reader);
    Require(!saved && TestFiles::Bytes(target) == before &&
                std::distance(fs::directory_iterator(folder), fs::directory_iterator{}) == 1,
            "a blocked INI replacement leaves the original intact and no temporary files");
    Require(settings.SuppressMessage("Test") && ReadSettings(path).Contains("Keep=original"),
            "retry succeeds after the reader releases the INI");
#else
    const auto link = folder / "linked.ini";
    fs::create_symlink(target.filename(), link);
    const bool linked = SettingsStore(TestFiles::Filename(link)).SuppressMessage("Test");
    Require(linked && fs::is_symlink(link) && ReadSettings(path).Contains("Test=") &&
                ReadSettings(path).Contains("Keep=original"),
            "saving through an INI symlink updates its target and preserves the link");
    const auto file = folder / std::string(255, 's');
    WriteSettings(TestFiles::Filename(file), "[Unrelated]\nKeep=long\n");
    const bool longSaved = SettingsStore(TestFiles::Filename(file)).SuppressMessage("Test");
    Require(longSaved && ReadSettings(TestFiles::Filename(file)).Contains("Keep=long"),
            "an INI at the component length limit does not need a longer sibling name");
    const auto fifo = folder / "pipe.ini";
    Require(::mkfifo(fifo.c_str(), S_IRUSR | S_IWUSR) == 0, "prepare a non-regular INI destination");
    Require(!SettingsStore(TestFiles::Filename(fifo)).SuppressMessage("Test") && fs::is_fifo(fifo),
            "settings updates reject a named pipe without replacing it");
#endif
}

void CheckExternalChanges() {
    namespace fs = std::filesystem;
    const auto folder = TestFiles::TemporaryDirectory("external");
    fs::create_directory(folder);
    enum class Change { Replace, Create, Remove, Edit };
    for (const auto change : {Change::Replace, Change::Create, Change::Remove, Change::Edit}) {
        const auto file = folder / (std::to_string(static_cast<int>(change)) + ".ini");
        const auto path = TestFiles::Filename(file);
        if (change != Change::Create) WriteSettings(path, "[Other]\nKey=old\n");
        IniDocument document(path);
        Require(document.Load(), "read initial INI snapshot");
        const bool saved = document.Update([&] {
            document.WriteInt("Local", 1, 0);
            if (change == Change::Remove) {
                fs::remove(file);
            } else if (change == Change::Replace) {
                const auto moved = folder / "moved.ini";
                fs::rename(file, moved);
                WriteSettings(path, "[Other]\nKey=new\n");
                fs::last_write_time(file, fs::last_write_time(moved));
            } else {
                WriteSettings(path, "[Other]\nKey=external\n");
            }
        });
        Require(!saved && !document.FindValue("Local", "Settings"),
                "a stale INI update fails and rolls back its in-memory edit");
        if (change == Change::Remove) {
            Require(!fs::exists(file), "an external deletion is not silently undone");
        } else {
            const auto expected = change == Change::Replace ? "Key=new" : "Key=external";
            Require(ReadSettings(path).Contains(expected) && !ReadSettings(path).Contains("Local="),
                    "the external INI contents survive a stale commit");
            Require(document.Update([&] { document.WriteInt("Local", 1, 0); }) &&
                        ReadSettings(path).Contains(expected) && ReadSettings(path).Contains("Local=1"),
                    "retry merges the local edit into the latest INI");
        }
    }
}

void CheckDamagedSettings() {
    const auto file = TestFiles::TemporaryDirectory("damaged.ini");
    const auto path = TestFiles::Filename(file);
    WriteSettings(path, "[Unrelated]\nKeep=original\n");
    const auto valid = TestFiles::Bytes(file);
    const auto truncated = valid.substr(0, valid.size() - 1);
    const std::string invalidUtf8 = "\x{ef}\x{bb}\x{bf}[Unrelated]\nKeep=\x{ff}";
    using namespace std::string_literals;
    const auto lead = valid + "\0\xd8"s;
    const auto trail = valid + "\0\xdc"s;
    const auto bigEndianLead = "\xfe\xff\0A\xd8\0"s;
    const auto embeddedNull = valid + "\0\0X\0"s;
    const auto utf8Null = "\xef\xbb\xbf[Other]\nK=a\0b\n"s;
    for (const auto& bytes : {truncated, invalidUtf8, lead, trail, bigEndianLead, embeddedNull, utf8Null}) {
        TestFiles::WriteBytes(file, bytes);
        SettingsStore settings(path);
        Require(!settings.Save(true) && !settings.SuppressMessage("Test") && TestFiles::Bytes(file) == bytes,
                "a decoding failure must block explicit and immediate writes without replacing the damaged INI");
        TestFiles::WriteBytes(file, valid);
        Require(settings.Save(false) && ReadSettings(path).Contains("Keep=original"),
                "a repaired file accepts the pending save and retains unrelated settings");
    }
    IniDocument document(path);
    Require(document.Load(), "reload the repaired settings before an invalid edit");
    const auto before = TestFiles::Bytes(file);
    const wxString withNull = "a" + wxString(wxUniChar(0)) + "b";
    Require(withNull.size() == 3 && !document.Update([&] { document.WriteString("Invalid", withNull, {}); }) &&
                TestFiles::Bytes(file) == before && !document.FindValue("Invalid", "Settings"),
            "a new embedded NUL cannot create unreadable settings or change the loaded snapshot");
    document.IndexValues();
    WriteSettings(path, "[Unrelated]\nKeep=external\n");
    bool interrupted = false;
    try {
        document.Update([&] {
            document.WriteInt("Local", 1, 0);
            document.IndexValues();
            throw std::bad_alloc();
        });
    } catch (const std::bad_alloc&) {
        interrupted = true;
    }
    Require(interrupted && document.ReadString("Keep", {}, "Unrelated") == "original" &&
                !document.FindValue("Local", "Settings") && !ReadSettings(path).Contains("Local="),
            "an interrupted edit restores the previous INI snapshot and drops the unfinished index");
    Require(document.Update([&] { document.WriteInt("Local", 2, 0); }) &&
                document.ReadString("Keep", {}, "Unrelated") == "external" && document.ReadInt("Local", 0) == 2,
            "retry after an interrupted edit merges the latest file");
    for (const auto* bytes : {"", "\x{ff}\x{fe}", "\x{ef}\x{bb}\x{bf}"}) {
        TestFiles::WriteBytes(file, bytes);
        Require(SettingsStore(path).SuppressMessage("Test"), "empty and BOM-only files remain writable");
    }
}

void CheckUtf16Bounds(const wxString& path) {
    const auto emoji = wxString::FromUTF8("😀");
    const auto replacement = wxString(wxUniChar(0xfffd));
    const wxString format('d', 254);
    const wxString directory('x', 258);
    const wxString action('y', 518);
    const wxString fits('a', 253);
    WriteSettings(path, "[Settings2]\nDateTimeShort=" + format + emoji + "\nDateTimeLong=" + fits + emoji +
                            "z\nDefaultDirectory=" + directory + emoji + "\nTimeStamp=" + format + emoji +
                            "\nCustomAction1=" + action + emoji + "\n");
    SettingsStore settings(path);
    Require(settings.values.dateTimeLong == fits + emoji, "a complete surrogate pair fits at the date format limit");
    bool correct = true;
    const auto check = [&](const char* key, const wxString& actual, const wxString& prefix) {
        if (actual == prefix + replacement) return;
        std::println(stderr, "{} did not replace the partial surrogate pair", key);
        correct = false;
    };
    check("DateTimeShort", settings.values.dateTimeShort, format);
    check("DefaultDirectory", settings.values.defaultDirectory, directory);
    check("TimeStamp", settings.TimestampTemplate(), format);
    check("CustomAction1", settings.SelectionActionTemplate(SelectionAction::Custom1), action);
    Require(correct, "fixed-width INI reads yield valid Unicode at a split UTF-16 pair");
}

void CheckScalarSettings(const wxString& path) {
    WriteSettings(path, " [sEtTiNgS] \n"
                        "wordwrap=0\nShowLineNumbers= 0suffix\nAutoIndent=\"0\"\n"
                        "TabWidth = +7suffix\nIndentWidth=invalid\n"
                        "[Settings]\nIndentWidth=9\n"
                        "[Other]\nWordWrap=0\nTabWidth=99\n"
                        "[gLoBaL sTyLeS]\n"
                        "default code style=wrong-case\nDefault Code Style = \" font:Fixture; size:12 \" \n"
                        "Default Text Style=\"\"\n"
                        "[Global Styles]\nDefault Text Style=ignored-duplicate\n"
                        "[SETTINGS2]\ndAtEtImEsHoRt = ' format %Y ' \nDATETIMELONG=\"\"\n"
                        "[Settings2]\nDateTimeLong=ignored-duplicate\n");
    const SettingsStore settings(path);
    const OriginalSettings defaults;
    Require(settings.values.wordWrap == defaults.wordWrap && !settings.values.showLineNumbers &&
                settings.values.indentation.autoIndent == defaults.indentation.autoIndent,
            "boolean keys are exact-case and retain leading 0/1 parsing without removing quotes");
    Require(settings.values.indentation.globalTabs.tabWidth == 7 &&
                settings.values.indentation.globalTabs.indentWidth == defaults.indentation.globalTabs.indentWidth,
            "integer keys use signed decimal prefixes and the first matching field, including invalid values");
    Require(settings.values.fonts.codeStyle == " font:Fixture; size:12 " &&
                settings.values.fonts.textStyle == defaults.fonts.textStyle,
            "string fields remove double quotes, retain enclosed spaces and use the fallback for empty values");
    Require(settings.values.dateTimeShort == " format %Y " && settings.values.dateTimeLong.empty(),
            "date formats use case-insensitive keys, either quote style and the first matching empty field");
}

void CheckWindowCoordinates(const wxString& path) {
    const wxSize screen(1920, 1080);
    for (const wxString fields : {"WindowPosX=\nWindowPosY=120", "WindowPosX=100\nWindowPosY=invalid",
                                  "WindowPosX=-2147483648\nWindowPosY=0", "WindowPosX=0\nWindowPosY=-2147483648"}) {
        const auto record = "\nWindowSizeX=640\nWindowSizeY=480\n" + fields + "\n";
        WriteSettings(path, "[Window Position 1920x1080]" + record + "[wxnotepad Wayland Window]" + record);
        const SettingsStore settings(path);
        Require(!settings.LoadWindowPosition(screen, true), "an invalid coordinate requests default placement");
        const auto wayland = settings.LoadWindowPosition(screen, false);
        Require(wayland && wayland->normal.GetSize() == wxSize(640, 480),
                "Wayland still restores the size without reading coordinates");
    }
    WriteSettings(path, "[Window Position 1920x1080]\nWindowPosX=-100left\nWindowPosY=0\n"
                        "WindowSizeX=640\nWindowSizeY=480\n");
    const auto valid = SettingsStore(path).LoadWindowPosition(screen, true);
    Require(valid && valid->normal == wxRect(-100, 0, 640, 480),
            "signed decimal prefixes and zero are valid window coordinates");
}

void CheckSchemeIndentation(const wxString& path) {
    const wxString section = SyntaxSettingsSection(SyntaxLanguage::Matlab);
    const IndentationPreferences initial;
    const auto& defaults = initial.TabsFor(SyntaxLanguage::Matlab);
    const wxString overrideSpaces = defaults.tabsAsSpaces ? "+0suffix" : "+2suffix";
    WriteSettings(path, "[Settings]\nTabsAsSpaces=2\n[" + section + "]\nTabsAsSpaces=" + overrideSpaces +
                            "\nTabWidth=99\nKeep=scheme\n[Unrelated]\nTabWidth=77\n");
    SettingsStore store(path);
    auto& scheme = store.values.indentation.TabsFor(SyntaxLanguage::Octave);
    Require(!store.values.indentation.globalTabs.tabsAsSpaces && scheme.tabsAsSpaces != defaults.tabsAsSpaces &&
                scheme.tabWidth == 99,
            "global tabs use booleans while an alias reads signed integer overrides from its shared scheme section");
    scheme = defaults;
    Require(store.SaveSchemeTabs(SyntaxLanguage::Octave), "save a scheme through its alias");
    const auto text = ReadSettings(path);
    const SettingsStore restarted(path);
    Require(text.Contains("[Settings]\r\nTabsAsSpaces=2\r\n") && text.Contains("Keep=scheme") &&
                text.Contains("[Unrelated]\r\nTabWidth=77\r\n") && !text.Contains("TabWidth=99") &&
                !text.Contains(overrideSpaces) &&
                restarted.values.indentation.TabsFor(SyntaxLanguage::Octave) == defaults,
            "restoring scheme defaults removes only its overrides and preserves unrelated sections");
}

void CheckCompletionPunctuation(const wxString& path) {
    const auto emoji = wxString::FromUTF8("😀");
    WriteSettings(path, "[Settings]\nAutoCFillUpPunctuation=" + wxString('a', 28) + emoji + "!?\n");
    Require(SettingsStore(path).values.completion.fillUpPunctuation == "!",
            "completion punctuation is filtered after applying the 31 UTF-16 unit limit");
    for (const wxString punctuation : {"\"!\"", "\"\"", "\"!;?\""}) {
        SettingsStore settings(path);
        settings.values.completion.SetFillUpPunctuation(punctuation);
        Require(settings.Save(true) && SettingsStore(path).values.completion.fillUpPunctuation == punctuation,
                "leading and trailing double quotes are literal completion punctuation after restart");
    }
    WriteSettings(path, "[Settings]\nAutoCFillUpPunctuation=\n");
    Require(SettingsStore(path).values.completion.fillUpPunctuation == WordCompletionSettings{}.fillUpPunctuation,
            "an empty punctuation field still selects the original default");
}

void CheckIniLineEndings(const wxString& path) {
    const auto value = wxString::FromUTF8("中文😀");
    WriteSettings(path,
                  "[Settings]\r\nTabWidth=4\rKeep=" + value + "\n\r[Recent Find]\r01=\" query \"\r[Other]\rKey=last");
    IniDocument document(path);
    Require(document.Update([&] { document.WriteInt("TabWidth", 8, 4); }), "update a mixed-line-ending INI");
    Require(document.Load() && document.ReadInt("TabWidth", 0) == 8 && document.ReadString("Keep", {}) == value &&
                document.ReadHistory("Recent Find", 32) == std::vector<wxString>{" query "} &&
                document.ReadString("Key", {}, "Other") == "last",
            "editing an INI key retains unrelated fields and history separated by bare carriage returns");
    document.IndexValues();
    Require(document.FindValue("Keep", "Settings") == value &&
                ReadSettings(path).Contains("Keep=" + value + "\r\n\r\n[Recent Find]\r\n"),
            "indexed settings preserve the blank line and normalize mixed separators to CRLF");
}

void CheckHistoryFields(const wxString& path) {
    WriteSettings(path, "[Recent Find]\n01.multiline = \"a\\nb\"\n02 = \"a\\nb\"\n"
                        "[Recent Replace]\n01.multiline\t= \" c\\r\\nd \"\n");
    IniDocument document(path);
    Require(document.Load(), "load search history with padded keys");
    Require(document.ReadHistory("Recent Find", 2) == std::vector<wxString>{"a\nb", "a\\nb"} &&
                document.ReadHistory("Recent Replace", 1) == std::vector<wxString>{" c\r\nd "},
            "spaces around the equals sign preserve multiline markers and quoted whitespace");
    Require(document.ReadHistory("Recent Find", 0).empty(), "a zero history limit reads no entries");
}

void CheckAsciiIniNames(const wxString& path) {
    WriteSettings(path, "[SETTINGS]\nTabWidth=7\n[SETTINGS2]\nTIMESTAMP=custom\n"
                        "[RECENT FIND]\n01=before\n[WINDOW POSITION 800X600]\nLeft=4\n");
    const TurkishCtype locale;
    IniDocument document(path);
    Require(document.Load() && document.ReadInt("TabWidth", 0) == 7 && !document.FindValue("tabwidth", "Settings") &&
                document.FindValue("TimeStamp", "Settings2", IniDocument::KeyCase::Insensitive) == "custom",
            "INI section names and insensitive keys follow ASCII case rules while exact keys stay exact");
    document.IndexValues();
    Require(document.ReadInt("TabWidth", 0) == 7 &&
                document.ReadHistory("Recent Find", 1) == std::vector<wxString>{"before"},
            "indexed INI lookups and history reads recognize uppercase sections");
    Require(document.Update([&] {
        document.WriteInt("TabWidth", 6, 4);
        const std::array<IniDocument::Field, 1> fields{{{"Settings", "IndentWidth", "3"}}};
        document.WriteFields(fields);
        document.ReplaceHistorySection("Recent Find", {"after"});
    }),
            "write uppercase INI sections");
    Require(document.SectionNames().size() == 4 && document.ReadInt("TabWidth", 0, "SETTINGS") == 6 &&
                document.ReadInt("IndentWidth", 0, "SETTINGS") == 3 &&
                document.ReadHistory("RECENT FIND", 2) == std::vector<wxString>{"after"},
            "individual, bulk and history updates reuse the original INI sections");
    SettingsStore settings(path);
    Require(settings.ClearWindowPositionHistory() && !ReadSettings(path).Contains("WINDOW POSITION"),
            "clearing window history removes uppercase resolution sections");
}

void CheckIndexedValues(const wxString& path) {
    WriteSettings(path,
                  "[Styles]\nToken= first \n[styles]\nToken=duplicate\ntoken=lower\nEmpty=\n[broken\nOther=ignored\n");
    IniDocument document(path);
    Require(document.Load(), "load duplicate style sections");
    document.IndexValues();
    Require(document.FindValue("Token", "STYLES") == " first" && document.FindValue("token", "styles") == "lower" &&
                document.FindValue("Empty", "styles") == "" && !document.FindValue("Other", "styles"),
            "indexed style lookups preserve first values, exact keys, empty fields and section boundaries");
    document.WriteString("Absent", {}, {}, "Styles");
    document.WriteString("Explicit", {}, {}, "styles", true);
    Require(document.FindValue("Explicit", "STYLES") == "", "explicit empty fields are inserted in indexed sections");
    document.IndexValues();
    document.WriteString("Empty", {}, {}, "STYLES");
    Require(!document.FindValue("Empty", "Styles"), "an indexed, explicitly empty default is removed");
    document.IndexValues();
    document.WriteString("Token", "updated", {}, "styles");
    Require(document.FindValue("Token", "styles") == "updated", "a field edit invalidates indexed values");
    document.IndexValues();
    document.ReplaceHistorySection("styles", {});
    Require(!document.FindValue("Token", "styles"), "removing duplicate sections invalidates indexed values");
    document.IndexValues();
    Require(document.Load() && document.FindValue("Token", "styles") == " first", "reload replaces indexed values");
}

void CheckHistoryCapacity(const wxString& path) {
    for (const bool remember : {false, true}) {
        WriteSettings(path, "[Settings]\n");
        SettingsStore settings(path);
        settings.values.saveRecentFiles = remember;
        settings.values.maxRecentFiles = std::numeric_limits<int>::max();
        Require(settings.Save(false), "save a capacity larger than the packed field");
        const SettingsStore restarted(path);
        Require(restarted.values.maxRecentFiles == std::numeric_limits<int>::max() / 2 &&
                    restarted.values.saveRecentFiles == remember,
                "large history capacities retain the maximum encodable count and the independent remember bit");
    }
}

void CheckHistorySections(const wxString& path) {
    const auto first = TestFiles::Filename(TestFiles::TemporaryDirectory("first.txt"));
    const auto second = TestFiles::Filename(TestFiles::TemporaryDirectory("second.txt"));
    const auto third = TestFiles::Filename(TestFiles::TemporaryDirectory("third.txt"));
    WriteSettings(path, "[Settings]\nSaveSettings=0\nSaveRecentFiles=65\nSaveFindReplace=1\n"
                        "[Settings2]\nRelativeFileMRU=0\n"
                        "[Recent Files]\n01=\"" +
                            first +
                            "\"\n"
                            "[Unrelated]\nKeep=preserved\n"
                            "[recent files]\n02=\"" +
                            second +
                            "\"\n"
                            "[Recent Find]\n01=\" older \"\n"
                            "[recent find]\n02=last\n"
                            "[Recent Replace]\n01=\"replacement\"\n"
                            "[Untouched]\nOther=retained\n");
    SettingsStore settings(path);
    Require(settings.values.recentFiles == std::vector<wxString>({first, second}),
            "file history reads each matching section in order");
    settings.AddRecentFile(third);
    settings.values.recentFind = {"next", " older "};
    settings.values.recentReplace.clear();
    Require(settings.Save(false), "save merged histories");

    const auto saved = ReadSettings(path);
    Require(
        saved.Contains("[Recent Files]\r\n01=\"" + third + "\"\r\n02=\"" + first + "\"\r\n03=\"" + second + "\"\r\n") &&
            !saved.Contains("[recent files]"),
        "file history replaces all matching sections with one numbered, quoted history");
    Require(saved.Contains("[Recent Find]\r\n01=\"next\"\r\n02=\" older \"\r\n03=\"last\"\r\n") &&
                !saved.Contains("[recent find]"),
            "search history retains merge order and whitespace while replacing duplicate sections");
    Require(saved.Contains("[Recent Replace]\r\n01=\"replacement\"\r\n") &&
                saved.Contains("[Unrelated]\r\nKeep=preserved\r\n") &&
                saved.Contains("[Untouched]\r\nOther=retained\r\n"),
            "an empty search history and unrelated sections retain their stored content");

    settings.ClearRecentFiles({});
    const auto cleared = ReadSettings(path);
    Require(settings.values.recentFiles.empty() && !cleared.Lower().Contains("[recent files]"),
            "clearing file history removes the entire section");
    Require(cleared.Contains("[Recent Find]") && cleared.Contains("[Untouched]\r\nOther=retained\r\n"),
            "clearing file history retains adjacent sections and search history");
}

#ifdef __WXMSW__
void CheckLiteralPaths() {
    const auto root = TestFiles::TemporaryDirectory();
    const auto path = TestFiles::Filename(root / "literal.ini");
    Require(wxSetEnv("WXNOTEPAD_TEST_TOKEN", "expanded"), "set directory environment fixture");
    const auto programs = root / "tools-%WXNOTEPAD_TEST_TOKEN%";
    const auto favorites = root / "favorites-$WXNOTEPAD_TEST_TOKEN";
    std::filesystem::create_directory(programs);
    std::filesystem::create_directory(favorites);
    auto parent = std::filesystem::path(L"\\\\?\\" + root.native());
    for (int i = 0; i < 5; ++i)
        parent /= std::string(100, 'a');
    const auto name = TestFiles::Filename(parent / "selected.txt");
    for (const bool relative : {false, true}) {
        WriteSettings(path, wxString::Format("[Settings]\nSaveRecentFiles=65\n[Settings2]\nRelativeFileMRU=%d\n",
                                             static_cast<int>(relative)));
        SettingsStore settings(path);
        settings.AddRecentFile(name);
        settings.values.openWithDirectory = TestFiles::Filename(programs);
        settings.values.favoritesDirectory = TestFiles::Filename(favorites);
        Require(settings.Save(false), "save literal Windows paths");
        const SettingsStore restarted(path);
        Require(restarted.values.recentFiles == std::vector<wxString>{name},
                "extended recent file paths survive a settings round trip");
        Require(restarted.values.openWithDirectory == settings.values.openWithDirectory &&
                    restarted.values.favoritesDirectory == settings.values.favoritesDirectory,
                "Open With and Favorites preserve literal percent and dollar references after restart");
    }
    WriteSettings(path, "[Settings]\nFavorites=%WXNOTEPAD_TEST_TOKEN%\n");
    Require(wxFileName(SettingsStore(path).values.favoritesDirectory).GetFullName() == "expanded",
            "a configured directory still expands environment variables");
    wxUnsetEnv("WXNOTEPAD_TEST_TOKEN");
}
#else
void CheckLiteralPaths() {
    const auto root = TestFiles::TemporaryDirectory();
    const auto file = root / "报告 #1%20\nsecond line.txt";
    const auto real = root / "actual";
    std::filesystem::create_directories(real / "child");
    std::filesystem::create_directory_symlink(real / "child", root / "alias");
    const auto linked = TestFiles::Filename(root / "alias" / ".." / "item.txt");
    const auto selected = TestFiles::Filename(real / "item.txt");
    Require(RecentFiles::ExpandPath(linked) == selected &&
                RecentFiles::ExpandPath(RecentFiles::PortablePath(linked, true, false)) == selected,
            "a recent file with a linked parent keeps the filesystem target when loaded and stored");
    const auto linkedFile = TestFiles::Filename(root / "alias" / ".." / "item\nname.txt");
    const auto linkedDirectory = TestFiles::Filename(root / "alias" / ".." / "$HOME");
    const auto missing = TestFiles::Filename(root / "missing" / ".." / "item\nname.txt");
    const auto missingParent = TestFiles::Filename(root / "missing" / "..");
    const auto special = root / "linked\nparent";
    std::filesystem::create_directories(special / "child");
    std::filesystem::create_directory_symlink(special / "child", root / "plain");
    for (const bool relative : {false, true}) {
        using enum RecentFiles::PathKind;
        const auto roundTrip = [&](const wxString& name, RecentFiles::PathKind kind) {
            return RecentFiles::ExpandPath(RecentFiles::PortablePath(name, relative, false, kind), kind);
        };
        Require(roundTrip(linkedFile, File) == TestFiles::Filename(real / "item\nname.txt"),
                "encoding a multiline path preserves the linked parent");
        Require(roundTrip(linkedDirectory, Directory) == TestFiles::Filename(real / "$HOME"),
                "encoding a literal directory preserves the linked parent");
        const auto plain = TestFiles::Filename(root / "plain" / ".." / "item.txt");
        Require(!RecentFiles::PortablePath(plain, relative, false).Contains("\n") &&
                    roundTrip(plain, File) == TestFiles::Filename(special / "item.txt"),
                "a linked parent cannot introduce extra INI lines");
        Require(roundTrip(missing, File) == missing && roundTrip(missingParent, Directory) == missingParent,
                "unresolved parents cannot turn into unrelated valid paths during serialization");
    }
    const auto programs = root / "open with ";
    const auto quoted = root / R"("quoted")";
    const auto multiline = root / "line\r\nbreak";
    std::filesystem::create_directory(quoted);
    std::filesystem::create_directory(multiline);
    const auto favorites = root / "literal-$HOME-%HOME%";
    TestFiles::WriteBytes(file, "document");
    std::filesystem::create_directory(programs);
    std::filesystem::create_directory(favorites);
    bool correct = true;
    for (const bool relative : {false, true}) {
        const auto path = TestFiles::Filename(root / (relative ? "relative.ini" : "absolute.ini"));
        WriteSettings(path, wxString::Format("[Settings]\nSaveRecentFiles=65\n[Settings2]\nRelativeFileMRU=%d\n",
                                             static_cast<int>(relative)));
        SettingsStore settings(path);
        settings.AddRecentFile(TestFiles::Filename(file));
        settings.values.openWithDirectory = TestFiles::Filename(programs);
        settings.values.favoritesDirectory = TestFiles::Filename(favorites);
        Require(settings.Save(false), "save literal POSIX paths");
        const SettingsStore restarted(path);
        const bool files = restarted.values.recentFiles == settings.values.recentFiles;
        const bool tools = restarted.values.openWithDirectory == settings.values.openWithDirectory;
        const bool folders = restarted.values.favoritesDirectory == settings.values.favoritesDirectory;
        if (!files || !tools || !folders) {
            std::println(stderr, "relative {}: recent {}, open with {}, favorites {}", relative, files, tools, folders);
            correct = false;
        }
        settings.values.openWithDirectory = TestFiles::Filename(quoted);
        settings.values.favoritesDirectory = TestFiles::Filename(multiline);
        Require(settings.Save(true), "save literal directory names explicitly");
        const SettingsStore saved(path);
        Require(saved.values.openWithDirectory == settings.values.openWithDirectory &&
                    saved.values.favoritesDirectory == settings.values.favoritesDirectory &&
                    saved.values.recentFiles == settings.values.recentFiles,
                "quoted and multiline directory names round-trip without adding INI lines");
    }
    Require(correct, "newlines, trailing spaces and environment-like names survive a settings restart");
}
#endif

void CheckDirectoryVariables(const wxString& path) {
    const auto root = TestFiles::TemporaryDirectory();
    const auto literal = root / "tools-$WXNOTEPAD_INNER-%WXNOTEPAD_INNER%";
    std::filesystem::create_directory(literal);
    const auto directory = TestFiles::Filename(literal);
    Require(wxSetEnv("WXNOTEPAD_OUTER", directory) && wxSetEnv("WXNOTEPAD_INNER", "expanded"),
            "prepare a directory variable with literal variable names");
    WriteSettings(path,
                  "[Settings]\nOpenWithDir=%WXNOTEPAD_OUTER%\nFavorites=%WXNOTEPAD_OUTER%/sub-$WXNOTEPAD_INNER\n");
    const SettingsStore settings(path);
    const auto child =
        RecentFiles::ExpandPath(TestFiles::Filename(root / "$WXNOTEPAD_INNER"), RecentFiles::PathKind::Directory);
#ifndef __WXMSW__
    wxString oldConfig;
    const bool hadConfig = wxGetEnv("XDG_CONFIG_HOME", &oldConfig);
    TestFiles::WriteBytes(root / "user-dirs.dirs", "XDG_DOCUMENTS_DIR=\"" + directory.utf8_string() + "\"\n");
    Require(wxSetEnv("XDG_CONFIG_HOME", TestFiles::Filename(root)), "select an isolated Documents directory");
    const auto document = RecentFiles::ExpandPath("%CSIDL:MYDOCUMENTS%/$WXNOTEPAD_INNER/report.txt");
    const auto favorites =
        RecentFiles::ExpandPath("%CSIDL:MYDOCUMENTS%/sub-$WXNOTEPAD_INNER", RecentFiles::PathKind::Directory);
    if (hadConfig)
        wxSetEnv("XDG_CONFIG_HOME", oldConfig);
    else
        wxUnsetEnv("XDG_CONFIG_HOME");
    Require(document == TestFiles::Filename(literal / "$WXNOTEPAD_INNER" / "report.txt"),
            "a portable recent file keeps the native Documents path and the literal suffix");
    Require(favorites == TestFiles::Filename(literal / "sub-expanded"),
            "expand the configured suffix without expanding variables inside the native Documents path");
#endif
    wxUnsetEnv("WXNOTEPAD_OUTER");
    wxUnsetEnv("WXNOTEPAD_INNER");
    Require(settings.values.openWithDirectory == directory &&
                settings.values.favoritesDirectory == TestFiles::Filename(literal / "sub-expanded"),
            "expand variables in the configured directory only once, including mixed percent and dollar syntax");
    Require(child == TestFiles::Filename(root / "expanded"), "a native separator before a variable stays in the path");
}

void CheckBulkFields(const wxString& path) {
    const auto referencePath = TestFiles::Filename(TestFiles::TemporaryDirectory("sequential-fields.ini"));
    const wxString original = "; preamble\n [STYLES] \n ; keep\nComment=old\ncomment=lower-case\n"
                              "[Styles]\nComment = duplicate\nUnknown=keep\n[broken\nComment=outside\n";
    WriteSettings(referencePath, original);
    WriteSettings(path, original);
    const std::array<IniDocument::Field, 6> fields{{
        {"Styles", "Comment", "first"},
        {"New section", "one", ""},
        {"Styles", "Empty", ""},
        {"Other", "one", "other"},
        {"new SECTION", "two", "second"},
        {"styles", "Comment", "last"},
    }};
    IniDocument sequential(referencePath);
    Require(sequential.Update([&] {
        for (const auto& field : fields)
            sequential.WriteString(field.key, field.value, {}, field.section, true);
    }),
            "write reference fields individually");
    IniDocument batch(path);
    Require(batch.Update([&] {
        batch.IndexValues();
        batch.WriteFields(fields);
    }) && batch.FindValue("Comment", "styles") == "last",
            "bulk write invalidates the old index");
    Require(ReadSettings(path) == ReadSettings(referencePath),
            "bulk and sequential writes preserve identical section order, duplicate handling and unknown lines");
}

void CheckRepeatedKeys(const wxString& path) {
    constexpr int Count = 16000;
    wxString original = "[Settings]\nKeep=before\n";
    for (int i = 0; i < Count; ++i)
        original += "Repeated=old\n";
    original += "repeated=lower\n[SETTINGS]\nRepeated=duplicate\nKeep=after\n[Other]\nRepeated=other\n";
    WriteSettings(path, original);
    IniDocument document(path);
    Require(document.Update([&] { document.WriteString("Repeated", "new", {}); }), "replace many duplicate keys");
    const auto saved = ReadSettings(path);
    Require(saved.EndsWith("[Settings]\r\nRepeated=new\r\nKeep=before\r\nrepeated=lower\r\n"
                           "[SETTINGS]\r\nKeep=after\r\n[Other]\r\nRepeated=other\r\n"),
            "one new key replaces all matching keys without moving unrelated lines");
}

void CheckSharedStyleDestination() {
    namespace fs = std::filesystem;
    const auto folder = TestFiles::TemporaryDirectory("shared-theme");
    fs::create_directory(folder);
    const auto profile = folder / "wxnotepad DarkTheme.ini";
    const auto check = [&](const fs::path& main, bool switchTheme) {
        const auto path = TestFiles::Filename(main);
        WriteSettings(path, "[Styles]\nStyleTheme=1\n[Unrelated]\nKeep=original\n");
        SettingsStore settings(path);
        Require(settings.values.fonts.theme == StyleTheme::Dark, "open the selected dark configuration");
        const wxString style = "font:$(Code); size:16";
        settings.values.fonts.codeStyle = style;
        settings.values.schemeExtensions[SyntaxLanguage::Python] = "shared";
        settings.values.showToolbar = false;
        const bool saved = switchTheme ? settings.SwitchStyleTheme(StyleTheme::Default) : settings.Save(true);
        const SettingsStore restarted(path);
        const bool complete =
            saved && restarted.values.fonts.codeStyle == style &&
            SyntaxExtensionsFor(SyntaxLanguage::Python, restarted.values.schemeExtensions) == "shared" &&
            (switchTheme || !restarted.values.showToolbar) && ReadSettings(path).Contains("Keep=original");
        if (!complete) std::println(stderr, "shared theme switch {} saved {}", switchTheme, saved);
        return complete;
    };
    bool complete = check(profile, false);
    complete &= check(profile, true);
#ifndef __WXMSW__
    const auto alias = folder / "alias.ini";
    fs::create_symlink(profile.filename(), alias);
    complete &= check(alias, false);
    complete &= check(alias, true);
    Require(fs::is_symlink(alias), "a shared style save keeps the configuration symlink");
#endif
    Require(complete, "style and configuration edits sharing one destination are committed together");
}

void CheckStyleBounds() {
    const auto path = TestFiles::Filename(TestFiles::TemporaryDirectory("bounded-styles.ini"));
    const auto source = TestFiles::Filename(TestFiles::TemporaryDirectory("bounded-import.ini"));
    const auto target = TestFiles::Filename(TestFiles::TemporaryDirectory("bounded-export.ini"));
    const auto emoji = wxString::FromUTF8("😀");
    const auto replacement = wxString(wxUniChar(0xfffd));
    const wxString style('a', 126);
    const wxString fits('b', 125);
    const wxString extensions('c', 254);
    WriteSettings(source, "[Global Styles]\nDefault Code Style=" + style + emoji + "x\nDefault Text Style=" + fits +
                              emoji + "x\nMargin and Line Number=" + style + emoji + "\n[Python Script]\nDefault=" +
                              style + emoji + "\n[File Extensions]\nPython Script=" + extensions + emoji + "\n");
    SettingsStore settings(path);
    Require(settings.ImportStyles(source), "import styles near the original UTF-16 limits");
    const auto checkStyles = [&](const SettingsStore& store) {
        const auto& fonts = store.values.fonts;
        Require(fonts.GlobalStyle("Margin and Line Number") == style + replacement &&
                    fonts.Scheme(SyntaxLanguage::Python).defaultStyle == style + replacement &&
                    store.values.schemeExtensions.at(SyntaxLanguage::Python) == extensions + replacement,
                "style and extension limits count UTF-16 units and replace only split pairs");
    };
    Require(settings.Save(false) && settings.ExportStyles(target), "persist and export valid bounded styles");
    for (const SettingsStore& store : {settings, SettingsStore(path), SettingsStore(target)}) {
        checkStyles(store);
        Require(store.values.fonts.codeStyle == style + replacement && store.values.fonts.textStyle == fits + emoji,
                "manual import bounds the default styles before saving and exporting");
    }
    SettingsStore startup(source);
    checkStyles(startup);
    Require(startup.values.fonts.codeStyle == style + emoji + "x" &&
                startup.values.fonts.textStyle == fits + emoji + "x",
            "startup retains complete default font strings for the font chooser");
    startup.values.showToolbar = !startup.values.showToolbar;
    Require(startup.Save(false) && ReadSettings(source).Contains("Default Code Style=" + style + emoji + "x") &&
                ReadSettings(source).Contains("Python Script=" + extensions + emoji),
            "changing an unrelated option retains the complete original style and extension fields");
}

void CheckStyleFileIsolation(const wxString& path) {
    WriteSettings(path, "[Settings]\nWordWrap=1\n[Main Only]\nKeep=main\n"
                        "[Window Position 1024x768]\nRunDlgSizeX=321\n");
    const auto importFile = TestFiles::TemporaryDirectory("imported-styles.ini");
    const auto exportFile = TestFiles::TemporaryDirectory("exported-styles.ini");
    const auto importPath = TestFiles::Filename(importFile);
    const auto exportPath = TestFiles::Filename(exportFile);
    WriteSettings(importPath, "[Settings]\nWordWrap=0\n[Import Only]\nKeep=import\n"
                              "[Window Position 1024x768]\nRunDlgSizeX=999\n"
                              "[Global Styles]\nDefault Code Style=font:Fixture; size:17\n"
                              "[File Extensions]\nPython Script=fixture\n");
    WriteSettings(exportPath, "[Settings]\nWordWrap=0\n[Export Only]\nKeep=export\n");
    const auto importedBytes = TestFiles::Bytes(importFile);
    SettingsStore settings(path);
    const auto saveMain = [&](bool wordWrap) {
        Require(settings.Path() == path && settings.OriginalRunCommandWidth(1024, 768) == 321 &&
                    settings.OriginalRunCommandWidth(800, 600) == 321,
                "profile operations retain the primary file identity and cached section data");
        settings.values.wordWrap = wordWrap;
        Require(settings.Save(false), "ordinary settings save succeeds after an external profile operation");
        const SettingsStore restarted(path);
        const auto mainText = ReadSettings(path);
        Require(restarted.values.wordWrap == wordWrap && mainText.Contains("[Main Only]\r\nKeep=main\r\n") &&
                    !mainText.Contains("[Import Only]") && !mainText.Contains("[Export Only]"),
                "ordinary settings save updates the primary file and preserves only its unrelated sections");
        Require(TestFiles::Bytes(importFile) == importedBytes,
                "ordinary settings save leaves the import source intact");
    };

    const auto initialMain = ReadSettings(path);
    Require(settings.ImportStyles(importPath) && settings.values.fonts.codeStyle == "font:Fixture; size:17" &&
                settings.values.schemeExtensions.at(SyntaxLanguage::Python) == "fixture" && settings.values.wordWrap,
            "import reads styles and associations without importing ordinary settings");
    Require(ReadSettings(path) == initialMain, "style import leaves primary file bytes pending until settings save");
    saveMain(false);
    Require(SettingsStore(path).values.fonts.codeStyle == "font:Fixture; size:17",
            "imported styles are persisted by the following primary settings save");

    const auto beforeExport = ReadSettings(path);
    Require(settings.ExportStyles(exportPath), "export styles into an existing separate file");
    const auto exportedBytes = TestFiles::Bytes(exportFile);
    Require(ReadSettings(exportPath).Contains("[Export Only]\r\nKeep=export\r\n") &&
                ReadSettings(exportPath).Contains("Default Code Style=font:Fixture; size:17") &&
                ReadSettings(path) == beforeExport,
            "style export preserves destination sections and leaves the primary file untouched");
    saveMain(true);
    Require(TestFiles::Bytes(exportFile) == exportedBytes,
            "ordinary settings save leaves the export destination intact");

    const auto fonts = settings.values.fonts;
    const auto extensions = settings.values.schemeExtensions;
    const auto beforeFailure = ReadSettings(path);
    const auto missingImport = TestFiles::Filename(TestFiles::TemporaryDirectory("missing-styles.ini"));
    Require(!settings.ImportStyles(missingImport) && settings.values.fonts == fonts &&
                settings.values.schemeExtensions == extensions && ReadSettings(path) == beforeFailure,
            "failed import retains the current profile and primary file");
    saveMain(false);
    Require(TestFiles::Bytes(exportFile) == exportedBytes,
            "save after failed import leaves the export destination intact");

    const auto missingExport = TestFiles::Filename(TestFiles::TemporaryDirectory("missing-style-directory/export.ini"));
    Require(!settings.ExportStyles(missingExport) && !wxFileExists(missingExport),
            "export failure in an absent directory leaves no destination file");
    saveMain(true);
    Require(TestFiles::Bytes(exportFile) == exportedBytes, "save after failed export leaves the earlier export intact");
}
} // namespace

class SettingsStoreApp final : public wxApp {
public:
    bool OnInit() override { return true; }
    int OnRun() override {
        try {
            const auto path = TestFiles::Filename(TestFiles::TemporaryDirectory("settings.ini"));
            CheckSettingsReplacement();
            CheckExternalChanges();
            CheckDamagedSettings();
            CheckUtf16Bounds(path);
            CheckScalarSettings(path);
            CheckWindowCoordinates(path);
            CheckCompletionPunctuation(path);
            CheckIniLineEndings(path);
            CheckHistoryFields(path);
            CheckAsciiIniNames(path);
            CheckIndexedValues(path);
            CheckSchemeIndentation(path);
            CheckHistoryCapacity(path);
            CheckHistorySections(path);
            CheckLiteralPaths();
            CheckDirectoryVariables(path);
            CheckBulkFields(path);
            CheckRepeatedKeys(path);
            CheckSharedStyleDestination();
            CheckStyleBounds();
            CheckStyleFileIsolation(path);
            std::puts("PASS: settings INI semantics, history replacement and profile file isolation");
            return 0;
        } catch (const std::exception& error) {
            DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
            return 1;
        }
    }
};
wxIMPLEMENT_APP(SettingsStoreApp);
