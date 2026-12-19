#include "app/window_request.h"
#include "app/startup_options.h"
#include "turkish_ctype.h"
#include <wx/cmdargs.h>
#include <array>
#include <cstdio>
#include <string_view>
#include <type_traits>

namespace {
static_assert(!std::is_assignable_v<WindowRequest::SourceEncoding&, FileEncoding>);
static_assert(!std::is_assignable_v<WindowRequest::SourceEncoding&, QuickReloadEncoding>);

bool StartupFlags() {
    const TurkishCtype locale;
    for (const auto* flag : {L"-UTF8SIG", L"--UTF-8-SIGNATURE", L"-UNICODE"}) {
        std::array args = {L"wxnotepad", flag, L"-I", L"-s", L"INI", L"FILE.INI"};
        wxCmdLineArgsArray argv;
        argv.Init(static_cast<int>(args.size()), args.data());
        const auto options = ParseStartupOptions(static_cast<int>(args.size()), argv, false);
        const auto format = std::wstring_view(flag) == L"-UNICODE" ? FileEncoding::Utf16Le : FileEncoding::Utf8;
        if (!options.valid || !options.startInTray || options.request.currentEncoding != EncodingChoice(format, true) ||
            options.schemeName != "INI" || options.request.startup != "FILE.INI")
            return false;
    }
    return true;
}

bool ExplicitSource() {
    WindowRequest request;
    request.source = EncodingChoice(FileEncoding::Windows949);
    request.search = StartupSearch{};
    const wxString packet = "open\n\n\n\n949\n0\n0\n0\n0\n\n\n\n\n\n\n\n8\n0\n\n";
    const auto decoded = WindowRequestProtocol::Decode(packet);
    return WindowRequestProtocol::Encode(request) == packet && decoded &&
           std::get<EncodingChoice>(decoded->LoadSource()) == EncodingChoice(FileEncoding::Windows949);
}

bool FileRequest() {
    WindowRequest request;
#ifdef __WXMSW__
    request.startup = L"C:\\\u8d44\u6599.txt";
    const wxString path = "Qzpc6LWE5paZLnR4dA==";
#else
    request.startup = L"/\u8d44\u6599.txt";
    const wxString path = "L+i1hOaWmS50eHQ=";
#endif
    request.encoding = EncodingChoice(FileEncoding::Windows932);
    request.scheme = SyntaxLanguage::Python;
    request.source = DocumentLoad::NativeAnsiSource{};
    request.readOnly = true;
    request.line = 24;
    request.column = 7;
    request.ordinaryFile = true;
    request.initialLocation = InitialLocation{9, 5, 2};
    request.startupId = "app-42";
    request.currentEncoding = EncodingChoice(FileEncoding::Windows949);
    request.eol = Scintilla::EndOfLine::Lf;
    request.quietCreate = true;
    request.changeNotify = false;
    request.titleExcerpt = L"\u6807\u9898";
    const wxString packet =
        "open\n" + path + "\n932\n2\nANSI\n1\n24\n7\n1\n9\n5\n2\nYXBwLTQy\n949\n2\n\n0\n1\n0\n5qCH6aKY";
    const auto decoded = WindowRequestProtocol::Decode(packet);
    return WindowRequestProtocol::Encode(request) == packet && decoded && decoded->startup == request.startup &&
           decoded->encoding == request.encoding && decoded->scheme == request.scheme &&
           std::holds_alternative<DocumentLoad::NativeAnsiSource>(decoded->source) && decoded->readOnly &&
           decoded->line == 24 && decoded->column == 7 && decoded->ordinaryFile && decoded->initialLocation &&
           decoded->initialLocation->line == 9 && decoded->initialLocation->column == 5 &&
           decoded->initialLocation->columnType == 2 && decoded->startupId == "app-42" &&
           decoded->currentEncoding == request.currentEncoding && decoded->eol == request.eol && !decoded->search &&
           decoded->quietCreate && decoded->changeNotify == false && decoded->titleExcerpt == request.titleExcerpt;
}

bool LocationFields() {
    WindowRequest request;
    request.search = StartupSearch{"find"};
    const auto accepted = [&] {
        return WindowRequestProtocol::Decode(WindowRequestProtocol::Encode(request)).has_value();
    };
    for (unsigned type : {0U, 1U, 2U, 16U, 4096U}) {
        request.initialLocation = InitialLocation{0, -1, type};
        if (!accepted()) return false;
    }
    for (unsigned type : {3U, 17U, 4112U, 0xffffffffU}) {
        request.initialLocation = InitialLocation{1, 2, type};
        if (accepted()) return false;
    }
    request.initialLocation.reset();
    request.line = 1;
    if (accepted()) return false;
    request.line = 0;
    request.column = 1;
    if (accepted()) return false;
    request.line = -1;
    return !accepted();
}

bool InvalidTextFields() {
    WindowRequest request;
    request.search = StartupSearch{"find"};
    request.startupId = "id";
    request.titleExcerpt = "title";
    const auto packet = WindowRequestProtocol::Encode(request);
    const auto rejected = [&](const wxString& oldText, const wxString& replacement) {
        auto changed = packet;
        return changed.Replace(oldText, replacement) == 1 && !WindowRequestProtocol::Decode(changed);
    };
    // A broken path must never turn an open-and-find request into a search
    // of the receiver's current document. /w== decodes to an invalid UTF-8 byte.
    return rejected("open\n\n", "open\n!\n") && rejected("open\n\n", "open\n/w==\n") && rejected("ZmluZA==", "ZmluZ") &&
           rejected("ZmluZA==", "/w==") && rejected("aWQ=", "AA==") && rejected("aWQ=", "!") &&
           rejected("dGl0bGU=", "dGl0bGU");
}

bool FilelessSearch() {
    WindowRequest request;
    request.search = StartupSearch{L"\u67e5\u627e\n", true, false, true};
    const wxString packet = "open\n\n\n\n\n0\n0\n0\n0\n\n\n\n\n\n\n5p+l5om+Cg==\n13\n0\n\n";
    const auto decoded = WindowRequestProtocol::Decode(packet);
    return WindowRequestProtocol::Encode(request) == packet && decoded && decoded->startup.empty() &&
           !decoded->initialLocation && !decoded->changeNotify && decoded->search &&
           decoded->search->query == request.search->query && decoded->search->regularExpression &&
           !decoded->search->transformBackslashes && decoded->search->backward &&
           !WindowRequestProtocol::Decode(packet + "\n");
}
} // namespace

int main() {
    if (!StartupFlags()) {
        std::fputs("Startup flags must use ASCII case rules without changing operands\n", stderr);
        return 1;
    }
    if (!ExplicitSource()) {
        std::fputs("Explicit source encoding differs from the existing window protocol\n", stderr);
        return 1;
    }
    if (!FileRequest()) {
        std::fputs("File request differs from the existing window protocol\n", stderr);
        return 1;
    }
    if (!LocationFields()) {
        std::fputs("Invalid jump mode or partial restart caret accepted by the window protocol\n", stderr);
        return 1;
    }
    if (!InvalidTextFields()) {
        std::fputs("Invalid text fields changed the meaning of a window request\n", stderr);
        return 1;
    }
    if (!FilelessSearch()) {
        std::fputs("Fileless search differs from the existing window protocol\n", stderr);
        return 1;
    }
    return 0;
}
