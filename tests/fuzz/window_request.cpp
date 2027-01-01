#include "support.h"
#include "app/window_request.h"
#include "settings/original_settings_constants.h"
#include <wx/filename.h>
#include <algorithm>
#include <array>
#include <limits>
#include <string>
#include <utility>

namespace {
constexpr size_t StructuredHeaderBytes = 16;

bool SameInitialLocation(const std::optional<InitialLocation>& first, const std::optional<InitialLocation>& second) {
    if (first.has_value() != second.has_value()) return false;
    if (!first) return true;
    return first->line == second->line && first->column == second->column && first->columnType == second->columnType;
}

bool SameSearch(const std::optional<StartupSearch>& first, const std::optional<StartupSearch>& second) {
    if (first.has_value() != second.has_value()) return false;
    if (!first) return true;
    return first->query == second->query && first->regularExpression == second->regularExpression &&
           first->transformBackslashes == second->transformBackslashes && first->backward == second->backward;
}

bool SameSource(const WindowRequest::SourceEncoding& first, const WindowRequest::SourceEncoding& second) {
    if (first.index() != second.index()) return false;
    if (std::holds_alternative<EncodingChoice>(first))
        return std::get<EncodingChoice>(first) == std::get<EncodingChoice>(second);
    return true;
}

bool SameRequest(const WindowRequest& first, const WindowRequest& second) {
    return first.startup == second.startup && first.encoding == second.encoding &&
           first.currentEncoding == second.currentEncoding && first.eol == second.eol &&
           first.scheme == second.scheme &&
           first.titleExcerpt.value_or(wxString{}) == second.titleExcerpt.value_or(wxString{}) &&
           SameSource(first.source, second.source) &&
           SameInitialLocation(first.initialLocation, second.initialLocation) && first.readOnly == second.readOnly &&
           first.ordinaryFile == second.ordinaryFile && first.quietCreate == second.quietCreate &&
           first.changeNotify == second.changeNotify && first.line == second.line && first.column == second.column &&
           first.startupId == second.startupId && SameSearch(first.search, second.search);
}

void CheckDecodedRequest(const WindowRequest& request) {
    Fuzz::Check(request.line >= 0 && request.column >= 0 && (request.line == 0) == (request.column == 0),
                "decoded restart caret is either absent or a positive pair");
    if (request.scheme)
        Fuzz::Check(std::to_underlying(*request.scheme) < std::to_underlying(SyntaxLanguage::Count),
                    "decoded scheme stays within SyntaxLanguage::Count");
    if (request.eol)
        Fuzz::Check(*request.eol >= Scintilla::EndOfLine::CrLf && *request.eol <= Scintilla::EndOfLine::Lf,
                    "decoded EOL stays within Scintilla::EndOfLine bounds");
    Fuzz::Check(request.startup.empty() ? request.search.has_value() : wxFileName(request.startup).IsAbsolute(),
                "decoded request has an absolute path or a search query");
    (void)request.LoadSource(false);
    (void)request.LoadSource(true);

    const auto reencoded = WindowRequestProtocol::Encode(request);
    const auto redecoded = WindowRequestProtocol::Decode(reencoded);
    if (!redecoded) Fuzz::Fail("an accepted WindowRequest re-decodes after Encode");
    Fuzz::Check(SameRequest(request, *redecoded), "WindowRequest roundtrips losslessly through Encode/Decode");
}

wxString SanitizedText(std::string_view bytes) {
    std::string clean;
    clean.reserve(bytes.size());
    for (const char ch : bytes) {
        if (ch != '\0') clean.push_back(ch);
    }
    if (!IsUtf8(clean)) {
        for (char& ch : clean) {
            if (static_cast<unsigned char>(ch) >= 0x80U)
                ch = static_cast<char>('a' + (static_cast<unsigned>(static_cast<unsigned char>(ch)) & 15U));
        }
    }
    return wxString::FromUTF8(clean.data(), clean.size());
}

std::optional<EncodingChoice> CanonicalEncoding(uint8_t byte) {
    const auto all = ReloadEncodings();
    const auto index = static_cast<size_t>(byte) % (all.size() + 3);
    if (index == 0) return std::nullopt;
    if (index == 1) return DefaultEncodingChoice(0);
    if (index == 2) return DefaultEncodingChoice(5);
    return DefaultEncodingChoice(EncodingSetting(EncodingChoice(all[index - 3].encoding)));
}

void CheckStructuredRoundTrip(const uint8_t* data, size_t size) {
    if (size < StructuredHeaderBytes) return;
    WindowRequest request;
    const unsigned flags = data[0];
    const unsigned flags2 = data[1];
    const auto payload = Fuzz::Bytes(data + StructuredHeaderBytes, size - StructuredHeaderBytes);
    const size_t split1 = payload.size() / 3;
    const size_t split2 = (payload.size() * 2) / 3;
    const auto part1 = SanitizedText(payload.substr(0, split1));
    const auto part2 = SanitizedText(payload.substr(split1, split2 - split1));
    const auto part3 = SanitizedText(payload.substr(split2));

    const bool hasSearch = (flags & 1U) != 0;
    if (!hasSearch || (flags & 2U) != 0) {
#ifdef __WXMSW__
        request.startup = "C:\\wxnotepad-fuzz\\" + part1;
#else
        request.startup = "/wxnotepad-fuzz/" + part1;
#endif
    }
    request.encoding = CanonicalEncoding(data[2]);
    request.currentEncoding = CanonicalEncoding(data[3]);
    if (flags & 4U) {
        request.eol = static_cast<Scintilla::EndOfLine>(data[4] % 3);
    }
    if (flags & 8U) {
        const auto count = static_cast<size_t>(std::to_underlying(SyntaxLanguage::Count));
        request.scheme = static_cast<SyntaxLanguage>(data[5] % count);
    }
    if (flags & 16U) {
        request.source = DocumentLoad::NativeAnsiSource{};
    } else if (const auto source = CanonicalEncoding(data[6])) {
        request.source = *source;
    }
    request.readOnly = (flags & 32U) != 0;
    request.ordinaryFile = (flags & 64U) != 0;
    request.quietCreate = (flags & 128U) != 0;
    if (flags2 & 1U) request.changeNotify = (flags2 & 2U) != 0;
    if (flags2 & 4U) {
        request.line = static_cast<Scintilla::Position>(data[7]) + 1;
        request.column = static_cast<Scintilla::Position>(data[8]) + 1;
    }
    if (flags2 & 8U) {
        const intptr_t line = static_cast<intptr_t>(data[9]) - 128;
        const intptr_t column = static_cast<intptr_t>(data[10]) - 128;
        const unsigned locationBits = data[11];
        unsigned type = 0;
        if (locationBits & 1U) {
            type = (locationBits >> 1U) % (std::to_underlying(Scintilla::ColumnType::Byte) + 1);
        } else {
            const unsigned tabWidth =
                (locationBits >> 1U) % (static_cast<unsigned>(OriginalSettingLimits::MaxTabWidth) + 1);
            type = tabWidth << InitialLocation::TabWidthShift;
        }
        request.initialLocation = InitialLocation{line, column, type};
    }
    request.startupId = part2;
    if (flags2 & 16U) request.titleExcerpt = part3;
    if (hasSearch) {
        request.search = StartupSearch{
            .query = part3,
            .regularExpression = (flags2 & 32U) != 0,
            .transformBackslashes = (flags2 & 64U) != 0,
            .backward = (flags2 & 128U) != 0,
        };
    }

    const auto encoded = WindowRequestProtocol::Encode(request);
    const auto decoded = WindowRequestProtocol::Decode(encoded);
    if (!decoded) Fuzz::Fail("a valid structured WindowRequest decodes after Encode");
    Fuzz::Check(SameRequest(request, *decoded), "structured WindowRequest roundtrips losslessly");
}
} // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    Fuzz::InitializeWx();
    const auto bytes = Fuzz::Bytes(data, size);
    const auto packet = IsUtf8(bytes) ? wxString::FromUTF8(bytes.data(), bytes.size())
                                      : wxString(reinterpret_cast<const char*>(data), wxConvISO8859_1, size);

    if (const auto text = WindowRequestProtocol::DecodeText(packet)) {
        Fuzz::Check(text->find('\0') == wxString::npos, "DecodeText never accepts embedded NUL");
    }
    if (const auto decoded = WindowRequestProtocol::Decode(packet)) {
        CheckDecodedRequest(*decoded);
    }
    CheckStructuredRoundTrip(data, size);
    return 0;
}
