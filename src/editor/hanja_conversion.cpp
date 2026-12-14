// Adapted from pinned Scintilla HanjaDic.cxx / ScintillaWin::SelectionToHangul.
// Copyright 2015 Neil Hodgson; see licenses/Scintilla.txt.
#include "editor/editor_core.h"
#include "editor/command_undo_group.h"
#include <wx/string.h>
#include <windows.h>
#include <ole2.h>

namespace {
interface IRadical;
interface IHanja;
interface IStrokes;

enum HANJA_TYPE { HANJA_UNKNOWN = 0, HANJA_K0 = 1, HANJA_K1 = 2, HANJA_OTHER = 3 };

interface IHanjaDic : IUnknown {
    STDMETHOD(OpenMainDic)();
    STDMETHOD(CloseMainDic)();
    STDMETHOD(GetHanjaWords)(BSTR bstrHangul, SAFEARRAY * ppsaHanja, VARIANT_BOOL * pfFound);
    STDMETHOD(GetHanjaChars)(unsigned short wchHangul, BSTR* pbstrHanjaChars, VARIANT_BOOL* pfFound);
    STDMETHOD(HanjaToHangul)(BSTR bstrHanja, BSTR * pbstrHangul);
    STDMETHOD(GetHanjaType)(unsigned short wchHanja, HANJA_TYPE* pHanjaType);
    STDMETHOD(GetHanjaSense)(unsigned short wchHanja, BSTR* pbstrSense);
    STDMETHOD(GetRadicalID)(short SeqNumOfRadical, short* pRadicalID, unsigned short* pwchRadical);
    STDMETHOD(GetRadical)(short nRadicalID, IRadical** ppIRadical);
    STDMETHOD(RadicalIDToHanja)(short nRadicalID, unsigned short* pwchRadical);
    STDMETHOD(GetHanja)(unsigned short wchHanja, IHanja** ppIHanja);
    STDMETHOD(GetStrokes)(short nStrokes, IStrokes** ppIStrokes);
    STDMETHOD(OpenDefaultCustomDic)();
    STDMETHOD(OpenCustomDic)(BSTR bstrPath, long* plUdr);
    STDMETHOD(CloseDefaultCustomDic)();
    STDMETHOD(CloseCustomDic)(long lUdr);
    STDMETHOD(CloseAllCustomDics)();
    STDMETHOD(GetDefaultCustomHanjaWords)(BSTR bstrHangul, SAFEARRAY * *ppsaHanja, VARIANT_BOOL * pfFound);
    STDMETHOD(GetCustomHanjaWords)(long lUdr, BSTR bstrHangul, SAFEARRAY** ppsaHanja, VARIANT_BOOL* pfFound);
    STDMETHOD(PutDefaultCustomHanjaWord)(BSTR bstrHangul, BSTR bstrHanja);
    STDMETHOD(PutCustomHanjaWord)(long lUdr, BSTR bstrHangul, BSTR bstrHanja);
    STDMETHOD(MaxNumOfRadicals)(short* pVal);
    STDMETHOD(MaxNumOfStrokes)(short* pVal);
    STDMETHOD(DefaultCustomDic)(long* pVal);
    STDMETHOD(DefaultCustomDic)(long pVal);
    STDMETHOD(MaxHanjaType)(HANJA_TYPE * pHanjaType);
    STDMETHOD(MaxHanjaType)(HANJA_TYPE pHanjaType);
};

constexpr GUID HanjaDictionaryInterface = {
    0xad75f3ac, 0x18cd, 0x48c6, {0xa2, 0x7d, 0xf1, 0xe9, 0xa7, 0xdc, 0xe4, 0x32}};

class Dictionary {
public:
    ~Dictionary() {
        if (dictionary_) {
            if (opened_) dictionary_->CloseMainDic();
            dictionary_->Release();
        }
    }
    bool Open() { return Open(L"imkrhjd.hanjadic") || Open(L"mshjdic.hanjadic"); }
    bool Map(std::wstring& text) const {
        bool changed = false;
        for (wchar_t& character : text) {
            HANJA_TYPE type = HANJA_UNKNOWN;
            if (FAILED(dictionary_->GetHanjaType(character, &type)) || type == HANJA_UNKNOWN) continue;
            BSTR input = SysAllocStringLen(&character, 1);
            BSTR output = nullptr;
            if (SUCCEEDED(dictionary_->HanjaToHangul(input, &output)) && output && SysStringLen(output)) {
                character = output[0];
                changed = true;
            }
            SysFreeString(output);
            SysFreeString(input);
        }
        return changed;
    }

private:
    bool Open(const wchar_t* program) {
        CLSID id{};
        if (FAILED(CLSIDFromProgID(program, &id))) return false;
        IHanjaDic* instance = nullptr;
        if (FAILED(CoCreateInstance(id, nullptr, CLSCTX_INPROC_SERVER, HanjaDictionaryInterface,
                                    reinterpret_cast<void**>(&instance))))
            return false;
        if (dictionary_) dictionary_->Release();
        dictionary_ = instance;
        opened_ = SUCCEEDED(instance->OpenMainDic());
        return opened_;
    }
    IHanjaDic* dictionary_ = nullptr;
    bool opened_ = false;
};
} // namespace

bool EditorControl::Core::ConvertHanja() {
    // Pinned ToggleHanja rejects multiple carets before SelectionToHangul.
    // The menu is disabled without a selection, so it never invokes IME candidates.
    if (sel.Count() > 1 || sel.Empty()) return true;
    AdjustedRanges adjusted;
    if (!CollectStreamRanges(StreamEdit::MapText, adjusted)) return true;
    const auto& range = adjusted.ranges.empty() ? sel.RangeMain() : adjusted.ranges.front();
    const auto start = range.Start().Position();
    const auto length = range.Length();
    if (pdoc->CountUTF16(start, start + length) <= 0) return true;
    const auto input = RangeText(start, start + length);
    auto text = wxString::FromUTF8(input.data(), input.size()).ToStdWstring();
    Dictionary dictionary;
    if (!dictionary.Open()) return false;
    if (dictionary.Map(text)) {
        const auto output = wxString(text).ToStdString(wxConvUTF8);
        const CommandUndoGroup undo(*this);
        ApplyStreamRanges(adjusted);
        ClearSelection();
        InsertPaste(output);
    }
    return true;
}

bool EditorControl::ConvertHanja() {
    bool available = false;
    return core_->RunNativeOperation([&] { available = core_->ConvertHanja(); }) && available;
}
