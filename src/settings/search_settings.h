#pragma once

class SearchSession;
struct OriginalSettings;

int MergeSearchFlags(const OriginalSettings& current, const OriginalSettings& saved, int previousFlags,
                     int storedFlags);

void RestoreSearchSettings(SearchSession& search, const OriginalSettings& settings);
void CaptureSearchSettings(const SearchSession& search, OriginalSettings& settings);
