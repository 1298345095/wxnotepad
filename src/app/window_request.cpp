#include "app/window_request.h"
#include "settings/original_settings_constants.h"
#include <wx/arrstr.h>
#include <wx/base64.h>
#include <wx/filename.h>
#include <limits>
#include <string_view>
#include <utility>

namespace {
constexpr int SearchRegex = 1;
constexpr int SearchBackslashes = 2;
constexpr int SearchBackward = 4;
constexpr int SearchPresent = 8;
constexpr int SearchAllFlags = SearchPresent | SearchRegex | SearchBackslashes | SearchBackward;

// Field order is the wire contract used by both endpoints.
namespace RequestField {
enum : size_t {
    Command,
    Path,
    Encoding,
    Scheme,
    Source,
    ReadOnly,
    Line,
    Column,
    OrdinaryFile,
    InitialLine,
    InitialColumn,
    InitialColumnType,
    StartupId,
    CurrentEncoding,
    EndOfLine,
    SearchQuery,
    SearchFlags,
    QuietCreate,
    ChangeNotify,
    TitleExcerpt,
    Count
};
} // namespace RequestField

wxString EncodeText(const wxString& text) {
    const auto bytes = text.utf8_string();
    return wxBase64Encode(bytes.data(), bytes.size());
}

struct EncodeSource {
    wxString operator()(std::monostate) const { return {}; }
    wxString operator()(DocumentLoad::NativeAnsiSource) const { return "ANSI"; }
    wxString operator()(EncodingChoice encoding) const { return wxString::Format("%d", EncodingSetting(encoding)); }
};

bool DecodeRequestLocation(const wxArrayString& parts, WindowRequest& request) {
    if ((parts[RequestField::ReadOnly] != "0" && parts[RequestField::ReadOnly] != "1") ||
        (parts[RequestField::OrdinaryFile] != "0" && parts[RequestField::OrdinaryFile] != "1"))
        return false;
    request.readOnly = parts[RequestField::ReadOnly] == "1";
    request.ordinaryFile = parts[RequestField::OrdinaryFile] == "1";
    wxLongLong_t line = 0, column = 0;
    if (!parts[RequestField::Line].ToLongLong(&line) || !parts[RequestField::Column].ToLongLong(&column)) return false;
    // A restart caret is either absent (0, 0) or a pair of one-based values.
    if (line < 0 || column < 0 || (line == 0) != (column == 0) || !std::in_range<Scintilla::Position>(line) ||
        !std::in_range<Scintilla::Position>(column))
        return false;
    request.line = static_cast<Scintilla::Position>(line);
    request.column = static_cast<Scintilla::Position>(column);
    if (!parts[RequestField::InitialLine].empty()) {
        unsigned long type = 0;
        if (!parts[RequestField::InitialLine].ToLongLong(&line) ||
            !parts[RequestField::InitialColumn].ToLongLong(&column) ||
            !parts[RequestField::InitialColumnType].ToULong(&type) || !std::in_range<intptr_t>(line) ||
            !std::in_range<intptr_t>(column))
            return false;
        constexpr unsigned tabUnit = 1U << InitialLocation::TabWidthShift;
        if (type > std::to_underlying(Scintilla::ColumnType::Byte) &&
            (type % tabUnit != 0 || type / tabUnit > OriginalSettingLimits::MaxTabWidth))
            return false;
        request.initialLocation =
            InitialLocation{static_cast<intptr_t>(line), static_cast<intptr_t>(column), static_cast<unsigned>(type)};
    } else if (!parts[RequestField::InitialColumn].empty() || !parts[RequestField::InitialColumnType].empty())
        return false;
    return true;
}

std::optional<EncodingChoice> DecodeEncodingSetting(const wxString& text) {
    long setting = 0;
    if (!text.ToLong(&setting) || setting < std::numeric_limits<int>::min() ||
        setting > std::numeric_limits<int>::max())
        return std::nullopt;
    return DefaultEncodingChoice(static_cast<int>(setting));
}

bool DecodeRequestEncoding(const wxArrayString& parts, WindowRequest& request) {
    if (!parts[RequestField::Encoding].empty()) {
        request.encoding = DecodeEncodingSetting(parts[RequestField::Encoding]);
        if (!request.encoding) return false;
    }
    if (!parts[RequestField::CurrentEncoding].empty()) {
        request.currentEncoding = DecodeEncodingSetting(parts[RequestField::CurrentEncoding]);
        if (!request.currentEncoding) return false;
    }
    if (!parts[RequestField::EndOfLine].empty()) {
        long mode = 0;
        if (!parts[RequestField::EndOfLine].ToLong(&mode) || mode < std::to_underlying(Scintilla::EndOfLine::CrLf) ||
            mode > std::to_underlying(Scintilla::EndOfLine::Lf))
            return false;
        request.eol = static_cast<Scintilla::EndOfLine>(mode);
    }
    if (!parts[RequestField::Scheme].empty()) {
        unsigned long scheme = 0;
        if (!parts[RequestField::Scheme].ToULong(&scheme) || scheme >= std::to_underlying(SyntaxLanguage::Count))
            return false;
        request.scheme = static_cast<SyntaxLanguage>(scheme);
    }
    if (parts[RequestField::Source] == "ANSI")
        request.source = DocumentLoad::NativeAnsiSource{};
    else if (!parts[RequestField::Source].empty()) {
        const auto source = DecodeEncodingSetting(parts[RequestField::Source]);
        if (!source) return false;
        request.source = *source;
    }
    return true;
}

} // namespace

DocumentLoad::SourceDecoding WindowRequest::LoadSource(bool newlyCreated) const {
    // Original FileLoad initializes ANSI directly on creation. Existing empty files go through recoding.
    if (newlyCreated && std::holds_alternative<DocumentLoad::NativeAnsiSource>(source)) {
        if (const auto native = NativeEncodingChoice()) return *native;
    }
    return std::visit([](auto value) -> DocumentLoad::SourceDecoding { return value; }, source);
}

wxString WindowRequestProtocol::Encode(const WindowRequest& request) {
    wxArrayString fields;
    fields.Add(wxString{}, RequestField::Count);
    fields[RequestField::Command] = "open";
    fields[RequestField::Path] = EncodeText(request.startup);
    if (request.encoding) fields[RequestField::Encoding] = wxString::Format("%d", EncodingSetting(*request.encoding));
    if (request.scheme) fields[RequestField::Scheme] = wxString::Format("%d", std::to_underlying(*request.scheme));
    fields[RequestField::Source] = std::visit(EncodeSource{}, request.source);
    fields[RequestField::ReadOnly] = request.readOnly ? "1" : "0";
    fields[RequestField::Line] = wxString::Format("%lld", static_cast<long long>(request.line));
    fields[RequestField::Column] = wxString::Format("%lld", static_cast<long long>(request.column));
    fields[RequestField::OrdinaryFile] = request.ordinaryFile ? "1" : "0";
    if (request.initialLocation) {
        const auto& location = *request.initialLocation;
        fields[RequestField::InitialLine] = wxString::Format("%lld", static_cast<long long>(location.line));
        fields[RequestField::InitialColumn] = wxString::Format("%lld", static_cast<long long>(location.column));
        fields[RequestField::InitialColumnType] = wxString::Format("%u", location.columnType);
    }
    fields[RequestField::StartupId] = EncodeText(request.startupId);
    if (request.currentEncoding)
        fields[RequestField::CurrentEncoding] = wxString::Format("%d", EncodingSetting(*request.currentEncoding));
    if (request.eol) fields[RequestField::EndOfLine] = wxString::Format("%d", std::to_underlying(*request.eol));
    int flags = 0;
    if (request.search) {
        const auto& search = *request.search;
        fields[RequestField::SearchQuery] = EncodeText(search.query);
        flags = SearchPresent | (search.regularExpression ? SearchRegex : 0) |
                (search.transformBackslashes ? SearchBackslashes : 0) | (search.backward ? SearchBackward : 0);
    }
    fields[RequestField::SearchFlags] = wxString::Format("%d", flags);
    fields[RequestField::QuietCreate] = request.quietCreate ? "1" : "0";
    if (request.changeNotify) fields[RequestField::ChangeNotify] = *request.changeNotify ? "1" : "0";
    if (request.titleExcerpt) fields[RequestField::TitleExcerpt] = EncodeText(*request.titleExcerpt);
    return wxJoin(fields, '\n', '\0');
}

std::optional<wxString> WindowRequestProtocol::DecodeText(const wxString& field) {
    // wxBase64Decode returns an empty buffer on error. Only an actually
    // empty field can mean a missing path or a deliberately empty query.
    if (field.empty()) return wxString{};
    if (field.find('\0') != wxString::npos) return std::nullopt;
    const auto bytes = wxBase64Decode(field);
    if (!bytes.GetDataLen()) return std::nullopt;
    const std::string_view text(static_cast<const char*>(bytes.GetData()), bytes.GetDataLen());
    if (text.contains('\0') || !IsUtf8(text)) return std::nullopt;
    return wxString::FromUTF8(text.data(), text.size());
}

std::optional<WindowRequest> WindowRequestProtocol::Decode(const wxString& packet) {
    if (packet.length() > MaximumPacketBytes) return std::nullopt;
    const auto parts = wxSplit(packet, '\n', '\0');
    if (parts.size() != RequestField::Count || parts[RequestField::Command] != "open") return std::nullopt;
    WindowRequest request;
    auto path = DecodeText(parts[RequestField::Path]);
    auto startupId = DecodeText(parts[RequestField::StartupId]);
    request.titleExcerpt = DecodeText(parts[RequestField::TitleExcerpt]);
    if (!path || !startupId || !request.titleExcerpt) return std::nullopt;
    request.startup = std::move(*path);
    request.startupId = std::move(*startupId);
    if (!DecodeRequestEncoding(parts, request)) return std::nullopt;
    if (!DecodeRequestLocation(parts, request) ||
        (parts[RequestField::QuietCreate] != "0" && parts[RequestField::QuietCreate] != "1"))
        return std::nullopt;
    request.quietCreate = parts[RequestField::QuietCreate] == "1";
    if (!parts[RequestField::ChangeNotify].empty()) {
        if (parts[RequestField::ChangeNotify] != "0" && parts[RequestField::ChangeNotify] != "1") return std::nullopt;
        request.changeNotify = parts[RequestField::ChangeNotify] == "1";
    }
    if (parts[RequestField::SearchFlags] != "0") {
        long flags = 0;
        if (!parts[RequestField::SearchFlags].ToLong(&flags) || flags < SearchPresent || flags > SearchAllFlags)
            return std::nullopt;
        auto query = DecodeText(parts[RequestField::SearchQuery]);
        if (!query) return std::nullopt;
        request.search = StartupSearch{std::move(*query), (flags & SearchRegex) != 0, (flags & SearchBackslashes) != 0,
                                       (flags & SearchBackward) != 0};
    } else if (!parts[RequestField::SearchQuery].empty())
        return std::nullopt;
    if (request.startup.empty() ? !request.search.has_value() : !wxFileName(request.startup).IsAbsolute())
        return std::nullopt;
    return request;
}
