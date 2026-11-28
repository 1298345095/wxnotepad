#ifndef WXNOTEPAD_TESTS_FILE_HELPERS_H
#define WXNOTEPAD_TESTS_FILE_HELPERS_H

#include <wx/string.h>
#include <wx/filefn.h>
#include <wx/filename.h>
#include <filesystem>
#include <fstream>
#include <array>
#include <stdexcept>
#include <string>
#include <string_view>

namespace TestFiles {
class TemporaryRoot {
public:
    TemporaryRoot() {
        const auto name = wxFileName::CreateTempFileName("wxnotepad-tests-");
        // Reject collisions when converting the reserved name to a directory.
        // wxMkdir creates it atomically; Unix access is restricted to the owner.
        if (name.empty() || !wxRemoveFile(name) || !wxMkdir(name, 0700))
            throw std::filesystem::filesystem_error("create private test directory",
                                                    std::make_error_code(std::errc::io_error));
#ifdef __WXMSW__
        path_ = std::filesystem::canonical(std::filesystem::path(name.ToStdWstring()));
#else
        path_ = std::filesystem::canonical(std::filesystem::path(name.ToStdString(wxConvUTF8)));
#endif
    }
    ~TemporaryRoot() {
        std::error_code error;
        std::filesystem::remove_all(path_, error);
    }
    TemporaryRoot(const TemporaryRoot&) = delete;
    TemporaryRoot& operator=(const TemporaryRoot&) = delete;
    const std::filesystem::path& Path() const { return path_; }

private:
    std::filesystem::path path_;
};

inline std::filesystem::path TemporaryDirectory(std::string_view fixture = {}) {
    // Document Open and native dialogs expand Windows TEMP's 8.3 aliases.
    static const TemporaryRoot root;
    return fixture.empty() ? root.Path() : root.Path() / fixture;
}
inline wxString Filename(const std::filesystem::path& path) {
#ifdef __WXMSW__
    return wxString(path.wstring());
#else
    return wxString::FromUTF8(path.string());
#endif
}
inline std::filesystem::path Utf8Path(std::string_view text) {
    // Runtime narrow inputs are UTF-8, independent of the Windows ANSI code page.
    return std::filesystem::path(std::u8string(text.begin(), text.end()));
}
inline std::string Unhex(std::string_view hex) {
    std::string bytes;
    for (size_t index = 0; index < hex.size(); index += 2)
        bytes += static_cast<char>(std::stoul(std::string(hex.substr(index, 2)), nullptr, 16));
    return bytes;
}
inline std::string Bytes(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input.is_open()) throw std::runtime_error("saved file must exist");
    // Read blocks without an instrumented iterator step for every byte.
    // Reading to EOF also preserves callers observing a growing child-process log.
    std::array<char, 64 * 1024> buffer;
    std::string bytes;
    while (input) {
        input.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        bytes.append(buffer.data(), static_cast<size_t>(input.gcount()));
    }
    if (input.bad() || !input.eof()) throw std::runtime_error("saved file must be read completely");
    return bytes;
}
inline void WriteBytes(const std::filesystem::path& path, std::string_view bytes) {
    std::ofstream output(path, std::ios::binary);
    output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
}
} // namespace TestFiles

#endif // WXNOTEPAD_TESTS_FILE_HELPERS_H
