#pragma once

class SearchSession;
struct SearchHistoryEdits;
struct OriginalSettings;

int MergeSearchFlags(const OriginalSettings& current, const OriginalSettings& saved, int previousFlags, int storedFlags,
                     SearchHistoryEdits edits);

void RestoreSearchSettings(SearchSession& search, const OriginalSettings& settings);
void CaptureSearchSettings(const SearchSession& search, OriginalSettings& settings);
