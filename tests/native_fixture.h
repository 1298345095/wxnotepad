#pragma once

#include <wx/app.h>
#include <wx/init.h>
#include <stdexcept>

namespace NativeFixture {
class Failure final : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// Fixtures own their scenario state; wxApp owns the native event loop and the
// windows released to it. Keep fixture state alive through wxEntryCleanup.
template <class Fixture> int RunInitialized() {
    Fixture fixture;
    const int result = fixture.Start() ? fixture.Run() : 2;
    wxTheApp->OnExit();
    wxEntryCleanup();
    return result;
}
} // namespace NativeFixture

#ifdef __WXMSW__
#define WXNOTEPAD_NATIVE_FIXTURE(Fixture)                                                                              \
    wxIMPLEMENT_APP_NO_MAIN(wxApp);                                                                                    \
    extern "C" int WINAPI WinMain(HINSTANCE instance, HINSTANCE previous, wxCmdLineArgType commandLine, int show) {    \
        wxDISABLE_DEBUG_SUPPORT();                                                                                     \
        if (!wxEntryStart(instance, previous, commandLine, show)) return 2;                                            \
        return NativeFixture::RunInitialized<Fixture>();                                                               \
    }
#else
#define WXNOTEPAD_NATIVE_FIXTURE(Fixture)                                                                              \
    wxIMPLEMENT_APP_NO_MAIN(wxApp);                                                                                    \
    int main(int argc, char** argv) {                                                                                  \
        wxDISABLE_DEBUG_SUPPORT();                                                                                     \
        if (!wxEntryStart(argc, argv)) return 2;                                                                       \
        return NativeFixture::RunInitialized<Fixture>();                                                               \
    }
#endif
