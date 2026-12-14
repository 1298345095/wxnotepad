#pragma once

#include <optional>

#include <string>
#include <string_view>
#include "editor/native_byte_ranges.h"
#include <wx/string.h>
#include <wx/strconv.h>
#ifdef __WXMSW__
#include <windows.h>
#endif

inline constexpr unsigned Gb18030CodePage = 54936;

// The migrated core stores UTF-8, retaining undecodable native bytes as raw
// invalid UTF-8 bytes. These two boundaries preserve the original ANSI buffer.
std::string NativeDefaultEncodingBytes(std::string_view text);
std::string NativeBytesFromRanges(std::string_view text, intptr_t start, const NativeByteRanges& ranges,
                                  std::optional<unsigned> codePage = std::nullopt);
std::string NativeDefaultEncodingBuffer(std::string_view bytes, NativeByteRanges& raw,
                                        std::optional<unsigned> codePage = std::nullopt);
// Keep high bytes and their DBCS trails, leaving standalone ASCII available to parsers.
void AppendNativeCharacters(NativeByteRanges& output, std::string_view bytes, intptr_t offset, unsigned page);
bool IsDbcsLeadByte(unsigned char byte, unsigned page);
bool StartsWithDbcsPair(std::string_view bytes, unsigned page);
// Width of a native character, or zero for a clipped or malformed lead.
int NativeLegacyCharacterWidth(std::string_view bytes, unsigned page);
// Count UTF-16 units without materializing a converted copy of the raw run.
size_t NativeUtf16Units(std::string_view bytes, unsigned page);
uint32_t NativeDefaultEncodingCharacter(std::string_view bytes, unsigned page);
// Decode only marked runs in a copied range. When requested, retain their
// corresponding UTF-8 offsets for mapping literal fields back to source bytes.
std::string DecodeNativeSpans(std::string_view text, const NativeByteRanges& raw, unsigned page,
                              NativeByteRanges* decoded = nullptr);
// Leave the native buffer without re-encoding Unicode edits through the old page.
std::optional<std::string> NativeBufferToUnicode(std::string_view text, const NativeByteRanges& raw, unsigned page);
std::string NativeDefaultEncodingUnicode(std::string_view bytes, std::optional<unsigned> codePage = {});
// Convert UTF-8 through the target buffer code page after an accepted ANSI warning.
std::optional<std::string> NativeDefaultEncodingRoundTrip(std::string_view text, unsigned page);

// Original WideCharToMultiByte(cpEdit, 0) insertion boundary.
wxString NativeDefaultEncodingText(const wxString& text, unsigned codePage, size_t* nativeLength = nullptr);
