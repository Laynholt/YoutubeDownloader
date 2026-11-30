#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>

#include "AppPaths.h"
#include "Config.h"
#include "UiActions.h"

#include <filesystem>
#include <string>
#include <vector>

struct ReleaseAssetInfo;
class Logger;

struct AudioTrackPickerItem {
    std::wstring label;
    std::wstring tag;
    std::wstring countBadge;
    bool checked = false;
};

struct AudioTrackPickerSpec {
    std::wstring windowTitle;
    std::wstring headerTitle;
    std::wstring subtitle;
    std::wstring footerNote;
    bool radioMode = false;
    std::vector<AudioTrackPickerItem> items;
};

enum class SettingsInitialSection {
    Downloads,
    Transcription,
    Translation,
    Tools,
    About
};

void ShowInfoDialog(HWND owner, HINSTANCE instance, const std::wstring& title, const std::wstring& message);
void ShowErrorDialog(HWND owner, HINSTANCE instance, const std::wstring& title, const std::wstring& message);
void ShowLogsDialog(HWND owner, HINSTANCE instance, const std::wstring& logText);
bool ShowToolReadinessDialog(HWND owner, HINSTANCE instance, ToolReadinessIssue issue);
bool ShowAffectedFilesOverwriteDialog(
    HWND owner,
    HINSTANCE instance,
    const AffectedFilesPrompt& prompt,
    const std::vector<std::filesystem::path>& affectedFiles
);
bool ShowAudioTracksDialog(
    HWND owner,
    HINSTANCE instance,
    const AudioTrackPickerSpec& spec,
    std::vector<bool>& selected
);
bool ShowSettingsDialog(
    HWND owner,
    HINSTANCE instance,
    const AppPaths& paths,
    AppConfig& config,
    SettingsInitialSection initialSection = SettingsInitialSection::Downloads,
    Logger* logger = nullptr
);
bool ShowFfmpegDialog(HWND owner, HINSTANCE instance, const AppPaths& paths, AppConfig& config);
void ShowAboutDialog(HWND owner, HINSTANCE instance, const AppPaths& paths);
bool OfferAppUpdate(HWND owner, HINSTANCE instance, const AppPaths& paths, const ReleaseAssetInfo& release, bool notifyWhenCurrent);
bool CheckAndOfferAppUpdate(HWND owner, HINSTANCE instance, const AppPaths& paths, bool notifyWhenCurrent);
