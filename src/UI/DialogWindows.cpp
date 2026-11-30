#include "DialogWindows.h"
#include "BrowserCookies.h"

#include "AppVersion.h"
#include "BackendText.h"
#include "Localization.h"
#include "ToolManagers.h"
#include "UiActions.h"
#include "UiRenderer.h"
#include "YandexAuth.h"

#include <commctrl.h>
#include <dwmapi.h>
#include <gdiplus.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <windowsx.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <deque>
#include <cwctype>
#include <functional>
#include <iterator>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

bool ShowFfmpegInstallProgress(HWND owner, HINSTANCE instance, const AppPaths& paths, AppConfig& config);
bool ShowWhisperDialog(HWND owner, HINSTANCE instance, const AppPaths& paths, AppConfig& config);
bool ShowVotDialog(HWND owner, HINSTANCE instance, const AppPaths& paths, AppConfig& config);
bool ShowWhisperModelDialog(HWND owner, HINSTANCE instance, const AppPaths& paths, AppConfig& config);
bool ShowWhisperInstallProgress(HWND owner, HINSTANCE instance, const AppPaths& paths, AppConfig& config);
bool ShowWhisperModelDownloadProgress(
    HWND owner,
    HINSTANCE instance,
    const AppPaths& paths,
    AppConfig& config,
    const WhisperModelInfo& model
);
bool ShowVotInstallProgress(HWND owner, HINSTANCE instance, const AppPaths& paths, AppConfig& config);
bool ShowDenoDialog(HWND owner, HINSTANCE instance, const AppPaths& paths, AppConfig& config);
bool ShowDenoInstallProgress(HWND owner, HINSTANCE instance, const AppPaths& paths, AppConfig& config);
bool ShowAppUpdateProgress(HWND owner, HINSTANCE instance, const AppPaths& paths, const ReleaseAssetInfo& release);

namespace {

constexpr const wchar_t* kDialogClassName = L"YoutubeDownloaderDialogWindow";
constexpr const wchar_t* kDialogButtonClassName = L"YoutubeDownloaderDialogButton";
constexpr const wchar_t* kScrollTextClassName = L"YoutubeDownloaderScrollText";
constexpr const wchar_t* kLogViewClassName = L"YoutubeDownloaderLogView";
constexpr const wchar_t* kLogCopyMenuClassName = L"YoutubeDownloaderLogCopyMenu";
constexpr const wchar_t* kSettingsComboMenuClassName = L"YoutubeDownloaderSettingsComboMenu";

constexpr COLORREF kBackgroundColor = RGB(20, 20, 22);
constexpr COLORREF kPanelColor = RGB(28, 28, 31);
constexpr COLORREF kCookieInputColor = RGB(30, 30, 33);
constexpr COLORREF kTextColor = RGB(242, 242, 242);
constexpr COLORREF kMutedTextColor = RGB(172, 172, 178);
constexpr int kDialogPanelInset = 12;
constexpr int kDialogButtonInset = 16;
constexpr int kDialogButtonGap = 12;
constexpr int kDialogButtonHeight = 34;
constexpr int kScrollTextTopPadding = 12;
constexpr int kScrollTextBottomPadding = 12;
constexpr int kScrollTextClipTopPadding = 8;
constexpr int kScrollTextClipBottomPadding = 8;
constexpr int kSettingsDialogWidth = 980;
constexpr int kSettingsDialogHeight = 760;
constexpr int kSettingsMinWidth = 760;
constexpr int kSettingsMinHeight = 600;
constexpr int kSettingsSidebarExpandedWidth = 214;
constexpr int kSettingsSidebarCollapsedWidth = 70;
constexpr int kSettingsSidebarCollapseWidth = 820;
constexpr int kSettingsSidebarGap = 18;
constexpr int kSettingsContentTop = 86;
constexpr int kSettingsCardGap = 14;
constexpr int kSettingsCardPadding = 18;
constexpr int kSettingsChoiceCardHeight = 112;
constexpr int kSettingsParallelCardHeight = 120;
constexpr int kSettingsCookieCardHeight = 160;
constexpr int kSettingsBehaviorCardHeight = 158;
constexpr int kSettingsWorkflowCardHeight = 128;
constexpr int kSettingsWorkflowLanguageCardHeight = kSettingsChoiceCardHeight;
constexpr int kSettingsToolCardHeight = 116;
constexpr int kSettingsAboutCardHeight = 172;
constexpr int kSettingsCardControlTop = 66;
constexpr int kSettingsBottomButtonWidth = 128;
constexpr int kSettingsScrollbarGutter = 18;
constexpr UINT kProgressUpdateMessage = WM_APP + 40;
constexpr UINT kProgressDoneMessage = WM_APP + 41;
constexpr UINT_PTR kCookieLoginCloseTimer = 1;

enum class DialogType {
    Info,
    Error,
    Confirmation,
    AffectedFiles,
    AudioTracks,
    Settings,
    About,
    Logs,
    Ffmpeg,
    Whisper,
    Vot,
    Deno,
    VotCandidate,
    WhisperModel,
    Progress
};

enum class ProgressMode {
    CookieLogin,
    YandexLogin,
    FfmpegInstall,
    WhisperInstall,
    WhisperModelDownload,
    VotInstall,
    DenoInstall,
    AppUpdate
};

bool IsLoginProgress(ProgressMode mode) {
    return mode == ProgressMode::CookieLogin || mode == ProgressMode::YandexLogin;
}

constexpr int kProgressCardTop = 92;
constexpr int kProgressCardHeight = 64;
constexpr int kProgressClientHeight = 262;

enum class SettingsSection {
    Downloads,
    Transcription,
    Translation,
    Additional,
    Tools,
    About
};

enum DialogCommand {
    IdOk = 1,
    IdCancel = 2,
    IdCopy = 10,
    IdAbout = 11,
    IdFfmpeg = 12,
    IdInstall = 13,
    IdSkip = 15,
    IdCheckUpdates = 16,
    IdChooseFolder = 17,
    IdAutoUpdate = 120,
    IdParallelMinus = 121,
    IdParallelPlus = 122,
    IdSettingsNavDownloads = 123,
    IdSettingsNavTranscription = 124,
    IdSettingsNavTranslation = 125,
    IdSettingsNavTools = 126,
    IdSettingsNavAbout = 127,
    IdSettingsToggleSidebar = 128,
    IdTranscriptionOpenTools = 129,
    IdTranscriptionWhisper = 130,
    IdTranscriptionVot = 131,
    IdVoiceModeOff = 132,
    IdVoiceModeTrack = 133,
    IdVoiceModeMix = 134,
    IdSubtitleModeOff = 135,
    IdSubtitleModeTrack = 136,
    IdSubtitleModeBurn = 137,
    IdVoiceLanguageEdit = 141,
    IdChooseWhisperFolder = 142,
    IdChooseVotFolder = 143,
    IdTranslationOpenTools = 144,
    IdYtDlpDetails = 145,
    IdFfmpegDetails = 146,
    IdWhisperDetails = 147,
    IdVotDetails = 148,
    IdWhisperDownloadModel = 149,
    IdWhisperModelDownloadSelected = 150,
    IdVotCandidateSelect = 151,
    IdVotSubtitleLanguageEdit = 153,
    IdVoiceVolumeMinus = 154,
    IdVoiceVolumePlus = 155,
    IdWhisperModelChooseFolder = 156,
    IdUiLanguage = 157,
    IdSettingsNavAdditional = 158,
    IdSponsorBlock = 159,
    IdCookieOff = 160,
    IdCookieBrowser = 161,
    IdCookieFile = 162,
    IdCookieBrowserSelect = 163,
    IdCookiePathEdit = 164,
    IdCookieBrowse = 165,
    IdDenoDetails = 166,
    IdDenoSetup = 167,
    IdLivelyVoice = 168,
    IdYandexSignOut = 169,
    IdTextInput = 170,
    IdLogFilterAll = 171,
    IdLogFilterErrors = 172,
    IdToolPath = 173,
    IdWhisperModelPath = 174,
    IdYoutubeAudioOriginal = 175,
    IdYoutubeAudioDub = 176,
    IdYoutubeAudioAsk = 177,
    IdWhisperModelBase = 300,
    IdVotCandidateBase = 500
};

struct ButtonState {
    int commandId = 0;
    bool primary = false;
    bool onCard = true;
    bool enabled = true;
    bool hot = false;
    bool pressed = false;
    bool segment = false;  // part of a segmented switch; `primary` marks the chosen option
    bool segmentFirst = false;
    bool segmentLast = false;
    std::wstring textKey;
    std::wstring text;
};

struct ScrollTextState {
    std::wstring text;
    int scrollY = 0;
    int contentHeight = 0;
    bool draggingThumb = false;
    int dragStartY = 0;
    int dragStartScrollY = 0;
    bool monospace = false;
};

struct LogLineLayout {
    RECT rect = {};
};

struct LogViewState {
    std::wstring text;
    std::vector<std::wstring> allLines;
    std::vector<LogLineParts> allParts;
    bool errorsOnly = false;
    std::vector<std::wstring> lines;  // the visible lines: all of them or only errors
    std::vector<LogLineParts> parts;
    std::vector<LogLineLayout> layouts;
    int layoutWidth = 0;
    int scrollY = 0;
    int contentHeight = 0;
    LogSelection selection;
    bool draggingThumb = false;
    int dragStartY = 0;
    int dragStartScrollY = 0;
};

struct LogCopyMenuState {
    HWND owner = nullptr;
    std::vector<UiRenderer::PopupMenuItem> items;  // ids are 1-based indexes into texts
    std::vector<std::wstring> texts;               // what each item copies; empty: item disabled
    UINT hot = 0;
};

enum class SettingsComboTarget {
    VotSubtitle,
    VoiceOver,
    Interface,
    SponsorBlock,
    CookieBrowser
};

struct SettingsComboMenuState {
    HWND owner = nullptr;
    SettingsComboTarget target = SettingsComboTarget::VotSubtitle;
    std::vector<std::wstring> values;
    std::vector<std::wstring> labels;
    int hotIndex = -1;
};

struct ProgressUpdate {
    std::uint64_t downloaded = 0;
    std::uint64_t total = 0;
    std::wstring status;
};

struct DialogTooltipState {
    HWND tooltip = nullptr;
    HWND tool = nullptr;
    std::wstring key;
    std::wstring text;
};

struct CookieBrowserOption {
    std::wstring id;
    std::wstring label;
    std::filesystem::path executable;
};

enum class MessageTone {
    Default,
    Warning,
    Success,
    Error
};

struct DialogState {
    Logger* logger = nullptr;
    DialogType type = DialogType::Info;
    HINSTANCE instance = nullptr;
    HWND owner = nullptr;
    HWND window = nullptr;
    HWND scrollText = nullptr;
    HWND logView = nullptr;
    std::wstring title;
    std::wstring subtitle;
    std::wstring message;
    wchar_t iconGlyph = 0;  // 0: picked from the dialog type
    MessageTone tone = MessageTone::Default;
    std::wstring currentVersion;  // non-empty: version cards instead of the message text
    std::wstring newVersion;
    // Tool dialogs: status read at Show time; the dialog closes after any change.
    bool toolReady = false;
    std::wstring toolVersion;
    std::filesystem::path toolPath;
    std::filesystem::path whisperModelPath;  // empty: no model
    std::wstring whisperBackendText;
    std::wstring primaryButtonText;
    std::wstring cancelButtonText;
    const AppPaths* paths = nullptr;
    AppConfig* config = nullptr;
    AppConfig workingConfig;
    SettingsSection settingsSection = SettingsSection::Downloads;
    bool settingsSidebarCollapsed = false;
    int settingsScrollY = 0;
    bool settingsScrollbarDragging = false;
    int settingsScrollbarDragStartY = 0;
    int settingsScrollbarDragStartScrollY = 0;
    AudioTrackPickerSpec audioTracksSpec;
    std::vector<bool>* audioTracksSelection = nullptr;
    int audioTracksScrollY = 0;
    int audioTracksHoverRow = -2;  // -2 = none, -1 = "All", >=0 = item index
    bool audioTracksScrollbarDragging = false;
    int audioTracksScrollbarDragStartY = 0;
    int audioTracksScrollbarDragStartScrollY = 0;
    bool audioTracksTrackingMouse = false;
    bool ytDlpDetailsExpanded = false;
    bool ffmpegDetailsExpanded = false;
    bool whisperDetailsExpanded = false;
    bool votDetailsExpanded = false;
    bool denoDetailsExpanded = false;
    bool* savedResult = nullptr;
    std::uint64_t progressDownloaded = 0;
    std::uint64_t progressTotal = 0;
    HWND tooltip = nullptr;
    HFONT editFont = nullptr;
    std::vector<HWND> tooltips;
    std::vector<DialogTooltipState> tooltipStates;
    HANDLE cancelEvent = nullptr;
    bool progressDone = false;
    bool progressSuccess = false;
    ProgressMode progressMode = ProgressMode::FfmpegInstall;
    ReleaseAssetInfo release;
    std::jthread worker;
    std::mutex progressMutex;
    std::optional<ProgressUpdate> pendingProgress;
    std::optional<std::wstring> progressError;
    std::optional<std::wstring> progressSuccessMessage;
    std::vector<WhisperModelInfo> whisperModels;
    int selectedWhisperModelIndex = 0;
    std::optional<WhisperModelInfo> progressWhisperModel;
    std::vector<std::filesystem::path> votExecutableCandidates;
    int selectedVotExecutableIndex = 0;
    std::filesystem::path* selectedVotExecutableResult = nullptr;
    std::vector<UiLanguage> uiLanguages;
    std::vector<CookieBrowserOption> cookieBrowsers;
    CookieBrowserOption loginBrowser;
    std::wstring* inputResult = nullptr;
    AffectedFilesPrompt affectedPrompt;
    std::vector<std::filesystem::path> affectedFiles;
    std::wstring yandexCode;
    std::string yandexCodeVerifier;
    std::wstring originalUiLanguage;
};

void ShowModal(DialogState* state, int width, int height);

using ProgressReporter = std::function<void(std::uint64_t downloaded, std::uint64_t total, const std::wstring& status)>;
using ProgressWork = std::function<void(const ProgressReporter& reportProgress)>;
void RefreshSettingsButtons(DialogState* state);

void CloseDialogWindow(HWND window) {
    ShowWindow(window, SW_HIDE);
    DestroyWindow(window);
}

SettingsSection ToSettingsSection(SettingsInitialSection section) {
    switch (section) {
    case SettingsInitialSection::Transcription:
        return SettingsSection::Transcription;
    case SettingsInitialSection::Translation:
        return SettingsSection::Translation;
    case SettingsInitialSection::Tools:
        return SettingsSection::Tools;
    case SettingsInitialSection::About:
        return SettingsSection::About;
    case SettingsInitialSection::Downloads:
    default:
        return SettingsSection::Downloads;
    }
}

bool IsSettingsSidebarCollapsed(const DialogState* state, int width) {
    return width < kSettingsSidebarCollapseWidth || (state && state->settingsSidebarCollapsed);
}

int SettingsSidebarWidth(const DialogState* state, int width) {
    return IsSettingsSidebarCollapsed(state, width)
        ? kSettingsSidebarCollapsedWidth
        : kSettingsSidebarExpandedWidth;
}

RECT SettingsPanelRect(int width, int height) {
    return {kDialogPanelInset, kDialogPanelInset, width - kDialogPanelInset, height - kDialogPanelInset};
}

RECT SettingsSidebarRect(const DialogState* state, int width, int height) {
    const RECT panel = SettingsPanelRect(width, height);
    const int left = panel.left + kDialogButtonInset;
    const int top = panel.top + kDialogButtonInset;
    return {
        left,
        top,
        left + SettingsSidebarWidth(state, width),
        panel.bottom - kDialogButtonInset
    };
}

RECT SettingsContentRect(const DialogState* state, int width, int height) {
    const RECT panel = SettingsPanelRect(width, height);
    const RECT sidebar = SettingsSidebarRect(state, width, height);
    return {
        sidebar.right + kSettingsSidebarGap,
        panel.top + kDialogButtonInset,
        panel.right - kDialogButtonInset,
        panel.bottom - kDialogButtonInset - kDialogButtonHeight - 18
    };
}

bool IsSettingsSectionScrollable(SettingsSection section) {
    return section == SettingsSection::Downloads ||
        section == SettingsSection::Translation ||
        section == SettingsSection::Tools;
}

RECT SettingsCardsViewportRect(const DialogState* state, int width, int height) {
    RECT content = SettingsContentRect(state, width, height);
    content.top += kSettingsContentTop;
    if (state && IsSettingsSectionScrollable(state->settingsSection)) {
        content.right -= kSettingsScrollbarGutter;
    }
    return content;
}

int SettingsBottomButtonY(int height) {
    const RECT panel = SettingsPanelRect(0, height);
    return panel.bottom - kDialogButtonInset - kDialogButtonHeight;
}

RECT SettingsStackCardRect(const DialogState* state, int width, int height, int index, int cardHeight) {
    if (state && (state->settingsSection == SettingsSection::Downloads ||
                  state->settingsSection == SettingsSection::Translation)) {
        const RECT viewport = SettingsCardsViewportRect(state, width, height);
        const int top = viewport.top - state->settingsScrollY + index * (cardHeight + kSettingsCardGap);
        return {viewport.left, top, viewport.right, top + cardHeight};
    }
    const RECT content = SettingsContentRect(state, width, height);
    const int top = content.top + kSettingsContentTop + index * (cardHeight + kSettingsCardGap);
    return {content.left, top, content.right, top + cardHeight};
}

RECT SettingsDownloadsParallelCardRect(const DialogState* state, int width, int height) {
    const RECT previous = SettingsStackCardRect(state, width, height, 2, kSettingsChoiceCardHeight);
    return {previous.left, previous.bottom + kSettingsCardGap, previous.right, previous.bottom + kSettingsCardGap + kSettingsParallelCardHeight};
}

RECT SettingsSponsorBlockCardRect(const DialogState* state, int width, int height) {
    return SettingsStackCardRect(state, width, height, 2, kSettingsChoiceCardHeight);
}

RECT SettingsCardBelow(const RECT& previous, int cardHeight) {
    return {previous.left, previous.bottom + kSettingsCardGap, previous.right, previous.bottom + kSettingsCardGap + cardHeight};
}

RECT SettingsCookiesCardRect(const DialogState* state, int width, int height) {
    return SettingsCardBelow(SettingsDownloadsParallelCardRect(state, width, height), kSettingsCookieCardHeight);
}

RECT SettingsTranscriptionEngineCardRect(const DialogState* state, int width, int height) {
    return SettingsStackCardRect(state, width, height, 0, kSettingsWorkflowCardHeight);
}

RECT SettingsTranscriptionSubtitleCardRect(const DialogState* state, int width, int height) {
    return SettingsCardBelow(SettingsTranscriptionEngineCardRect(state, width, height), kSettingsWorkflowLanguageCardHeight);
}

RECT SettingsTranscriptionLanguageCardRect(const DialogState* state, int width, int height) {
    return SettingsCardBelow(SettingsTranscriptionSubtitleCardRect(state, width, height), kSettingsWorkflowLanguageCardHeight);
}

RECT SettingsTranscriptionToolsCardRect(const DialogState* state, int width, int height) {
    return SettingsCardBelow(SettingsTranscriptionLanguageCardRect(state, width, height), 92);
}

RECT SettingsTranslationWorkflowCardRect(const DialogState* state, int width, int height) {
    return SettingsStackCardRect(state, width, height, 0, kSettingsBehaviorCardHeight);
}

RECT SettingsTranslationYoutubeAudioCardRect(const DialogState* state, int width, int height) {
    return SettingsCardBelow(SettingsTranslationWorkflowCardRect(state, width, height), kSettingsChoiceCardHeight);
}

RECT SettingsTranslationLivelyCardRect(const DialogState* state, int width, int height) {
    return SettingsCardBelow(SettingsTranslationYoutubeAudioCardRect(state, width, height), kSettingsChoiceCardHeight);
}

RECT SettingsTranslationToolsCardRect(const DialogState* state, int width, int height) {
    return SettingsCardBelow(SettingsTranslationLivelyCardRect(state, width, height), 92);
}

bool IsYandexSignedIn(const DialogState* state) {
    return state && state->paths && HasYandexToken(*state->paths);
}

int SettingsToolCardHeight(const DialogState* state, int index) {
    if (index == 0) {
        return state && state->ytDlpDetailsExpanded ? 124 : kSettingsToolCardHeight;
    }
    if (index == 1) {
        return state && state->ffmpegDetailsExpanded ? 124 : kSettingsToolCardHeight;
    }
    if (index == 2) {
        return state && state->whisperDetailsExpanded ? 226 : kSettingsToolCardHeight;
    }
    if (index == 3) {
        return state && state->votDetailsExpanded ? 124 : kSettingsToolCardHeight;
    }
    return state && state->denoDetailsExpanded ? 124 : kSettingsToolCardHeight;
}

RECT SettingsToolCardRect(const DialogState* state, int width, int height, int index) {
    const RECT viewport = SettingsCardsViewportRect(state, width, height);
    int top = viewport.top - (state ? state->settingsScrollY : 0);
    for (int i = 0; i < index; ++i) {
        top += SettingsToolCardHeight(state, i) + kSettingsCardGap;
    }
    const int cardHeight = SettingsToolCardHeight(state, index);
    return {viewport.left, top, viewport.right, top + cardHeight};
}

int SettingsDownloadsContentHeight() {
    return (3 * kSettingsChoiceCardHeight) +
        kSettingsParallelCardHeight +
        kSettingsCookieCardHeight +
        (4 * kSettingsCardGap);
}

int SettingsToolsContentHeight(const DialogState* state) {
    int height = 0;
    for (int i = 0; i < 5; ++i) {
        height += SettingsToolCardHeight(state, i);
        if (i != 4) {
            height += kSettingsCardGap;
        }
    }
    return height;
}

bool ShowTranslationToolsCard(const DialogState* state);

int SettingsTranslationContentHeight(const DialogState* state) {
    int height = kSettingsBehaviorCardHeight +
        kSettingsCardGap +
        kSettingsChoiceCardHeight +
        kSettingsCardGap +
        kSettingsChoiceCardHeight;
    if (ShowTranslationToolsCard(state)) {
        height += kSettingsCardGap + 92;
    }
    return height;
}

int SettingsSectionContentHeight(const DialogState* state) {
    if (!state) {
        return 0;
    }
    if (state->settingsSection == SettingsSection::Downloads) {
        return SettingsDownloadsContentHeight();
    }
    if (state->settingsSection == SettingsSection::Translation) {
        return SettingsTranslationContentHeight(state);
    }
    if (state->settingsSection == SettingsSection::Tools) {
        return SettingsToolsContentHeight(state);
    }
    return 0;
}

int SettingsMaxScroll(const DialogState* state, int width, int height) {
    if (!state) {
        return 0;
    }
    const int contentHeight = SettingsSectionContentHeight(state);
    const RECT viewport = SettingsCardsViewportRect(state, width, height);
    return std::max(0, contentHeight - static_cast<int>(viewport.bottom - viewport.top));
}

bool ClampSettingsScroll(DialogState* state, int width, int height) {
    if (!state) {
        return false;
    }
    const int previous = state->settingsScrollY;
    const RECT viewport = SettingsCardsViewportRect(state, width, height);
    const int contentHeight = SettingsSectionContentHeight(state);
    state->settingsScrollY = ClampSettingsScrollOffset(
        state->settingsScrollY,
        contentHeight,
        static_cast<int>(viewport.bottom - viewport.top)
    );
    return state->settingsScrollY != previous;
}

bool IsRegularFile(const std::filesystem::path& path);
std::filesystem::path ResolveDialogWhisperModelPath(const DialogState* state);
RECT GetScrollbarThumb(const RECT& client, int contentHeight, int scrollY);

RECT SettingsScrollbarRect(const DialogState* state, int width, int height) {
    const RECT viewport = SettingsCardsViewportRect(state, width, height);
    return {viewport.right, viewport.top, viewport.right + kSettingsScrollbarGutter, viewport.bottom};
}

RECT SettingsScrollbarThumb(const DialogState* state, int width, int height) {
    const RECT scrollbar = SettingsScrollbarRect(state, width, height);
    const int contentHeight = SettingsSectionContentHeight(state);
    RECT thumb = GetScrollbarThumb(scrollbar, contentHeight, state ? state->settingsScrollY : 0);
    const int trackTop = scrollbar.top + 6;
    const int trackBottom = scrollbar.bottom - 6;
    const int thumbHeight = thumb.bottom - thumb.top;
    const int maxScroll = SettingsMaxScroll(state, width, height);
    const int travel = std::max(0, trackBottom - trackTop - thumbHeight);
    thumb.top = trackTop + ((state ? state->settingsScrollY : 0) * travel) / std::max(1, maxScroll);
    thumb.bottom = thumb.top + thumbHeight;
    return thumb;
}

void InvalidateSettingsCards(DialogState* state) {
    if (!state || !state->window) {
        return;
    }
    RECT client = {};
    GetClientRect(state->window, &client);
    RECT viewport = SettingsCardsViewportRect(state, client.right, client.bottom);
    viewport.right += kSettingsScrollbarGutter;
    RedrawWindow(
        state->window,
        &viewport,
        nullptr,
        RDW_INVALIDATE | RDW_ALLCHILDREN
    );
}

bool RectInside(const RECT& inner, const RECT& outer) {
    return inner.left >= outer.left && inner.right <= outer.right &&
        inner.top >= outer.top && inner.bottom <= outer.bottom;
}

RECT SettingsParallelValueRect(const DialogState* state, int width, int height) {
    const RECT card = SettingsDownloadsParallelCardRect(state, width, height);
    const int valueRight = card.right - kSettingsCardPadding - 46 - kDialogButtonGap;
    return {valueRight - 54, card.top + kSettingsCardControlTop, valueRight, card.top + kSettingsCardControlTop + kDialogButtonHeight};
}

RECT SettingsCookiePathFrameRect(const DialogState* state, int width, int height) {
    const RECT card = SettingsCookiesCardRect(state, width, height);
    return {
        card.left + kSettingsCardPadding,
        card.top + 108,
        card.right - kSettingsCardPadding - 112 - 10,
        card.top + 108 + 36
    };
}

bool IsFfmpegReady(const DialogState* state) {
    if (!state || !state->config) {
        return false;
    }
    if (state->paths) {
        return FfmpegManager::Resolve(*state->paths, state->workingConfig).available;
    }
    return !state->workingConfig.ffmpegPath.empty() &&
        FfmpegManager::ResolveUserPath(state->workingConfig.ffmpegPath).available;
}

void EnableDarkTitleBar(HWND window) {
    BOOL enabled = TRUE;
    constexpr DWORD kDwmUseImmersiveDarkMode = 20;
    if (FAILED(DwmSetWindowAttribute(window, kDwmUseImmersiveDarkMode, &enabled, sizeof(enabled)))) {
        constexpr DWORD kDwmUseImmersiveDarkModeBefore20H1 = 19;
        DwmSetWindowAttribute(window, kDwmUseImmersiveDarkModeBefore20H1, &enabled, sizeof(enabled));
    }
}

HFONT CreateUiFont(int height = -16, int weight = FW_NORMAL) {
    LOGFONTW font = {};
    font.lfHeight = height;
    font.lfWeight = weight;
    wcscpy_s(font.lfFaceName, L"Segoe UI");
    return CreateFontIndirectW(&font);
}

HFONT CreateMonoFont(int height) {
    LOGFONTW font = {};
    font.lfHeight = height;
    wcscpy_s(font.lfFaceName, L"Consolas");
    return CreateFontIndirectW(&font);
}

void DrawTextBlock(HDC dc, const std::wstring& text, RECT rect, COLORREF color, HFONT font, UINT format) {
    const std::wstring translated = Localization::UiText(text);
    HFONT oldFont = reinterpret_cast<HFONT>(SelectObject(dc, font));
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color);
    DrawTextW(dc, translated.c_str(), -1, &rect, format | DT_NOPREFIX);
    SelectObject(dc, oldFont);
}

void AddRoundedRect(Gdiplus::GraphicsPath& path, const RECT& rect, int radius) {
    const int diameter = radius * 2;
    path.AddArc(rect.left, rect.top, diameter, diameter, 180.0f, 90.0f);
    path.AddArc(rect.right - diameter, rect.top, diameter, diameter, 270.0f, 90.0f);
    path.AddArc(rect.right - diameter, rect.bottom - diameter, diameter, diameter, 0.0f, 90.0f);
    path.AddArc(rect.left, rect.bottom - diameter, diameter, diameter, 90.0f, 90.0f);
    path.CloseFigure();
}

void PaintBuffered(HWND window, const std::function<void(HDC, const RECT&)>& paintContent) {
    PAINTSTRUCT paint = {};
    HDC screenDc = BeginPaint(window, &paint);

    RECT client = {};
    GetClientRect(window, &client);
    const int width = std::max(1, static_cast<int>(client.right - client.left));
    const int height = std::max(1, static_cast<int>(client.bottom - client.top));

    HDC bufferDc = CreateCompatibleDC(screenDc);
    HBITMAP bitmap = CreateCompatibleBitmap(screenDc, width, height);
    HGDIOBJ oldBitmap = SelectObject(bufferDc, bitmap);
    HBRUSH background = CreateSolidBrush(kPanelColor);
    FillRect(bufferDc, &client, background);
    DeleteObject(background);

    paintContent(bufferDc, client);
    BitBlt(
        screenDc,
        paint.rcPaint.left,
        paint.rcPaint.top,
        paint.rcPaint.right - paint.rcPaint.left,
        paint.rcPaint.bottom - paint.rcPaint.top,
        bufferDc,
        paint.rcPaint.left,
        paint.rcPaint.top,
        SRCCOPY
    );

    SelectObject(bufferDc, oldBitmap);
    DeleteObject(bitmap);
    DeleteDC(bufferDc);
    EndPaint(window, &paint);
}

std::optional<std::filesystem::path> PickFolder(HWND owner, const wchar_t* title) {
    IFileOpenDialog* dialog = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) {
        return std::nullopt;
    }

    DWORD options = 0;
    if (SUCCEEDED(dialog->GetOptions(&options))) {
        dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
    }
    dialog->SetTitle(title);

    std::optional<std::filesystem::path> result;
    if (SUCCEEDED(dialog->Show(owner))) {
        IShellItem* item = nullptr;
        if (SUCCEEDED(dialog->GetResult(&item))) {
            PWSTR path = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
                result = std::filesystem::path(path);
                CoTaskMemFree(path);
            }
            item->Release();
        }
    }
    dialog->Release();
    return result;
}

std::optional<std::filesystem::path> PickCookieFile(HWND owner) {
    IFileOpenDialog* dialog = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) {
        return std::nullopt;
    }

    DWORD options = 0;
    if (SUCCEEDED(dialog->GetOptions(&options))) {
        dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST);
    }
    const COMDLG_FILTERSPEC filters[] = {
        {L"Cookie files", L"*.txt"},
        {L"All files", L"*.*"}
    };
    dialog->SetFileTypes(static_cast<UINT>(std::size(filters)), filters);
    const std::wstring title = Localization::UiText(L"dialog.cookies");
    dialog->SetTitle(title.c_str());

    std::optional<std::filesystem::path> result;
    if (SUCCEEDED(dialog->Show(owner))) {
        IShellItem* item = nullptr;
        if (SUCCEEDED(dialog->GetResult(&item))) {
            PWSTR path = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
                result = std::filesystem::path(path);
                CoTaskMemFree(path);
            }
            item->Release();
        }
    }
    dialog->Release();
    return result;
}

std::filesystem::path RegistryAppPath(const wchar_t* executableName) {
    const std::wstring subkey =
        L"Software\\Microsoft\\Windows\\CurrentVersion\\App Paths\\" +
        std::wstring(executableName);
    for (HKEY root : {HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE}) {
        DWORD size = 0;
        if (RegGetValueW(
                root,
                subkey.c_str(),
                nullptr,
                RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ,
                nullptr,
                nullptr,
                &size
            ) == ERROR_SUCCESS) {
            if (size == 0 || size > 65536) {
                continue;
            }
            std::wstring value(size / sizeof(wchar_t), L'\0');
            if (RegGetValueW(root, subkey.c_str(), nullptr, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ,
                    nullptr, value.data(), &size) == ERROR_SUCCESS) {
                value.resize(std::wcslen(value.c_str()));
                if (value.size() >= 2 && value.front() == L'"' && value.back() == L'"') {
                    value = value.substr(1, value.size() - 2);
                }
                std::error_code error;
                if (std::filesystem::is_regular_file(value, error)) {
                    return value;
                }
            }
        }
    }
    return {};
}

std::optional<std::filesystem::path> EnvironmentDirectory(const wchar_t* name) {
    const DWORD size = GetEnvironmentVariableW(name, nullptr, 0);
    if (size == 0) {
        return std::nullopt;
    }
    std::wstring value(size, L'\0');
    const DWORD written = GetEnvironmentVariableW(name, value.data(), size);
    if (written == 0 || written >= size) {
        return std::nullopt;
    }
    value.resize(written);
    return std::filesystem::path(std::move(value));
}

std::vector<CookieBrowserOption> DetectCookieBrowsers() {
    using Fallback = std::pair<const wchar_t*, const wchar_t*>;
    struct BrowserSpec {
        const wchar_t* id;
        const wchar_t* label;
        const wchar_t* executable;
        std::array<Fallback, 2> fallbacks;
    };
    const std::array browsers = {
        BrowserSpec{L"chrome", L"Chrome", L"chrome.exe", {{
            {L"LOCALAPPDATA", L"Google\\Chrome\\Application\\chrome.exe"},
            {L"ProgramFiles", L"Google\\Chrome\\Application\\chrome.exe"}
        }}},
        BrowserSpec{L"edge", L"Edge", L"msedge.exe", {{
            {L"ProgramFiles", L"Microsoft\\Edge\\Application\\msedge.exe"},
            {L"ProgramFiles(x86)", L"Microsoft\\Edge\\Application\\msedge.exe"}
        }}},
        BrowserSpec{L"firefox", L"Firefox", L"firefox.exe", {{
            {L"ProgramFiles", L"Mozilla Firefox\\firefox.exe"},
            {L"ProgramFiles(x86)", L"Mozilla Firefox\\firefox.exe"}
        }}},
        BrowserSpec{L"brave", L"Brave", L"brave.exe", {{
            {L"LOCALAPPDATA", L"BraveSoftware\\Brave-Browser\\Application\\brave.exe"},
            {L"ProgramFiles", L"BraveSoftware\\Brave-Browser\\Application\\brave.exe"}
        }}},
        BrowserSpec{L"opera", L"Opera", L"opera.exe", {{
            {L"LOCALAPPDATA", L"Programs\\Opera\\launcher.exe"},
            {nullptr, nullptr}
        }}},
        BrowserSpec{L"vivaldi", L"Vivaldi", L"vivaldi.exe", {{
            {L"LOCALAPPDATA", L"Vivaldi\\Application\\vivaldi.exe"},
            {L"ProgramFiles", L"Vivaldi\\Application\\vivaldi.exe"}
        }}}
    };

    std::vector<CookieBrowserOption> result;
    for (const BrowserSpec& browser : browsers) {
        std::filesystem::path executable = RegistryAppPath(browser.executable);
        for (const auto& [environment, relative] : browser.fallbacks) {
            if (!executable.empty() || !environment) {
                break;
            }
            const std::optional<std::filesystem::path> directory = EnvironmentDirectory(environment);
            std::error_code error;
            if (directory && std::filesystem::is_regular_file(*directory / relative, error)) {
                executable = *directory / relative;
            }
        }
        if (!executable.empty()) {
            result.push_back({browser.id, browser.label, executable});
        }
    }
    return result;
}

std::optional<std::filesystem::path> PickFfmpegFolder(HWND owner) {
    return PickFolder(owner, L"dialog.choose_the_ffmpeg_folder_or_the_bin_folder");
}

std::wstring GetChildText(HWND parent, int id) {
    HWND control = GetDlgItem(parent, id);
    if (!control) {
        return {};
    }
    const int length = GetWindowTextLengthW(control);
    std::wstring text(static_cast<size_t>(length) + 1, L'\0');
    if (length > 0) {
        GetWindowTextW(control, text.data(), length + 1);
    }
    text.resize(static_cast<size_t>(length));
    return text;
}

HWND CreateSettingsEdit(DialogState* state, int id, const std::wstring& text) {
    HWND edit = CreateWindowExW(
        0,
        L"EDIT",
        text.c_str(),
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
        0,
        0,
        10,
        10,
        state->window,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
        state->instance,
        nullptr
    );
    if (edit) {
        if (!state->editFont) {
            state->editFont = CreateUiFont(-16, FW_NORMAL);
        }
        SendMessageW(edit, WM_SETFONT, reinterpret_cast<WPARAM>(state->editFont), TRUE);
        SendMessageW(edit, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(10, 10));
    }
    return edit;
}

std::vector<std::wstring> VotSubtitleLanguageOptions() {
    return {L"ru", L"en"};
}

std::vector<std::wstring> VoiceLanguageOptions() {
    return {L"ru", L"en"};
}

std::wstring SettingsLanguageButtonText(const std::wstring& value) {
    return (value.empty() ? L"auto" : value) + L"  ▾";
}

std::wstring SponsorBlockModeButtonText(const std::wstring& mode) {
    const wchar_t* key =
        mode == L"sponsor"
            ? L"dialog.sponsorblock_sponsor"
            : mode == L"sponsor_selfpromo"
                ? L"dialog.sponsorblock_sponsor_selfpromo"
                : L"dialog.sponsorblock_off";
    return Localization::UiText(key) + L"  ▾";
}

std::wstring InterfaceLanguageButtonText(const DialogState* state) {
    const std::wstring selected = state && !state->workingConfig.uiLanguage.empty()
        ? state->workingConfig.uiLanguage
        : L"ru";
    if (state) {
        for (const UiLanguage& language : state->uiLanguages) {
            if (language.id == selected) {
                return language.name + L"  ▾";
            }
        }
    }
    return L"dialog.russian";
}

std::wstring CookieBrowserButtonText(const DialogState* state) {
    const std::wstring selected = state
        ? NormalizeCookieBrowser(state->workingConfig.cookiesBrowser)
        : std::wstring{};
    if (state) {
        for (const CookieBrowserOption& browser : state->cookieBrowsers) {
            if (browser.id == selected) {
                return browser.label + L"  \u25BE";
            }
        }
    }
    const std::wstring required = Localization::UiText(L"dialog.cookies_browser_required");
    return (selected.empty() ? required : selected + L": " + required) + L"  \u25BE";
}

void SetControlsVisible(HWND parent, std::initializer_list<int> ids, bool visible) {
    for (int id : ids) {
        HWND control = GetDlgItem(parent, id);
        if (control && HasOwnWindowVisibleStyle(control) != visible) {
            ShowWindow(control, visible ? SW_SHOW : SW_HIDE);
        }
    }
}

UINT TooltipInfoSize();
bool IsTooltipRelayMessage(UINT message);
void RelayDialogTooltipMessage(const DialogState* state, const MSG& message);

HWND CreateTooltip(HWND parent, HWND tool, const wchar_t* text) {
    HWND tooltip = CreateWindowExW(
        WS_EX_TOPMOST,
        TOOLTIPS_CLASSW,
        nullptr,
        WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX,
        CW_USEDEFAULT,
        CW_USEDEFAULT,
        CW_USEDEFAULT,
        CW_USEDEFAULT,
        parent,
        nullptr,
        GetModuleHandleW(nullptr),
        nullptr
    );
    if (!tooltip) {
        return nullptr;
    }

    SendMessageW(tooltip, TTM_SETMAXTIPWIDTH, 0, 360);
    SendMessageW(tooltip, TTM_SETDELAYTIME, TTDT_INITIAL, 500);
    SendMessageW(tooltip, TTM_SETDELAYTIME, TTDT_RESHOW, 100);
    SendMessageW(tooltip, TTM_SETDELAYTIME, TTDT_AUTOPOP, 10000);
    SendMessageW(tooltip, TTM_SETTIPBKCOLOR, RGB(35, 35, 38), 0);
    SendMessageW(tooltip, TTM_SETTIPTEXTCOLOR, kTextColor, 0);
    SendMessageW(tooltip, TTM_ACTIVATE, TRUE, 0);
    SetWindowPos(tooltip, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    TOOLINFOW info = {};
    info.cbSize = TooltipInfoSize();
    info.uFlags = TTF_IDISHWND | TTF_TRANSPARENT;
    info.hwnd = parent;
    info.uId = reinterpret_cast<UINT_PTR>(tool);
    info.lpszText = const_cast<LPWSTR>(text);
    SendMessageW(tooltip, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&info));
    return tooltip;
}

UINT TooltipInfoSize() {
#ifdef TTTOOLINFOW_V2_SIZE
    return TTTOOLINFOW_V2_SIZE;
#else
    return sizeof(TOOLINFOW);
#endif
}

bool IsTooltipRelayMessage(UINT message) {
    switch (message) {
    case WM_MOUSEMOVE:
    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP:
    case WM_MBUTTONDOWN:
    case WM_MBUTTONUP:
    case WM_RBUTTONDOWN:
    case WM_RBUTTONUP:
    case WM_XBUTTONDOWN:
    case WM_XBUTTONUP:
    case WM_MOUSEWHEEL:
    case WM_MOUSEHWHEEL:
        return true;
    default:
        return false;
    }
}

void RelayDialogTooltipMessage(const DialogState* state, const MSG& message) {
    if (!state || !IsTooltipRelayMessage(message.message)) {
        return;
    }

    MSG relayMessage = message;
    if (state->tooltip) {
        SendMessageW(state->tooltip, TTM_RELAYEVENT, 0, reinterpret_cast<LPARAM>(&relayMessage));
    }
    for (HWND tooltip : state->tooltips) {
        if (tooltip) {
            relayMessage = message;
            SendMessageW(tooltip, TTM_RELAYEVENT, 0, reinterpret_cast<LPARAM>(&relayMessage));
        }
    }
}

void AddDialogTooltip(DialogState* state, HWND tool, std::wstring text);

void AddDialogTooltip(DialogState* state, HWND tool, const wchar_t* text) {
    if (!state || !tool || !text) {
        return;
    }
    AddDialogTooltip(state, tool, std::wstring(text));
}

void AddDialogTooltip(DialogState* state, HWND tool, std::wstring text) {
    if (!state || !tool) {
        return;
    }
    DialogTooltipState tooltipState;
    tooltipState.tool = tool;
    tooltipState.key = std::move(text);
    tooltipState.text = Localization::UiText(tooltipState.key);
    tooltipState.tooltip = CreateTooltip(state->window, tool, tooltipState.text.c_str());
    state->tooltips.push_back(tooltipState.tooltip);
    state->tooltipStates.push_back(std::move(tooltipState));
}

const WhisperModelInfo* RecommendedWhisperModel(const std::vector<WhisperModelInfo>& catalog);
std::optional<std::filesystem::path> FindWhisperModelNear(
    const std::filesystem::path& folder,
    const std::filesystem::path& executable,
    const WhisperModelInfo& selected,
    const std::vector<WhisperModelInfo>& catalog
);

bool ApplySelectedFfmpegPath(HWND owner, HINSTANCE instance, AppConfig& config, const std::filesystem::path& path) {
    const FfmpegStatus status = FfmpegManager::ResolveUserPath(path);
    if (!status.available) {
        ShowErrorDialog(owner, instance, L"dialog.ffmpeg_not_found", status.message);
        return false;
    }
    config.ffmpegPath = status.ffmpegExe;
    config.ffmpegVersion = FfmpegManager::ExecutableVersion(status.ffmpegExe);
    return true;
}

bool ApplySelectedWhisperPath(HWND owner, HINSTANCE instance, AppConfig& config, const std::filesystem::path& path) {
    std::error_code ec;
    std::filesystem::path executable = path / L"whisper-cli.exe";
    if (!std::filesystem::is_regular_file(executable, ec)) {
        ec.clear();
        const std::filesystem::path discoveredDir = WhisperManager::FindExecutableDir(path);
        executable = discoveredDir.empty() ? std::filesystem::path{} : discoveredDir / L"whisper-cli.exe";
    }
    if (executable.empty() || !std::filesystem::is_regular_file(executable, ec)) {
        ShowErrorDialog(owner, instance, L"dialog.whisper_not_found", L"dialog.whisper_cli_exe_was_not_found_in_the_selected_folder");
        return false;
    }
    if (!WhisperManager::SelfTestExecutable(executable)) {
        ShowErrorDialog(
            owner,
            instance,
            L"dialog.whisper_does_not_start",
            L"dialog.the_selected_whisper_cli_exe_was_found_but_failed_the_la"
        );
        return false;
    }
    config.whisperPath = executable;
    config.whisperVersion = WhisperManager::ExecutableVersion(executable);
    config.whisperBackend = WhisperBackend::Custom;
    const std::vector<WhisperModelInfo> catalog = WhisperManager::ModelCatalog();
    if (const WhisperModelInfo* recommended = RecommendedWhisperModel(catalog)) {
        if (auto modelPath = FindWhisperModelNear(path, executable, *recommended, catalog)) {
            config.whisperModelPath = *modelPath;
        }
    }
    return true;
}

std::optional<std::filesystem::path> ShowVotExecutableChoiceDialog(
    HWND owner,
    HINSTANCE instance,
    std::vector<std::filesystem::path> candidates
) {
    if (candidates.empty()) {
        return std::nullopt;
    }
    if (candidates.size() == 1) {
        return candidates.front();
    }

    auto* state = new DialogState{};
    state->type = DialogType::VotCandidate;
    state->instance = instance;
    state->owner = owner;
    state->title = L"dialog.choose_vot_helper";
    state->votExecutableCandidates = std::move(candidates);
    state->selectedVotExecutableIndex = 0;
    bool selected = false;
    std::filesystem::path selectedPath;
    state->savedResult = &selected;
    state->selectedVotExecutableResult = &selectedPath;
    const int dialogHeight = std::min(
        620,
        230 + static_cast<int>(state->votExecutableCandidates.size()) * 46
    );
    ShowModal(state, 760, std::max(360, dialogHeight));
    return selected ? std::optional<std::filesystem::path>{selectedPath} : std::nullopt;
}

bool ApplySelectedVotPath(HWND owner, HINSTANCE instance, AppConfig& config, const std::filesystem::path& path) {
    const std::vector<std::filesystem::path> candidates = VotExeManager::FindExecutables(path);
    const std::optional<std::filesystem::path> selected = ShowVotExecutableChoiceDialog(owner, instance, candidates);
    if (!selected) {
        if (candidates.empty()) {
            ShowErrorDialog(owner, instance, L"dialog.vot_helper_not_found", L"dialog.vot_helper_exe_was_not_found_at_the_selected_path");
        }
        return false;
    }
    if (!VotExeManager::SelfTestExecutable(*selected)) {
        ShowErrorDialog(
            owner,
            instance,
            L"dialog.vot_helper_does_not_start",
            L"dialog.the_selected_vot_helper_exe_was_found_but_failed_the_lau"
        );
        return false;
    }
    config.votExePath = *selected;
    config.votExeVersion = VotExeManager::ExecutableVersion(*selected);
    return true;
}

FfmpegStatus ResolveDialogFfmpegStatus(const DialogState* state) {
    if (!state || !state->config) {
        return {};
    }
    if (state->paths) {
        return FfmpegManager::Resolve(*state->paths, *state->config);
    }
    if (!state->config->ffmpegPath.empty()) {
        return FfmpegManager::ResolveUserPath(state->config->ffmpegPath);
    }
    return {};
}

std::wstring FfmpegDialogTitle(const FfmpegStatus& status) {
    return status.available ? L"dialog.ffmpeg_selected" : L"dialog.ffmpeg_not_found";
}

std::wstring WhisperDialogTitle(const ToolInstallStatus& status, bool modelReady) {
    if (status.installed && modelReady) {
        return L"dialog.whisper_cpp_ready";
    }
    if (status.installed) {
        return L"dialog.whisper_model_required";
    }
    return L"dialog.whisper_cpp_not_found";
}

std::wstring VotDialogTitle(const VotExeStatus& status) {
    return status.available ? L"dialog.vot_helper_ready" : L"dialog.vot_helper_not_found";
}

std::wstring DenoDialogTitle(const ToolInstallStatus& status) {
    return status.installed ? L"dialog.deno_ready" : L"dialog.deno_not_installed";
}

bool ApplySelectedDenoPath(HWND owner, HINSTANCE instance, AppConfig& config, const std::filesystem::path& folder) {
    const std::filesystem::path exe = folder / L"deno.exe";
    const std::wstring version = IsRegularFile(exe) ? DenoManager::ExecutableVersion(exe) : std::wstring{};
    if (version.empty()) {
        ShowErrorDialog(owner, instance, L"dialog.deno_not_installed", L"dialog.deno_exe_was_not_found_or_does_not_start");
        return false;
    }
    config.denoPath = exe;
    config.denoVersion = version;
    return true;
}

std::filesystem::path ResolveDialogWhisperModelPath(const DialogState* state) {
    if (!state || !state->config) {
        return {};
    }
    if (!state->config->whisperModelPath.empty()) {
        return state->config->whisperModelPath;
    }
    return state->paths ? state->paths->localWhisperModelPath() : std::filesystem::path{};
}

bool IsRegularFile(const std::filesystem::path& path) {
    std::error_code ec;
    return !path.empty() && std::filesystem::is_regular_file(path, ec);
}

std::wstring ToLower(std::wstring text) {
    std::transform(text.begin(), text.end(), text.begin(), [](wchar_t ch) {
        return static_cast<wchar_t>(std::towlower(ch));
    });
    return text;
}

std::wstring InferCustomWhisperBackendText(const std::filesystem::path& executable) {
    const std::wstring pathText = ToLower(executable.wstring());
    if (pathText.find(L"cuda") != std::wstring::npos || pathText.find(L"cublas") != std::wstring::npos) {
        return L"GPU";
    }
    if (pathText.find(L"cpu") != std::wstring::npos) {
        return L"CPU";
    }

    const std::filesystem::path dir = executable.parent_path();
    const std::array<const wchar_t*, 3> gpuDlls = {L"cublas64_12.dll", L"cudart64_12.dll", L"ggml-cuda.dll"};
    for (const wchar_t* dll : gpuDlls) {
        if (IsRegularFile(dir / dll)) {
            return L"GPU";
        }
    }
    return L"dialog.custom";
}

std::wstring WhisperStatusPillText(
    const AppConfig& config,
    const ToolInstallStatus& status,
    bool cudaAvailable
) {
    if (status.whisperBackend == WhisperBackend::Custom) {
        return InferCustomWhisperBackendText(status.executable);
    }
    return WhisperBackendStatusText(config.whisperBackend, status.whisperBackend, cudaAvailable);
}

std::optional<std::filesystem::path> FindWhisperModelInFolder(
    const std::filesystem::path& folder,
    const WhisperModelInfo& selected,
    const std::vector<WhisperModelInfo>& catalog
) {
    const std::filesystem::path selectedPath = folder / selected.fileName;
    if (IsRegularFile(selectedPath)) {
        return selectedPath;
    }
    for (const WhisperModelInfo& model : catalog) {
        const std::filesystem::path path = folder / model.fileName;
        if (IsRegularFile(path)) {
            return path;
        }
    }
    return std::nullopt;
}

std::optional<std::filesystem::path> FindWhisperModelNear(
    const std::filesystem::path& folder,
    const std::filesystem::path& executable,
    const WhisperModelInfo& selected,
    const std::vector<WhisperModelInfo>& catalog
) {
    std::vector<std::filesystem::path> folders = {folder, folder / L"models"};
    if (!executable.empty()) {
        const std::filesystem::path exeDir = executable.parent_path();
        folders.push_back(exeDir);
        folders.push_back(exeDir / L"models");
        folders.push_back(exeDir.parent_path() / L"models");
    }
    for (const auto& candidate : folders) {
        if (auto model = FindWhisperModelInFolder(candidate, selected, catalog)) {
            return model;
        }
    }
    return std::nullopt;
}

bool IsWhisperReady(const DialogState* state) {
    return state && state->paths &&
        WhisperManager::Resolve(*state->paths, state->workingConfig).installed;
}

bool IsVotReady(const DialogState* state) {
    return state && state->paths &&
        VotExeManager::Resolve(*state->paths, state->workingConfig).available;
}

bool ShowTranscriptionToolsCard(const DialogState* state) {
    return !IsFfmpegReady(state) || !IsWhisperReady(state) || !IsVotReady(state);
}

bool ShowTranslationToolsCard(const DialogState* state) {
    return !IsFfmpegReady(state) || !IsVotReady(state);
}

void AppendMissingTool(std::wstring& text, const wchar_t* tool) {
    if (!text.empty()) {
        text += L", ";
    }
    text += tool;
}

std::wstring MissingToolsText(const DialogState* state, bool includeWhisper) {
    std::wstring missing;
    if (!IsFfmpegReady(state)) {
        AppendMissingTool(missing, L"FFmpeg");
    }
    if (includeWhisper && !IsWhisperReady(state)) {
        AppendMissingTool(missing, L"Whisper.cpp");
    }
    if (!IsVotReady(state)) {
        AppendMissingTool(missing, L"VOT");
    }
    return L"dialog.missing" + missing + L"dialog.install_it_or_set_the_path_in_tools";
}

std::wstring FormatModelSize(std::uint64_t bytes) {
    if (bytes == 0) {
        return L"";
    }
    const double mib = static_cast<double>(bytes) / (1024.0 * 1024.0);
    if (mib >= 1024.0) {
        const double gib = mib / 1024.0;
        wchar_t buffer[32] = {};
        swprintf_s(buffer, L"%.1f GiB", gib);
        return buffer;
    }
    return std::to_wstring(static_cast<int>(mib + 0.5)) + L" MiB";
}

const WhisperModelInfo* RecommendedWhisperModel(const std::vector<WhisperModelInfo>& catalog) {
    auto it = std::find_if(catalog.begin(), catalog.end(), [](const WhisperModelInfo& model) {
        return model.recommended;
    });
    return it != catalog.end() ? &*it : (catalog.empty() ? nullptr : &catalog.front());
}

std::wstring WhisperModelButtonText(const WhisperModelInfo& model) {
    std::wstring text = model.name;
    if (model.recommended) {
        text += L"dialog.recommended";
    } else if (model.bestQuality) {
        text += L"dialog.best_quality";
    }
    const std::wstring size = FormatModelSize(model.sizeBytes);
    if (!size.empty()) {
        text += L" · " + size;
    }
    return text;
}


void RegisterDialogClasses(HINSTANCE instance);
LRESULT CALLBACK DialogWindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
LRESULT CALLBACK DialogButtonProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
LRESULT CALLBACK LogViewProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
LRESULT CALLBACK LogCopyMenuProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
LRESULT CALLBACK SettingsComboMenuProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
HWND CreateLogView(HWND parent, HINSTANCE instance, const std::wstring& text);
void ApplyLogFilter(LogViewState* state);
LRESULT CALLBACK ScrollTextProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);

HWND CreateDarkButton(HWND parent, HINSTANCE instance, const wchar_t* text, int id, bool primary, bool onCard = true) {
    auto* state = new ButtonState{};
    state->commandId = id;
    state->primary = primary;
    state->onCard = onCard;
    state->textKey = text ? text : L"";
    state->text = Localization::UiText(text);

    HWND button = CreateWindowExW(
        0,
        kDialogButtonClassName,
        state->text.c_str(),
        WS_CHILD | WS_VISIBLE | WS_TABSTOP,
        0,
        0,
        10,
        10,
        parent,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
        instance,
        state
    );
    if (!button) {
        delete state;
    }
    return button;
}

ButtonState* GetButtonState(HWND button) {
    return reinterpret_cast<ButtonState*>(GetWindowLongPtrW(button, GWLP_USERDATA));
}

bool IsDialogButton(HWND window) {
    wchar_t className[64] = {};
    GetClassNameW(window, className, static_cast<int>(ARRAYSIZE(className)));
    return wcscmp(className, kDialogButtonClassName) == 0;
}

void SetDarkButtonState(HWND parent, int id, bool primary, const std::wstring& text = L"") {
    HWND button = GetDlgItem(parent, id);
    if (!button) {
        return;
    }
    ButtonState* state = GetButtonState(button);
    if (!state) {
        return;
    }
    const std::wstring translated = text.empty() ? std::wstring{} : Localization::UiText(text);
    const bool textChanged = !translated.empty() && state->text != translated;
    if (!text.empty()) {
        state->textKey = text;
    }
    if (state->primary == primary && !textChanged) {
        return;
    }
    state->primary = primary;
    if (textChanged) {
        state->text = translated;
    }
    InvalidateRect(button, nullptr, TRUE);
}

void SetDarkButtonEnabled(HWND parent, int id, bool enabled) {
    HWND button = GetDlgItem(parent, id);
    if (!button) {
        return;
    }
    ButtonState* state = GetButtonState(button);
    if (!state) {
        return;
    }
    state->enabled = enabled;
    if (!enabled) {
        state->pressed = false;
        state->hot = false;
    }
    InvalidateRect(button, nullptr, TRUE);
}

void UpdateDialogTooltipText(HWND tooltip, HWND owner, HWND tool, const std::wstring& text) {
    if (!tooltip || !tool) {
        return;
    }
    TOOLINFOW info = {};
    info.cbSize = TooltipInfoSize();
    info.uFlags = TTF_IDISHWND;
    info.hwnd = owner;
    info.uId = reinterpret_cast<UINT_PTR>(tool);
    info.lpszText = const_cast<LPWSTR>(text.c_str());
    SendMessageW(tooltip, TTM_UPDATETIPTEXTW, 0, reinterpret_cast<LPARAM>(&info));
}

void RelocalizeChildButtons(HWND parent) {
    for (HWND child = GetWindow(parent, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT)) {
        if (!IsDialogButton(child)) {
            continue;
        }
        ButtonState* state = GetButtonState(child);
        if (state && !state->textKey.empty()) {
            state->text = Localization::UiText(state->textKey);
            InvalidateRect(child, nullptr, TRUE);
        }
    }
}

void RelocalizeDialog(DialogState* state) {
    if (!state || !state->window) {
        return;
    }
    SetWindowTextW(state->window, Localization::UiText(state->title).c_str());
    RelocalizeChildButtons(state->window);
    for (DialogTooltipState& tooltip : state->tooltipStates) {
        tooltip.text = Localization::UiText(tooltip.key);
        UpdateDialogTooltipText(tooltip.tooltip, state->window, tooltip.tool, tooltip.text);
    }
    if (state->type == DialogType::Settings) {
        RefreshSettingsButtons(state);
    }
    InvalidateRect(state->window, nullptr, FALSE);
}

void RefreshWhisperModelButtons(DialogState* state) {
    if (!state || !state->window) {
        return;
    }
    for (size_t i = 0; i < state->whisperModels.size(); ++i) {
        SetDarkButtonState(
            state->window,
            IdWhisperModelBase + static_cast<int>(i),
            static_cast<int>(i) == state->selectedWhisperModelIndex,
            WhisperModelButtonText(state->whisperModels[i])
        );
    }
}

void RefreshVotCandidateButtons(DialogState* state) {
    if (!state || !state->window) {
        return;
    }
    for (size_t i = 0; i < state->votExecutableCandidates.size(); ++i) {
        SetDarkButtonState(
            state->window,
            IdVotCandidateBase + static_cast<int>(i),
            static_cast<int>(i) == state->selectedVotExecutableIndex,
            state->votExecutableCandidates[i].wstring()
        );
    }
}

void RefreshSettingsButtons(DialogState* state) {
    if (!state || !state->window) {
        return;
    }

    RECT client = {};
    GetClientRect(state->window, &client);
    const bool collapsed = IsSettingsSidebarCollapsed(state, client.right);

    SetDarkButtonState(state->window, IdSettingsToggleSidebar, false, collapsed ? L">" : L"<");
    SetDarkButtonState(state->window, IdSettingsNavDownloads, state->settingsSection == SettingsSection::Downloads, collapsed ? L"⬇" : L"dialog.downloads");
    SetDarkButtonState(state->window, IdSettingsNavTranscription, state->settingsSection == SettingsSection::Transcription, collapsed ? L"▤" : L"dialog.transcription");
    SetDarkButtonState(state->window, IdSettingsNavTranslation, state->settingsSection == SettingsSection::Translation, collapsed ? TranslationSettingsCollapsedIcon() : L"dialog.translation");
    SetDarkButtonState(state->window, IdSettingsNavAdditional, state->settingsSection == SettingsSection::Additional, collapsed ? L"•••" : L"dialog.additional");
    SetDarkButtonState(state->window, IdSettingsNavTools, state->settingsSection == SettingsSection::Tools, collapsed ? L"⚒" : L"dialog.tools");
    SetDarkButtonState(state->window, IdSettingsNavAbout, state->settingsSection == SettingsSection::About, collapsed ? L"ℹ" : L"dialog.about");

    SetDarkButtonState(state->window, 101, state->workingConfig.quality == L"audio");
    SetDarkButtonState(state->window, 102, state->workingConfig.quality == L"360p");
    SetDarkButtonState(state->window, 103, state->workingConfig.quality == L"480p");
    SetDarkButtonState(state->window, 104, state->workingConfig.quality == L"720p");
    SetDarkButtonState(state->window, 105, state->workingConfig.quality == L"1080p");
    SetDarkButtonState(state->window, 106, state->workingConfig.quality == L"max");

    SetDarkButtonState(state->window, 111, state->workingConfig.container == L"auto");
    SetDarkButtonState(state->window, 112, state->workingConfig.container == L"mp4");
    SetDarkButtonState(state->window, 113, state->workingConfig.container == L"mkv");
    SetDarkButtonState(state->window, 114, state->workingConfig.container == L"webm");

    SetDarkButtonState(
        state->window,
        IdAutoUpdate,
        state->workingConfig.autoUpdateApp,
        state->workingConfig.autoUpdateApp ? L"dialog.auto_check_on" : L"dialog.auto_check_off"
    );
    SetDarkButtonState(state->window, IdUiLanguage, false, InterfaceLanguageButtonText(state));
    SetDarkButtonState(state->window, IdSponsorBlock, false, SponsorBlockModeButtonText(state->workingConfig.sponsorBlockMode));
    SetDarkButtonState(state->window, IdCookieOff, state->workingConfig.cookieSource == L"off");
    SetDarkButtonState(state->window, IdCookieBrowser, state->workingConfig.cookieSource == L"browser");
    SetDarkButtonState(state->window, IdCookieFile, state->workingConfig.cookieSource == L"file");
    SetDarkButtonState(state->window, IdCookieBrowserSelect, false, CookieBrowserButtonText(state));
    SetDarkButtonState(state->window, IdTranscriptionWhisper, state->workingConfig.transcriptionEngine == TranscriptionEngine::Whisper);
    SetDarkButtonState(state->window, IdTranscriptionVot, state->workingConfig.transcriptionEngine == TranscriptionEngine::Vot);
    SetDarkButtonState(state->window, IdVotSubtitleLanguageEdit, false, SettingsLanguageButtonText(state->workingConfig.votSubtitleLanguage));
    SetDarkButtonState(state->window, IdVoiceLanguageEdit, false, SettingsLanguageButtonText(state->workingConfig.voiceOverLanguage));
    SetDarkButtonState(state->window, IdVoiceModeOff, state->workingConfig.voiceOverFfmpegMode == VoiceOverFfmpegMode::Off, VoiceOverFfmpegModeDisplayText(VoiceOverFfmpegMode::Off));
    SetDarkButtonState(state->window, IdVoiceModeTrack, state->workingConfig.voiceOverFfmpegMode == VoiceOverFfmpegMode::AudioTrack, VoiceOverFfmpegModeDisplayText(VoiceOverFfmpegMode::AudioTrack));
    SetDarkButtonState(state->window, IdVoiceModeMix, state->workingConfig.voiceOverFfmpegMode == VoiceOverFfmpegMode::Mix, VoiceOverFfmpegModeDisplayText(VoiceOverFfmpegMode::Mix));
    SetDarkButtonState(state->window, IdYoutubeAudioOriginal, state->workingConfig.youtubeAudioMode == YoutubeAudioMode::Original, L"dialog.youtube_audio_original");
    SetDarkButtonState(state->window, IdYoutubeAudioDub, state->workingConfig.youtubeAudioMode == YoutubeAudioMode::Dub, L"dialog.youtube_audio_dub");
    SetDarkButtonState(state->window, IdYoutubeAudioAsk, state->workingConfig.youtubeAudioMode == YoutubeAudioMode::Ask, L"dialog.youtube_audio_ask");
    SetDarkButtonState(state->window, IdSubtitleModeOff, state->workingConfig.subtitleFfmpegMode == SubtitleFfmpegMode::Off, SubtitleFfmpegModeDisplayText(SubtitleFfmpegMode::Off));
    SetDarkButtonState(state->window, IdSubtitleModeTrack, state->workingConfig.subtitleFfmpegMode == SubtitleFfmpegMode::SubtitleTrack, SubtitleFfmpegModeDisplayText(SubtitleFfmpegMode::SubtitleTrack));
    SetDarkButtonState(state->window, IdSubtitleModeBurn, state->workingConfig.subtitleFfmpegMode == SubtitleFfmpegMode::BurnIn, SubtitleFfmpegModeDisplayText(SubtitleFfmpegMode::BurnIn));
    SetDarkButtonState(state->window, IdYtDlpDetails, state->ytDlpDetailsExpanded, state->ytDlpDetailsExpanded ? L"dialog.hide" : L"dialog.details");
    SetDarkButtonState(state->window, IdFfmpegDetails, state->ffmpegDetailsExpanded, state->ffmpegDetailsExpanded ? L"dialog.hide" : L"dialog.details");
    SetDarkButtonState(state->window, IdWhisperDetails, state->whisperDetailsExpanded, state->whisperDetailsExpanded ? L"dialog.hide" : L"dialog.details");
    SetDarkButtonState(state->window, IdVotDetails, state->votDetailsExpanded, state->votDetailsExpanded ? L"dialog.hide" : L"dialog.details");
    SetDarkButtonState(state->window, IdDenoDetails, state->denoDetailsExpanded, state->denoDetailsExpanded ? L"dialog.hide" : L"dialog.details");

    const bool ffmpegReady = IsFfmpegReady(state);
    const bool whisperReady = IsWhisperReady(state);
    const bool votReady = IsVotReady(state);
    const bool selectedTranscriptionReady =
        state->workingConfig.transcriptionEngine == TranscriptionEngine::Whisper
            ? ffmpegReady && whisperReady
            : votReady;
    SetDarkButtonEnabled(state->window, 111, true);
    SetDarkButtonEnabled(state->window, 112, ffmpegReady);
    SetDarkButtonEnabled(state->window, 113, ffmpegReady);
    SetDarkButtonEnabled(state->window, 114, ffmpegReady);
    SetDarkButtonEnabled(state->window, IdTranscriptionWhisper, ffmpegReady && whisperReady);
    SetDarkButtonEnabled(state->window, IdTranscriptionVot, votReady);
    SetDarkButtonEnabled(state->window, IdVotSubtitleLanguageEdit, votReady);
    SetDarkButtonEnabled(state->window, IdSubtitleModeOff, selectedTranscriptionReady);
    SetDarkButtonEnabled(state->window, IdSubtitleModeTrack, selectedTranscriptionReady && ffmpegReady);
    SetDarkButtonEnabled(state->window, IdSubtitleModeBurn, selectedTranscriptionReady && ffmpegReady);
    // Language selector is also used for YouTube dubbing, so it stays enabled even without VOT.
    SetDarkButtonEnabled(state->window, IdVoiceLanguageEdit, true);
    SetDarkButtonEnabled(state->window, IdVoiceModeOff, votReady);
    SetDarkButtonEnabled(state->window, IdVoiceModeTrack, votReady && ffmpegReady);
    SetDarkButtonEnabled(state->window, IdVoiceModeMix, votReady && ffmpegReady);
    SetDarkButtonEnabled(state->window, IdYoutubeAudioOriginal, true);
    SetDarkButtonEnabled(state->window, IdYoutubeAudioDub, ffmpegReady);
    SetDarkButtonEnabled(state->window, IdYoutubeAudioAsk, ffmpegReady);
    SetDarkButtonEnabled(state->window, IdVoiceVolumeMinus, votReady && ffmpegReady && state->workingConfig.voiceOverFfmpegMode == VoiceOverFfmpegMode::Mix);
    SetDarkButtonEnabled(state->window, IdVoiceVolumePlus, votReady && ffmpegReady && state->workingConfig.voiceOverFfmpegMode == VoiceOverFfmpegMode::Mix);
    SetDarkButtonState(
        state->window,
        IdLivelyVoice,
        state->workingConfig.voiceOverLivelyVoice,
        state->workingConfig.voiceOverLivelyVoice ? L"dialog.lively_voices_on" : L"dialog.lively_voices_off"
    );
    SetDarkButtonEnabled(state->window, IdLivelyVoice, votReady);
    SetDarkButtonEnabled(state->window, IdTranscriptionOpenTools, ShowTranscriptionToolsCard(state));
    SetDarkButtonEnabled(state->window, IdTranslationOpenTools, ShowTranslationToolsCard(state));
}

HWND CreateScrollText(HWND parent, HINSTANCE instance, const std::wstring& text, bool monospace = false) {
    auto* state = new ScrollTextState{};
    state->text = text;
    state->monospace = monospace;

    HWND view = CreateWindowExW(
        0,
        kScrollTextClassName,
        L"",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP,
        0,
        0,
        10,
        10,
        parent,
        nullptr,
        instance,
        state
    );
    if (!view) {
        delete state;
    }
    return view;
}

void CenterWindow(HWND window, HWND owner, int width, int height) {
    RECT ownerRect = {};
    if (owner && IsWindow(owner)) {
        GetWindowRect(owner, &ownerRect);
    } else {
        ownerRect = {
            0,
            0,
            GetSystemMetrics(SM_CXSCREEN),
            GetSystemMetrics(SM_CYSCREEN)
        };
    }

    const int x = ownerRect.left + ((ownerRect.right - ownerRect.left) - width) / 2;
    const int y = ownerRect.top + ((ownerRect.bottom - ownerRect.top) - height) / 2;
    SetWindowPos(window, nullptr, std::max(0, x), std::max(0, y), width, height, SWP_NOZORDER | SWP_NOACTIVATE);
}

void RunModal(HWND owner, HWND window) {
    const bool ownerWasEnabled = owner && IsWindow(owner) && IsWindowEnabled(owner);
    if (ownerWasEnabled) {
        EnableWindow(owner, FALSE);
    }

    ShowWindow(window, SW_SHOW);
    UpdateWindow(window);

    MSG message = {};
    while (IsWindow(window) && GetMessageW(&message, nullptr, 0, 0) > 0) {
        DialogState* state = reinterpret_cast<DialogState*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        RelayDialogTooltipMessage(state, message);
        if (state &&
            state->type == DialogType::Settings && state->settingsSection == SettingsSection::Tools &&
            message.message == WM_MOUSEWHEEL) {
            SendMessageW(window, WM_MOUSEWHEEL, message.wParam, message.lParam);
            continue;
        }
        if (!IsDialogMessageW(window, &message)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }

    RestoreModalOwner(owner, ownerWasEnabled);
}

void ShowModal(DialogState* state, int width, int height) {
    if (state->type == DialogType::Progress) {
        RECT frame = {0, 0, width, kProgressClientHeight};
        AdjustWindowRectEx(&frame, WS_POPUP | WS_CAPTION | WS_SYSMENU, FALSE, WS_EX_DLGMODALFRAME);
        height = frame.bottom - frame.top;
    }
    RegisterDialogClasses(state->instance);

    DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU;
    DWORD exStyle = WS_EX_DLGMODALFRAME;
    if (state->type == DialogType::Logs) {
        style |= WS_THICKFRAME | WS_MAXIMIZEBOX;
    }

    HWND window = CreateWindowExW(
        exStyle,
        kDialogClassName,
        Localization::UiText(state->title).c_str(),
        style,
        0,
        0,
        width,
        height,
        state->owner,
        nullptr,
        state->instance,
        state
    );
    if (!window) {
        delete state;
        return;
    }

    CenterWindow(window, state->owner, width, height);
    RunModal(state->owner, window);
}

RECT MessageInputFrameRect(int width, int height) {
    const int buttonY = height - kDialogPanelInset - kDialogButtonInset - kDialogButtonHeight;
    return {24, buttonY - 56, width - 24, buttonY - 18};
}

void LayoutMessageDialog(DialogState* state, int width, int height) {
    HWND input = GetDlgItem(state->window, IdTextInput);
    if (state->scrollText) {
        MoveWindow(state->scrollText, 24, 92, width - 48, height - 168 - (input ? 60 : 0), TRUE);
    }
    if (input) {
        const RECT inputRect = CenteredMainInputEditRect(MessageInputFrameRect(width, height));
        MoveWindow(input, inputRect.left, inputRect.top, inputRect.right - inputRect.left, inputRect.bottom - inputRect.top, TRUE);
    }

    const int panelRight = width - kDialogPanelInset;
    const int panelBottom = height - kDialogPanelInset;
    const int buttonY = panelBottom - kDialogButtonInset - kDialogButtonHeight;
    HWND copyButton = GetDlgItem(state->window, IdCopy);
    HWND cancelButton = GetDlgItem(state->window, IdCancel);
    HWND okButton = GetDlgItem(state->window, IdOk);
    HWND updateButton = GetDlgItem(state->window, IdCheckUpdates);
    const int okButtonWidth =
        state->primaryButtonText == L"dialog.open_tools" || state->type == DialogType::AffectedFiles ? 172 : 112;
    if (updateButton) {
        MoveWindow(updateButton, kDialogPanelInset + kDialogButtonInset, buttonY, 190, kDialogButtonHeight, TRUE);
    }
    if (copyButton) {
        MoveWindow(
            copyButton,
            panelRight - kDialogButtonInset - 112 - kDialogButtonGap - 140,
            buttonY,
            140,
            kDialogButtonHeight,
            TRUE
        );
    }
    if (cancelButton) {
        MoveWindow(
            cancelButton,
            panelRight - kDialogButtonInset - okButtonWidth - kDialogButtonGap - 112,
            buttonY,
            112,
            kDialogButtonHeight,
            TRUE
        );
    }
    if (okButton) {
        MoveWindow(okButton, panelRight - kDialogButtonInset - okButtonWidth, buttonY, okButtonWidth, kDialogButtonHeight, TRUE);
    }
}

constexpr int kToolCardTop = 92;
constexpr int kToolCardHeight = 72;
constexpr int kWhisperCardHeight = 146;
constexpr COLORREF kToolCardFill = RGB(25, 25, 28);

int TextWidth(HDC dc, const std::wstring& text, HFONT font) {
    const std::wstring shown = Localization::UiText(text);
    HGDIOBJ oldFont = SelectObject(dc, font);
    SIZE size = {};
    GetTextExtentPoint32W(dc, shown.c_str(), static_cast<int>(shown.size()), &size);
    SelectObject(dc, oldFont);
    return size.cx;
}

void LayoutFfmpegDialog(DialogState* state, int width, int height) {
    const int buttonY = height - kDialogPanelInset - kDialogButtonInset - kDialogButtonHeight;
    if (state->type == DialogType::Whisper && state->config) {
        const bool cudaAvailable = IsWhisperCudaCandidateAvailable();
        const WhisperBackend installBackend = SelectWhisperInstallBackend(state->config->whisperBackend, cudaAvailable);
        const ToolInstallStatus cpuStatus = state->paths
            ? WhisperManager::ResolveBackend(*state->paths, WhisperBackend::Cpu)
            : ToolInstallStatus{};
        const ToolInstallStatus cudaStatus = state->paths
            ? WhisperManager::ResolveBackend(*state->paths, WhisperBackend::Cuda)
            : ToolInstallStatus{};
        const bool installTargetInstalled = IsWhisperInstallTargetInstalled(
            installBackend,
            cpuStatus.installed,
            cudaStatus.installed
        );
        SetDarkButtonState(state->window, IdInstall, true,
            WhisperInstallButtonText(state->config->whisperBackend, cudaAvailable, installTargetInstalled));
    }
    // Folder choices on the left; Close and the primary Install on the right.
    HDC dc = GetDC(state->window);
    HFONT font = CreateUiFont(-13, FW_NORMAL);
    auto place = [&](int id, int x, bool fromRight) {
        HWND button = GetDlgItem(state->window, id);
        ButtonState* buttonState = button ? GetButtonState(button) : nullptr;
        if (!buttonState) {
            return x;
        }
        const int buttonWidth = std::max(112, TextWidth(dc, buttonState->text, font) + 36);
        const int left = fromRight ? x - buttonWidth : x;
        MoveWindow(button, left, buttonY, buttonWidth, kDialogButtonHeight, TRUE);
        return fromRight ? left - kDialogButtonGap : left + buttonWidth + kDialogButtonGap;
    };
    const int left = place(IdChooseFolder, kDialogPanelInset + kDialogButtonInset, false);
    place(IdWhisperDownloadModel, left, false);
    place(IdSkip, place(IdInstall, width - kDialogPanelInset - kDialogButtonInset, true), true);
    // Same spots as the path lines DrawFfmpegDialog leaves empty for them.
    const int pathLeft = 24 + 16;
    const int pathWidth = width - 48 - 32;
    if (HWND toolPath = GetDlgItem(state->window, IdToolPath)) {
        MoveWindow(toolPath, pathLeft, kToolCardTop + 43, pathWidth, 18, TRUE);
    }
    if (HWND modelPath = GetDlgItem(state->window, IdWhisperModelPath)) {
        MoveWindow(modelPath, pathLeft, kToolCardTop + 115, pathWidth, 18, TRUE);
    }
    DeleteObject(font);
    ReleaseDC(state->window, dc);
}

void LayoutWhisperModelDialog(DialogState* state, int width, int height) {
    const int panelLeft = kDialogPanelInset;
    const int panelRight = width - kDialogPanelInset;
    const int panelBottom = height - kDialogPanelInset;
    const int sidePadding = kDialogButtonInset;
    const int listTop = 118;
    const int rowHeight = 38;
    const int rowGap = 8;
    const int columnGap = 12;
    const int columnWidth = (panelRight - panelLeft - (sidePadding * 2) - columnGap) / 2;
    const int rowsPerColumn = static_cast<int>((state->whisperModels.size() + 1) / 2);

    for (size_t i = 0; i < state->whisperModels.size(); ++i) {
        HWND button = GetDlgItem(state->window, IdWhisperModelBase + static_cast<int>(i));
        if (!button) {
            continue;
        }
        const int column = static_cast<int>(i) / std::max(1, rowsPerColumn);
        const int row = static_cast<int>(i) % std::max(1, rowsPerColumn);
        const int x = panelLeft + sidePadding + (column * (columnWidth + columnGap));
        const int y = listTop + (row * (rowHeight + rowGap));
        MoveWindow(button, x, y, columnWidth, rowHeight, TRUE);
    }

    const int buttonY = panelBottom - kDialogButtonInset - kDialogButtonHeight;
    HWND download = GetDlgItem(state->window, IdWhisperModelDownloadSelected);
    HWND chooseFolder = GetDlgItem(state->window, IdWhisperModelChooseFolder);
    HWND cancel = GetDlgItem(state->window, IdCancel);
    if (download) {
        MoveWindow(download, panelRight - sidePadding - 170 - kDialogButtonGap - 142 - kDialogButtonGap - 126, buttonY, 170, kDialogButtonHeight, TRUE);
    }
    if (chooseFolder) {
        MoveWindow(chooseFolder, panelRight - sidePadding - 142 - kDialogButtonGap - 126, buttonY, 142, kDialogButtonHeight, TRUE);
    }
    if (cancel) {
        MoveWindow(cancel, panelRight - sidePadding - 126, buttonY, 126, kDialogButtonHeight, TRUE);
    }
}

void LayoutVotCandidateDialog(DialogState* state, int width, int height) {
    const int panelLeft = kDialogPanelInset;
    const int panelRight = width - kDialogPanelInset;
    const int panelBottom = height - kDialogPanelInset;
    const int sidePadding = kDialogButtonInset;
    const int listTop = 112;
    const int rowHeight = 38;
    const int rowGap = 8;
    const int listWidth = panelRight - panelLeft - (sidePadding * 2);

    for (size_t i = 0; i < state->votExecutableCandidates.size(); ++i) {
        HWND button = GetDlgItem(state->window, IdVotCandidateBase + static_cast<int>(i));
        if (!button) {
            continue;
        }
        const int y = listTop + static_cast<int>(i) * (rowHeight + rowGap);
        MoveWindow(button, panelLeft + sidePadding, y, listWidth, rowHeight, TRUE);
    }

    const int buttonY = panelBottom - kDialogButtonInset - kDialogButtonHeight;
    HWND select = GetDlgItem(state->window, IdVotCandidateSelect);
    HWND cancel = GetDlgItem(state->window, IdCancel);
    if (select) {
        MoveWindow(select, panelRight - sidePadding - 126 - kDialogButtonGap - 126, buttonY, 126, kDialogButtonHeight, TRUE);
    }
    if (cancel) {
        MoveWindow(cancel, panelRight - sidePadding - 126, buttonY, 126, kDialogButtonHeight, TRUE);
    }
}

void LayoutProgressDialog(DialogState* state, int width, int height) {
    const int panelRight = width - kDialogPanelInset;
    const int panelBottom = height - kDialogPanelInset;
    if (state->scrollText) {
        // Login steps always, other tasks only for the error after a failure.
        const int textBottom = panelBottom - kDialogButtonInset - kDialogButtonHeight - 12;
        MoveWindow(state->scrollText, 24, kProgressCardTop, width - 48, std::max(40, textBottom - kProgressCardTop), TRUE);
    }

    HWND cancel = GetDlgItem(state->window, IdCancel);
    if (cancel) {
        MoveWindow(
            cancel,
            panelRight - kDialogButtonInset - 112,
            panelBottom - kDialogButtonInset - kDialogButtonHeight,
            112,
            kDialogButtonHeight,
            TRUE
        );
    }
}

constexpr int kLogFilterAllWidth = 118;
constexpr int kLogFilterErrorsWidth = 136;
constexpr int kLogFilterWidth = kLogFilterAllWidth + 8 + kLogFilterErrorsWidth + 12;

void LayoutLogsDialog(DialogState* state, int width, int height) {
    HWND filterAll = GetDlgItem(state->window, IdLogFilterAll);
    HWND filterErrors = GetDlgItem(state->window, IdLogFilterErrors);
    if (filterErrors) {
        MoveWindow(filterErrors, width - 24 - kLogFilterErrorsWidth, 30, kLogFilterErrorsWidth, 32, TRUE);
    }
    if (filterAll) {
        MoveWindow(filterAll, width - 24 - kLogFilterErrorsWidth - 8 - kLogFilterAllWidth, 30, kLogFilterAllWidth, 32, TRUE);
    }

    const int panelRight = width - kDialogPanelInset;
    const int panelBottom = height - kDialogPanelInset;
    const int buttonY = panelBottom - kDialogButtonInset - kDialogButtonHeight;

    HWND copyButton = GetDlgItem(state->window, IdCopy);
    HWND okButton = GetDlgItem(state->window, IdOk);
    if (copyButton) {
        MoveWindow(
            copyButton,
            panelRight - kDialogButtonInset - 112 - kDialogButtonGap - 150,
            buttonY,
            150,
            kDialogButtonHeight,
            TRUE
        );
    }
    if (okButton) {
        MoveWindow(okButton, panelRight - kDialogButtonInset - 112, buttonY, 112, kDialogButtonHeight, TRUE);
    }
    if (state->logView) {
        MoveWindow(
            state->logView,
            24,
            82,
            std::max(120, width - 48),
            std::max(80, buttonY - 98),
            TRUE
        );
    }
}

void SetSettingsControlsVisibleInViewport(
    HWND parent,
    std::initializer_list<int> ids,
    bool sectionVisible,
    const RECT& viewport
) {
    for (int id : ids) {
        HWND control = GetDlgItem(parent, id);
        if (!control) {
            continue;
        }
        RECT rect = {};
        GetWindowRect(control, &rect);
        MapWindowPoints(HWND_DESKTOP, parent, reinterpret_cast<POINT*>(&rect), 2);
        const bool visible = sectionVisible && RectInside(rect, viewport);
        if (HasOwnWindowVisibleStyle(control) != visible) {
            ShowWindow(control, visible ? SW_SHOW : SW_HIDE);
        }
    }
}

void LayoutSettingsScrollableControls(DialogState* state, int width, int height) {
    ClampSettingsScroll(state, width, height);
    const RECT viewport = SettingsCardsViewportRect(state, width, height);
    const std::array<int, 6> qualityIds = {101, 102, 103, 104, 105, 106};
    RECT card = SettingsStackCardRect(state, width, height, 0, kSettingsChoiceCardHeight);
    int x = card.left + kSettingsCardPadding;
    const int qualityWidth = std::max(62, static_cast<int>((card.right - card.left - 2 * kSettingsCardPadding - 5 * 8) / 6));
    for (int id : qualityIds) {
        HWND button = GetDlgItem(state->window, id);
        if (button) {
            MoveWindow(button, x, card.top + kSettingsCardControlTop, qualityWidth, 32, FALSE);
            x += qualityWidth + 8;
        }
    }

    const std::array<int, 4> containerIds = {111, 112, 113, 114};
    card = SettingsStackCardRect(state, width, height, 1, kSettingsChoiceCardHeight);
    x = card.left + kSettingsCardPadding;
    const int containerWidth = std::max(76, static_cast<int>((card.right - card.left - 2 * kSettingsCardPadding - 3 * 10) / 4));
    for (int id : containerIds) {
        HWND button = GetDlgItem(state->window, id);
        if (button) {
            MoveWindow(button, x, card.top + kSettingsCardControlTop, containerWidth, 32, FALSE);
            x += containerWidth + 10;
        }
    }

    HWND sponsorBlock = GetDlgItem(state->window, IdSponsorBlock);
    HWND cookieOff = GetDlgItem(state->window, IdCookieOff);
    HWND cookieBrowser = GetDlgItem(state->window, IdCookieBrowser);
    HWND cookieFile = GetDlgItem(state->window, IdCookieFile);
    HWND cookieBrowserSelect = GetDlgItem(state->window, IdCookieBrowserSelect);
    HWND cookiePathEdit = GetDlgItem(state->window, IdCookiePathEdit);
    HWND cookieBrowse = GetDlgItem(state->window, IdCookieBrowse);
    HWND parallelMinus = GetDlgItem(state->window, IdParallelMinus);
    HWND parallelPlus = GetDlgItem(state->window, IdParallelPlus);
    HWND ffmpeg = GetDlgItem(state->window, IdFfmpeg);
    HWND chooseWhisper = GetDlgItem(state->window, IdChooseWhisperFolder);
    HWND chooseVot = GetDlgItem(state->window, IdChooseVotFolder);
    HWND chooseWhisperDetails = GetDlgItem(state->window, IdWhisperDetails);
    HWND chooseVotDetails = GetDlgItem(state->window, IdVotDetails);
    HWND ffmpegDetails = GetDlgItem(state->window, IdFfmpegDetails);
    HWND ytDlpDetails = GetDlgItem(state->window, IdYtDlpDetails);
    HWND denoDetails = GetDlgItem(state->window, IdDenoDetails);
    HWND denoSetup = GetDlgItem(state->window, IdDenoSetup);

    card = SettingsDownloadsParallelCardRect(state, width, height);
    const RECT parallelValue = SettingsParallelValueRect(state, width, height);
    if (parallelMinus) {
        MoveWindow(parallelMinus, parallelValue.left - 46 - kDialogButtonGap, parallelValue.top, 46, 34, FALSE);
    }
    if (parallelPlus) {
        MoveWindow(parallelPlus, parallelValue.right + kDialogButtonGap, parallelValue.top, 46, 34, FALSE);
    }
    card = SettingsSponsorBlockCardRect(state, width, height);
    if (sponsorBlock) {
        MoveWindow(sponsorBlock, card.left + kSettingsCardPadding, card.top + kSettingsCardControlTop, 300, 34, FALSE);
    }
    card = SettingsCookiesCardRect(state, width, height);
    const int cookieModeWidth = std::max(
        90,
        static_cast<int>((card.right - card.left - 2 * kSettingsCardPadding - 2 * 10) / 3)
    );
    x = card.left + kSettingsCardPadding;
    for (HWND button : {cookieOff, cookieBrowser, cookieFile}) {
        if (button) {
            MoveWindow(button, x, card.top + 66, cookieModeWidth, 34, FALSE);
            x += cookieModeWidth + 10;
        }
    }
    if (cookieBrowserSelect) {
        MoveWindow(
            cookieBrowserSelect,
            card.left + kSettingsCardPadding,
            card.top + 108,
            card.right - card.left - 2 * kSettingsCardPadding,
            34,
            FALSE
        );
    }
    const RECT cookiePathFrame = SettingsCookiePathFrameRect(state, width, height);
    if (cookiePathEdit) {
        const RECT cookiePathEditRect = CenteredMainInputEditRect(cookiePathFrame);
        MoveWindow(
            cookiePathEdit,
            cookiePathEditRect.left,
            cookiePathEditRect.top,
            cookiePathEditRect.right - cookiePathEditRect.left,
            cookiePathEditRect.bottom - cookiePathEditRect.top,
            FALSE
        );
    }
    if (cookieBrowse) {
        MoveWindow(cookieBrowse, cookiePathFrame.right + 10, cookiePathFrame.top, 112, 34, FALSE);
    }

    auto layoutToolCard = [&](int index, HWND action, HWND details) {
        const RECT toolCard = SettingsToolCardRect(state, width, height, index);
        const int actionWidth = action ? 142 : 0;
        const int detailsWidth = 112;
        const int y = toolCard.top + 18;
        if (details) {
            MoveWindow(details, toolCard.right - kSettingsCardPadding - detailsWidth, y, detailsWidth, 34, FALSE);
        }
        if (action) {
            MoveWindow(
                action,
                toolCard.right - kSettingsCardPadding - detailsWidth - kDialogButtonGap - actionWidth,
                y,
                actionWidth,
                34,
                FALSE
            );
        }
    };
    layoutToolCard(0, nullptr, ytDlpDetails);
    layoutToolCard(1, ffmpeg, ffmpegDetails);
    layoutToolCard(2, chooseWhisper, chooseWhisperDetails);
    layoutToolCard(3, chooseVot, chooseVotDetails);
    layoutToolCard(4, denoSetup, denoDetails);

    if (ffmpeg) {
        const std::wstring text = Localization::UiText(ToolSetupButtonText());
        SetWindowTextW(ffmpeg, text.c_str());
    }
    if (chooseWhisper) {
        const std::wstring text = Localization::UiText(ToolSetupButtonText());
        SetWindowTextW(chooseWhisper, text.c_str());
    }
    if (chooseVot) {
        const std::wstring text = Localization::UiText(ToolSetupButtonText());
        SetWindowTextW(chooseVot, text.c_str());
    }
    if (denoSetup) {
        const std::wstring text = Localization::UiText(ToolSetupButtonText());
        SetWindowTextW(denoSetup, text.c_str());
    }

    SetSettingsControlsVisibleInViewport(state->window, {
        101, 102, 103, 104, 105, 106, 111, 112, 113, 114,
        IdParallelMinus, IdParallelPlus, IdSponsorBlock,
        IdCookieOff, IdCookieBrowser, IdCookieFile, IdCookieBrowserSelect,
        IdCookiePathEdit, IdCookieBrowse
    }, state->settingsSection == SettingsSection::Downloads, viewport);
    if (state->workingConfig.cookieSource != L"browser") {
        SetControlsVisible(state->window, {IdCookieBrowserSelect}, false);
    }
    if (state->workingConfig.cookieSource != L"file") {
        SetControlsVisible(state->window, {IdCookiePathEdit, IdCookieBrowse}, false);
    }
    SetSettingsControlsVisibleInViewport(state->window, {
        IdFfmpeg, IdChooseWhisperFolder, IdChooseVotFolder,
        IdYtDlpDetails, IdFfmpegDetails, IdWhisperDetails, IdVotDetails, IdDenoDetails, IdDenoSetup
    }, state->settingsSection == SettingsSection::Tools, viewport);

    // Translation section cards also scroll when the window is short.
    const RECT voiceCard = SettingsTranslationWorkflowCardRect(state, width, height);
    const int translationModeTop = voiceCard.top + kSettingsCardControlTop;
    if (HWND voiceLanguage = GetDlgItem(state->window, IdVoiceLanguageEdit)) {
        MoveWindow(voiceLanguage, voiceCard.left + kSettingsCardPadding, translationModeTop, 150, 34, FALSE);
    }
    const int voiceSwitchLeft = voiceCard.left + kSettingsCardPadding + 166;
    const std::array<int, 3> voiceModeIds = {IdVoiceModeOff, IdVoiceModeTrack, IdVoiceModeMix};
    for (size_t i = 0; i < voiceModeIds.size(); ++i) {
        if (HWND button = GetDlgItem(state->window, voiceModeIds[i])) {
            MoveWindow(button, voiceSwitchLeft + static_cast<int>(i) * 150, translationModeTop, 150, 34, FALSE);
        }
    }
    const int voiceVolumeTop = voiceCard.top + 108;
    if (HWND voiceVolumeMinus = GetDlgItem(state->window, IdVoiceVolumeMinus)) {
        MoveWindow(voiceVolumeMinus, voiceCard.left + kSettingsCardPadding, voiceVolumeTop, 46, 34, FALSE);
    }
    if (HWND voiceVolumePlus = GetDlgItem(state->window, IdVoiceVolumePlus)) {
        MoveWindow(voiceVolumePlus, voiceCard.left + kSettingsCardPadding + 118, voiceVolumeTop, 46, 34, FALSE);
    }
    const RECT ytAudioCard = SettingsTranslationYoutubeAudioCardRect(state, width, height);
    const std::array<int, 3> ytAudioIds = {IdYoutubeAudioOriginal, IdYoutubeAudioDub, IdYoutubeAudioAsk};
    for (size_t i = 0; i < ytAudioIds.size(); ++i) {
        if (HWND button = GetDlgItem(state->window, ytAudioIds[i])) {
            MoveWindow(
                button,
                ytAudioCard.left + kSettingsCardPadding + 166 + static_cast<int>(i) * 150,
                ytAudioCard.top + kSettingsCardControlTop,
                150,
                34,
                FALSE
            );
        }
    }
    const RECT livelyCard = SettingsTranslationLivelyCardRect(state, width, height);
    if (HWND signOut = GetDlgItem(state->window, IdYandexSignOut)) {
        MoveWindow(signOut, livelyCard.left + kSettingsCardPadding, livelyCard.top + kSettingsCardControlTop, 200, 34, FALSE);
    }
    if (HWND lively = GetDlgItem(state->window, IdLivelyVoice)) {
        // Ends on the same line as the voice-mode and YouTube audio switches above.
        const int switchRight = voiceSwitchLeft + 3 * 150;
        MoveWindow(lively, switchRight - 200, livelyCard.top + kSettingsCardControlTop, 200, 34, FALSE);
    }
    const RECT translationToolsCard = SettingsTranslationToolsCardRect(state, width, height);
    if (HWND translationTools = GetDlgItem(state->window, IdTranslationOpenTools);
        translationTools && ShowTranslationToolsCard(state)) {
        MoveWindow(translationTools, translationToolsCard.right - kSettingsCardPadding - 172, translationToolsCard.top + 28, 172, 34, FALSE);
    }
    const bool inTranslation = state->settingsSection == SettingsSection::Translation;
    SetSettingsControlsVisibleInViewport(state->window, {
        IdVoiceLanguageEdit, IdVoiceModeOff, IdVoiceModeTrack, IdVoiceModeMix,
        IdVoiceVolumeMinus, IdVoiceVolumePlus,
        IdYoutubeAudioOriginal, IdYoutubeAudioDub, IdYoutubeAudioAsk,
        IdLivelyVoice
    }, inTranslation, viewport);
    SetSettingsControlsVisibleInViewport(state->window, {IdYandexSignOut}, inTranslation && IsYandexSignedIn(state), viewport);
    SetSettingsControlsVisibleInViewport(state->window, {IdTranslationOpenTools}, inTranslation && ShowTranslationToolsCard(state), viewport);
}

constexpr int kSegmentWidth = 150;

void MarkSegmentButtons(std::initializer_list<HWND> buttons) {
    size_t index = 0;
    for (HWND button : buttons) {
        if (ButtonState* buttonState = button ? GetButtonState(button) : nullptr) {
            buttonState->segment = true;
            buttonState->segmentFirst = index == 0;
            buttonState->segmentLast = index + 1 == buttons.size();
        }
        ++index;
    }
}

// Choice groups drawn as one segmented switch; the buttons tile the track and each paints its slice.
struct SettingsSegmentGroup {
    SettingsSection section;
    RECT track;
    std::vector<int> ids;
};

std::vector<SettingsSegmentGroup> SettingsSegmentGroups(const DialogState* state, int width, int height) {
    auto group = [](SettingsSection section, int left, int top, std::vector<int> ids) {
        const int right = left + static_cast<int>(ids.size()) * kSegmentWidth;
        return SettingsSegmentGroup{section, {left, top, right, top + 34}, std::move(ids)};
    };
    const RECT engine = SettingsTranscriptionEngineCardRect(state, width, height);
    const RECT subtitles = SettingsTranscriptionSubtitleCardRect(state, width, height);
    const RECT voice = SettingsTranslationWorkflowCardRect(state, width, height);
    const RECT ytAudio = SettingsTranslationYoutubeAudioCardRect(state, width, height);
    return {
        group(SettingsSection::Transcription, engine.left + kSettingsCardPadding, engine.top + kSettingsCardControlTop,
            {IdTranscriptionWhisper, IdTranscriptionVot}),
        group(SettingsSection::Transcription, subtitles.left + kSettingsCardPadding, subtitles.top + kSettingsCardControlTop,
            {IdSubtitleModeOff, IdSubtitleModeTrack, IdSubtitleModeBurn}),
        // Right of the 150 px language list.
        group(SettingsSection::Translation, voice.left + kSettingsCardPadding + 166, voice.top + kSettingsCardControlTop,
            {IdVoiceModeOff, IdVoiceModeTrack, IdVoiceModeMix}),
        group(SettingsSection::Translation, ytAudio.left + kSettingsCardPadding + 166, ytAudio.top + kSettingsCardControlTop,
            {IdYoutubeAudioOriginal, IdYoutubeAudioDub, IdYoutubeAudioAsk}),
    };
}

void LayoutSettingsDialog(DialogState* state, int width, int height) {
    RefreshSettingsButtons(state);
    ClampSettingsScroll(state, width, height);

    const RECT sidebar = SettingsSidebarRect(state, width, height);

    HWND toggle = GetDlgItem(state->window, IdSettingsToggleSidebar);
    if (toggle) {
        MoveWindow(toggle, sidebar.right - 46, sidebar.top + 16, 32, 32, FALSE);
    }
    const std::array<int, 5> navIds = {
        IdSettingsNavDownloads,
        IdSettingsNavTranscription,
        IdSettingsNavTranslation,
        IdSettingsNavAdditional,
        IdSettingsNavTools
    };
    int navTop = sidebar.top + 70;
    for (int id : navIds) {
        HWND button = GetDlgItem(state->window, id);
        if (button) {
            MoveWindow(
                button,
                sidebar.left + 12,
                navTop,
                std::max(36, static_cast<int>(sidebar.right - sidebar.left - 24)),
                36,
                FALSE
            );
            navTop += 44;
        }
    }
    HWND aboutButton = GetDlgItem(state->window, IdSettingsNavAbout);
    if (aboutButton) {
        MoveWindow(
            aboutButton,
            sidebar.left + 12,
            sidebar.bottom - 12 - 36,
            std::max(36, static_cast<int>(sidebar.right - sidebar.left - 24)),
            36,
            FALSE
        );
    }

    HWND checkUpdates = GetDlgItem(state->window, IdCheckUpdates);
    HWND autoUpdate = GetDlgItem(state->window, IdAutoUpdate);
    HWND uiLanguage = GetDlgItem(state->window, IdUiLanguage);
    HWND votSubtitleLanguage = GetDlgItem(state->window, IdVotSubtitleLanguageEdit);
    HWND transcriptionTools = GetDlgItem(state->window, IdTranscriptionOpenTools);
    HWND cancel = GetDlgItem(state->window, IdCancel);
    HWND ok = GetDlgItem(state->window, IdOk);

    RECT card = SettingsStackCardRect(state, width, height, 0, kSettingsChoiceCardHeight);
    if (uiLanguage) {
        MoveWindow(uiLanguage, card.right - kSettingsCardPadding - 260, card.top + kSettingsCardControlTop, 260, 34, FALSE);
    }
    card = SettingsCardBelow(card, kSettingsChoiceCardHeight);
    if (autoUpdate) {
        MoveWindow(autoUpdate, card.right - kSettingsCardPadding - 260, card.top + kSettingsCardControlTop, 260, 34, FALSE);
    }

    for (const SettingsSegmentGroup& group : SettingsSegmentGroups(state, width, height)) {
        int x = group.track.left;
        for (int id : group.ids) {
            if (HWND button = GetDlgItem(state->window, id)) {
                MoveWindow(button, x, group.track.top, kSegmentWidth, 34, FALSE);
            }
            x += kSegmentWidth;
        }
    }
    card = SettingsTranscriptionLanguageCardRect(state, width, height);
    if (votSubtitleLanguage) {
        MoveWindow(votSubtitleLanguage, card.left + kSettingsCardPadding, card.top + kSettingsCardControlTop, 150, 34, FALSE);
    }
    card = SettingsTranscriptionToolsCardRect(state, width, height);
    if (transcriptionTools && ShowTranscriptionToolsCard(state)) {
        MoveWindow(transcriptionTools, card.right - kSettingsCardPadding - 172, card.top + 28, 172, 34, FALSE);
    }

    card = SettingsStackCardRect(state, width, height, 0, kSettingsAboutCardHeight);
    if (checkUpdates) {
        MoveWindow(checkUpdates, card.left + kSettingsCardPadding, card.top + 112, 188, 34, FALSE);
    }
    const int panelRight = width - kDialogPanelInset;
    const int bottomButtonY = SettingsBottomButtonY(height);
    if (cancel) {
        MoveWindow(
            cancel,
            panelRight - kDialogButtonInset - kSettingsBottomButtonWidth - kDialogButtonGap - kSettingsBottomButtonWidth,
            bottomButtonY,
            kSettingsBottomButtonWidth,
            kDialogButtonHeight,
            FALSE
        );
    }
    if (ok) {
        MoveWindow(ok, panelRight - kDialogButtonInset - kSettingsBottomButtonWidth, bottomButtonY, kSettingsBottomButtonWidth, kDialogButtonHeight, FALSE);
    }

    LayoutSettingsScrollableControls(state, width, height);
    SetControlsVisible(state->window, {
        IdAutoUpdate, IdUiLanguage
    }, state->settingsSection == SettingsSection::Additional);
    SetControlsVisible(state->window, {
        IdTranscriptionWhisper, IdTranscriptionVot, IdVotSubtitleLanguageEdit,
        IdSubtitleModeOff, IdSubtitleModeTrack, IdSubtitleModeBurn
    }, state->settingsSection == SettingsSection::Transcription);
    SetControlsVisible(
        state->window,
        {IdTranscriptionOpenTools},
        state->settingsSection == SettingsSection::Transcription && ShowTranscriptionToolsCard(state)
    );
    SetControlsVisible(state->window, {IdCheckUpdates}, state->settingsSection == SettingsSection::About);
}

void LayoutDialog(DialogState* state, int width, int height) {
    switch (state->type) {
    case DialogType::Info:
    case DialogType::Error:
    case DialogType::Confirmation:
    case DialogType::AffectedFiles:
    case DialogType::About:
        LayoutMessageDialog(state, width, height);
        break;
    case DialogType::AudioTracks:
        {
            const int panelRight = width - kDialogPanelInset;
            const int panelBottom = height - kDialogPanelInset;
            const int buttonY = panelBottom - kDialogButtonInset - kDialogButtonHeight;
            constexpr int cancelWidth = 114;
            constexpr int okWidth = 122;
            if (HWND ok = GetDlgItem(state->window, IdOk)) {
                MoveWindow(ok, panelRight - kDialogButtonInset - okWidth, buttonY, okWidth, kDialogButtonHeight, TRUE);
            }
            if (HWND cancel = GetDlgItem(state->window, IdCancel)) {
                MoveWindow(cancel, panelRight - kDialogButtonInset - okWidth - kDialogButtonGap - cancelWidth, buttonY, cancelWidth, kDialogButtonHeight, TRUE);
            }
        }
        break;
    case DialogType::Logs:
        LayoutLogsDialog(state, width, height);
        break;
    case DialogType::Ffmpeg:
    case DialogType::Whisper:
    case DialogType::Vot:
    case DialogType::Deno:
        LayoutFfmpegDialog(state, width, height);
        break;
    case DialogType::WhisperModel:
        LayoutWhisperModelDialog(state, width, height);
        break;
    case DialogType::VotCandidate:
        LayoutVotCandidateDialog(state, width, height);
        break;
    case DialogType::Progress:
        LayoutProgressDialog(state, width, height);
        break;
    case DialogType::Settings:
        LayoutSettingsDialog(state, width, height);
        break;
    }
}

void RelayoutDialog(DialogState* state) {
    if (!state || !state->window) {
        return;
    }
    RECT client = {};
    GetClientRect(state->window, &client);
    LayoutDialog(state, client.right, client.bottom);
}

void DrawDialogBackground(HDC dc, const RECT& client) {
    UiRenderer::DrawBackground(dc, client);

    RECT panel = {kDialogPanelInset, kDialogPanelInset, client.right - kDialogPanelInset, client.bottom - kDialogPanelInset};
    UiRenderer::DrawPanel(dc, panel);
}

void DrawRoundedPanel(HDC dc, const RECT& rect, Gdiplus::Color fill, Gdiplus::Color border, int radius);
HFONT CreateIconFont(int height);
void DrawIconGlyph(HDC dc, const RECT& box, wchar_t glyph, COLORREF color, HFONT iconFont);

constexpr int kMessageTextLeft = 80;

void DrawMessageIcon(const DialogState* state, HDC dc) {
    const bool error = state->type == DialogType::Error || state->tone == MessageTone::Error;
    const bool warning = !error && state->tone == MessageTone::Warning;
    const bool success = !error && state->tone == MessageTone::Success;
    const Gdiplus::Color fill = error ? Gdiplus::Color(255, 56, 37, 41) : warning ? Gdiplus::Color(255, 58, 46, 24)
        : success ? Gdiplus::Color(255, 31, 58, 42) : Gdiplus::Color(255, 31, 51, 80);
    const Gdiplus::Color border = error ? Gdiplus::Color(255, 122, 58, 66) : warning ? Gdiplus::Color(255, 120, 92, 40)
        : success ? Gdiplus::Color(255, 47, 102, 68) : Gdiplus::Color(255, 45, 74, 112);
    const COLORREF glyphColor = error ? RGB(255, 190, 198) : warning ? RGB(240, 200, 120)
        : success ? RGB(143, 217, 168) : RGB(140, 188, 240);
    const wchar_t glyph = state->iconGlyph ? state->iconGlyph
        : error || warning ? L'\xE7BA' : success ? L'\xE930' : L'\xE946';  // Warning : Completed : Info

    const RECT box = {24, 26, 66, 68};
    DrawRoundedPanel(dc, box, fill, border, 10);
    HFONT iconFont = CreateIconFont(-20);
    DrawIconGlyph(dc, box, glyph, glyphColor, iconFont);
    DeleteObject(iconFont);
}

constexpr int kVersionCardsTop = 92;
constexpr int kVersionCardHeight = 64;

void DrawVersionCard(HDC dc, const RECT& card, const std::wstring& label, const std::wstring& version, COLORREF versionColor, bool highlight) {
    DrawRoundedPanel(dc, card, Gdiplus::Color(255, 25, 25, 28),
        highlight ? Gdiplus::Color(255, 45, 74, 112) : Gdiplus::Color(255, 44, 44, 49), 8);
    HFONT labelFont = CreateUiFont(-12, FW_NORMAL);
    HFONT versionFont = CreateUiFont(-22, FW_SEMIBOLD);
    DrawTextBlock(dc, label, {card.left + 14, card.top + 8, card.right - 14, card.top + 26}, RGB(124, 124, 132), labelFont,
        DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    DrawTextBlock(dc, version, {card.left + 14, card.top + 26, card.right - 14, card.bottom - 6}, versionColor, versionFont,
        DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    DeleteObject(labelFont);
    DeleteObject(versionFont);
}

void DrawVersionCards(const DialogState* state, HDC dc, const RECT& client) {
    const int top = kVersionCardsTop;
    const int bottom = top + kVersionCardHeight;
    if (state->newVersion.empty()) {
        DrawVersionCard(dc, {24, top, client.right - 24, bottom}, L"dialog.version", state->currentVersion, kTextColor, false);
        return;
    }
    const int middle = client.right / 2;
    DrawVersionCard(dc, {24, top, middle - 18, bottom}, L"dialog.version_current", state->currentVersion, kMutedTextColor, false);
    DrawVersionCard(dc, {middle + 18, top, client.right - 24, bottom}, L"dialog.version_new", state->newVersion, RGB(140, 188, 240), true);
    HFONT iconFont = CreateIconFont(-14);
    DrawIconGlyph(dc, {middle - 18, top, middle + 18, bottom}, L'\xE72A', RGB(124, 124, 132), iconFont);  // Forward
    DeleteObject(iconFont);
}

int VersionDialogClientHeight() {
    return kVersionCardsTop + kVersionCardHeight + 22 + kDialogButtonHeight + kDialogButtonInset + kDialogPanelInset;
}

void DrawMessageDialog(DialogState* state, HDC dc, const RECT& client) {
    DrawDialogBackground(dc, client);

    HFONT titleFont = CreateUiFont(-18, FW_SEMIBOLD);
    HFONT textFont = CreateUiFont(-15, FW_NORMAL);

    DrawMessageIcon(state, dc);
    RECT titleRect = {kMessageTextLeft, 24, client.right - 24, 50};
    DrawTextBlock(dc, state->title, titleRect, kTextColor, titleFont, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    const std::wstring subtitle = !state->subtitle.empty()
        ? state->subtitle
        : state->type == DialogType::Error
        ? L"dialog.error_the_text_can_be_copied_for_diagnostics"
        : (state->type == DialogType::Confirmation
            ? L"dialog.application_update_is_available"
            : L"dialog.application_information");
    RECT subtitleRect = {kMessageTextLeft, 50, client.right - 24, 72};
    DrawTextBlock(dc, subtitle, subtitleRect, kMutedTextColor, textFont, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    if (state->inputResult) {
        UiRenderer::DrawInputFrame(dc, MessageInputFrameRect(client.right, client.bottom), kCookieInputColor);
    }
    if (!state->currentVersion.empty()) {
        DrawVersionCards(state, dc, client);
    }

    DeleteObject(titleFont);
    DeleteObject(textFont);
}

constexpr int kAffectedDialogWidth = 640;
constexpr int kAffectedPadding = 28;
constexpr int kAffectedTextLeft = 84;
constexpr int kAffectedRowHeight = 56;
constexpr int kAffectedRowGap = 8;

HFONT CreateIconFont(int height) {
    LOGFONTW font = {};
    font.lfHeight = height;
    wcscpy_s(font.lfFaceName, L"Segoe MDL2 Assets");
    return CreateFontIndirectW(&font);
}

int AffectedRowsTop(HDC dc, const DialogState* state, int clientWidth) {
    HFONT textFont = CreateUiFont(-14, FW_NORMAL);
    HFONT oldFont = reinterpret_cast<HFONT>(SelectObject(dc, textFont));
    RECT description = {0, 0, clientWidth - kAffectedTextLeft - kAffectedPadding, 0};
    DrawTextW(dc, Localization::UiText(state->affectedPrompt.description).c_str(), -1, &description,
        DT_WORDBREAK | DT_CALCRECT | DT_NOPREFIX);
    SelectObject(dc, oldFont);
    DeleteObject(textFont);
    return std::max(kAffectedPadding + 44, kAffectedPadding + 32 + static_cast<int>(description.bottom)) + 18;
}

int AffectedDialogClientHeight(HDC dc, const DialogState* state) {
    const int rows = static_cast<int>(state->affectedFiles.size());
    return AffectedRowsTop(dc, state, kAffectedDialogWidth) + rows * (kAffectedRowHeight + kAffectedRowGap) - kAffectedRowGap +
        22 + kDialogButtonHeight + kDialogButtonInset + kDialogPanelInset;
}

void DrawIconGlyph(HDC dc, const RECT& box, wchar_t glyph, COLORREF color, HFONT iconFont) {
    const wchar_t text[2] = {glyph, 0};
    RECT rect = box;
    HFONT oldFont = reinterpret_cast<HFONT>(SelectObject(dc, iconFont));
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color);
    DrawTextW(dc, text, 1, &rect, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(dc, oldFont);
}

wchar_t AffectedFileGlyph(const std::filesystem::path& path, const std::filesystem::path& changedMedia) {
    std::wstring extension = path.extension().wstring();
    std::transform(extension.begin(), extension.end(), extension.begin(), ::towlower);
    if (path == changedMedia) {
        return L'\xE714';  // Video
    }
    return extension == L".mp3" ? L'\xE8D6' : L'\xE8A5';  // Audio : Page
}

void DrawAffectedFilesDialog(DialogState* state, HDC dc, const RECT& client) {
    DrawDialogBackground(dc, client);

    HFONT titleFont = CreateUiFont(-19, FW_SEMIBOLD);
    HFONT textFont = CreateUiFont(-14, FW_NORMAL);
    HFONT nameFont = CreateUiFont(-14, FW_SEMIBOLD);
    HFONT smallFont = CreateUiFont(-12, FW_NORMAL);
    HFONT headerIconFont = CreateIconFont(-20);
    HFONT rowIconFont = CreateIconFont(-17);

    const COLORREF infoText = RGB(140, 188, 240);
    const Gdiplus::Color infoFill(255, 31, 51, 80);
    const Gdiplus::Color infoBorder(255, 45, 74, 112);
    const AffectedFilesPrompt& prompt = state->affectedPrompt;

    const RECT headerIcon = {kAffectedPadding, kAffectedPadding, kAffectedPadding + 42, kAffectedPadding + 42};
    DrawRoundedPanel(dc, headerIcon, infoFill, infoBorder, 10);
    DrawIconGlyph(dc, headerIcon, prompt.translation ? L'\xE8C1' : L'\xE7F0', infoText, headerIconFont);  // Characters : ClosedCaption

    DrawTextBlock(dc, prompt.title, {kAffectedTextLeft, kAffectedPadding - 2, client.right - kAffectedPadding, kAffectedPadding + 26},
        kTextColor, titleFont, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    DrawTextBlock(dc, prompt.description, {kAffectedTextLeft, kAffectedPadding + 32, client.right - kAffectedPadding, client.bottom},
        kMutedTextColor, textFont, DT_LEFT | DT_WORDBREAK);

    int top = AffectedRowsTop(dc, state, client.right);
    std::filesystem::path previousFolder;
    for (const std::filesystem::path& file : state->affectedFiles) {
        const RECT row = {kAffectedPadding, top, client.right - kAffectedPadding, top + kAffectedRowHeight};
        DrawRoundedPanel(dc, row, Gdiplus::Color(255, 35, 35, 39), Gdiplus::Color(255, 46, 46, 51), 10);

        const RECT icon = {row.left + 11, row.top + 11, row.left + 45, row.top + 45};
        DrawRoundedPanel(dc, icon, Gdiplus::Color(255, 44, 44, 50), Gdiplus::Color(255, 44, 44, 50), 8);
        DrawIconGlyph(dc, icon, AffectedFileGlyph(file, prompt.changedMedia), RGB(201, 201, 207), rowIconFont);

        const bool changed = file == prompt.changedMedia;
        const std::wstring tag = Localization::UiText(changed ? L"dialog.file_will_change" : L"dialog.file_will_be_replaced");
        RECT tagSize = {0, 0, 0, 0};
        HFONT oldFont = reinterpret_cast<HFONT>(SelectObject(dc, smallFont));
        DrawTextW(dc, tag.c_str(), -1, &tagSize, DT_SINGLELINE | DT_CALCRECT | DT_NOPREFIX);
        SelectObject(dc, oldFont);
        const RECT tagRect = {row.right - 12 - tagSize.right - 22, row.top + 16, row.right - 12, row.top + 40};
        DrawRoundedPanel(
            dc,
            tagRect,
            changed ? infoFill : Gdiplus::Color(255, 56, 37, 41),
            changed ? infoBorder : Gdiplus::Color(255, 122, 58, 66),
            12
        );
        DrawTextBlock(dc, tag, tagRect, changed ? infoText : RGB(255, 190, 198), smallFont,
            DT_CENTER | DT_VCENTER | DT_SINGLELINE);

        const int textRight = tagRect.left - 14;
        DrawTextBlock(dc, file.filename().wstring(), {row.left + 58, row.top + 9, textRight, row.top + 29},
            kTextColor, nameFont, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        const std::filesystem::path folder = file.parent_path();
        DrawTextBlock(dc, folder == previousFolder ? L"dialog.same_folder" : folder.wstring(),
            {row.left + 58, row.top + 29, textRight, row.top + 47},
            RGB(142, 142, 149), smallFont, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_PATH_ELLIPSIS);
        previousFolder = folder;
        top += kAffectedRowHeight + kAffectedRowGap;
    }

    DeleteObject(titleFont);
    DeleteObject(textFont);
    DeleteObject(nameFont);
    DeleteObject(smallFont);
    DeleteObject(headerIconFont);
    DeleteObject(rowIconFont);
}

constexpr int kAudioTracksPadding = 28;
constexpr int kAudioTracksCardTop = 86;
constexpr int kAudioTracksRowHeight = 36;
constexpr int kAudioTracksRowStride = 38;
constexpr int kAudioTracksMaxListHeight = 250;
constexpr int kAudioTracksScrollbarWidth = 14;

int AudioTracksContentHeight(const DialogState* state) {
    if (!state || state->audioTracksSpec.items.empty()) {
        return 0;
    }
    return static_cast<int>(state->audioTracksSpec.items.size()) * kAudioTracksRowStride - 2;
}

int AudioTracksVisibleListHeight(const DialogState* state) {
    return std::min(AudioTracksContentHeight(state), kAudioTracksMaxListHeight);
}

int AudioTracksDialogClientHeight(const DialogState* state) {
    const bool hasAllRow = state && !state->audioTracksSpec.radioMode;
    const int listTopOffset = hasAllRow ? 56 : 8;
    const int cardBottom = kAudioTracksCardTop + listTopOffset + AudioTracksVisibleListHeight(state) + 8;
    return cardBottom + 18 + kDialogButtonHeight + kDialogButtonInset + kDialogPanelInset;
}

RECT AudioTracksCardRect(const DialogState* state, int width) {
    const bool hasAllRow = state && !state->audioTracksSpec.radioMode;
    const int listTopOffset = hasAllRow ? 56 : 8;
    const int cardBottom = kAudioTracksCardTop + listTopOffset + AudioTracksVisibleListHeight(state) + 8;
    return {kAudioTracksPadding, kAudioTracksCardTop, width - kAudioTracksPadding, cardBottom};
}

RECT AudioTracksAllRowRect(const DialogState* state, int width) {
    if (!state || state->audioTracksSpec.radioMode) {
        return {};
    }
    const RECT card = AudioTracksCardRect(state, width);
    return {card.left + 8, card.top + 8, card.right - 8, card.top + 8 + kAudioTracksRowHeight};
}

RECT AudioTracksListViewportRect(const DialogState* state, int width) {
    const RECT card = AudioTracksCardRect(state, width);
    const bool hasAllRow = state && !state->audioTracksSpec.radioMode;
    const int top = card.top + (hasAllRow ? 56 : 8);
    const bool hasScrollbar = AudioTracksContentHeight(state) > kAudioTracksMaxListHeight;
    return {card.left + 8, top, card.right - 8 - (hasScrollbar ? kAudioTracksScrollbarWidth : 0), card.bottom - 8};
}

int AudioTracksMaxScroll(const DialogState* state) {
    return std::max(0, AudioTracksContentHeight(state) - AudioTracksVisibleListHeight(state));
}

RECT AudioTracksScrollbarRect(const DialogState* state, int width) {
    const RECT card = AudioTracksCardRect(state, width);
    const RECT viewport = AudioTracksListViewportRect(state, width);
    return {viewport.right + 2, viewport.top, card.right - 4, viewport.bottom};
}

RECT AudioTracksScrollbarThumb(const DialogState* state, int width) {
    const RECT scrollbar = AudioTracksScrollbarRect(state, width);
    const int contentHeight = AudioTracksContentHeight(state);
    RECT thumb = GetScrollbarThumb(scrollbar, contentHeight, state ? state->audioTracksScrollY : 0);
    const int trackTop = scrollbar.top + 2;
    const int trackBottom = scrollbar.bottom - 2;
    const int thumbHeight = thumb.bottom - thumb.top;
    const int maxScroll = AudioTracksMaxScroll(state);
    const int travel = std::max(0, trackBottom - trackTop - thumbHeight);
    thumb.top = trackTop + ((state ? state->audioTracksScrollY : 0) * travel) / std::max(1, maxScroll);
    thumb.bottom = thumb.top + thumbHeight;
    thumb.left = scrollbar.left + 3;
    thumb.right = scrollbar.left + 9;
    return thumb;
}

size_t CountSelectedAudioTracks(const DialogState* state) {
    if (!state) {
        return 0;
    }
    size_t count = 0;
    for (const AudioTrackPickerItem& item : state->audioTracksSpec.items) {
        if (item.checked) {
            ++count;
        }
    }
    return count;
}

void UpdateAudioTracksOkEnabled(DialogState* state) {
    if (!state || !state->window) {
        return;
    }
    SetDarkButtonEnabled(state->window, IdOk, CountSelectedAudioTracks(state) > 0);
}

int HitTestAudioTracksRow(const DialogState* state, int width, POINT pt) {
    if (!state) {
        return -2;
    }
    if (!state->audioTracksSpec.radioMode) {
        const RECT allRow = AudioTracksAllRowRect(state, width);
        if (PtInRect(&allRow, pt)) {
            return -1;
        }
    }
    const RECT viewport = AudioTracksListViewportRect(state, width);
    if (!PtInRect(&viewport, pt)) {
        return -2;
    }
    const int relY = pt.y - viewport.top + state->audioTracksScrollY;
    if (relY < 0) {
        return -2;
    }
    const int index = relY / kAudioTracksRowStride;
    const int offsetInRow = relY % kAudioTracksRowStride;
    if (index >= 0 && index < static_cast<int>(state->audioTracksSpec.items.size()) &&
        offsetInRow < kAudioTracksRowHeight) {
        return index;
    }
    return -2;
}

void DrawAudioTrackCheckbox(HDC dc, const RECT& box, bool checked) {
    const Gdiplus::Color accent(255, 232, 72, 85);
    DrawRoundedPanel(
        dc,
        box,
        checked ? accent : Gdiplus::Color(255, 28, 28, 31),
        checked ? accent : Gdiplus::Color(255, 92, 92, 100),
        5
    );
    if (!checked) {
        return;
    }
    Gdiplus::Graphics graphics(dc);
    graphics.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
    Gdiplus::Pen pen(Gdiplus::Color(255, 255, 255, 255), 2.0f);
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapRound);
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    const Gdiplus::PointF points[3] = {
        {static_cast<Gdiplus::REAL>(box.left + 4), static_cast<Gdiplus::REAL>(box.top + 9)},
        {static_cast<Gdiplus::REAL>(box.left + 7.5f), static_cast<Gdiplus::REAL>(box.top + 12.5f)},
        {static_cast<Gdiplus::REAL>(box.left + 14), static_cast<Gdiplus::REAL>(box.top + 5.5f)}
    };
    graphics.DrawLines(&pen, points, 3);
}

void DrawAudioTrackRadio(HDC dc, const RECT& box, bool checked) {
    Gdiplus::Graphics graphics(dc);
    graphics.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
    const Gdiplus::RectF outer(
        static_cast<Gdiplus::REAL>(box.left) + 0.5f,
        static_cast<Gdiplus::REAL>(box.top) + 0.5f,
        static_cast<Gdiplus::REAL>(box.right - box.left) - 1.0f,
        static_cast<Gdiplus::REAL>(box.bottom - box.top) - 1.0f
    );
    Gdiplus::SolidBrush fill(Gdiplus::Color(255, 28, 28, 31));
    Gdiplus::Pen border(
        checked ? Gdiplus::Color(255, 232, 72, 85) : Gdiplus::Color(255, 92, 92, 100),
        1.5f
    );
    graphics.FillEllipse(&fill, outer);
    graphics.DrawEllipse(&border, outer);
    if (checked) {
        Gdiplus::SolidBrush dot(Gdiplus::Color(255, 232, 72, 85));
        graphics.FillEllipse(
            &dot,
            static_cast<Gdiplus::REAL>(box.left + 5),
            static_cast<Gdiplus::REAL>(box.top + 5),
            8.0f,
            8.0f
        );
    }
}

void DrawAudioTracksDialog(DialogState* state, HDC dc, const RECT& client) {
    DrawDialogBackground(dc, client);

    HFONT titleFont = CreateUiFont(-18, FW_SEMIBOLD);
    HFONT textFont = CreateUiFont(-14, FW_NORMAL);
    HFONT mediumFont = CreateUiFont(-14, FW_SEMIBOLD);
    HFONT smallFont = CreateUiFont(-12, FW_NORMAL);
    HFONT headerIconFont = CreateIconFont(-20);

    const COLORREF infoText = RGB(140, 188, 240);
    const Gdiplus::Color infoFill(255, 31, 51, 80);
    const Gdiplus::Color infoBorder(255, 45, 74, 112);

    const RECT headerIcon = {kAudioTracksPadding, kAudioTracksPadding, kAudioTracksPadding + 42, kAudioTracksPadding + 42};
    DrawRoundedPanel(dc, headerIcon, infoFill, infoBorder, 10);
    DrawIconGlyph(dc, headerIcon, L'\xE8D6', infoText, headerIconFont);

    const int textLeft = kAudioTracksPadding + 56;
    DrawTextBlock(
        dc,
        state->audioTracksSpec.headerTitle,
        {textLeft, kAudioTracksPadding - 2, client.right - kAudioTracksPadding, kAudioTracksPadding + 24},
        kTextColor,
        titleFont,
        DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS
    );
    DrawTextBlock(
        dc,
        state->audioTracksSpec.subtitle,
        {textLeft, kAudioTracksPadding + 25, client.right - kAudioTracksPadding, kAudioTracksPadding + 45},
        kMutedTextColor,
        smallFont,
        DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS
    );

    const RECT card = AudioTracksCardRect(state, client.right);
    DrawRoundedPanel(dc, card, Gdiplus::Color(255, 35, 35, 38), Gdiplus::Color(255, 48, 48, 52), 8);

    const size_t totalCount = state->audioTracksSpec.items.size();
    const size_t selectedCount = CountSelectedAudioTracks(state);

    if (!state->audioTracksSpec.radioMode) {
        const RECT allRow = AudioTracksAllRowRect(state, client.right);
        if (state->audioTracksHoverRow == -1) {
            DrawRoundedPanel(dc, allRow, Gdiplus::Color(255, 44, 44, 50), Gdiplus::Color(255, 44, 44, 50), 7);
        }
        const RECT allBox = {allRow.left + 12, allRow.top + 9, allRow.left + 30, allRow.top + 27};
        DrawAudioTrackCheckbox(dc, allBox, totalCount > 0 && selectedCount == totalCount);
        DrawTextBlock(
            dc,
            L"dialog.audio_tracks_all",
            {allRow.left + 42, allRow.top, allRow.right - 90, allRow.bottom},
            kTextColor,
            mediumFont,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE
        );
        const std::wstring countSummary =
            std::to_wstring(selectedCount) + Localization::UiText(L"dialog.audio_tracks_count_of") + std::to_wstring(totalCount);
        DrawTextBlock(
            dc,
            countSummary,
            {allRow.right - 90, allRow.top, allRow.right - 12, allRow.bottom},
            kMutedTextColor,
            smallFont,
            DT_RIGHT | DT_VCENTER | DT_SINGLELINE
        );

        Gdiplus::Graphics graphics(dc);
        Gdiplus::Pen dividerPen(Gdiplus::Color(255, 52, 52, 58), 1.0f);
        const int dividerY = card.top + 50;
        graphics.DrawLine(&dividerPen, card.left + 16, dividerY, card.right - 16, dividerY);
    }

    const RECT viewport = AudioTracksListViewportRect(state, client.right);
    const int clipState = SaveDC(dc);
    IntersectClipRect(dc, viewport.left, viewport.top, viewport.right, viewport.bottom);

    for (size_t i = 0; i < totalCount; ++i) {
        const int rowTop = viewport.top - state->audioTracksScrollY + static_cast<int>(i) * kAudioTracksRowStride;
        const RECT row = {viewport.left, rowTop, viewport.right, rowTop + kAudioTracksRowHeight};
        if (row.bottom < viewport.top || row.top > viewport.bottom) {
            continue;
        }
        const AudioTrackPickerItem& item = state->audioTracksSpec.items[i];
        if (state->audioTracksHoverRow == static_cast<int>(i)) {
            DrawRoundedPanel(dc, row, Gdiplus::Color(255, 44, 44, 50), Gdiplus::Color(255, 44, 44, 50), 7);
        }
        const RECT box = {row.left + 12, row.top + 9, row.left + 30, row.top + 27};
        if (state->audioTracksSpec.radioMode) {
            DrawAudioTrackRadio(dc, box, item.checked);
        } else {
            DrawAudioTrackCheckbox(dc, box, item.checked);
        }

        int textRight = row.right - 12;
        if (!item.countBadge.empty()) {
            const int badgeTextWidth = TextWidth(dc, item.countBadge, smallFont);
            const RECT pill = {
                row.right - 10 - badgeTextWidth - 18,
                row.top + 7,
                row.right - 10,
                row.top + 29
            };
            DrawRoundedPanel(dc, pill, Gdiplus::Color(255, 44, 44, 50), Gdiplus::Color(255, 58, 58, 64), 10);
            DrawTextBlock(dc, item.countBadge, pill, kMutedTextColor, smallFont, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            textRight = pill.left - 10;
        }

        const int labelLeft = row.left + 42;
        if (item.tag.empty()) {
            DrawTextBlock(
                dc,
                item.label,
                {labelLeft, row.top, textRight, row.bottom},
                kTextColor,
                textFont,
                DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS
            );
        } else {
            const int labelWidth = TextWidth(dc, item.label, textFont);
            const int labelEnd = std::min(textRight, labelLeft + labelWidth);
            DrawTextBlock(
                dc,
                item.label,
                {labelLeft, row.top, labelEnd, row.bottom},
                kTextColor,
                textFont,
                DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS
            );
            if (labelEnd + 4 < textRight) {
                DrawTextBlock(
                    dc,
                    L" — " + item.tag,
                    {labelEnd, row.top, textRight, row.bottom},
                    kMutedTextColor,
                    textFont,
                    DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS
                );
            }
        }
    }

    RestoreDC(dc, clipState);

    if (AudioTracksMaxScroll(state) > 0) {
        const RECT scrollbar = AudioTracksScrollbarRect(state, client.right);
        const RECT thumb = AudioTracksScrollbarThumb(state, client.right);
        Gdiplus::Graphics graphics(dc);
        graphics.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
        Gdiplus::SolidBrush trackBrush(Gdiplus::Color(255, 28, 28, 31));
        Gdiplus::SolidBrush thumbBrush(Gdiplus::Color(255, 76, 76, 82));
        graphics.FillRectangle(
            &trackBrush,
            static_cast<INT>(scrollbar.left + 3),
            static_cast<INT>(scrollbar.top + 2),
            6,
            static_cast<INT>(scrollbar.bottom - scrollbar.top - 4)
        );
        graphics.FillRectangle(
            &thumbBrush,
            static_cast<INT>(thumb.left),
            static_cast<INT>(thumb.top),
            static_cast<INT>(thumb.right - thumb.left),
            static_cast<INT>(thumb.bottom - thumb.top)
        );
    }

    if (!state->audioTracksSpec.footerNote.empty()) {
        const int buttonY = client.bottom - kDialogPanelInset - kDialogButtonInset - kDialogButtonHeight;
        const int buttonsLeft = client.right - kDialogPanelInset - kDialogButtonInset - 122 - kDialogButtonGap - 114 - 12;
        DrawTextBlock(
            dc,
            state->audioTracksSpec.footerNote,
            {kAudioTracksPadding, buttonY, buttonsLeft, buttonY + kDialogButtonHeight},
            kMutedTextColor,
            smallFont,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS
        );
    }

    DeleteObject(titleFont);
    DeleteObject(textFont);
    DeleteObject(mediumFont);
    DeleteObject(smallFont);
    DeleteObject(headerIconFont);
}

void DrawUtilityStatusLine(
    HDC dc,
    const std::wstring& label,
    const std::filesystem::path& path,
    int left,
    int top,
    int right,
    HFONT textFont
);
void DrawUtilityStatusWrapped(
    HDC dc,
    const std::wstring& label,
    const std::filesystem::path& path,
    const RECT& rect,
    HFONT textFont
);
void DrawRoundedPanel(HDC dc, const RECT& rect, Gdiplus::Color fill, Gdiplus::Color border, int radius);
void DrawToolStatusPill(HDC dc, const RECT& rect, const std::wstring& text, bool ok, HFONT smallFont);

int ToolDialogClientHeight(DialogType type) {
    return kToolCardTop + (type == DialogType::Whisper ? kWhisperCardHeight : kToolCardHeight) + 22 +
        kDialogButtonHeight + kDialogButtonInset + kDialogPanelInset;
}

enum class PillTone { Ok, Bad, Neutral };

// Draws a pill as wide as its text; returns its right edge.
int DrawFittedPill(HDC dc, int left, int top, int maxRight, const std::wstring& text, PillTone tone, HFONT font) {
    const RECT rect = {left, top, std::min(maxRight, left + TextWidth(dc, text, font) + 24), top + 24};
    if (tone == PillTone::Neutral) {
        DrawRoundedPanel(dc, rect, Gdiplus::Color(255, 38, 38, 43), Gdiplus::Color(255, 56, 56, 62), 8);
        DrawTextBlock(dc, text, rect, kMutedTextColor, font, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    } else {
        DrawToolStatusPill(dc, rect, text, tone == PillTone::Ok, font);
    }
    return rect.right;
}

// What to do when a tool is missing; a found path is a selectable field placed by the layout.
void DrawToolPathLine(HDC dc, int left, int top, int right, const std::filesystem::path& path,
    const std::wstring& missingHint, HFONT textFont) {
    if (path.empty()) {
        DrawTextBlock(dc, missingHint, {left, top, right, top + 20}, kMutedTextColor, textFont,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }
}

void DrawFfmpegDialog(DialogState* state, HDC dc, const RECT& client) {
    DrawDialogBackground(dc, client);

    HFONT titleFont = CreateUiFont(-18, FW_SEMIBOLD);
    HFONT textFont = CreateUiFont(-15, FW_NORMAL);
    HFONT labelFont = CreateUiFont(-14, FW_SEMIBOLD);
    HFONT smallFont = CreateUiFont(-13, FW_NORMAL);

    DrawMessageIcon(state, dc);
    DrawTextBlock(dc, state->title, {kMessageTextLeft, 24, client.right - 24, 50}, kTextColor, titleFont,
        DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    DrawTextBlock(dc, state->subtitle, {kMessageTextLeft, 50, client.right - 24, 72}, kMutedTextColor, textFont,
        DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    const bool whisper = state->type == DialogType::Whisper;
    const RECT card = {24, kToolCardTop, client.right - 24, kToolCardTop + (whisper ? kWhisperCardHeight : kToolCardHeight)};
    DrawRoundedPanel(dc, card, Gdiplus::Color(255, 25, 25, 28), Gdiplus::Color(255, 44, 44, 49), 8);  // fill = kToolCardFill
    const int left = card.left + 16;
    const int right = card.right - 16;
    if (!whisper) {
        const int x = DrawFittedPill(dc, left, card.top + 12, right, state->toolReady ? L"dialog.ready" : L"dialog.no",
            state->toolReady ? PillTone::Ok : PillTone::Bad, smallFont);
        if (!state->toolVersion.empty()) {
            DrawFittedPill(dc, x + 8, card.top + 12, right, state->toolVersion, PillTone::Neutral, smallFont);
        }
        DrawToolPathLine(dc, left, card.top + 42, right, state->toolPath, L"dialog.tool_not_found_hint", smallFont);
    } else {
        auto drawRow = [&](int top, const std::wstring& label, bool ready, const std::wstring& readyText,
            const std::wstring& extra, const std::filesystem::path& path, const std::wstring& missingHint) {
            const int labelRight = left + TextWidth(dc, label, labelFont) + 12;
            DrawTextBlock(dc, label, {left, top, labelRight, top + 24}, kTextColor, labelFont, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            const int x = DrawFittedPill(dc, labelRight, top, right, ready ? readyText : L"dialog.no",
                ready ? PillTone::Ok : PillTone::Bad, smallFont);
            if (!extra.empty()) {
                DrawFittedPill(dc, x + 8, top, right, extra, PillTone::Neutral, smallFont);
            }
            DrawToolPathLine(dc, left, top + 30, right, path, missingHint, smallFont);
        };
        drawRow(card.top + 12, L"whisper-cli.exe", state->toolReady, L"dialog.ready", state->whisperBackendText,
            state->toolPath, L"dialog.tool_not_found_hint");
        HPEN divider = CreatePen(PS_SOLID, 1, RGB(44, 44, 49));
        HGDIOBJ oldPen = SelectObject(dc, divider);
        MoveToEx(dc, left, card.top + 72, nullptr);
        LineTo(dc, right, card.top + 72);
        SelectObject(dc, oldPen);
        DeleteObject(divider);
        drawRow(card.top + 84, L"dialog.model_2", !state->whisperModelPath.empty(), L"dialog.model_ready", L"",
            state->whisperModelPath, L"dialog.not_found_you_can_download_the_recommended_model");
    }

    DeleteObject(titleFont);
    DeleteObject(textFont);
    DeleteObject(labelFont);
    DeleteObject(smallFont);
}

void DrawWhisperModelDialog(DialogState* state, HDC dc, const RECT& client) {
    DrawDialogBackground(dc, client);

    HFONT titleFont = CreateUiFont(-18, FW_SEMIBOLD);
    HFONT textFont = CreateUiFont(-14, FW_NORMAL);
    HFONT smallFont = CreateUiFont(-12, FW_NORMAL);

    DrawTextBlock(dc, L"dialog.whisper_model", {24, 24, client.right - 24, 54}, kTextColor, titleFont, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    DrawTextBlock(
        dc,
        L"dialog.choose_the_recognition_model_larger_models_are_more_accu",
        {24, 54, client.right - 24, 82},
        kMutedTextColor,
        textFont,
        DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS
    );

    if (!state->whisperModels.empty()) {
        const int selected = std::clamp(
            state->selectedWhisperModelIndex,
            0,
            static_cast<int>(state->whisperModels.size()) - 1
        );
        const WhisperModelInfo& model = state->whisperModels[static_cast<size_t>(selected)];
        std::wstring selectedText = L"dialog.selected" + model.name + L" · " + model.tags;
        DrawTextBlock(
            dc,
            selectedText,
            {24, 84, client.right - 24, 108},
            kTextColor,
            smallFont,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS
        );
    }

    DeleteObject(titleFont);
    DeleteObject(textFont);
    DeleteObject(smallFont);
}

void DrawVotCandidateDialog(DialogState* state, HDC dc, const RECT& client) {
    DrawDialogBackground(dc, client);

    HFONT titleFont = CreateUiFont(-18, FW_SEMIBOLD);
    HFONT textFont = CreateUiFont(-14, FW_NORMAL);
    HFONT smallFont = CreateUiFont(-12, FW_NORMAL);

    DrawTextBlock(dc, L"dialog.choose_vot_helper", {24, 24, client.right - 24, 54}, kTextColor, titleFont, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    DrawTextBlock(
        dc,
        L"dialog.several_vot_helper_exe_files_were_found_in_the_selected",
        {24, 54, client.right - 24, 82},
        kMutedTextColor,
        textFont,
        DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS
    );

    if (!state->votExecutableCandidates.empty()) {
        const int selected = std::clamp(
            state->selectedVotExecutableIndex,
            0,
            static_cast<int>(state->votExecutableCandidates.size()) - 1
        );
        const std::wstring selectedText = L"dialog.selected" + state->votExecutableCandidates[static_cast<size_t>(selected)].wstring();
        DrawTextBlock(
            dc,
            selectedText,
            {24, 84, client.right - 24, 108},
            kTextColor,
            smallFont,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS
        );
    }

    DeleteObject(titleFont);
    DeleteObject(textFont);
    DeleteObject(smallFont);
}

void DrawProgressDialog(DialogState* state, HDC dc, const RECT& client) {
    DrawDialogBackground(dc, client);

    HFONT titleFont = CreateUiFont(-18, FW_SEMIBOLD);
    HFONT textFont = CreateUiFont(-15, FW_NORMAL);
    HFONT smallFont = CreateUiFont(-13, FW_NORMAL);
    HFONT percentFont = CreateUiFont(-22, FW_SEMIBOLD);

    DrawMessageIcon(state, dc);
    if (IsLoginProgress(state->progressMode)) {
        // The login steps are in the scroll text below.
        DrawTextBlock(dc, state->title, {kMessageTextLeft, 24, client.right - 24, 68}, kTextColor, titleFont,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    } else {
        DrawTextBlock(dc, state->title, {kMessageTextLeft, 24, client.right - 24, 50}, kTextColor, titleFont,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        // After a failure the subtitle says what failed and the scroll text holds the error.
        DrawTextBlock(dc, state->subtitle.empty() ? state->message : state->subtitle,
            {kMessageTextLeft, 50, client.right - 24, 72}, kMutedTextColor, textFont,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }

    if (!IsLoginProgress(state->progressMode) && !(state->progressDone && !state->progressSuccess)) {
        const RECT card = {24, kProgressCardTop, client.right - 24, kProgressCardTop + kProgressCardHeight};
        DrawRoundedPanel(dc, card, Gdiplus::Color(255, 25, 25, 28), Gdiplus::Color(255, 44, 44, 49), 8);
        const int percent = state->progressSuccess
            ? 100
            : CalculateProgressPercent(state->progressDownloaded, state->progressTotal);
        DrawTextBlock(dc, FormatProgressBytes(state->progressDownloaded, state->progressTotal),
            {card.left + 16, card.top + 8, card.right - 100, card.top + 34}, kMutedTextColor, smallFont,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        DrawTextBlock(dc, std::to_wstring(percent) + L"%", {card.right - 100, card.top + 6, card.right - 16, card.top + 36},
            kTextColor, percentFont, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        UiRenderer::DrawProgressBar(dc, {card.left + 16, card.top + 42, card.right - 16, card.top + 52}, percent);
    }

    DeleteObject(titleFont);
    DeleteObject(textFont);
    DeleteObject(smallFont);
    DeleteObject(percentFont);
}

void DrawLogsDialog(DialogState* state, HDC dc, const RECT& client) {
    DrawDialogBackground(dc, client);

    HFONT titleFont = CreateUiFont(-18, FW_SEMIBOLD);
    HFONT textFont = CreateUiFont(-14, FW_NORMAL);

    DrawMessageIcon(state, dc);
    RECT titleRect = {kMessageTextLeft, 24, client.right - 24 - kLogFilterWidth, 50};
    DrawTextBlock(dc, L"app.logs", titleRect, kTextColor, titleFont, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    RECT subtitleRect = {kMessageTextLeft, 50, client.right - 24 - kLogFilterWidth, 72};
    DrawTextBlock(
        dc,
        L"dialog.select_the_needed_lines_or_copy_the_whole_current_log",
        subtitleRect,
        kMutedTextColor,
        textFont,
        DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS
    );

    DeleteObject(titleFont);
    DeleteObject(textFont);
}

void DrawRoundedPanel(HDC dc, const RECT& rect, Gdiplus::Color fill, Gdiplus::Color border, int radius) {
    Gdiplus::Graphics graphics(dc);
    graphics.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
    Gdiplus::GraphicsPath path;
    AddRoundedRect(path, rect, radius);
    Gdiplus::SolidBrush fillBrush(fill);
    Gdiplus::Pen borderPen(border, 1.0f);
    graphics.FillPath(&fillBrush, &path);
    graphics.DrawPath(&borderPen, &path);
}

void DrawSettingsCard(
    HDC dc,
    const RECT& rect,
    const std::wstring& title,
    const std::wstring& subtitle,
    HFONT labelFont,
    HFONT textFont,
    int rightReserve = 18,
    bool wrapSubtitle = false
) {
    DrawRoundedPanel(dc, rect, Gdiplus::Color(255, 35, 35, 38), Gdiplus::Color(255, 48, 48, 52), 8);
    RECT titleRect = {rect.left + kSettingsCardPadding, rect.top + 14, rect.right - rightReserve, rect.top + 38};
    DrawTextBlock(dc, title, titleRect, kTextColor, labelFont, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    RECT subtitleRect = {
        rect.left + kSettingsCardPadding,
        rect.top + 40,
        rect.right - rightReserve,
        wrapSubtitle ? rect.bottom - 12 : rect.top + 64
    };
    DrawTextBlock(
        dc,
        subtitle,
        subtitleRect,
        kMutedTextColor,
        textFont,
        wrapSubtitle ? DT_LEFT | DT_WORDBREAK | DT_END_ELLIPSIS : DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS
    );
}

void DrawToolStatusPill(HDC dc, const RECT& rect, const std::wstring& text, bool ok, HFONT smallFont) {
    DrawRoundedPanel(
        dc,
        rect,
        ok ? Gdiplus::Color(255, 28, 53, 39) : Gdiplus::Color(255, 56, 37, 41),
        ok ? Gdiplus::Color(255, 70, 124, 91) : Gdiplus::Color(255, 122, 58, 66),
        8
    );
    DrawTextBlock(
        dc,
        text,
        rect,
        ok ? RGB(171, 230, 193) : RGB(255, 190, 198),
        smallFont,
        DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS
    );
}

void DrawUtilityStatusPath(
    HDC dc,
    const std::wstring& label,
    const std::filesystem::path& path,
    int left,
    int top,
    int right,
    HFONT textFont
) {
    RECT labelRect = {left, top, right, top + 20};
    DrawTextBlock(dc, label, labelRect, kMutedTextColor, textFont, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    RECT pathRect = {left, top + 22, right, top + 44};
    const std::wstring text = path.empty() ? L"-" : path.wstring();
    DrawTextBlock(dc, text, pathRect, kMutedTextColor, textFont, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
}

void DrawUtilityStatusLine(
    HDC dc,
    const std::wstring& label,
    const std::filesystem::path& path,
    int left,
    int top,
    int right,
    HFONT textFont
) {
    const std::wstring text = label + L" " + (path.empty() ? L"-" : path.wstring());
    DrawTextBlock(
        dc,
        text,
        {left, top, right, top + 20},
        kMutedTextColor,
        textFont,
        DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS
    );
}

std::wstring WrapPathText(std::wstring text, size_t maxLine = 76) {
    size_t lineStart = 0;
    size_t lastSeparator = std::wstring::npos;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == L'\\' || text[i] == L'/') {
            lastSeparator = i;
        }
        if (i - lineStart < maxLine) {
            continue;
        }
        const size_t breakAt = lastSeparator != std::wstring::npos && lastSeparator >= lineStart
            ? lastSeparator + 1
            : i;
        text.insert(text.begin() + static_cast<std::ptrdiff_t>(breakAt), L'\n');
        lineStart = breakAt + 1;
        lastSeparator = std::wstring::npos;
        ++i;
    }
    return text;
}

void DrawUtilityStatusWrapped(
    HDC dc,
    const std::wstring& label,
    const std::filesystem::path& path,
    const RECT& rect,
    HFONT textFont
) {
    const std::wstring text = label + L" " + (path.empty() ? L"-" : WrapPathText(path.wstring()));
    DrawTextBlock(dc, text, rect, kMutedTextColor, textFont, DT_LEFT | DT_WORDBREAK | DT_END_ELLIPSIS);
}

void DrawSettingsDialog(DialogState* state, HDC dc, const RECT& client) {
    DrawDialogBackground(dc, client);

    HFONT titleFont = CreateUiFont(-22, FW_SEMIBOLD);
    HFONT labelFont = CreateUiFont(-15, FW_SEMIBOLD);
    HFONT textFont = CreateUiFont(-14, FW_NORMAL);
    HFONT smallFont = CreateUiFont(-12, FW_NORMAL);

    const RECT sidebar = SettingsSidebarRect(state, client.right, client.bottom);
    const RECT content = SettingsContentRect(state, client.right, client.bottom);
    const bool collapsed = IsSettingsSidebarCollapsed(state, client.right);
    DrawRoundedPanel(dc, sidebar, Gdiplus::Color(255, 25, 25, 28), Gdiplus::Color(255, 48, 48, 52), 8);
    if (!collapsed) {
        DrawTextBlock(
            dc,
            L"app.settings",
            {sidebar.left + 16, sidebar.top + 18, sidebar.right - 54, sidebar.top + 52},
            kTextColor,
            labelFont,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE
        );
    }

    std::wstring sectionTitle;
    std::wstring sectionSubtitle;
    switch (state->settingsSection) {
    case SettingsSection::Transcription:
        sectionTitle = L"dialog.transcription";
        sectionSubtitle = L"dialog.engine_subtitles_and_vot_subtitle_translation";
        break;
    case SettingsSection::Translation:
        sectionTitle = L"dialog.translation";
        sectionSubtitle = L"dialog.voice_over_target_language_and_ffmpeg_integration";
        break;
    case SettingsSection::Additional:
        sectionTitle = L"dialog.additional";
        sectionSubtitle = L"dialog.application_language_and_updates";
        break;
    case SettingsSection::Tools:
        sectionTitle = L"dialog.tools";
        sectionSubtitle = L"dialog.yt_dlp_ffmpeg_whisper_cpp_and_voice_over_translation_sta";
        break;
    case SettingsSection::About:
        sectionTitle = L"dialog.about";
        sectionSubtitle = L"dialog.application_version_and_updates";
        break;
    case SettingsSection::Downloads:
    default:
        sectionTitle = L"dialog.downloads";
        sectionSubtitle = L"dialog.quality_container_and_new_task_behavior";
        break;
    }
    DrawTextBlock(dc, sectionTitle, {content.left, content.top + 2, content.right, content.top + 36}, kTextColor, titleFont, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    DrawTextBlock(dc, sectionSubtitle, {content.left, content.top + 36, content.right, content.top + 64}, kMutedTextColor, textFont, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    const bool scrollableSection = IsSettingsSectionScrollable(state->settingsSection);
    const int cardsClipState = scrollableSection ? SaveDC(dc) : 0;
    if (scrollableSection) {
        const RECT viewport = SettingsCardsViewportRect(state, client.right, client.bottom);
        IntersectClipRect(dc, viewport.left, viewport.top, viewport.right, viewport.bottom);
    }

    const bool ffmpegReady = IsFfmpegReady(state);
    if (state->settingsSection == SettingsSection::Downloads) {
        DrawSettingsCard(dc, SettingsStackCardRect(state, client.right, client.bottom, 0, kSettingsChoiceCardHeight), L"dialog.quality", L"dialog.default_quality_for_new_downloads", labelFont, textFont);
        DrawSettingsCard(dc, SettingsStackCardRect(state, client.right, client.bottom, 1, kSettingsChoiceCardHeight), L"dialog.container", L"dialog.final_file_container_without_changing_naming", labelFont, textFont);
        DrawSettingsCard(dc, SettingsSponsorBlockCardRect(state, client.right, client.bottom), L"dialog.sponsorblock", L"dialog.sponsorblock_segments_to_remove", labelFont, textFont);
        const RECT behaviorCard = SettingsDownloadsParallelCardRect(state, client.right, client.bottom);
        DrawSettingsCard(dc, behaviorCard, L"dialog.parallelism", L"dialog.how_many_tasks_can_download_at_the_same_time", labelFont, textFont);
        DrawTextBlock(
            dc,
            L"dialog.parallel_downloads",
            {
                behaviorCard.left + kSettingsCardPadding,
                behaviorCard.top + kSettingsCardControlTop,
                behaviorCard.right - 180,
                behaviorCard.top + kSettingsCardControlTop + 34
            },
            kTextColor,
            textFont,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS
        );
        DrawTextBlock(dc, std::to_wstring(state->workingConfig.maxParallelDownloads), SettingsParallelValueRect(state, client.right, client.bottom), kTextColor, labelFont, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        DrawSettingsCard(
            dc,
            SettingsCookiesCardRect(state, client.right, client.bottom),
            L"dialog.cookies",
            L"dialog.cookies_description",
            labelFont,
            textFont
        );
        if (state->workingConfig.cookieSource == L"file") {
            UiRenderer::DrawInputFrame(
                dc,
                SettingsCookiePathFrameRect(state, client.right, client.bottom),
                kCookieInputColor
            );
        }
    } else if (state->settingsSection == SettingsSection::Additional) {
        const RECT languageCard = SettingsStackCardRect(state, client.right, client.bottom, 0, kSettingsChoiceCardHeight);
        DrawSettingsCard(dc, languageCard, L"dialog.application_language", L"dialog.interface_language_applies_after_restart", labelFont, textFont);
        if (state->config && state->workingConfig.uiLanguage != state->config->uiLanguage) {
            DrawTextBlock(
                dc,
                L"dialog.language_will_apply_after_restart",
                {
                    languageCard.left + kSettingsCardPadding,
                    languageCard.top + kSettingsCardControlTop,
                    languageCard.right - kSettingsCardPadding - 280,
                    languageCard.top + kSettingsCardControlTop + 34
                },
                kMutedTextColor,
                textFont,
                DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS
            );
        }
        DrawSettingsCard(
            dc,
            SettingsCardBelow(languageCard, kSettingsChoiceCardHeight),
            L"dialog.update_checks",
            L"dialog.automatically_check_for_new_versions_on_startup",
            labelFont,
            textFont
        );
    } else if (state->settingsSection == SettingsSection::Transcription) {
        DrawSettingsCard(dc, SettingsTranscriptionEngineCardRect(state, client.right, client.bottom), L"dialog.engine", L"dialog.whisper_cpp_or_vot_helper_exe_for_txt_srt_creation", labelFont, textFont);
        DrawSettingsCard(
            dc,
            SettingsTranscriptionSubtitleCardRect(state, client.right, client.bottom),
            L"dialog.subtitles",
            ffmpegReady ? L"dialog.ffmpeg_modes_are_available" : L"dialog.ffmpeg_modes_are_visible_but_require_ffmpeg",
            labelFont,
            textFont
        );
        DrawSettingsCard(
            dc,
            SettingsTranscriptionLanguageCardRect(state, client.right, client.bottom),
            L"dialog.vot_subtitle_translation",
            L"dialog.used_only_with_the_vot_engine",
            labelFont,
            textFont
        );
        if (ShowTranscriptionToolsCard(state)) {
            DrawSettingsCard(
                dc,
                SettingsTranscriptionToolsCardRect(state, client.right, client.bottom),
                L"dialog.tools",
                MissingToolsText(state, true),
                labelFont,
                textFont,
                220,
                true
            );
        }
    } else if (state->settingsSection == SettingsSection::Translation) {
        DrawSettingsCard(
            dc,
            SettingsTranslationWorkflowCardRect(state, client.right, client.bottom),
            L"dialog.language_and_integration",
            ffmpegReady ? L"dialog.mp3_is_always_created_ffmpeg_can_embed_or_mix_the_voice" : L"dialog.mp3_is_always_created_video_modes_require_ffmpeg",
            labelFont,
            textFont
        );
        const RECT translationCard = SettingsTranslationWorkflowCardRect(state, client.right, client.bottom);
        DrawTextBlock(
            dc,
            std::to_wstring(std::clamp(state->workingConfig.voiceOverOriginalVolumePercent, 0, 100)) + L"%",
            {translationCard.left + kSettingsCardPadding + 54, translationCard.top + 108, translationCard.left + kSettingsCardPadding + 110, translationCard.top + 142},
            kTextColor,
            labelFont,
            DT_CENTER | DT_VCENTER | DT_SINGLELINE
        );
        DrawTextBlock(
            dc,
            L"dialog.original_volume_while_mixing",
            {translationCard.left + kSettingsCardPadding + 180, translationCard.top + 108, translationCard.right - kSettingsCardPadding, translationCard.top + 142},
            kMutedTextColor,
            textFont,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS
        );
        DrawSettingsCard(
            dc,
            SettingsTranslationYoutubeAudioCardRect(state, client.right, client.bottom),
            L"dialog.youtube_audio_tracks",
            L"dialog.youtube_audio_tracks_description",
            labelFont,
            textFont
        );
        DrawSettingsCard(
            dc,
            SettingsTranslationLivelyCardRect(state, client.right, client.bottom),
            L"dialog.lively_voices",
            IsYandexSignedIn(state) ? L"dialog.lively_voices_signed_in" : L"dialog.lively_voices_description",
            labelFont,
            textFont
        );
        if (ShowTranslationToolsCard(state)) {
            DrawSettingsCard(
                dc,
                SettingsTranslationToolsCardRect(state, client.right, client.bottom),
                L"dialog.tools",
                MissingToolsText(state, false),
                labelFont,
                textFont,
                220,
                true
            );
        }
    } else if (state->settingsSection == SettingsSection::Tools) {
        const ToolInstallStatus ytDlpStatus = state->paths ? YtDlpManager(*state->paths).Status() : ToolInstallStatus{};
        RECT toolCard = SettingsToolCardRect(state, client.right, client.bottom, 0);
        DrawSettingsCard(dc, toolCard, L"yt-dlp", ytDlpStatus.installed ? L"dialog.main_downloader_found" : L"dialog.main_downloader_not_found", labelFont, textFont, 280);
        DrawToolStatusPill(dc, {toolCard.left + 18, toolCard.top + 68, toolCard.left + 112, toolCard.top + 92}, ytDlpStatus.installed ? L"dialog.ready" : L"dialog.no", ytDlpStatus.installed, smallFont);
        DrawToolStatusPill(dc, {toolCard.left + 122, toolCard.top + 68, toolCard.left + 246, toolCard.top + 92}, ytDlpStatus.version.empty() ? L"dialog.version" : ytDlpStatus.version, ytDlpStatus.installed, smallFont);
        if (state->ytDlpDetailsExpanded) {
            DrawUtilityStatusLine(dc, L"dialog.path", ytDlpStatus.executable, toolCard.left + 18, toolCard.top + 98, toolCard.right - 18, textFont);
        }

        const FfmpegStatus ffmpegStatus = state->paths
            ? FfmpegManager::Resolve(*state->paths, state->workingConfig)
            : FfmpegManager::ResolveUserPath(state->workingConfig.ffmpegPath);
        toolCard = SettingsToolCardRect(state, client.right, client.bottom, 1);
        DrawSettingsCard(dc, toolCard, L"FFmpeg", ffmpegStatus.available ? L"dialog.ready_for_containers_subtitles_and_audio_tracks" : L"dialog.not_found_or_path_unavailable", labelFont, textFont, 280);
        DrawToolStatusPill(dc, {toolCard.left + 18, toolCard.top + 68, toolCard.left + 112, toolCard.top + 92}, ffmpegStatus.available ? L"dialog.ready" : L"dialog.no", ffmpegStatus.available, smallFont);
        DrawToolStatusPill(dc, {toolCard.left + 122, toolCard.top + 68, toolCard.left + 246, toolCard.top + 92}, ffmpegStatus.version.empty() ? L"dialog.version" : ffmpegStatus.version, ffmpegStatus.available, smallFont);
        if (state->ffmpegDetailsExpanded) {
            DrawUtilityStatusLine(dc, ffmpegStatus.available ? L"dialog.path" : L"dialog.status", ffmpegStatus.ffmpegExe, toolCard.left + 18, toolCard.top + 98, toolCard.right - 18, textFont);
        }

        const ToolInstallStatus whisperStatus = state->paths ? WhisperManager::Resolve(*state->paths, state->workingConfig) : ToolInstallStatus{};
        std::filesystem::path modelPath = state->workingConfig.whisperModelPath;
        if (modelPath.empty() && state->paths) {
            modelPath = state->paths->localWhisperModelPath();
        }
        std::error_code modelEc;
        const bool modelReady = !modelPath.empty() && std::filesystem::is_regular_file(modelPath, modelEc);
        toolCard = SettingsToolCardRect(state, client.right, client.bottom, 2);
        DrawSettingsCard(dc, toolCard, L"Whisper.cpp", whisperStatus.installed ? L"dialog.whisper_cli_exe_found" : L"dialog.required_for_local_transcription", labelFont, textFont, 280);
        DrawToolStatusPill(dc, {toolCard.left + 18, toolCard.top + 68, toolCard.left + 112, toolCard.top + 92}, whisperStatus.installed ? L"dialog.ready" : L"dialog.no", whisperStatus.installed, smallFont);
        DrawToolStatusPill(dc, {toolCard.left + 122, toolCard.top + 68, toolCard.left + 246, toolCard.top + 92}, whisperStatus.version.empty() ? L"dialog.version" : whisperStatus.version, whisperStatus.installed, smallFont);
        DrawToolStatusPill(dc, {toolCard.left + 256, toolCard.top + 68, toolCard.left + 366, toolCard.top + 92}, modelReady ? L"dialog.model_2" : L"dialog.no_model", modelReady, smallFont);
        const bool cudaAvailable = IsWhisperCudaCandidateAvailable();
        DrawToolStatusPill(
            dc,
            {toolCard.left + 376, toolCard.top + 68, toolCard.left + 486, toolCard.top + 92},
            WhisperStatusPillText(state->workingConfig, whisperStatus, cudaAvailable),
            state->workingConfig.whisperBackend != WhisperBackend::Cuda ||
                (cudaAvailable && whisperStatus.whisperBackend == WhisperBackend::Cuda),
            smallFont
        );
        if (state->whisperDetailsExpanded) {
            DrawUtilityStatusWrapped(
                dc,
                L"whisper-cli.exe:",
                whisperStatus.executable,
                {toolCard.left + 18, toolCard.top + 98, toolCard.right - 18, toolCard.top + 150},
                textFont
            );
            DrawUtilityStatusWrapped(
                dc,
                L"dialog.model_3",
                modelReady ? modelPath : std::filesystem::path{},
                {toolCard.left + 18, toolCard.top + 154, toolCard.right - 18, toolCard.top + 206},
                textFont
            );
        }

        const VotExeStatus votStatus = state->paths
            ? VotExeManager::Resolve(*state->paths, state->workingConfig)
            : VotExeManager::ResolveUserPath(state->workingConfig.votExePath);
        toolCard = SettingsToolCardRect(state, client.right, client.bottom, 3);
        DrawSettingsCard(dc, toolCard, L"Voice Over Translation", votStatus.available ? L"dialog.vot_helper_exe_found" : (votStatus.message.empty() ? L"dialog.vot_helper_exe_not_found" : votStatus.message), labelFont, textFont, 280);
        DrawToolStatusPill(dc, {toolCard.left + 18, toolCard.top + 68, toolCard.left + 112, toolCard.top + 92}, votStatus.available ? L"dialog.ready" : L"dialog.no", votStatus.available, smallFont);
        DrawToolStatusPill(dc, {toolCard.left + 122, toolCard.top + 68, toolCard.left + 246, toolCard.top + 92}, votStatus.version.empty() ? L"dialog.version" : votStatus.version, votStatus.available, smallFont);
        if (state->votDetailsExpanded) {
            DrawUtilityStatusLine(dc, L"vot-helper.exe:", votStatus.executable, toolCard.left + 18, toolCard.top + 98, toolCard.right - 18, textFont);
        }

        const ToolInstallStatus denoStatus = state->paths ? DenoManager(*state->paths).Resolve(state->workingConfig) : ToolInstallStatus{};
        toolCard = SettingsToolCardRect(state, client.right, client.bottom, 4);
        DrawSettingsCard(dc, toolCard, L"Deno", denoStatus.installed ? L"dialog.deno_found" : L"dialog.deno_not_found", labelFont, textFont, 280);
        DrawToolStatusPill(dc, {toolCard.left + 18, toolCard.top + 68, toolCard.left + 112, toolCard.top + 92}, denoStatus.installed ? L"dialog.ready" : L"dialog.no", denoStatus.installed, smallFont);
        DrawToolStatusPill(dc, {toolCard.left + 122, toolCard.top + 68, toolCard.left + 246, toolCard.top + 92}, denoStatus.version.empty() ? L"dialog.version" : denoStatus.version, denoStatus.installed, smallFont);
        if (state->denoDetailsExpanded) {
            DrawUtilityStatusLine(dc, L"dialog.path", denoStatus.executable, toolCard.left + 18, toolCard.top + 98, toolCard.right - 18, textFont);
        }
    } else {
        const RECT aboutCard = SettingsStackCardRect(state, client.right, client.bottom, 0, kSettingsAboutCardHeight);
        DrawSettingsCard(dc, aboutCard, L"YouTube Downloader", L"dialog.portable_win32_downloader_with_yt_dlp_ffmpeg_whisper_cpp", labelFont, textFont);
        DrawTextBlock(
            dc,
            L"dialog.version_2" YTD_APP_VERSION_WIDE,
            {aboutCard.left + kSettingsCardPadding, aboutCard.top + 78, aboutCard.right - kSettingsCardPadding, aboutCard.top + 104},
            kTextColor,
            textFont,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE
        );
    }

    if (scrollableSection) {
        RestoreDC(dc, cardsClipState);
        if (SettingsMaxScroll(state, client.right, client.bottom) > 0) {
            const RECT scrollbar = SettingsScrollbarRect(state, client.right, client.bottom);
            const RECT thumb = SettingsScrollbarThumb(state, client.right, client.bottom);
            Gdiplus::Graphics graphics(dc);
            graphics.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
            Gdiplus::SolidBrush trackBrush(Gdiplus::Color(255, 39, 39, 43));
            Gdiplus::SolidBrush thumbBrush(Gdiplus::Color(255, 86, 86, 92));
            graphics.FillRectangle(
                &trackBrush,
                static_cast<INT>(scrollbar.right - 14),
                static_cast<INT>(scrollbar.top + 8),
                6,
                static_cast<INT>(scrollbar.bottom - scrollbar.top - 16)
            );
            graphics.FillRectangle(
                &thumbBrush,
                static_cast<INT>(thumb.left),
                static_cast<INT>(thumb.top),
                static_cast<INT>(thumb.right - thumb.left),
                static_cast<INT>(thumb.bottom - thumb.top)
            );
        }
    }

    DeleteObject(titleFont);
    DeleteObject(labelFont);
    DeleteObject(textFont);
    DeleteObject(smallFont);
}

void CreateMessageControls(DialogState* state) {
    if (state->type != DialogType::AffectedFiles && state->currentVersion.empty()) {
        state->scrollText = CreateScrollText(state->window, state->instance, state->message, state->type == DialogType::Error);
    }
    if (state->type == DialogType::Confirmation || state->type == DialogType::AffectedFiles) {
        const std::wstring cancelText = state->cancelButtonText.empty() ? L"dialog.later" : state->cancelButtonText;
        const std::wstring primaryText = state->primaryButtonText.empty() ? L"dialog.install" : state->primaryButtonText;
        HWND laterButton = CreateDarkButton(state->window, state->instance, cancelText.c_str(), IdCancel, false, false);
        HWND primaryButton = CreateDarkButton(state->window, state->instance, primaryText.c_str(), IdOk, true, false);
        AddDialogTooltip(state, laterButton, L"dialog.closes_the_window_without_continuing");
        AddDialogTooltip(state, primaryButton, L"dialog.runs_the_main_action_in_this_window");
        if (state->inputResult) {
            SetFocus(CreateSettingsEdit(state, IdTextInput, *state->inputResult));
        }
        return;
    }
    if (state->type == DialogType::About) {
        HWND updateButton = CreateDarkButton(state->window, state->instance, L"dialog.check_for_update", IdCheckUpdates, false, false);
        AddDialogTooltip(state, updateButton, L"dialog.checks_for_a_new_application_version");
    }
    if (state->currentVersion.empty()) {
        HWND copyButton = CreateDarkButton(state->window, state->instance, L"dialog.copy", IdCopy, false, false);
        AddDialogTooltip(state, copyButton, L"dialog.copies_this_window_text_to_the_clipboard");
    }
    HWND okButton = CreateDarkButton(state->window, state->instance, L"OK", IdOk, true, false);
    AddDialogTooltip(state, okButton, L"dialog.closes_the_window");
}

void CreateLogsControls(DialogState* state) {
    state->logView = CreateLogView(state->window, state->instance, state->message);
    if (const auto* view = reinterpret_cast<LogViewState*>(GetWindowLongPtrW(state->logView, GWLP_USERDATA))) {
        const auto entries = std::ranges::count_if(view->allParts, [](const LogLineParts& part) { return !part.level.empty(); });
        const auto errors = std::ranges::count_if(view->allParts, [](const LogLineParts& part) { return part.level == L"ERROR"; });
        const std::wstring allText = L"dialog.log_filter_all · " + std::to_wstring(entries);
        const std::wstring errorsText = L"dialog.log_filter_errors · " + std::to_wstring(errors);
        HWND all = CreateDarkButton(state->window, state->instance, allText.c_str(), IdLogFilterAll, true, false);
        HWND onlyErrors = CreateDarkButton(state->window, state->instance, errorsText.c_str(), IdLogFilterErrors, false, false);
        AddDialogTooltip(state, all, L"dialog.shows_every_log_entry");
        AddDialogTooltip(state, onlyErrors, L"dialog.shows_only_errors");
    }
    HWND copyButton = CreateDarkButton(state->window, state->instance, L"dialog.copy_all", IdCopy, false, false);
    HWND okButton = CreateDarkButton(state->window, state->instance, L"app.close", IdOk, true, false);
    AddDialogTooltip(state, copyButton, L"dialog.copies_the_whole_current_log_to_the_clipboard");
    AddDialogTooltip(state, okButton, L"dialog.closes_the_log_window");
}

void ShowCopyMenu(HWND owner, HINSTANCE instance, POINT screenPoint,
    const std::vector<std::pair<std::wstring, std::wstring>>& entries);

// Right click on a tool path: copy the selected part or the whole path.
LRESULT CALLBACK ToolPathEditProc(HWND edit, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR) {
    if (message == WM_CONTEXTMENU) {
        POINT point = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        if (point.x == -1 && point.y == -1) {
            RECT rect = {};
            GetWindowRect(edit, &rect);
            point = {rect.left, rect.bottom};
        }
        const std::wstring path = GetChildText(GetParent(edit), GetDlgCtrlID(edit));
        DWORD start = 0;
        DWORD end = 0;
        SendMessageW(edit, EM_GETSEL, reinterpret_cast<WPARAM>(&start), reinterpret_cast<LPARAM>(&end));
        const std::wstring selected = end > start && end <= path.size() ? path.substr(start, end - start) : L"";
        ShowCopyMenu(GetParent(edit), reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(edit, GWLP_HINSTANCE)), point,
            {{L"dialog.copy_2", selected}, {L"dialog.copy_path", path}});
        return 0;
    }
    if (message == WM_NCDESTROY) {
        RemoveWindowSubclass(edit, ToolPathEditProc, 1);
    }
    return DefSubclassProc(edit, message, wParam, lParam);
}

// A borderless read-only field so the path can be selected and copied.
void CreateToolPathEdit(DialogState* state, int id, const std::filesystem::path& path) {
    if (path.empty()) {
        return;
    }
    HWND edit = CreateWindowExW(0, L"EDIT", path.c_str(),
        WS_CHILD | WS_VISIBLE | ES_READONLY | ES_AUTOHSCROLL | ES_NOHIDESEL,
        0, 0, 10, 10, state->window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), state->instance, nullptr);
    if (!edit) {
        return;
    }
    if (!state->editFont) {
        state->editFont = CreateUiFont(-13, FW_NORMAL);
    }
    SendMessageW(edit, WM_SETFONT, reinterpret_cast<WPARAM>(state->editFont), TRUE);
    SetWindowSubclass(edit, ToolPathEditProc, 1, 0);
}

void CreateFfmpegControls(DialogState* state) {
    CreateToolPathEdit(state, IdToolPath, state->toolPath);
    HWND installButton = CreateDarkButton(state->window, state->instance, L"dialog.install", IdInstall, true, false);
    HWND folderButton = CreateDarkButton(state->window, state->instance, L"dialog.choose_folder", IdChooseFolder, false, false);
    HWND skipButton = CreateDarkButton(state->window, state->instance, L"dialog.skip", IdSkip, false, false);
    AddDialogTooltip(state, installButton, L"dialog.downloads_and_configures_local_ffmpeg_for_merging_video");
    AddDialogTooltip(state, skipButton, L"dialog.closes_the_window_without_configuring_ffmpeg");
    if (folderButton) {
        AddDialogTooltip(state, folderButton, L"dialog.choose_the_folder_containing_ffmpeg_exe_or_the_parent_fo");
    }
}

void InvalidateProgressContent(HWND window) {
    auto* state = reinterpret_cast<DialogState*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (state && state->scrollText) {
        auto* text = reinterpret_cast<ScrollTextState*>(GetWindowLongPtrW(state->scrollText, GWLP_USERDATA));
        if (text && text->text != state->message) {
            text->text = state->message;
            text->scrollY = 0;
            InvalidateRect(state->scrollText, nullptr, FALSE);
        }
    }
    RECT client = {};
    GetClientRect(window, &client);
    RECT progressContent = {20, 20, client.right - 20, kProgressCardTop + kProgressCardHeight + 4};
    InvalidateRect(window, &progressContent, FALSE);
}

ProgressTaskKind ProgressKindFor(ProgressMode mode) {
    switch (mode) {
    case ProgressMode::CookieLogin:
        return ProgressTaskKind::CookieLogin;
    case ProgressMode::YandexLogin:
        return ProgressTaskKind::YandexLogin;
    case ProgressMode::AppUpdate:
        return ProgressTaskKind::AppUpdate;
    case ProgressMode::WhisperInstall:
        return ProgressTaskKind::WhisperInstall;
    case ProgressMode::WhisperModelDownload:
        return ProgressTaskKind::WhisperModelDownload;
    case ProgressMode::VotInstall:
        return ProgressTaskKind::VotInstall;
    case ProgressMode::DenoInstall:
        return ProgressTaskKind::DenoInstall;
    case ProgressMode::FfmpegInstall:
    default:
        return ProgressTaskKind::FfmpegInstall;
    }
}

ProgressReporter MakeProgressReporter(DialogState* state, HWND window) {
    return [state, window](std::uint64_t downloaded, std::uint64_t total, const std::wstring& statusText) {
        {
            std::lock_guard lock(state->progressMutex);
            state->pendingProgress = ProgressUpdate{downloaded, total, statusText};
        }
        PostMessageW(window, kProgressUpdateMessage, 0, 0);
    };
}

void SetProgressFailure(DialogState* state, const std::wstring& message) {
    std::lock_guard lock(state->progressMutex);
    state->progressError = ErrorDetails(message);
}

void PostProgressDone(HWND window, bool success) {
    PostMessageW(window, kProgressDoneMessage, success ? TRUE : FALSE, 0);
}

void StartProgressWorker(DialogState* state, ProgressTaskKind kind, ProgressWork work) {
    HWND window = state->window;
    state->worker = std::jthread([state, window, kind, work = std::move(work)](std::stop_token) {
        try {
            work(MakeProgressReporter(state, window));
            PostProgressDone(window, true);
        } catch (const std::exception& ex) {
            SetProgressFailure(state, LocalizedToolErrorText(ex.what()));
            PostProgressDone(window, false);
        } catch (...) {
            SetProgressFailure(state, ProgressTaskUnknownErrorMessage(kind));
            PostProgressDone(window, false);
        }
    });
}

void CreateWhisperControls(DialogState* state) {
    CreateToolPathEdit(state, IdToolPath, state->toolPath);
    CreateToolPathEdit(state, IdWhisperModelPath, state->whisperModelPath);
    HWND installButton = CreateDarkButton(state->window, state->instance, L"dialog.install", IdInstall, true, false);
    HWND modelButton = CreateDarkButton(state->window, state->instance, L"dialog.choose_model", IdWhisperDownloadModel, false, false);
    HWND folderButton = CreateDarkButton(state->window, state->instance, L"dialog.choose_folder", IdChooseFolder, false, false);
    HWND skipButton = CreateDarkButton(state->window, state->instance, L"app.close", IdSkip, false, false);
    AddDialogTooltip(state, installButton, L"dialog.downloads_and_configures_whisper_cpp_gpu_version_when_av");
    AddDialogTooltip(state, modelButton, L"dialog.opens_whisper_model_selection_download_the_selected_mode");
    AddDialogTooltip(state, folderButton, L"dialog.choose_the_folder_containing_whisper_cli_exe");
    AddDialogTooltip(state, skipButton, L"dialog.closes_the_window_without_changes");
}

void CreateVotControls(DialogState* state) {
    CreateToolPathEdit(state, IdToolPath, state->toolPath);
    HWND installButton = CreateDarkButton(state->window, state->instance, L"dialog.install", IdInstall, true, false);
    HWND folderButton = CreateDarkButton(state->window, state->instance, L"dialog.choose_folder", IdChooseFolder, false, false);
    HWND skipButton = CreateDarkButton(state->window, state->instance, L"app.close", IdSkip, false, false);
    AddDialogTooltip(state, installButton, L"dialog.downloads_and_configures_vot_helper_exe");
    AddDialogTooltip(state, folderButton, L"dialog.choose_the_folder_containing_vot_helper_exe");
    AddDialogTooltip(state, skipButton, L"dialog.closes_the_window_without_changes");
}

void CreateDenoControls(DialogState* state) {
    CreateToolPathEdit(state, IdToolPath, state->toolPath);
    const bool installed = state->paths && state->config && DenoManager(*state->paths).Resolve(*state->config).installed;
    HWND installButton = CreateDarkButton(state->window, state->instance,
        installed ? L"dialog.reinstall_deno" : L"dialog.install", IdInstall, true, false);
    HWND folderButton = CreateDarkButton(state->window, state->instance, L"dialog.choose_folder", IdChooseFolder, false, false);
    HWND skipButton = CreateDarkButton(state->window, state->instance, L"app.close", IdSkip, false, false);
    AddDialogTooltip(state, installButton, L"dialog.downloads_the_latest_deno_from_github");
    AddDialogTooltip(state, folderButton, L"dialog.choose_the_folder_containing_deno_exe");
    AddDialogTooltip(state, skipButton, L"dialog.closes_the_window_without_changes");
}

void CreateWhisperModelControls(DialogState* state) {
    if (!state) {
        return;
    }
    state->whisperModels = WhisperManager::ModelCatalog();
    const WhisperModelInfo* recommended = RecommendedWhisperModel(state->whisperModels);
    if (recommended) {
        const auto it = std::find_if(state->whisperModels.begin(), state->whisperModels.end(), [recommended](const WhisperModelInfo& model) {
            return model.id == recommended->id;
        });
        if (it != state->whisperModels.end()) {
            state->selectedWhisperModelIndex = static_cast<int>(std::distance(state->whisperModels.begin(), it));
        }
    }
    for (size_t i = 0; i < state->whisperModels.size(); ++i) {
        HWND button = CreateDarkButton(
            state->window,
            state->instance,
            WhisperModelButtonText(state->whisperModels[i]).c_str(),
            IdWhisperModelBase + static_cast<int>(i),
            static_cast<int>(i) == state->selectedWhisperModelIndex,
            false
        );
        AddDialogTooltip(state, button, state->whisperModels[i].description.c_str());
    }
    HWND downloadButton = CreateDarkButton(state->window, state->instance, L"dialog.download_selected", IdWhisperModelDownloadSelected, true, false);
    HWND folderButton = CreateDarkButton(state->window, state->instance, L"dialog.choose_folder_2", IdWhisperModelChooseFolder, false, false);
    HWND cancelButton = CreateDarkButton(state->window, state->instance, L"dialog.cancel", IdCancel, false, false);
    AddDialogTooltip(state, downloadButton, L"dialog.downloads_the_selected_whisper_model");
    AddDialogTooltip(state, folderButton, L"dialog.choose_the_folder_with_already_downloaded_whisper_models");
    AddDialogTooltip(state, cancelButton, L"dialog.closes_the_window_without_downloading");
}

void CreateVotCandidateControls(DialogState* state) {
    if (!state) {
        return;
    }
    for (size_t i = 0; i < state->votExecutableCandidates.size(); ++i) {
        HWND button = CreateDarkButton(
            state->window,
            state->instance,
            state->votExecutableCandidates[i].wstring().c_str(),
            IdVotCandidateBase + static_cast<int>(i),
            static_cast<int>(i) == state->selectedVotExecutableIndex,
            false
        );
        AddDialogTooltip(state, button, state->votExecutableCandidates[i].wstring());
    }
    HWND selectButton = CreateDarkButton(state->window, state->instance, L"dialog.select", IdVotCandidateSelect, true, false);
    HWND cancelButton = CreateDarkButton(state->window, state->instance, L"dialog.cancel", IdCancel, false, false);
    AddDialogTooltip(state, selectButton, L"dialog.use_the_selected_vot_helper_exe");
    AddDialogTooltip(state, cancelButton, L"dialog.closes_the_window_without_choosing");
}

void StartFfmpegInstallWorker(DialogState* state) {
    if (!state || !state->paths || !state->config || !state->cancelEvent) {
        return;
    }

    const AppPaths paths = *state->paths;
    AppConfig* config = state->config;
    HANDLE cancelEvent = state->cancelEvent;

    StartProgressWorker(state, ProgressTaskKind::FfmpegInstall, [paths, config, cancelEvent](const ProgressReporter& reportProgress) {
        const FfmpegStatus status = FfmpegManager::InstallEssentials(paths, reportProgress, cancelEvent);
        config->ffmpegPath = status.ffmpegExe;
        config->ffmpegVersion = status.version;
    });
}

void StartWhisperInstallWorker(DialogState* state) {
    if (!state || !state->paths || !state->config || !state->cancelEvent) {
        return;
    }

    HWND window = state->window;
    const AppPaths paths = *state->paths;
    AppConfig* config = state->config;
    HANDLE cancelEvent = state->cancelEvent;
    const WhisperBackend installBackend = SelectWhisperInstallBackend(
        config->whisperBackend,
        IsWhisperCudaCandidateAvailable()
    );

    state->worker = std::jthread([state, window, paths, config, cancelEvent, installBackend](std::stop_token) {
        try {
            const ToolInstallStatus status = WhisperManager::Install(
                paths,
                installBackend,
                MakeProgressReporter(state, window),
                cancelEvent
            );
            config->whisperPath = status.executable;
            config->whisperVersion = status.version;
            config->whisperBackend = status.whisperBackend;
            PostProgressDone(window, true);
        } catch (const std::exception& ex) {
            const std::string installError = ex.what();
            const ToolInstallStatus cpuStatus = WhisperManager::ResolveBackend(paths, WhisperBackend::Cpu);
            const std::filesystem::path modelPath = config->whisperModelPath.empty()
                ? paths.localWhisperModelPath()
                : config->whisperModelPath;
            const bool modelReady = IsRegularFile(modelPath);
            const bool cpuSelfTestPassed = cpuStatus.installed &&
                WhisperManager::SelfTestExecutable(cpuStatus.executable, cancelEvent);
            if (ShouldFallbackWhisperCudaInstallToCpu(
                    installBackend,
                    installError,
                    cpuStatus.installed,
                    cpuSelfTestPassed,
                    modelReady
                )) {
                config->whisperPath = cpuStatus.executable;
                config->whisperVersion = cpuStatus.version;
                config->whisperBackend = WhisperBackend::Cpu;
                {
                    std::lock_guard lock(state->progressMutex);
                    state->progressSuccessMessage =
                        L"dialog.cuda_whisper_is_installed_but_failed_the_launch_check_sw";
                }
                PostProgressDone(window, true);
                return;
            }
            SetProgressFailure(state, LocalizedToolErrorText(installError));
            PostProgressDone(window, false);
        } catch (...) {
            SetProgressFailure(state, ProgressTaskUnknownErrorMessage(ProgressTaskKind::WhisperInstall));
            PostProgressDone(window, false);
        }
    });
}

void StartWhisperModelDownloadWorker(DialogState* state) {
    if (!state || !state->paths || !state->config || !state->cancelEvent) {
        return;
    }

    const AppPaths paths = *state->paths;
    AppConfig* config = state->config;
    HANDLE cancelEvent = state->cancelEvent;
    const std::optional<WhisperModelInfo> selectedModel = state->progressWhisperModel;

    StartProgressWorker(state, ProgressTaskKind::WhisperModelDownload, [paths, config, cancelEvent, selectedModel](const ProgressReporter& reportProgress) {
        const std::vector<WhisperModelInfo> catalog = WhisperManager::ModelCatalog();
        const WhisperModelInfo* model = selectedModel ? &*selectedModel : RecommendedWhisperModel(catalog);
        if (!model || model->id.empty()) {
            throw std::runtime_error("whisper model catalog is empty");
        }
        config->whisperModelPath = WhisperManager::DownloadModel(paths, *model, reportProgress, cancelEvent);
    });
}

void StartVotInstallWorker(DialogState* state) {
    if (!state || !state->paths || !state->config || !state->cancelEvent) {
        return;
    }

    const AppPaths paths = *state->paths;
    AppConfig* config = state->config;
    HANDLE cancelEvent = state->cancelEvent;

    StartProgressWorker(state, ProgressTaskKind::VotInstall, [paths, config, cancelEvent](const ProgressReporter& reportProgress) {
        const VotExeStatus status = VotExeManager::Install(paths, reportProgress, cancelEvent);
        config->votExePath = status.executable;
        config->votExeVersion = status.version;
    });
}

void StartDenoInstallWorker(DialogState* state) {
    if (!state || !state->paths || !state->config || !state->cancelEvent) {
        return;
    }

    const AppPaths paths = *state->paths;
    AppConfig* config = state->config;
    HANDLE cancelEvent = state->cancelEvent;

    StartProgressWorker(state, ProgressTaskKind::DenoInstall, [paths, config, cancelEvent](const ProgressReporter& reportProgress) {
        const DenoManager deno(paths);
        reportProgress(0, 0, L"tools.downloading_deno");
        deno.Install(deno.CheckLatestRelease(cancelEvent), cancelEvent, reportProgress);
        // The fresh copy in tools/deno replaces a manually chosen deno.exe.
        config->denoPath.clear();
        config->denoVersion.clear();
    });
}

void StartAppUpdateWorker(DialogState* state) {
    if (!state || !state->paths || !state->cancelEvent) {
        return;
    }

    const AppPaths paths = *state->paths;
    const ReleaseAssetInfo release = state->release;
    HANDLE cancelEvent = state->cancelEvent;

    StartProgressWorker(state, ProgressTaskKind::AppUpdate, [paths, release, cancelEvent](const ProgressReporter& reportProgress) {
        const std::filesystem::path downloadedExe = AppUpdateService::DownloadUpdateExe(
            paths,
            release,
            [&reportProgress](std::uint64_t downloaded, std::uint64_t total) {
                reportProgress(downloaded, total, L"dialog.downloading_update");
            },
            cancelEvent
        );
        if (cancelEvent && WaitForSingleObject(cancelEvent, 0) == WAIT_OBJECT_0) {
            throw std::runtime_error("operation canceled");
        }
        AppUpdateService::StartDownloadedUpdate(paths, downloadedExe);
    });
}

bool ShowBrowserLoginProgress(DialogState* settings) {
    if (!settings->paths) {
        return false;
    }
    const auto browser = std::ranges::find_if(settings->cookieBrowsers, [settings](const auto& item) {
        return item.id == settings->workingConfig.cookiesBrowser;
    });
    if (browser == settings->cookieBrowsers.end() || !SupportsBrowserLogin(browser->id)) {
        return false;
    }
    auto* state = new DialogState{};
    state->type = DialogType::Progress;
    state->progressMode = ProgressMode::CookieLogin;
    state->instance = settings->instance;
    state->owner = settings->window;
    state->paths = settings->paths;
    state->loginBrowser = *browser;
    state->logger = settings->logger;
    state->title = L"dialog.cookies_connect";
    state->message = L"dialog.cookies_login_waiting";
    state->cancelEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    bool saved = false;
    state->savedResult = &saved;
    ShowModal(state, 560, 270);
    return saved;
}

bool ShowYandexLogin(DialogState* settings) {
    if (!settings->paths) {
        return false;
    }
    YandexAuthLink link;
    try {
        link = CreateYandexAuthLink();
    } catch (...) {
        ShowErrorDialog(settings->window, settings->instance, L"dialog.yandex_login", L"dialog.yandex_login_failed");
        return false;
    }
    ShellExecuteW(settings->window, L"open", link.url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);

    std::wstring input;
    std::wstring code;
    while (code.empty()) {
        auto* prompt = new DialogState{};
        prompt->type = DialogType::Confirmation;
        prompt->instance = settings->instance;
        prompt->owner = settings->window;
        prompt->title = L"dialog.yandex_login";
        prompt->subtitle = L"dialog.yandex_login_subtitle";
        prompt->iconGlyph = L'\xE8D7';  // Permissions (key)
        prompt->message = L"dialog.yandex_login_instructions";
        prompt->primaryButtonText = L"dialog.yandex_login_confirm";
        prompt->cancelButtonText = L"dialog.cancel";
        prompt->inputResult = &input;
        bool confirmed = false;
        prompt->savedResult = &confirmed;
        ShowModal(prompt, 600, 400);
        if (!confirmed) {
            return false;
        }
        code = ExtractYandexConfirmationCode(input);
        if (code.empty()) {
            ShowErrorDialog(settings->window, settings->instance, L"dialog.yandex_login", L"dialog.yandex_code_required");
        }
    }

    auto* state = new DialogState{};
    state->type = DialogType::Progress;
    state->progressMode = ProgressMode::YandexLogin;
    state->instance = settings->instance;
    state->owner = settings->window;
    state->paths = settings->paths;
    state->logger = settings->logger;
    state->yandexCode = code;
    state->yandexCodeVerifier = link.codeVerifier;
    state->title = L"dialog.yandex_login";
    state->message = L"dialog.yandex_login_saving";
    state->cancelEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    bool saved = false;
    state->savedResult = &saved;
    ShowModal(state, 560, 270);
    return saved;
}

void CreateProgressControls(DialogState* state) {
    state->scrollText = CreateScrollText(state->window, state->instance, state->message);
    state->iconGlyph = IsLoginProgress(state->progressMode) ? L'\xE8D7' : L'\xE896';  // Key : Download
    if (!IsLoginProgress(state->progressMode) && state->scrollText) {
        ShowWindow(state->scrollText, SW_HIDE);  // shown with the error after a failure
    }
    HWND cancelButton = CreateDarkButton(state->window, state->instance, L"dialog.cancel", IdCancel, false, false);
    AddDialogTooltip(state, cancelButton, L"dialog.cancels_the_current_operation");
    if (state->progressMode == ProgressMode::CookieLogin) {
        StartProgressWorker(state, ProgressTaskKind::CookieLogin,
            [paths = *state->paths, browser = state->loginBrowser, cancel = state->cancelEvent, logger = state->logger](const ProgressReporter& report) {
                ConnectBrowserCookies(paths, browser.id, browser.executable, cancel, logger,
                    [&report](const std::wstring& status) { report(0, 0, status); });
            });
    } else if (state->progressMode == ProgressMode::YandexLogin) {
        StartProgressWorker(state, ProgressTaskKind::YandexLogin,
            [paths = *state->paths, code = state->yandexCode, verifier = state->yandexCodeVerifier, cancel = state->cancelEvent](const ProgressReporter&) {
                ConnectYandexAccount(paths, code, verifier, cancel);
            });
    } else if (state->progressMode == ProgressMode::AppUpdate) {
        StartAppUpdateWorker(state);
    } else if (state->progressMode == ProgressMode::FfmpegInstall) {
        StartFfmpegInstallWorker(state);
    } else if (state->progressMode == ProgressMode::WhisperInstall) {
        StartWhisperInstallWorker(state);
    } else if (state->progressMode == ProgressMode::WhisperModelDownload) {
        StartWhisperModelDownloadWorker(state);
    } else if (state->progressMode == ProgressMode::VotInstall) {
        StartVotInstallWorker(state);
    } else if (state->progressMode == ProgressMode::DenoInstall) {
        StartDenoInstallWorker(state);
    }
}

void CreateSettingsControls(DialogState* state) {
    HWND collapseButton = CreateDarkButton(state->window, state->instance, L"<", IdSettingsToggleSidebar, false, false);
    HWND downloadsNav = CreateDarkButton(state->window, state->instance, L"dialog.downloads", IdSettingsNavDownloads, true, false);
    HWND transcriptionNav = CreateDarkButton(state->window, state->instance, L"dialog.transcription", IdSettingsNavTranscription, false, false);
    HWND translationNav = CreateDarkButton(state->window, state->instance, L"dialog.translation", IdSettingsNavTranslation, false, false);
    HWND additionalNav = CreateDarkButton(state->window, state->instance, L"dialog.additional", IdSettingsNavAdditional, false, false);
    HWND toolsNav = CreateDarkButton(state->window, state->instance, L"dialog.tools", IdSettingsNavTools, false, false);
    HWND aboutNav = CreateDarkButton(state->window, state->instance, L"dialog.about", IdSettingsNavAbout, false, false);

    const std::array<std::pair<int, const wchar_t*>, 6> qualityButtons = {{
        {101, L"app.audio"},
        {102, L"360p"},
        {103, L"480p"},
        {104, L"720p"},
        {105, L"1080p"},
        {106, L"dialog.max"}
    }};
    for (const auto& [id, text] : qualityButtons) {
        const bool selected =
            (id == 101 && state->workingConfig.quality == L"audio") ||
            (id == 102 && state->workingConfig.quality == L"360p") ||
            (id == 103 && state->workingConfig.quality == L"480p") ||
            (id == 104 && state->workingConfig.quality == L"720p") ||
            (id == 105 && state->workingConfig.quality == L"1080p") ||
            (id == 106 && state->workingConfig.quality == L"max");
        HWND button = CreateDarkButton(state->window, state->instance, text, id, selected);
        AddDialogTooltip(state, button, L"dialog.selects_the_quality_used_for_new_tasks");
    }

    const std::array<std::pair<int, const wchar_t*>, 4> containerButtons = {{
        {111, L"Auto"},
        {112, L"MP4"},
        {113, L"MKV"},
        {114, L"WEBM"}
    }};
    for (const auto& [id, text] : containerButtons) {
        const bool selected =
            (id == 111 && state->workingConfig.container == L"auto") ||
            (id == 112 && state->workingConfig.container == L"mp4") ||
            (id == 113 && state->workingConfig.container == L"mkv") ||
            (id == 114 && state->workingConfig.container == L"webm");
        HWND button = CreateDarkButton(state->window, state->instance, text, id, selected);
        AddDialogTooltip(state, button, L"dialog.selects_the_final_file_container_for_new_tasks");
    }

    HWND ffmpegButton = CreateDarkButton(state->window, state->instance, ToolSetupButtonText().c_str(), IdFfmpeg, false);
    HWND transcriptionWhisperButton = CreateDarkButton(state->window, state->instance, L"Whisper", IdTranscriptionWhisper, state->workingConfig.transcriptionEngine == TranscriptionEngine::Whisper);
    HWND transcriptionVotButton = CreateDarkButton(state->window, state->instance, L"VOT", IdTranscriptionVot, state->workingConfig.transcriptionEngine == TranscriptionEngine::Vot);
    MarkSegmentButtons({transcriptionWhisperButton, transcriptionVotButton});
    HWND votSubtitleLanguageEdit = CreateDarkButton(
        state->window,
        state->instance,
        SettingsLanguageButtonText(state->workingConfig.votSubtitleLanguage.empty() ? L"ru" : state->workingConfig.votSubtitleLanguage).c_str(),
        IdVotSubtitleLanguageEdit,
        false
    );
    HWND chooseWhisperButton = CreateDarkButton(state->window, state->instance, ToolSetupButtonText().c_str(), IdChooseWhisperFolder, false);
    HWND chooseVotButton = CreateDarkButton(state->window, state->instance, ToolSetupButtonText().c_str(), IdChooseVotFolder, false);
    HWND subtitleOffButton = CreateDarkButton(state->window, state->instance, L"dialog.off", IdSubtitleModeOff, state->workingConfig.subtitleFfmpegMode == SubtitleFfmpegMode::Off);
    HWND subtitleTrackButton = CreateDarkButton(state->window, state->instance, SubtitleFfmpegModeDisplayText(SubtitleFfmpegMode::SubtitleTrack).c_str(), IdSubtitleModeTrack, state->workingConfig.subtitleFfmpegMode == SubtitleFfmpegMode::SubtitleTrack);
    HWND subtitleBurnButton = CreateDarkButton(state->window, state->instance, SubtitleFfmpegModeDisplayText(SubtitleFfmpegMode::BurnIn).c_str(), IdSubtitleModeBurn, state->workingConfig.subtitleFfmpegMode == SubtitleFfmpegMode::BurnIn);
    MarkSegmentButtons({subtitleOffButton, subtitleTrackButton, subtitleBurnButton});
    HWND voiceLanguageEdit = CreateDarkButton(
        state->window,
        state->instance,
        SettingsLanguageButtonText(state->workingConfig.voiceOverLanguage.empty() ? L"ru" : state->workingConfig.voiceOverLanguage).c_str(),
        IdVoiceLanguageEdit,
        false
    );
    HWND voiceOffButton = CreateDarkButton(state->window, state->instance, L"dialog.off", IdVoiceModeOff, state->workingConfig.voiceOverFfmpegMode == VoiceOverFfmpegMode::Off);
    HWND voiceTrackButton = CreateDarkButton(state->window, state->instance, VoiceOverFfmpegModeDisplayText(VoiceOverFfmpegMode::AudioTrack).c_str(), IdVoiceModeTrack, state->workingConfig.voiceOverFfmpegMode == VoiceOverFfmpegMode::AudioTrack);
    HWND voiceMixButton = CreateDarkButton(state->window, state->instance, VoiceOverFfmpegModeDisplayText(VoiceOverFfmpegMode::Mix).c_str(), IdVoiceModeMix, state->workingConfig.voiceOverFfmpegMode == VoiceOverFfmpegMode::Mix);
    MarkSegmentButtons({voiceOffButton, voiceTrackButton, voiceMixButton});
    HWND youtubeAudioOriginalButton = CreateDarkButton(state->window, state->instance, L"dialog.youtube_audio_original", IdYoutubeAudioOriginal, state->workingConfig.youtubeAudioMode == YoutubeAudioMode::Original);
    HWND youtubeAudioDubButton = CreateDarkButton(state->window, state->instance, L"dialog.youtube_audio_dub", IdYoutubeAudioDub, state->workingConfig.youtubeAudioMode == YoutubeAudioMode::Dub);
    HWND youtubeAudioAskButton = CreateDarkButton(state->window, state->instance, L"dialog.youtube_audio_ask", IdYoutubeAudioAsk, state->workingConfig.youtubeAudioMode == YoutubeAudioMode::Ask);
    MarkSegmentButtons({youtubeAudioOriginalButton, youtubeAudioDubButton, youtubeAudioAskButton});
    HWND voiceVolumeMinusButton = CreateDarkButton(state->window, state->instance, L"-", IdVoiceVolumeMinus, false);
    HWND voiceVolumePlusButton = CreateDarkButton(state->window, state->instance, L"+", IdVoiceVolumePlus, false);
    HWND transcriptionToolsButton = CreateDarkButton(state->window, state->instance, L"dialog.open_tools", IdTranscriptionOpenTools, false);
    HWND translationToolsButton = CreateDarkButton(state->window, state->instance, L"dialog.open_tools", IdTranslationOpenTools, false);
    HWND ytDlpDetailsButton = CreateDarkButton(state->window, state->instance, L"dialog.details", IdYtDlpDetails, false);
    HWND ffmpegDetailsButton = CreateDarkButton(state->window, state->instance, L"dialog.details", IdFfmpegDetails, false);
    HWND whisperDetailsButton = CreateDarkButton(state->window, state->instance, L"dialog.details", IdWhisperDetails, false);
    HWND votDetailsButton = CreateDarkButton(state->window, state->instance, L"dialog.details", IdVotDetails, false);
    HWND denoDetailsButton = CreateDarkButton(state->window, state->instance, L"dialog.details", IdDenoDetails, false);
    HWND denoSetupButton = CreateDarkButton(state->window, state->instance, ToolSetupButtonText().c_str(), IdDenoSetup, false);
    HWND autoUpdateButton = CreateDarkButton(
        state->window,
        state->instance,
        state->workingConfig.autoUpdateApp ? L"dialog.auto_check_on" : L"dialog.auto_check_off",
        IdAutoUpdate,
        state->workingConfig.autoUpdateApp
    );
    HWND uiLanguageButton = CreateDarkButton(
        state->window,
        state->instance,
        InterfaceLanguageButtonText(state).c_str(),
        IdUiLanguage,
        false
    );
    HWND sponsorBlockButton = CreateDarkButton(
        state->window,
        state->instance,
        SponsorBlockModeButtonText(state->workingConfig.sponsorBlockMode).c_str(),
        IdSponsorBlock,
        false
    );
    HWND cookieOffButton = CreateDarkButton(
        state->window,
        state->instance,
        L"dialog.cookies_off",
        IdCookieOff,
        state->workingConfig.cookieSource == L"off"
    );
    HWND cookieBrowserButton = CreateDarkButton(
        state->window,
        state->instance,
        L"dialog.cookies_browser",
        IdCookieBrowser,
        state->workingConfig.cookieSource == L"browser"
    );
    HWND cookieFileButton = CreateDarkButton(
        state->window,
        state->instance,
        L"dialog.cookies_file",
        IdCookieFile,
        state->workingConfig.cookieSource == L"file"
    );
    HWND cookieBrowserSelectButton = CreateDarkButton(
        state->window,
        state->instance,
        CookieBrowserButtonText(state).c_str(),
        IdCookieBrowserSelect,
        false
    );
    HWND cookiePathEdit = CreateSettingsEdit(state, IdCookiePathEdit, state->workingConfig.cookiesPath.wstring());
    HWND cookieBrowseButton = CreateDarkButton(
        state->window,
        state->instance,
        L"dialog.cookies_browse",
        IdCookieBrowse,
        false
    );
    HWND minusButton = CreateDarkButton(state->window, state->instance, L"-", IdParallelMinus, false);
    HWND plusButton = CreateDarkButton(state->window, state->instance, L"+", IdParallelPlus, false);
    HWND livelyVoiceButton = CreateDarkButton(
        state->window,
        state->instance,
        state->workingConfig.voiceOverLivelyVoice ? L"dialog.lively_voices_on" : L"dialog.lively_voices_off",
        IdLivelyVoice,
        state->workingConfig.voiceOverLivelyVoice
    );
    HWND yandexSignOutButton = CreateDarkButton(state->window, state->instance, L"dialog.yandex_sign_out", IdYandexSignOut, false);
    AddDialogTooltip(state, livelyVoiceButton, L"dialog.lively_voices_tooltip");
    AddDialogTooltip(state, yandexSignOutButton, L"dialog.yandex_sign_out_tooltip");
    HWND checkUpdatesButton = CreateDarkButton(state->window, state->instance, L"dialog.check_for_updates", IdCheckUpdates, false);
    HWND cancelButton = CreateDarkButton(state->window, state->instance, L"dialog.cancel", IdCancel, false, false);
    HWND saveButton = CreateDarkButton(state->window, state->instance, L"dialog.save", IdOk, true, false);
    AddDialogTooltip(state, collapseButton, L"dialog.collapses_or_expands_the_side_navigation");
    AddDialogTooltip(state, downloadsNav, L"dialog.opens_download_settings");
    AddDialogTooltip(state, transcriptionNav, L"dialog.opens_transcription_settings");
    AddDialogTooltip(state, translationNav, L"dialog.opens_translation_settings");
    AddDialogTooltip(state, additionalNav, L"dialog.opens_additional_application_settings");
    AddDialogTooltip(state, toolsNav, L"dialog.opens_tool_status_and_setup");
    AddDialogTooltip(state, aboutNav, L"dialog.opens_application_information");
    AddDialogTooltip(state, uiLanguageButton, L"dialog.selects_the_interface_language_after_application_restart");
    AddDialogTooltip(state, ffmpegButton, L"dialog.opens_ffmpeg_setup_and_the_existing_installation_flow");
    AddDialogTooltip(state, transcriptionWhisperButton, L"dialog.use_whisper_cli_exe_for_transcription");
    AddDialogTooltip(state, transcriptionVotButton, L"dialog.use_vot_helper_exe_subtitles_to_get_srt_txt");
    AddDialogTooltip(state, votSubtitleLanguageEdit, L"dialog.target_language_for_vot_subtitles");
    AddDialogTooltip(state, chooseWhisperButton, L"dialog.opens_whisper_cpp_model_and_folder_setup");
    AddDialogTooltip(state, chooseVotButton, L"dialog.opens_vot_helper_exe_setup");
    AddDialogTooltip(state, subtitleOffButton, L"dialog.save_txt_srt_next_to_the_video_without_changing_the_vide");
    const std::wstring subtitleTrackTooltip = FfmpegGatedOptionTooltip(L"dialog.add_srt_as_a_separate_subtitle_track");
    const std::wstring subtitleBurnTooltip = FfmpegGatedOptionTooltip(L"dialog.burn_subtitles_into_the_video_image");
    AddDialogTooltip(state, subtitleTrackButton, subtitleTrackTooltip);
    AddDialogTooltip(state, subtitleBurnButton, subtitleBurnTooltip);
    AddDialogTooltip(state, voiceLanguageEdit, L"dialog.target_language_for_vot_translation");
    AddDialogTooltip(state, voiceOffButton, L"dialog.save_translation_as_a_separate_mp3_next_to_the_video");
    const std::wstring voiceTrackTooltip = FfmpegGatedOptionTooltip(L"dialog.add_translation_as_a_separate_audio_track");
    const std::wstring voiceMixTooltip = FfmpegGatedOptionTooltip(L"dialog.mix_translation_with_the_original_audio_track");
    AddDialogTooltip(state, voiceTrackButton, voiceTrackTooltip);
    AddDialogTooltip(state, voiceMixButton, voiceMixTooltip);
    AddDialogTooltip(state, youtubeAudioOriginalButton, L"dialog.youtube_audio_original_tooltip");
    AddDialogTooltip(state, youtubeAudioDubButton, L"dialog.youtube_audio_dub_tooltip");
    AddDialogTooltip(state, youtubeAudioAskButton, L"dialog.youtube_audio_ask_tooltip");
    AddDialogTooltip(state, voiceVolumeMinusButton, L"dialog.decreases_the_original_track_volume_while_mixing");
    AddDialogTooltip(state, voiceVolumePlusButton, L"dialog.increases_the_original_track_volume_while_mixing");
    AddDialogTooltip(state, transcriptionToolsButton, L"dialog.goes_to_tool_selection_and_installation");
    AddDialogTooltip(state, translationToolsButton, L"dialog.goes_to_tool_selection_and_installation");
    AddDialogTooltip(state, ytDlpDetailsButton, L"dialog.shows_or_hides_the_yt_dlp_path");
    AddDialogTooltip(state, denoDetailsButton, L"dialog.shows_or_hides_the_deno_path");
    AddDialogTooltip(state, denoSetupButton, L"dialog.reinstall_deno_or_choose_your_own_deno_exe");
    AddDialogTooltip(state, ffmpegDetailsButton, L"dialog.shows_or_hides_the_ffmpeg_path");
    AddDialogTooltip(state, whisperDetailsButton, L"dialog.shows_or_hides_whisper_cpp_and_model_paths");
    AddDialogTooltip(state, votDetailsButton, L"dialog.shows_or_hides_the_vot_helper_exe_path");
    AddDialogTooltip(state, autoUpdateButton, L"dialog.enables_or_disables_automatic_application_update_checks");
    AddDialogTooltip(state, sponsorBlockButton, L"dialog.selects_sponsorblock_segments_for_new_downloads");
    for (HWND control : {
             cookieOffButton,
             cookieBrowserButton,
             cookieFileButton,
             cookieBrowserSelectButton,
             cookiePathEdit,
             cookieBrowseButton
         }) {
        AddDialogTooltip(state, control, L"dialog.cookies_description");
    }
    AddDialogTooltip(state, minusButton, L"dialog.decreases_the_number_of_parallel_downloads");
    AddDialogTooltip(state, plusButton, L"dialog.increases_the_number_of_parallel_downloads");
    AddDialogTooltip(state, checkUpdatesButton, L"dialog.checks_for_a_new_application_version");
    AddDialogTooltip(state, cancelButton, L"dialog.closes_settings_without_saving_changes");
    AddDialogTooltip(state, saveButton, L"dialog.saves_the_selected_settings");
    RefreshSettingsButtons(state);
}

void RegisterDialogClasses(HINSTANCE instance) {
    WNDCLASSEXW dialogClass = {};
    dialogClass.cbSize = sizeof(dialogClass);
    dialogClass.style = CS_HREDRAW | CS_VREDRAW;
    dialogClass.lpfnWndProc = DialogWindowProc;
    dialogClass.hInstance = instance;
    dialogClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    dialogClass.hbrBackground = nullptr;
    dialogClass.lpszClassName = kDialogClassName;
    RegisterClassExW(&dialogClass);

    WNDCLASSEXW buttonClass = {};
    buttonClass.cbSize = sizeof(buttonClass);
    buttonClass.lpfnWndProc = DialogButtonProc;
    buttonClass.hInstance = instance;
    buttonClass.hCursor = LoadCursorW(nullptr, IDC_HAND);
    buttonClass.hbrBackground = nullptr;
    buttonClass.lpszClassName = kDialogButtonClassName;
    RegisterClassExW(&buttonClass);

    WNDCLASSEXW scrollTextClass = {};
    scrollTextClass.cbSize = sizeof(scrollTextClass);
    scrollTextClass.lpfnWndProc = ScrollTextProc;
    scrollTextClass.hInstance = instance;
    scrollTextClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    scrollTextClass.hbrBackground = nullptr;
    scrollTextClass.lpszClassName = kScrollTextClassName;
    RegisterClassExW(&scrollTextClass);

    WNDCLASSEXW logViewClass = {};
    logViewClass.cbSize = sizeof(logViewClass);
    logViewClass.style = CS_HREDRAW | CS_VREDRAW;
    logViewClass.lpfnWndProc = LogViewProc;
    logViewClass.hInstance = instance;
    logViewClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    logViewClass.hbrBackground = nullptr;
    logViewClass.lpszClassName = kLogViewClassName;
    RegisterClassExW(&logViewClass);

    WNDCLASSEXW logMenuClass = {};
    logMenuClass.cbSize = sizeof(logMenuClass);
    logMenuClass.lpfnWndProc = LogCopyMenuProc;
    logMenuClass.hInstance = instance;
    logMenuClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    logMenuClass.hbrBackground = nullptr;
    logMenuClass.lpszClassName = kLogCopyMenuClassName;
    RegisterClassExW(&logMenuClass);

    WNDCLASSEXW comboMenuClass = {};
    comboMenuClass.cbSize = sizeof(comboMenuClass);
    comboMenuClass.lpfnWndProc = SettingsComboMenuProc;
    comboMenuClass.hInstance = instance;
    comboMenuClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    comboMenuClass.hbrBackground = nullptr;
    comboMenuClass.lpszClassName = kSettingsComboMenuClassName;
    RegisterClassExW(&comboMenuClass);
}

void ShowSettingsComboMenu(DialogState* state, HWND anchor, SettingsComboTarget target) {
    if (!state || !state->window || !anchor) {
        return;
    }

    auto* menuState = new SettingsComboMenuState{};
    menuState->owner = state->window;
    menuState->target = target;
    switch (target) {
    case SettingsComboTarget::VotSubtitle:
        menuState->values = VotSubtitleLanguageOptions();
        break;
    case SettingsComboTarget::VoiceOver:
        menuState->values = VoiceLanguageOptions();
        break;
    case SettingsComboTarget::Interface:
        for (const UiLanguage& language : state->uiLanguages) {
            menuState->values.push_back(language.id);
            menuState->labels.push_back(language.name);
        }
        break;
    case SettingsComboTarget::SponsorBlock:
        menuState->values = {L"off", L"sponsor", L"sponsor_selfpromo"};
        menuState->labels = {
            L"dialog.sponsorblock_off",
            L"dialog.sponsorblock_sponsor",
            L"dialog.sponsorblock_sponsor_selfpromo"
        };
        break;
    case SettingsComboTarget::CookieBrowser:
        for (const CookieBrowserOption& browser : state->cookieBrowsers) {
            menuState->values.push_back(browser.id);
            menuState->labels.push_back(browser.label);
        }
        break;
    default:
        menuState->values = VotSubtitleLanguageOptions();
        break;
    }
    if (menuState->labels.empty()) {
        menuState->labels = menuState->values;
    }
    if (menuState->values.empty()) {
        delete menuState;
        return;
    }

    RECT anchorRect = {};
    GetWindowRect(anchor, &anchorRect);
    constexpr int itemHeight = 34;
    const int menuWidth = std::max(150, static_cast<int>(anchorRect.right - anchorRect.left));
    const int menuHeight = static_cast<int>(menuState->values.size()) * itemHeight + 8;

    RECT workArea = {};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0);
    int x = anchorRect.left;
    int y = anchorRect.bottom + 4;
    if (x + menuWidth > workArea.right) {
        x = workArea.right - menuWidth;
    }
    if (y + menuHeight > workArea.bottom) {
        y = anchorRect.top - menuHeight - 4;
    }

    HWND menu = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        kSettingsComboMenuClassName,
        L"",
        WS_POPUP,
        std::max(static_cast<int>(workArea.left), x),
        std::max(static_cast<int>(workArea.top), y),
        menuWidth,
        menuHeight,
        state->window,
        nullptr,
        state->instance,
        menuState
    );
    if (!menu) {
        delete menuState;
        return;
    }
    ShowWindow(menu, SW_SHOW);
    SetFocus(menu);
}

LRESULT CALLBACK DialogWindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    DialogState* state = reinterpret_cast<DialogState*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        const CREATESTRUCTW* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        state = static_cast<DialogState*>(create->lpCreateParams);
        state->window = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
        EnableDarkTitleBar(window);
        return TRUE;
    }

    switch (message) {
    case WM_GETMINMAXINFO:
        if (state && state->type == DialogType::Settings) {
            auto* minMaxInfo = reinterpret_cast<MINMAXINFO*>(lParam);
            minMaxInfo->ptMinTrackSize.x = kSettingsMinWidth;
            minMaxInfo->ptMinTrackSize.y = kSettingsMinHeight;
            return 0;
        }
        if (state && state->type == DialogType::Logs) {
            auto* minMaxInfo = reinterpret_cast<MINMAXINFO*>(lParam);
            minMaxInfo->ptMinTrackSize.x = 720;
            minMaxInfo->ptMinTrackSize.y = 460;
            return 0;
        }
        break;

    case WM_CREATE:
        if (state) {
            if (state->type == DialogType::Settings) {
                CreateSettingsControls(state);
            } else if (state->type == DialogType::Ffmpeg) {
                CreateFfmpegControls(state);
            } else if (state->type == DialogType::Whisper) {
                CreateWhisperControls(state);
            } else if (state->type == DialogType::Vot) {
                CreateVotControls(state);
            } else if (state->type == DialogType::Deno) {
                CreateDenoControls(state);
            } else if (state->type == DialogType::WhisperModel) {
                CreateWhisperModelControls(state);
            } else if (state->type == DialogType::VotCandidate) {
                CreateVotCandidateControls(state);
            } else if (state->type == DialogType::Progress) {
                CreateProgressControls(state);
            } else if (state->type == DialogType::Logs) {
                CreateLogsControls(state);
            } else if (state->type == DialogType::AudioTracks) {
                CreateDarkButton(state->window, state->instance, L"dialog.cancel", IdCancel, false, false);
                CreateDarkButton(state->window, state->instance, L"app.download", IdOk, true, false);
                UpdateAudioTracksOkEnabled(state);
            } else {
                CreateMessageControls(state);
            }
            RECT client = {};
            GetClientRect(window, &client);
            LayoutDialog(state, client.right, client.bottom);
        }
        return 0;

    case WM_SIZE:
        if (state) {
            LayoutDialog(state, LOWORD(lParam), HIWORD(lParam));
            InvalidateRect(window, nullptr, TRUE);
            if (state->logView) {
                InvalidateRect(state->logView, nullptr, TRUE);
            }
        }
        return 0;

    case WM_ERASEBKGND:
        return 1;

    case WM_CTLCOLORSTATIC:
        if (state && (GetDlgCtrlID(reinterpret_cast<HWND>(lParam)) == IdToolPath ||
            GetDlgCtrlID(reinterpret_cast<HWND>(lParam)) == IdWhisperModelPath)) {
            HDC editDc = reinterpret_cast<HDC>(wParam);
            SetBkColor(editDc, kToolCardFill);
            SetTextColor(editDc, kMutedTextColor);
            SetDCBrushColor(editDc, kToolCardFill);
            return reinterpret_cast<INT_PTR>(GetStockObject(DC_BRUSH));
        }
        break;

    case WM_CTLCOLOREDIT:
        if (state &&
            ((state->type == DialogType::Settings && reinterpret_cast<HWND>(lParam) == GetDlgItem(window, IdCookiePathEdit)) ||
             (state->inputResult && reinterpret_cast<HWND>(lParam) == GetDlgItem(window, IdTextInput)))) {
            HDC editDc = reinterpret_cast<HDC>(wParam);
            SetBkColor(editDc, kCookieInputColor);
            SetTextColor(editDc, kTextColor);
            SetDCBrushColor(editDc, kCookieInputColor);
            return reinterpret_cast<INT_PTR>(GetStockObject(DC_BRUSH));
        }
        break;

    case WM_PAINT:
        if (state) {
            PaintBuffered(window, [state](HDC dc, const RECT& client) {
                if (state->type == DialogType::Settings) {
                    DrawSettingsDialog(state, dc, client);
                } else if (state->type == DialogType::Ffmpeg || state->type == DialogType::Whisper ||
                    state->type == DialogType::Vot || state->type == DialogType::Deno) {
                    DrawFfmpegDialog(state, dc, client);
                } else if (state->type == DialogType::WhisperModel) {
                    DrawWhisperModelDialog(state, dc, client);
                } else if (state->type == DialogType::VotCandidate) {
                    DrawVotCandidateDialog(state, dc, client);
                } else if (state->type == DialogType::Progress) {
                    DrawProgressDialog(state, dc, client);
                } else if (state->type == DialogType::Logs) {
                    DrawLogsDialog(state, dc, client);
                } else if (state->type == DialogType::AffectedFiles) {
                    DrawAffectedFilesDialog(state, dc, client);
                } else if (state->type == DialogType::AudioTracks) {
                    DrawAudioTracksDialog(state, dc, client);
                } else {
                    DrawMessageDialog(state, dc, client);
                }
            });
        }
        return 0;

    case WM_LBUTTONDOWN:
        if (state && state->type == DialogType::Settings) {
            RECT client = {};
            GetClientRect(window, &client);
            const int maxScroll = SettingsMaxScroll(state, client.right, client.bottom);
            const RECT scrollbar = SettingsScrollbarRect(state, client.right, client.bottom);
            const POINT point = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            if (maxScroll > 0 && PtInRect(&scrollbar, point)) {
                const RECT thumb = SettingsScrollbarThumb(state, client.right, client.bottom);
                if (PtInRect(&thumb, point)) {
                    state->settingsScrollbarDragging = true;
                    state->settingsScrollbarDragStartY = point.y;
                    state->settingsScrollbarDragStartScrollY = state->settingsScrollY;
                    SetCapture(window);
                } else {
                    const RECT viewport = SettingsCardsViewportRect(state, client.right, client.bottom);
                    const int page = viewport.bottom - viewport.top;
                    state->settingsScrollY = std::clamp(
                        state->settingsScrollY + (point.y < thumb.top ? -page : page),
                        0,
                        maxScroll
                    );
                    LayoutSettingsScrollableControls(state, client.right, client.bottom);
                    InvalidateSettingsCards(state);
                }
                return 0;
            }
        }
        if (state && state->type == DialogType::AudioTracks) {
            RECT client = {};
            GetClientRect(window, &client);
            const POINT point = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            const int maxScroll = AudioTracksMaxScroll(state);
            if (maxScroll > 0) {
                const RECT scrollbar = AudioTracksScrollbarRect(state, client.right);
                if (PtInRect(&scrollbar, point)) {
                    const RECT thumb = AudioTracksScrollbarThumb(state, client.right);
                    if (PtInRect(&thumb, point)) {
                        state->audioTracksScrollbarDragging = true;
                        state->audioTracksScrollbarDragStartY = point.y;
                        state->audioTracksScrollbarDragStartScrollY = state->audioTracksScrollY;
                        SetCapture(window);
                    } else {
                        const RECT viewport = AudioTracksListViewportRect(state, client.right);
                        const int page = viewport.bottom - viewport.top;
                        state->audioTracksScrollY = std::clamp(
                            state->audioTracksScrollY + (point.y < thumb.top ? -page : page),
                            0,
                            maxScroll
                        );
                        InvalidateRect(window, nullptr, FALSE);
                    }
                    return 0;
                }
            }
            const int hit = HitTestAudioTracksRow(state, client.right, point);
            if (hit == -1 && !state->audioTracksSpec.radioMode) {
                const bool allChecked = CountSelectedAudioTracks(state) == state->audioTracksSpec.items.size();
                for (AudioTrackPickerItem& item : state->audioTracksSpec.items) {
                    item.checked = !allChecked;
                }
                UpdateAudioTracksOkEnabled(state);
                InvalidateRect(window, nullptr, FALSE);
                return 0;
            }
            if (hit >= 0 && hit < static_cast<int>(state->audioTracksSpec.items.size())) {
                if (state->audioTracksSpec.radioMode) {
                    for (size_t i = 0; i < state->audioTracksSpec.items.size(); ++i) {
                        state->audioTracksSpec.items[i].checked = (static_cast<int>(i) == hit);
                    }
                } else {
                    state->audioTracksSpec.items[static_cast<size_t>(hit)].checked =
                        !state->audioTracksSpec.items[static_cast<size_t>(hit)].checked;
                }
                UpdateAudioTracksOkEnabled(state);
                InvalidateRect(window, nullptr, FALSE);
                return 0;
            }
        }
        break;

    case WM_MOUSEMOVE:
        if (state && state->audioTracksScrollbarDragging) {
            RECT client = {};
            GetClientRect(window, &client);
            const RECT scrollbar = AudioTracksScrollbarRect(state, client.right);
            const RECT thumb = AudioTracksScrollbarThumb(state, client.right);
            const int maxScroll = AudioTracksMaxScroll(state);
            const int trackTravel = std::max(
                1,
                static_cast<int>(scrollbar.bottom - scrollbar.top) - 4 -
                    static_cast<int>(thumb.bottom - thumb.top)
            );
            const int dy = GET_Y_LPARAM(lParam) - state->audioTracksScrollbarDragStartY;
            const int nextScroll = std::clamp(
                state->audioTracksScrollbarDragStartScrollY + (dy * maxScroll) / trackTravel,
                0,
                maxScroll
            );
            if (nextScroll != state->audioTracksScrollY) {
                state->audioTracksScrollY = nextScroll;
                InvalidateRect(window, nullptr, FALSE);
            }
            return 0;
        }
        if (state && state->type == DialogType::AudioTracks) {
            if (!state->audioTracksTrackingMouse) {
                TRACKMOUSEEVENT track = {sizeof(track), TME_LEAVE, window, 0};
                TrackMouseEvent(&track);
                state->audioTracksTrackingMouse = true;
            }
            RECT client = {};
            GetClientRect(window, &client);
            const POINT point = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            const int nextHover = HitTestAudioTracksRow(state, client.right, point);
            if (nextHover != state->audioTracksHoverRow) {
                state->audioTracksHoverRow = nextHover;
                InvalidateRect(window, nullptr, FALSE);
            }
        }
        if (state && state->settingsScrollbarDragging) {
            RECT client = {};
            GetClientRect(window, &client);
            const RECT scrollbar = SettingsScrollbarRect(state, client.right, client.bottom);
            const RECT thumb = SettingsScrollbarThumb(state, client.right, client.bottom);
            const int maxScroll = SettingsMaxScroll(state, client.right, client.bottom);
            const int trackTravel = std::max(
                1,
                static_cast<int>(scrollbar.bottom - scrollbar.top) - 12 -
                    static_cast<int>(thumb.bottom - thumb.top)
            );
            const int dy = GET_Y_LPARAM(lParam) - state->settingsScrollbarDragStartY;
            const int nextScroll = std::clamp(
                state->settingsScrollbarDragStartScrollY + (dy * maxScroll) / trackTravel,
                0,
                maxScroll
            );
            if (nextScroll != state->settingsScrollY) {
                state->settingsScrollY = nextScroll;
                LayoutSettingsScrollableControls(state, client.right, client.bottom);
                InvalidateSettingsCards(state);
            }
            return 0;
        }
        break;

    case WM_MOUSELEAVE:
        if (state && state->type == DialogType::AudioTracks) {
            state->audioTracksTrackingMouse = false;
            if (state->audioTracksHoverRow != -2) {
                state->audioTracksHoverRow = -2;
                InvalidateRect(window, nullptr, FALSE);
            }
            return 0;
        }
        break;

    case WM_LBUTTONUP:
        if (state && state->audioTracksScrollbarDragging) {
            state->audioTracksScrollbarDragging = false;
            if (GetCapture() == window) {
                ReleaseCapture();
            }
            return 0;
        }
        if (state && state->settingsScrollbarDragging) {
            state->settingsScrollbarDragging = false;
            if (GetCapture() == window) {
                ReleaseCapture();
            }
            return 0;
        }
        break;

    case WM_MOUSEWHEEL:
        if (state && state->type == DialogType::AudioTracks) {
            const int maxScroll = AudioTracksMaxScroll(state);
            if (maxScroll > 0) {
                const int delta = GET_WHEEL_DELTA_WPARAM(wParam);
                const int nextScroll = SettingsScrollOffsetAfterWheel(
                    state->audioTracksScrollY,
                    AudioTracksContentHeight(state),
                    AudioTracksVisibleListHeight(state),
                    delta
                );
                if (nextScroll != state->audioTracksScrollY) {
                    state->audioTracksScrollY = nextScroll;
                    InvalidateRect(window, nullptr, FALSE);
                }
                return 0;
            }
        }
        if (state && state->type == DialogType::Settings &&
            IsSettingsSectionScrollable(state->settingsSection)) {
            RECT client = {};
            GetClientRect(window, &client);
            const int maxScroll = SettingsMaxScroll(state, client.right, client.bottom);
            if (maxScroll > 0) {
                const int delta = GET_WHEEL_DELTA_WPARAM(wParam);
                const RECT viewport = SettingsCardsViewportRect(state, client.right, client.bottom);
                const int contentHeight = SettingsSectionContentHeight(state);
                const int nextScroll = SettingsScrollOffsetAfterWheel(
                    state->settingsScrollY,
                    contentHeight,
                    viewport.bottom - viewport.top,
                    delta
                );
                if (nextScroll != state->settingsScrollY) {
                    state->settingsScrollY = nextScroll;
                    LayoutSettingsScrollableControls(state, client.right, client.bottom);
                    InvalidateSettingsCards(state);
                }
                return 0;
            }
        }
        break;

    case WM_COMMAND:
        if (state) {
            const int commandId = LOWORD(wParam);
            if (state->type == DialogType::WhisperModel) {
                const int modelIndex = commandId - IdWhisperModelBase;
                if (modelIndex >= 0 && modelIndex < static_cast<int>(state->whisperModels.size())) {
                    state->selectedWhisperModelIndex = modelIndex;
                    RefreshWhisperModelButtons(state);
                    InvalidateRect(window, nullptr, FALSE);
                    return 0;
                }
                if (commandId == IdWhisperModelDownloadSelected && state->paths && state->config && !state->whisperModels.empty()) {
                    const int selectedIndex = std::clamp(
                        state->selectedWhisperModelIndex,
                        0,
                        static_cast<int>(state->whisperModels.size()) - 1
                    );
                    const WhisperModelInfo selected = state->whisperModels[static_cast<size_t>(selectedIndex)];
                    if (ShowWhisperModelDownloadProgress(window, state->instance, *state->paths, *state->config, selected)) {
                        if (state->savedResult) {
                            *state->savedResult = true;
                        }
                        DestroyWindow(window);
                    }
                    return 0;
                }
                if (commandId == IdWhisperModelChooseFolder && state->config && !state->whisperModels.empty()) {
                    const std::optional<std::filesystem::path> selectedFolder = PickFolder(window, L"dialog.choose_the_folder_with_whisper_models");
                    if (!selectedFolder) {
                        return 0;
                    }
                    const int selectedIndex = std::clamp(
                        state->selectedWhisperModelIndex,
                        0,
                        static_cast<int>(state->whisperModels.size()) - 1
                    );
                    const WhisperModelInfo selected = state->whisperModels[static_cast<size_t>(selectedIndex)];
                    const std::optional<std::filesystem::path> modelPath =
                        FindWhisperModelNear(*selectedFolder, {}, selected, state->whisperModels);
                    if (!modelPath) {
                        ShowErrorDialog(
                            window,
                            state->instance,
                            L"dialog.whisper_model_not_found",
                            L"dialog.no_known_whisper_models_were_found_in_the_selected_folde"
                        );
                        return 0;
                    }
                    state->config->whisperModelPath = *modelPath;
                    if (state->savedResult) {
                        *state->savedResult = true;
                    }
                    DestroyWindow(window);
                    return 0;
                }
            }
            if (state->type == DialogType::VotCandidate) {
                const int candidateIndex = commandId - IdVotCandidateBase;
                if (candidateIndex >= 0 && candidateIndex < static_cast<int>(state->votExecutableCandidates.size())) {
                    state->selectedVotExecutableIndex = candidateIndex;
                    RefreshVotCandidateButtons(state);
                    InvalidateRect(window, nullptr, FALSE);
                    return 0;
                }
                if (commandId == IdVotCandidateSelect && state->selectedVotExecutableResult && !state->votExecutableCandidates.empty()) {
                    const int selectedIndex = std::clamp(
                        state->selectedVotExecutableIndex,
                        0,
                        static_cast<int>(state->votExecutableCandidates.size()) - 1
                    );
                    *state->selectedVotExecutableResult = state->votExecutableCandidates[static_cast<size_t>(selectedIndex)];
                    if (state->savedResult) {
                        *state->savedResult = true;
                    }
                    DestroyWindow(window);
                    return 0;
                }
            }
            auto relayoutSettingsCards = [state]() {
                RECT client = {};
                GetClientRect(state->window, &client);
                LayoutSettingsScrollableControls(state, client.right, client.bottom);
                InvalidateSettingsCards(state);
            };
            switch (commandId) {
            case 101:
                state->workingConfig.quality = L"audio";
                RefreshSettingsButtons(state);
                return 0;
            case 102:
                state->workingConfig.quality = L"360p";
                RefreshSettingsButtons(state);
                return 0;
            case 103:
                state->workingConfig.quality = L"480p";
                RefreshSettingsButtons(state);
                return 0;
            case 104:
                state->workingConfig.quality = L"720p";
                RefreshSettingsButtons(state);
                return 0;
            case 105:
                state->workingConfig.quality = L"1080p";
                RefreshSettingsButtons(state);
                return 0;
            case 106:
                state->workingConfig.quality = L"max";
                RefreshSettingsButtons(state);
                return 0;
            case 111:
                state->workingConfig.container = L"auto";
                RefreshSettingsButtons(state);
                return 0;
            case 112:
                if (!IsFfmpegReady(state)) {
                    return 0;
                }
                state->workingConfig.container = L"mp4";
                RefreshSettingsButtons(state);
                return 0;
            case 113:
                if (!IsFfmpegReady(state)) {
                    return 0;
                }
                state->workingConfig.container = L"mkv";
                RefreshSettingsButtons(state);
                return 0;
            case 114:
                if (!IsFfmpegReady(state)) {
                    return 0;
                }
                state->workingConfig.container = L"webm";
                RefreshSettingsButtons(state);
                return 0;
            case IdSettingsNavDownloads:
                state->settingsSection = SettingsSection::Downloads;
                RelayoutDialog(state);
                RefreshSettingsButtons(state);
                InvalidateRect(window, nullptr, FALSE);
                return 0;
            case IdSettingsNavTranscription:
                state->settingsSection = SettingsSection::Transcription;
                RelayoutDialog(state);
                RefreshSettingsButtons(state);
                InvalidateRect(window, nullptr, FALSE);
                return 0;
            case IdSettingsNavTranslation:
                state->settingsSection = SettingsSection::Translation;
                RelayoutDialog(state);
                RefreshSettingsButtons(state);
                InvalidateRect(window, nullptr, FALSE);
                return 0;
            case IdSettingsNavAdditional:
                state->settingsSection = SettingsSection::Additional;
                RelayoutDialog(state);
                RefreshSettingsButtons(state);
                InvalidateRect(window, nullptr, FALSE);
                return 0;
            case IdSettingsNavTools:
            case IdTranscriptionOpenTools:
            case IdTranslationOpenTools:
                state->settingsSection = SettingsSection::Tools;
                RelayoutDialog(state);
                RefreshSettingsButtons(state);
                InvalidateRect(window, nullptr, FALSE);
                return 0;
            case IdSettingsNavAbout:
                state->settingsSection = SettingsSection::About;
                RelayoutDialog(state);
                RefreshSettingsButtons(state);
                InvalidateRect(window, nullptr, FALSE);
                return 0;
            case IdSettingsToggleSidebar:
                state->settingsSidebarCollapsed = !state->settingsSidebarCollapsed;
                {
                    RECT client = {};
                    GetClientRect(window, &client);
                    LayoutDialog(state, client.right, client.bottom);
                }
                RefreshSettingsButtons(state);
                InvalidateRect(window, nullptr, FALSE);
                return 0;
            case IdAutoUpdate:
                state->workingConfig.autoUpdateApp = !state->workingConfig.autoUpdateApp;
                RefreshSettingsButtons(state);
                return 0;
            case IdLivelyVoice:
                if (!state->workingConfig.voiceOverLivelyVoice && !IsYandexSignedIn(state) && !ShowYandexLogin(state)) {
                    return 0;
                }
                state->workingConfig.voiceOverLivelyVoice = !state->workingConfig.voiceOverLivelyVoice;
                relayoutSettingsCards();
                RefreshSettingsButtons(state);
                InvalidateRect(window, nullptr, FALSE);
                return 0;
            case IdYandexSignOut:
                if (state->paths) {
                    RemoveYandexToken(*state->paths);
                }
                state->workingConfig.voiceOverLivelyVoice = false;
                relayoutSettingsCards();
                RefreshSettingsButtons(state);
                InvalidateRect(window, nullptr, FALSE);
                return 0;
            case IdUiLanguage:
                ShowSettingsComboMenu(state, GetDlgItem(window, IdUiLanguage), SettingsComboTarget::Interface);
                return 0;
            case IdSponsorBlock:
                ShowSettingsComboMenu(state, GetDlgItem(window, IdSponsorBlock), SettingsComboTarget::SponsorBlock);
                return 0;
            case IdCookieOff:
                state->workingConfig.cookieSource = NormalizeCookieSource(L"off");
                relayoutSettingsCards();
                RefreshSettingsButtons(state);
                return 0;
            case IdCookieBrowser:
                state->workingConfig.cookieSource = NormalizeCookieSource(L"browser");
                relayoutSettingsCards();
                RefreshSettingsButtons(state);
                return 0;
            case IdCookieFile:
                state->workingConfig.cookieSource = NormalizeCookieSource(L"file");
                relayoutSettingsCards();
                RefreshSettingsButtons(state);
                return 0;
            case IdCookieBrowserSelect:
                ShowSettingsComboMenu(
                    state,
                    GetDlgItem(window, IdCookieBrowserSelect),
                    SettingsComboTarget::CookieBrowser
                );
                return 0;
            case IdCookieBrowse:
                if (const std::optional<std::filesystem::path> selected = PickCookieFile(window)) {
                    state->workingConfig.cookiesPath = *selected;
                    SetWindowTextW(GetDlgItem(window, IdCookiePathEdit), selected->c_str());
                }
                return 0;
            case IdParallelMinus:
                state->workingConfig.maxParallelDownloads = std::clamp(state->workingConfig.maxParallelDownloads - 1, 1, 10);
                RefreshSettingsButtons(state);
                InvalidateRect(state->window, nullptr, FALSE);
                return 0;
            case IdParallelPlus:
                state->workingConfig.maxParallelDownloads = std::clamp(state->workingConfig.maxParallelDownloads + 1, 1, 10);
                RefreshSettingsButtons(state);
                InvalidateRect(state->window, nullptr, FALSE);
                return 0;
            case IdTranscriptionWhisper:
                if (!IsFfmpegReady(state) || !IsWhisperReady(state)) {
                    return 0;
                }
                state->workingConfig.transcriptionEngine = TranscriptionEngine::Whisper;
                RefreshSettingsButtons(state);
                return 0;
            case IdTranscriptionVot:
                if (!IsVotReady(state)) {
                    return 0;
                }
                state->workingConfig.transcriptionEngine = TranscriptionEngine::Vot;
                RefreshSettingsButtons(state);
                return 0;
            case IdVotSubtitleLanguageEdit:
                if (!IsVotReady(state)) {
                    return 0;
                }
                ShowSettingsComboMenu(state, GetDlgItem(window, IdVotSubtitleLanguageEdit), SettingsComboTarget::VotSubtitle);
                return 0;
            case IdVoiceLanguageEdit:
                ShowSettingsComboMenu(state, GetDlgItem(window, IdVoiceLanguageEdit), SettingsComboTarget::VoiceOver);
                return 0;
            case IdYoutubeAudioOriginal:
                state->workingConfig.youtubeAudioMode = YoutubeAudioMode::Original;
                RefreshSettingsButtons(state);
                return 0;
            case IdYoutubeAudioDub:
                if (!IsFfmpegReady(state)) {
                    return 0;
                }
                state->workingConfig.youtubeAudioMode = YoutubeAudioMode::Dub;
                RefreshSettingsButtons(state);
                return 0;
            case IdYoutubeAudioAsk:
                if (!IsFfmpegReady(state)) {
                    return 0;
                }
                state->workingConfig.youtubeAudioMode = YoutubeAudioMode::Ask;
                RefreshSettingsButtons(state);
                return 0;
            case IdVoiceModeOff:
                if (!IsVotReady(state)) {
                    return 0;
                }
                state->workingConfig.voiceOverFfmpegMode = VoiceOverFfmpegMode::Off;
                RefreshSettingsButtons(state);
                return 0;
            case IdVoiceModeTrack:
                if (!IsVotReady(state) || !IsFfmpegReady(state)) {
                    return 0;
                }
                state->workingConfig.voiceOverFfmpegMode = VoiceOverFfmpegMode::AudioTrack;
                RefreshSettingsButtons(state);
                return 0;
            case IdVoiceModeMix:
                if (!IsVotReady(state) || !IsFfmpegReady(state)) {
                    return 0;
                }
                state->workingConfig.voiceOverFfmpegMode = VoiceOverFfmpegMode::Mix;
                RefreshSettingsButtons(state);
                return 0;
            case IdVoiceVolumeMinus:
                if (!IsVotReady(state) || !IsFfmpegReady(state) || state->workingConfig.voiceOverFfmpegMode != VoiceOverFfmpegMode::Mix) {
                    return 0;
                }
                state->workingConfig.voiceOverOriginalVolumePercent = std::clamp(
                    state->workingConfig.voiceOverOriginalVolumePercent - 5,
                    0,
                    100
                );
                InvalidateRect(window, nullptr, FALSE);
                return 0;
            case IdVoiceVolumePlus:
                if (!IsVotReady(state) || !IsFfmpegReady(state) || state->workingConfig.voiceOverFfmpegMode != VoiceOverFfmpegMode::Mix) {
                    return 0;
                }
                state->workingConfig.voiceOverOriginalVolumePercent = std::clamp(
                    state->workingConfig.voiceOverOriginalVolumePercent + 5,
                    0,
                    100
                );
                InvalidateRect(window, nullptr, FALSE);
                return 0;
            case IdSubtitleModeOff:
                if (state->workingConfig.transcriptionEngine == TranscriptionEngine::Whisper) {
                    if (!IsFfmpegReady(state) || !IsWhisperReady(state)) {
                        return 0;
                    }
                } else if (!IsVotReady(state)) {
                    return 0;
                }
                state->workingConfig.subtitleFfmpegMode = SubtitleFfmpegMode::Off;
                RefreshSettingsButtons(state);
                return 0;
            case IdSubtitleModeTrack:
                if (!IsFfmpegReady(state) ||
                    (state->workingConfig.transcriptionEngine == TranscriptionEngine::Whisper
                        ? !IsWhisperReady(state)
                        : !IsVotReady(state))) {
                    return 0;
                }
                state->workingConfig.subtitleFfmpegMode = SubtitleFfmpegMode::SubtitleTrack;
                RefreshSettingsButtons(state);
                return 0;
            case IdSubtitleModeBurn:
                if (!IsFfmpegReady(state) ||
                    (state->workingConfig.transcriptionEngine == TranscriptionEngine::Whisper
                        ? !IsWhisperReady(state)
                        : !IsVotReady(state))) {
                    return 0;
                }
                state->workingConfig.subtitleFfmpegMode = SubtitleFfmpegMode::BurnIn;
                RefreshSettingsButtons(state);
                return 0;
            case IdChooseWhisperFolder:
                if (state->type == DialogType::Settings) {
                    if (state->paths && ShowWhisperDialog(window, state->instance, *state->paths, state->workingConfig)) {
                        RefreshSettingsButtons(state);
                        InvalidateRect(window, nullptr, FALSE);
                        if (state->config) {
                            *state->config = state->workingConfig;
                        }
                        if (state->savedResult) {
                            *state->savedResult = true;
                        }
                    }
                    return 0;
                }
                return 0;
            case IdChooseVotFolder:
                if (state->type == DialogType::Settings) {
                    if (state->paths && ShowVotDialog(window, state->instance, *state->paths, state->workingConfig)) {
                        RefreshSettingsButtons(state);
                        InvalidateRect(window, nullptr, FALSE);
                        if (state->config) {
                            *state->config = state->workingConfig;
                        }
                        if (state->savedResult) {
                            *state->savedResult = true;
                        }
                    }
                    return 0;
                }
                return 0;
            case IdYtDlpDetails:
                state->ytDlpDetailsExpanded = !state->ytDlpDetailsExpanded;
                relayoutSettingsCards();
                RefreshSettingsButtons(state);
                return 0;
            case IdFfmpegDetails:
                state->ffmpegDetailsExpanded = !state->ffmpegDetailsExpanded;
                relayoutSettingsCards();
                RefreshSettingsButtons(state);
                return 0;
            case IdWhisperDetails:
                state->whisperDetailsExpanded = !state->whisperDetailsExpanded;
                relayoutSettingsCards();
                RefreshSettingsButtons(state);
                return 0;
            case IdVotDetails:
                state->votDetailsExpanded = !state->votDetailsExpanded;
                relayoutSettingsCards();
                RefreshSettingsButtons(state);
                return 0;
            case IdDenoSetup:
                if (state->type == DialogType::Settings && state->paths &&
                    ShowDenoDialog(window, state->instance, *state->paths, state->workingConfig)) {
                    RefreshSettingsButtons(state);
                    InvalidateRect(window, nullptr, FALSE);
                    if (state->config) {
                        *state->config = state->workingConfig;
                    }
                    if (state->savedResult) {
                        *state->savedResult = true;
                    }
                }
                return 0;
            case IdDenoDetails:
                state->denoDetailsExpanded = !state->denoDetailsExpanded;
                relayoutSettingsCards();
                RefreshSettingsButtons(state);
                return 0;
            case IdCopy:
                CopyTextToClipboard(window, state->message);
                return 0;
            case IdLogFilterAll:
            case IdLogFilterErrors:
                if (auto* view = state->logView
                        ? reinterpret_cast<LogViewState*>(GetWindowLongPtrW(state->logView, GWLP_USERDATA)) : nullptr) {
                    view->errorsOnly = LOWORD(wParam) == IdLogFilterErrors;
                    ApplyLogFilter(view);
                    SetDarkButtonState(window, IdLogFilterAll, !view->errorsOnly);
                    SetDarkButtonState(window, IdLogFilterErrors, view->errorsOnly);
                    InvalidateRect(state->logView, nullptr, FALSE);
                }
                return 0;
            case IdCheckUpdates:
                if (!state->paths) {
                    ShowErrorDialog(window, state->instance, L"dialog.updates", L"dialog.application_path_is_unavailable");
                    return 0;
                }
                if (CheckAndOfferAppUpdate(window, state->instance, *state->paths, true)) {
                    HWND owner = GetAncestor(window, GA_ROOTOWNER);
                    DestroyWindow(window);
                    if (owner && IsWindow(owner)) {
                        PostMessageW(owner, WM_CLOSE, 0, 0);
                    }
                }
                return 0;
            case IdAbout:
                if (state->paths) {
                    ShowAboutDialog(window, state->instance, *state->paths);
                }
                return 0;
            case IdFfmpeg:
                if (state->paths && state->config) {
                    if (ShowFfmpegDialog(window, state->instance, *state->paths, state->workingConfig)) {
                        RefreshSettingsButtons(state);
                        InvalidateRect(window, nullptr, FALSE);
                        *state->config = state->workingConfig;
                        if (state->savedResult) {
                            *state->savedResult = true;
                        }
                    }
                }
                return 0;
            case IdInstall:
                if (state->type == DialogType::Ffmpeg && state->paths && state->config) {
                    if (ShowFfmpegInstallProgress(window, state->instance, *state->paths, *state->config)) {
                        if (state->savedResult) {
                            *state->savedResult = true;
                        }
                        DestroyWindow(window);
                    }
                    return 0;
                }
                if (state->type == DialogType::Whisper && state->paths && state->config) {
                    if (ShowWhisperInstallProgress(window, state->instance, *state->paths, *state->config)) {
                        if (!IsRegularFile(ResolveDialogWhisperModelPath(state))) {
                            ShowWhisperModelDialog(window, state->instance, *state->paths, *state->config);
                        }
                        if (state->savedResult) {
                            *state->savedResult = true;
                        }
                        DestroyWindow(window);
                    }
                    return 0;
                }
                if (state->type == DialogType::Vot && state->paths && state->config) {
                    if (ShowVotInstallProgress(window, state->instance, *state->paths, *state->config)) {
                        if (state->savedResult) {
                            *state->savedResult = true;
                        }
                        DestroyWindow(window);
                    }
                    return 0;
                }
                if (state->type == DialogType::Deno && state->paths && state->config) {
                    if (ShowDenoInstallProgress(window, state->instance, *state->paths, *state->config)) {
                        if (state->savedResult) {
                            *state->savedResult = true;
                        }
                        DestroyWindow(window);
                    }
                    return 0;
                }
                CloseDialogWindow(window);
                return 0;
            case IdWhisperDownloadModel:
                if (state->type == DialogType::Whisper && state->paths && state->config) {
                    if (ShowWhisperModelDialog(window, state->instance, *state->paths, *state->config)) {
                        if (state->savedResult) {
                            *state->savedResult = true;
                        }
                        DestroyWindow(window);
                    }
                    return 0;
                }
                return 0;
            case IdChooseFolder:
                if (state->type == DialogType::Ffmpeg && state->config) {
                    const std::optional<std::filesystem::path> selected = PickFfmpegFolder(window);
                    if (selected && ApplySelectedFfmpegPath(window, state->instance, *state->config, *selected)) {
                        if (state->savedResult) {
                            *state->savedResult = true;
                        }
                        DestroyWindow(window);
                    }
                    return 0;
                }
                if (state->type == DialogType::Whisper && state->config) {
                    const std::optional<std::filesystem::path> selected = PickFolder(window, L"dialog.choose_the_whisper_folder");
                    if (selected && ApplySelectedWhisperPath(window, state->instance, *state->config, *selected)) {
                        if (state->savedResult) {
                            *state->savedResult = true;
                        }
                        DestroyWindow(window);
                    }
                    return 0;
                }
                if (state->type == DialogType::Deno && state->config) {
                    const std::optional<std::filesystem::path> selected = PickFolder(window, L"dialog.choose_the_deno_folder");
                    if (selected && ApplySelectedDenoPath(window, state->instance, *state->config, *selected)) {
                        if (state->savedResult) {
                            *state->savedResult = true;
                        }
                        DestroyWindow(window);
                    }
                    return 0;
                }
                if (state->type == DialogType::Vot && state->config) {
                    const std::optional<std::filesystem::path> selected = PickFolder(window, L"dialog.choose_the_vot_helper_folder");
                    if (selected && ApplySelectedVotPath(window, state->instance, *state->config, *selected)) {
                        if (state->savedResult) {
                            *state->savedResult = true;
                        }
                        DestroyWindow(window);
                    }
                    return 0;
                }
                CloseDialogWindow(window);
                return 0;
            case IdSkip:
                CloseDialogWindow(window);
                return 0;
            case IdCancel:
                if (state->type == DialogType::Progress && !state->progressDone) {
                    if (state->cancelEvent) {
                        SetEvent(state->cancelEvent);
                    }
                    state->message = L"dialog.canceling";
                    InvalidateProgressContent(window);
                    return 0;
                }
                CloseDialogWindow(window);
                return 0;
            case IdOk:
                if (state->type == DialogType::Settings && state->config) {
                    state->workingConfig.cookiesPath = GetChildText(window, IdCookiePathEdit);
                    if (state->workingConfig.cookieSource == L"browser" &&
                        (state->workingConfig.cookiesBrowser.empty() ||
                         std::ranges::none_of(
                             state->cookieBrowsers,
                             [&](const CookieBrowserOption& item) {
                                 return item.id == state->workingConfig.cookiesBrowser;
                             }))) {
                        ShowErrorDialog(
                            window,
                            state->instance,
                            L"dialog.cookies",
                            L"dialog.cookies_browser_required"
                        );
                        return 0;
                    }

                    std::error_code cookieError;
                    if (state->workingConfig.cookieSource == L"browser" && state->paths &&
                        SupportsBrowserLogin(state->workingConfig.cookiesBrowser) &&
                        !HasManagedBrowserCookies(state->paths->ytDlpExePath(), state->workingConfig.cookiesBrowser)) {
                        if (!ShowBrowserLoginProgress(state)) {
                            return 0;
                        }
                    }
                    if (state->workingConfig.cookieSource == L"file" &&
                        !std::filesystem::is_regular_file(state->workingConfig.cookiesPath, cookieError)) {
                        ShowErrorDialog(
                            window,
                            state->instance,
                            L"dialog.cookies",
                            L"dialog.cookies_file_required"
                        );
                        return 0;
                    }
                    if (state->workingConfig.whisperLanguage.empty()) {
                        state->workingConfig.whisperLanguage = L"auto";
                    }
                    if (state->workingConfig.votSubtitleLanguage.empty()) {
                        state->workingConfig.votSubtitleLanguage = L"ru";
                    }
                    if (state->workingConfig.voiceOverLanguage.empty()) {
                        state->workingConfig.voiceOverLanguage = L"ru";
                    }
                    state->workingConfig.voiceOverOriginalVolumePercent = std::clamp(
                        state->workingConfig.voiceOverOriginalVolumePercent,
                        0,
                        100
                    );
                    *state->config = state->workingConfig;
                    if (state->savedResult) {
                        *state->savedResult = true;
                    }
                } else if (state->type == DialogType::AudioTracks && state->savedResult && state->audioTracksSelection) {
                    if (CountSelectedAudioTracks(state) == 0) {
                        return 0;
                    }
                    state->audioTracksSelection->clear();
                    state->audioTracksSelection->reserve(state->audioTracksSpec.items.size());
                    for (const AudioTrackPickerItem& item : state->audioTracksSpec.items) {
                        state->audioTracksSelection->push_back(item.checked);
                    }
                    *state->savedResult = true;
                } else if ((state->type == DialogType::Confirmation || state->type == DialogType::AffectedFiles) && state->savedResult) {
                    if (state->inputResult) {
                        *state->inputResult = GetChildText(window, IdTextInput);
                    }
                    *state->savedResult = true;
                }
                DestroyWindow(window);
                return 0;
            default:
                return 0;
            }
        }
        break;

    case kProgressUpdateMessage:
        if (state && state->type == DialogType::Progress) {
            std::optional<ProgressUpdate> update;
            {
                std::lock_guard lock(state->progressMutex);
                update = std::move(state->pendingProgress);
                state->pendingProgress.reset();
            }
            if (!update) {
                return 0;
            }
            state->message = update->status;
            state->progressDownloaded = update->downloaded;
            state->progressTotal = update->total;
            InvalidateProgressContent(window);
        }
        return 0;

    case kProgressDoneMessage:
        if (state && state->type == DialogType::Progress) {
            state->progressDone = true;
            state->progressSuccess = wParam == TRUE;
            const ProgressTaskKind progressKind = ProgressKindFor(state->progressMode);
            const bool whisperModelReady = progressKind == ProgressTaskKind::WhisperInstall &&
                IsRegularFile(ResolveDialogWhisperModelPath(state));
            if (state->progressSuccess) {
                state->tone = MessageTone::Success;
                state->iconGlyph = L'\xE930';  // Completed
                std::optional<std::wstring> successMessage;
                {
                    std::lock_guard lock(state->progressMutex);
                    successMessage = std::move(state->progressSuccessMessage);
                    state->progressSuccessMessage.reset();
                }
                if (successMessage) {
                    state->message = *successMessage;
                } else {
                    state->message = ProgressTaskSuccessMessage(progressKind, whisperModelReady);
                }
                if (state->savedResult) {
                    *state->savedResult = true;
                }
                if (state->progressMode == ProgressMode::AppUpdate) {
                    DestroyWindow(window);
                    return 0;
                }
                if (IsLoginProgress(state->progressMode)) {
                    // Non-blocking confirmation: show success briefly, then close on its own.
                    SetTimer(window, kCookieLoginCloseTimer, 2000, nullptr);
                }
            } else {
                std::optional<std::wstring> error;
                {
                    std::lock_guard lock(state->progressMutex);
                    error = std::move(state->progressError);
                    state->progressError.reset();
                }
                state->message = error ? *error : ProgressTaskFailureMessage(progressKind);
                state->tone = MessageTone::Error;
                state->iconGlyph = 0;
                if (!IsLoginProgress(state->progressMode) && state->scrollText) {
                    state->subtitle = ProgressTaskFailureMessage(progressKind);
                    ShowWindow(state->scrollText, SW_SHOW);
                }
            }
            const std::wstring doneButtonText = ProgressDoneButtonText(
                progressKind,
                state->progressSuccess,
                whisperModelReady
            );
            SetDarkButtonState(window, IdCancel, state->progressSuccess, doneButtonText);
            InvalidateProgressContent(window);
        }
        return 0;

    case WM_TIMER:
        if (wParam == kCookieLoginCloseTimer) {
            KillTimer(window, kCookieLoginCloseTimer);
            DestroyWindow(window);
            return 0;
        }
        break;

    case WM_CLOSE:
        if (state && state->type == DialogType::Progress && !state->progressDone) {
            if (state->cancelEvent) {
                SetEvent(state->cancelEvent);
            }
            state->message = L"dialog.canceling";
            InvalidateProgressContent(window);
            return 0;
        }
        CloseDialogWindow(window);
        return 0;

    case WM_NCDESTROY:
        if (state && state->tooltip) {
            DestroyWindow(state->tooltip);
            state->tooltip = nullptr;
        }
        if (state) {
            for (HWND tooltip : state->tooltips) {
                if (tooltip) {
                    DestroyWindow(tooltip);
                }
            }
            state->tooltips.clear();
        }
        if (state && state->worker.joinable()) {
            if (state->cancelEvent) {
                SetEvent(state->cancelEvent);
            }
            state->worker.request_stop();
            state->worker.join();
        }
        if (state && state->cancelEvent) {
            CloseHandle(state->cancelEvent);
            state->cancelEvent = nullptr;
        }
        if (state && state->editFont) {
            DeleteObject(state->editFont);
            state->editFont = nullptr;
        }
        if (state &&
            state->type == DialogType::Settings &&
            state->paths &&
            state->savedResult &&
            !*state->savedResult) {
            Localization::SetActive(Localization::Load(*state->paths, state->originalUiLanguage));
        }
        delete state;
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        return 0;
    }

    return DefWindowProcW(window, message, wParam, lParam);
}

LRESULT CALLBACK DialogButtonProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    ButtonState* state = reinterpret_cast<ButtonState*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        const CREATESTRUCTW* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        state = static_cast<ButtonState*>(create->lpCreateParams);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
        return TRUE;
    }

    switch (message) {
    case WM_ERASEBKGND:
        return 1;

    case WM_MOUSEMOVE:
        if (state && state->enabled && !state->hot) {
            state->hot = true;
            TRACKMOUSEEVENT track = {};
            track.cbSize = sizeof(track);
            track.dwFlags = TME_LEAVE;
            track.hwndTrack = window;
            TrackMouseEvent(&track);
            InvalidateRect(window, nullptr, TRUE);
        }
        return 0;

    case WM_MOUSELEAVE:
        if (state) {
            state->hot = false;
            state->pressed = false;
            InvalidateRect(window, nullptr, TRUE);
        }
        return 0;

    case WM_LBUTTONDOWN:
        if (state && state->enabled) {
            state->pressed = true;
            SetCapture(window);
            SetFocus(window);
            InvalidateRect(window, nullptr, TRUE);
        }
        return 0;

    case WM_LBUTTONUP:
        if (state && state->enabled) {
            if (GetCapture() == window) {
                ReleaseCapture();
            }
            const bool wasPressed = state->pressed;
            state->pressed = false;
            InvalidateRect(window, nullptr, TRUE);

            POINT point = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            RECT client = {};
            GetClientRect(window, &client);
            if (wasPressed && PtInRect(&client, point)) {
                SendMessageW(
                    GetParent(window),
                    WM_COMMAND,
                    MAKEWPARAM(state->commandId, BN_CLICKED),
                    reinterpret_cast<LPARAM>(window)
                );
            }
        }
        return 0;

    case WM_KEYDOWN:
        if (state && state->enabled && (wParam == VK_SPACE || wParam == VK_RETURN)) {
            SendMessageW(
                GetParent(window),
                WM_COMMAND,
                MAKEWPARAM(state->commandId, BN_CLICKED),
                reinterpret_cast<LPARAM>(window)
            );
            return 0;
        }
        break;

    case WM_PAINT:
        {
            PaintBuffered(window, [state](HDC dc, const RECT& client) {
                if (state && state->segment) {
                    UiRenderer::DrawSegment(dc, client, state->text.c_str(), state->primary, state->pressed, state->hot, state->enabled,
                        state->segmentFirst, state->segmentLast);
                } else if (state) {
                    UiRenderer::DrawButton(
                        dc,
                        client,
                        state->text.c_str(),
                        state->primary,
                        state->pressed,
                        state->hot,
                        true,
                        state->enabled,
                        state->onCard
                    );
                }
            });
        }
        return 0;

    case WM_NCDESTROY:
        delete state;
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        return 0;
    }

    return DefWindowProcW(window, message, wParam, lParam);
}

int MeasureTextHeight(HDC dc, HFONT font, const std::wstring& text, int width) {
    const std::wstring translated = Localization::UiText(text);
    HFONT oldFont = reinterpret_cast<HFONT>(SelectObject(dc, font));
    RECT measure = {0, 0, width, 1};
    DrawTextW(dc, translated.c_str(), -1, &measure, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
    SelectObject(dc, oldFont);
    return measure.bottom - measure.top;
}

bool ClampScroll(HWND window, ScrollTextState* state, int visibleHeight) {
    UNREFERENCED_PARAMETER(window);
    const int previousScrollY = state->scrollY;
    const int maxScroll = std::max(0, state->contentHeight - visibleHeight);
    state->scrollY = std::clamp(state->scrollY, 0, maxScroll);
    return state->scrollY != previousScrollY;
}

bool SetScrollY(HWND window, ScrollTextState* state, int desiredScrollY, int visibleHeight) {
    const int previousScrollY = state->scrollY;
    state->scrollY = desiredScrollY;
    ClampScroll(window, state, visibleHeight);
    return state->scrollY != previousScrollY;
}

bool ClampScroll(HWND window, LogViewState* state, int visibleHeight) {
    UNREFERENCED_PARAMETER(window);
    const int previousScrollY = state->scrollY;
    const int maxScroll = std::max(0, state->contentHeight - visibleHeight);
    state->scrollY = std::clamp(state->scrollY, 0, maxScroll);
    return state->scrollY != previousScrollY;
}

bool SetScrollY(HWND window, LogViewState* state, int desiredScrollY, int visibleHeight) {
    const int previousScrollY = state->scrollY;
    state->scrollY = desiredScrollY;
    ClampScroll(window, state, visibleHeight);
    return state->scrollY != previousScrollY;
}

int GetScrollVisibleEnd(const RECT& client) {
    return std::max(1, static_cast<int>(client.bottom - client.top) - kScrollTextClipBottomPadding);
}

RECT GetScrollbarThumb(const RECT& client, int contentHeight, int scrollY) {
    constexpr int barWidth = 8;
    constexpr int padding = 6;
    RECT track = {client.right - barWidth - padding, client.top + padding, client.right - padding, client.bottom - padding};
    const int trackHeight = std::max(1, static_cast<int>(track.bottom - track.top));
    const int visibleHeight = GetScrollVisibleEnd(client);
    const int thumbHeight = std::clamp((visibleHeight * trackHeight) / std::max(visibleHeight, contentHeight), 28, trackHeight);
    const int maxScroll = std::max(1, contentHeight - visibleHeight);
    const int maxThumbTravel = std::max(0, trackHeight - thumbHeight);
    const int thumbTop = static_cast<int>(track.top) + (scrollY * maxThumbTravel) / maxScroll;
    return {track.left, thumbTop, track.right, thumbTop + thumbHeight};
}

LRESULT CALLBACK ScrollTextProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    ScrollTextState* state = reinterpret_cast<ScrollTextState*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        const CREATESTRUCTW* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        state = static_cast<ScrollTextState*>(create->lpCreateParams);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
        return TRUE;
    }

    switch (message) {
    case WM_ERASEBKGND:
        return 1;

    case WM_MOUSEWHEEL:
        if (state) {
            RECT client = {};
            GetClientRect(window, &client);
            const int delta = GET_WHEEL_DELTA_WPARAM(wParam);
            const int desiredScrollY = state->scrollY - ((delta / WHEEL_DELTA) * 42);
            if (SetScrollY(window, state, desiredScrollY, GetScrollVisibleEnd(client))) {
                InvalidateRect(window, nullptr, TRUE);
            }
        }
        return 0;

    case WM_LBUTTONDOWN:
        if (state) {
            RECT client = {};
            GetClientRect(window, &client);
            RECT thumb = GetScrollbarThumb(client, state->contentHeight, state->scrollY);
            POINT point = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            if (state->contentHeight > GetScrollVisibleEnd(client) && PtInRect(&thumb, point)) {
                state->draggingThumb = true;
                state->dragStartY = point.y;
                state->dragStartScrollY = state->scrollY;
                SetCapture(window);
            }
        }
        return 0;

    case WM_MOUSEMOVE:
        if (state && state->draggingThumb) {
            RECT client = {};
            GetClientRect(window, &client);
            RECT thumb = GetScrollbarThumb(client, state->contentHeight, state->scrollY);
            const int visibleHeight = GetScrollVisibleEnd(client);
            const int maxScroll = std::max(0, state->contentHeight - visibleHeight);
            const int trackTravel = std::max(
                1,
                static_cast<int>(client.bottom - client.top) - 12 - static_cast<int>(thumb.bottom - thumb.top)
            );
            const int dy = GET_Y_LPARAM(lParam) - state->dragStartY;
            const int desiredScrollY = state->dragStartScrollY + (dy * maxScroll) / trackTravel;
            if (SetScrollY(window, state, desiredScrollY, visibleHeight)) {
                InvalidateRect(window, nullptr, TRUE);
            }
        }
        return 0;

    case WM_LBUTTONUP:
        if (state && state->draggingThumb) {
            state->draggingThumb = false;
            if (GetCapture() == window) {
                ReleaseCapture();
            }
        }
        return 0;

    case WM_PAINT:
        if (state) {
            PaintBuffered(window, [window, state](HDC dc, const RECT& client) {
                UiRenderer::DrawInputFrame(dc, client);

                HFONT font = state->monospace ? CreateMonoFont(-14) : CreateUiFont(-15, FW_NORMAL);
                const int textWidth = std::max(40, static_cast<int>(client.right - client.left) - 38);
                const int textHeight = MeasureTextHeight(dc, font, state->text, textWidth);
                state->contentHeight = textHeight + kScrollTextTopPadding + kScrollTextBottomPadding;
                ClampScroll(window, state, GetScrollVisibleEnd(client));

                RECT textRect = {
                    client.left + 14,
                    client.top + kScrollTextTopPadding - state->scrollY,
                    client.right - 24,
                    client.top + kScrollTextTopPadding - state->scrollY + textHeight
                };
                HRGN clip = CreateRectRgn(
                    client.left + 10,
                    client.top + kScrollTextClipTopPadding,
                    client.right - 16,
                    client.bottom - kScrollTextClipBottomPadding
                );
                SelectClipRgn(dc, clip);
                DrawTextBlock(dc, state->text, textRect, kTextColor, font, DT_LEFT | DT_WORDBREAK);
                SelectClipRgn(dc, nullptr);
                DeleteObject(clip);

                if (state->contentHeight > GetScrollVisibleEnd(client)) {
                    Gdiplus::Graphics graphics(dc);
                    graphics.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
                    RECT thumb = GetScrollbarThumb(client, state->contentHeight, state->scrollY);
                    Gdiplus::SolidBrush trackBrush(Gdiplus::Color(255, 39, 39, 43));
                    Gdiplus::SolidBrush thumbBrush(Gdiplus::Color(255, 86, 86, 92));
                    graphics.FillRectangle(
                        &trackBrush,
                        static_cast<INT>(client.right - 14),
                        static_cast<INT>(client.top + 8),
                        6,
                        static_cast<INT>(client.bottom - client.top - 16)
                    );
                    graphics.FillRectangle(
                        &thumbBrush,
                        static_cast<INT>(thumb.left),
                        static_cast<INT>(thumb.top),
                        static_cast<INT>(thumb.right - thumb.left),
                        static_cast<INT>(thumb.bottom - thumb.top)
                    );
                }

                DeleteObject(font);
            });
        }
        return 0;

    case WM_NCDESTROY:
        delete state;
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        return 0;
    }

    return DefWindowProcW(window, message, wParam, lParam);
}

std::vector<std::wstring> SplitLogLines(const std::wstring& text) {
    std::vector<std::wstring> lines;
    size_t start = 0;
    while (start <= text.size()) {
        const size_t end = text.find(L'\n', start);
        std::wstring line = end == std::wstring::npos
            ? text.substr(start)
            : text.substr(start, end - start);
        if (!line.empty() && line.back() == L'\r') {
            line.pop_back();
        }
        lines.push_back(std::move(line));
        if (end == std::wstring::npos) {
            break;
        }
        start = end + 1;
    }
    if (lines.empty()) {
        lines.push_back({});
    }
    return lines;
}

constexpr int kLogTimeWidth = 62;
constexpr int kLogLevelLeft = 68;
constexpr int kLogLevelWidth = 48;
constexpr int kLogMessageLeft = 128;

void ApplyLogFilter(LogViewState* state) {
    state->lines.clear();
    state->parts.clear();
    for (size_t index = 0; index < state->allLines.size(); ++index) {
        if (!state->errorsOnly || state->allParts[index].error) {
            state->lines.push_back(state->allLines[index]);
            state->parts.push_back(state->allParts[index]);
        }
    }
    if (state->lines.empty()) {
        state->lines.push_back({});
        state->parts.push_back({{}, {}, L"dialog.no_errors_in_the_log", false});
    }
    state->layouts.clear();
    state->layoutWidth = 0;
    state->scrollY = 0;
    state->selection = {};
}

void RebuildLogLayout(HDC dc, HFONT font, LogViewState* state, const RECT& client) {
    const int textWidth = std::max(40, static_cast<int>(client.right - client.left) - 42);
    const int messageWidth = std::max(40, textWidth - kLogMessageLeft);
    if (state->layoutWidth == textWidth && state->layouts.size() == state->lines.size()) {
        ClampScroll(nullptr, state, GetScrollVisibleEnd(client));
        return;
    }
    int y = kScrollTextTopPadding;
    state->layouts.clear();
    state->layouts.reserve(state->lines.size());
    for (const LogLineParts& part : state->parts) {
        const int textHeight = std::max(18, MeasureTextHeight(dc, font, part.message.empty() ? L" " : part.message, messageWidth));
        LogLineLayout layout;
        layout.rect = {0, y, textWidth, y + textHeight + 8};
        state->layouts.push_back(layout);
        y = layout.rect.bottom;
    }
    state->contentHeight = y + kScrollTextBottomPadding;
    state->layoutWidth = textWidth;
    ClampScroll(nullptr, state, GetScrollVisibleEnd(client));
}

int HitTestLogLine(LogViewState* state, int contentY) {
    const auto line = std::lower_bound(state->layouts.begin(), state->layouts.end(), contentY,
        [](const LogLineLayout& layout, int y) { return layout.rect.bottom <= y; });
    return line != state->layouts.end() && contentY >= line->rect.top
        ? static_cast<int>(line - state->layouts.begin()) : -1;
}

constexpr int kCopyMenuItemHeight = 34;  // UiRenderer's popup item height

// A dark popup whose items each copy a text: {label key, text to copy}.
void ShowCopyMenu(HWND owner, HINSTANCE instance, POINT screenPoint,
    const std::vector<std::pair<std::wstring, std::wstring>>& entries) {
    auto* state = new LogCopyMenuState{};
    state->owner = owner;
    for (const auto& [label, text] : entries) {
        state->items.push_back({static_cast<UINT>(state->items.size() + 1), label, false, !text.empty()});
        state->texts.push_back(text);
    }

    constexpr int menuWidth = 172;
    const int menuHeight = 4 + kCopyMenuItemHeight * static_cast<int>(state->items.size());
    RECT workArea = {};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0);
    const int x = std::max(
        static_cast<int>(workArea.left),
        std::min(static_cast<int>(screenPoint.x), static_cast<int>(workArea.right) - menuWidth)
    );
    const int y = std::max(
        static_cast<int>(workArea.top),
        std::min(static_cast<int>(screenPoint.y), static_cast<int>(workArea.bottom) - menuHeight)
    );

    HWND menu = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        kLogCopyMenuClassName,
        L"",
        WS_POPUP,
        x,
        y,
        menuWidth,
        menuHeight,
        owner,
        nullptr,
        instance,
        state
    );
    if (!menu) {
        delete state;
        return;
    }
    ShowWindow(menu, SW_SHOW);
    SetFocus(menu);
}

void ShowLogCopyMenu(HWND owner, HINSTANCE instance, POINT screenPoint, const std::wstring& text) {
    if (!text.empty()) {
        ShowCopyMenu(owner, instance, screenPoint, {{L"dialog.copy_2", text}});
    }
}

HWND CreateLogView(HWND parent, HINSTANCE instance, const std::wstring& text) {
    auto* state = new LogViewState{};
    state->text = text;
    state->allLines = SplitLogLines(text);
    bool previousError = false;
    for (const std::wstring& line : state->allLines) {
        state->allParts.push_back(ParseLogLine(line, previousError));
        previousError = state->allParts.back().error;
    }
    ApplyLogFilter(state);

    HWND view = CreateWindowExW(
        0,
        kLogViewClassName,
        L"",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP,
        0,
        0,
        10,
        10,
        parent,
        nullptr,
        instance,
        state
    );
    if (!view) {
        delete state;
    }
    return view;
}

LRESULT CALLBACK LogCopyMenuProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    LogCopyMenuState* state = reinterpret_cast<LogCopyMenuState*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        const CREATESTRUCTW* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        state = static_cast<LogCopyMenuState*>(create->lpCreateParams);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
        return TRUE;
    }
    // Copies the item's text and closes; a disabled item keeps the menu open.
    auto copyItem = [state, window](UINT id) {
        if (!state || id == 0 || id > state->items.size() || !state->items[id - 1].enabled) {
            return;
        }
        CopyTextToClipboard(state->owner ? state->owner : window, state->texts[id - 1]);
        DestroyWindow(window);
    };

    switch (message) {
    case WM_ERASEBKGND:
        return 1;

    case WM_MOUSEMOVE:
        if (state) {
            const int y = GET_Y_LPARAM(lParam) - 2;
            const UINT hot = y >= 0 && y / kCopyMenuItemHeight < static_cast<int>(state->items.size())
                ? static_cast<UINT>(y / kCopyMenuItemHeight + 1)
                : 0;
            if (hot != state->hot) {
                state->hot = hot;
                TRACKMOUSEEVENT track = {};
                track.cbSize = sizeof(track);
                track.dwFlags = TME_LEAVE;
                track.hwndTrack = window;
                TrackMouseEvent(&track);
                InvalidateRect(window, nullptr, FALSE);
            }
        }
        return 0;

    case WM_MOUSELEAVE:
        if (state && state->hot) {
            state->hot = 0;
            InvalidateRect(window, nullptr, FALSE);
        }
        return 0;

    case WM_PAINT:
        PaintBuffered(window, [state](HDC dc, const RECT& client) {
            if (state) {
                UiRenderer::DrawPopupMenu(dc, client, state->items, state->hot);
            }
        });
        return 0;

    case WM_LBUTTONUP:
        if (state) {
            copyItem(state->hot);
        }
        return 0;

    case WM_KEYDOWN:
        if (wParam == VK_ESCAPE) {
            DestroyWindow(window);
            return 0;
        }
        if (state && (wParam == VK_RETURN || wParam == VK_SPACE)) {
            copyItem(state->hot ? state->hot : 1);
            return 0;
        }
        break;

    case WM_KILLFOCUS:
        DestroyWindow(window);
        return 0;

    case WM_NCDESTROY:
        delete state;
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        return 0;
    }

    return DefWindowProcW(window, message, wParam, lParam);
}

void ApplySettingsComboSelection(SettingsComboMenuState* menuState, HWND menu, int index) {
    if (!menuState || index < 0 || index >= static_cast<int>(menuState->values.size())) {
        return;
    }
    DialogState* ownerState = reinterpret_cast<DialogState*>(GetWindowLongPtrW(menuState->owner, GWLP_USERDATA));
    if (!ownerState) {
        return;
    }

    const std::wstring value = menuState->values[static_cast<size_t>(index)];
    switch (menuState->target) {
    case SettingsComboTarget::VotSubtitle:
        ownerState->workingConfig.votSubtitleLanguage = value;
        break;
    case SettingsComboTarget::VoiceOver:
        ownerState->workingConfig.voiceOverLanguage = value;
        break;
    case SettingsComboTarget::Interface:
        ownerState->workingConfig.uiLanguage = value.empty() ? L"ru" : value;
        if (ownerState->paths) {
            Localization::SetActive(Localization::Load(*ownerState->paths, ownerState->workingConfig.uiLanguage));
        }
        break;
    case SettingsComboTarget::SponsorBlock:
        ownerState->workingConfig.sponsorBlockMode = value;
        break;
    case SettingsComboTarget::CookieBrowser:
        ownerState->workingConfig.cookiesBrowser = NormalizeCookieBrowser(value);
        break;
    }
    RefreshSettingsButtons(ownerState);
    RelocalizeDialog(ownerState);
    DestroyWindow(menu);
}

LRESULT CALLBACK SettingsComboMenuProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    SettingsComboMenuState* state = reinterpret_cast<SettingsComboMenuState*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        const CREATESTRUCTW* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        state = static_cast<SettingsComboMenuState*>(create->lpCreateParams);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
        return TRUE;
    }

    constexpr int itemTop = 4;
    constexpr int itemHeight = 34;
    switch (message) {
    case WM_ERASEBKGND:
        return 1;

    case WM_MOUSEMOVE:
        if (state) {
            const int index = (GET_Y_LPARAM(lParam) - itemTop) / itemHeight;
            const int hot = (index >= 0 && index < static_cast<int>(state->values.size())) ? index : -1;
            if (hot != state->hotIndex) {
                state->hotIndex = hot;
                TRACKMOUSEEVENT track = {};
                track.cbSize = sizeof(track);
                track.dwFlags = TME_LEAVE;
                track.hwndTrack = window;
                TrackMouseEvent(&track);
                InvalidateRect(window, nullptr, FALSE);
            }
        }
        return 0;

    case WM_MOUSELEAVE:
        if (state && state->hotIndex != -1) {
            state->hotIndex = -1;
            InvalidateRect(window, nullptr, FALSE);
        }
        return 0;

    case WM_LBUTTONUP:
        if (state) {
            const int index = (GET_Y_LPARAM(lParam) - itemTop) / itemHeight;
            ApplySettingsComboSelection(state, window, index);
        }
        return 0;

    case WM_KEYDOWN:
        if (state) {
            if (wParam == VK_ESCAPE) {
                DestroyWindow(window);
                return 0;
            }
            if (wParam == VK_DOWN) {
                state->hotIndex = std::min(static_cast<int>(state->values.size()) - 1, state->hotIndex + 1);
                InvalidateRect(window, nullptr, FALSE);
                return 0;
            }
            if (wParam == VK_UP) {
                state->hotIndex = std::max(0, state->hotIndex == -1 ? 0 : state->hotIndex - 1);
                InvalidateRect(window, nullptr, FALSE);
                return 0;
            }
            if (wParam == VK_RETURN || wParam == VK_SPACE) {
                ApplySettingsComboSelection(state, window, state->hotIndex == -1 ? 0 : state->hotIndex);
                return 0;
            }
        }
        break;

    case WM_KILLFOCUS:
        DestroyWindow(window);
        return 0;

    case WM_PAINT:
        PaintBuffered(window, [state](HDC dc, const RECT& client) {
            std::vector<UiRenderer::PopupMenuItem> items;
            if (state) {
                items.reserve(state->labels.size());
                for (size_t index = 0; index < state->labels.size(); ++index) {
                    items.push_back({static_cast<UINT>(index + 1), Localization::UiText(state->labels[index]), false});
                }
            }
            UiRenderer::DrawPopupMenu(dc, client, items, state && state->hotIndex >= 0 ? static_cast<UINT>(state->hotIndex + 1) : 0);
        });
        return 0;

    case WM_NCDESTROY:
        delete state;
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        return 0;
    }

    return DefWindowProcW(window, message, wParam, lParam);
}

LRESULT CALLBACK LogViewProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    LogViewState* state = reinterpret_cast<LogViewState*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        const CREATESTRUCTW* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        state = static_cast<LogViewState*>(create->lpCreateParams);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
        return TRUE;
    }

    switch (message) {
    case WM_ERASEBKGND:
        return 1;

    case WM_MOUSEWHEEL:
        if (state) {
            RECT client = {};
            GetClientRect(window, &client);
            const int delta = GET_WHEEL_DELTA_WPARAM(wParam);
            const int desiredScrollY = state->scrollY - ((delta / WHEEL_DELTA) * 44);
            if (SetScrollY(window, state, desiredScrollY, GetScrollVisibleEnd(client))) {
                InvalidateRect(window, nullptr, FALSE);
            }
        }
        return 0;

    case WM_LBUTTONDOWN:
    case WM_RBUTTONUP:
    case WM_CONTEXTMENU:
        if (state) {
            SetFocus(window);
            RECT client = {};
            GetClientRect(window, &client);
            POINT point = {};
            if (message == WM_CONTEXTMENU) {
                point = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
                if (point.x == -1 && point.y == -1) {
                    if (state->selection.focused >= 0 && state->selection.focused < static_cast<int>(state->layouts.size())) {
                        const RECT selected = state->layouts[static_cast<size_t>(state->selection.focused)].rect;
                        point = {client.left + 18, client.top + selected.top - state->scrollY + 4};
                    } else {
                        return 0;
                    }
                } else {
                    ScreenToClient(window, &point);
                }
            } else {
                point = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            }
            RECT thumb = GetScrollbarThumb(client, state->contentHeight, state->scrollY);
            if (message == WM_LBUTTONDOWN &&
                state->contentHeight > GetScrollVisibleEnd(client) &&
                PtInRect(&thumb, point)) {
                state->draggingThumb = true;
                state->dragStartY = point.y;
                state->dragStartScrollY = state->scrollY;
                SetCapture(window);
                return 0;
            }

            HDC dc = GetDC(window);
            HFONT font = CreateUiFont(-13, FW_NORMAL);
            RebuildLogLayout(dc, font, state, client);
            DeleteObject(font);
            ReleaseDC(window, dc);

            const int hit = HitTestLogLine(state, point.y + state->scrollY);
            if (hit >= 0) {
                SelectLogRow(state->selection, hit, static_cast<int>(state->lines.size()),
                    (wParam & MK_CONTROL) != 0, (wParam & MK_SHIFT) != 0, message != WM_LBUTTONDOWN);
                InvalidateRect(window, nullptr, FALSE);
                if (message == WM_RBUTTONUP || message == WM_CONTEXTMENU) {
                    POINT screenPoint = point;
                    ClientToScreen(window, &screenPoint);
                    HINSTANCE instance = reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(window, GWLP_HINSTANCE));
                    ShowLogCopyMenu(window, instance, screenPoint, SelectedLogText(state->lines, state->selection));
                }
            }
        }
        return 0;

    case WM_MOUSEMOVE:
        if (state && state->draggingThumb) {
            RECT client = {};
            GetClientRect(window, &client);
            RECT thumb = GetScrollbarThumb(client, state->contentHeight, state->scrollY);
            const int visibleHeight = GetScrollVisibleEnd(client);
            const int maxScroll = std::max(0, state->contentHeight - visibleHeight);
            const int trackTravel = std::max(
                1,
                static_cast<int>(client.bottom - client.top) - 12 - static_cast<int>(thumb.bottom - thumb.top)
            );
            const int dy = GET_Y_LPARAM(lParam) - state->dragStartY;
            const int desiredScrollY = state->dragStartScrollY + (dy * maxScroll) / trackTravel;
            if (SetScrollY(window, state, desiredScrollY, visibleHeight)) {
                InvalidateRect(window, nullptr, FALSE);
            }
        }
        return 0;

    case WM_LBUTTONUP:
        if (state && state->draggingThumb) {
            state->draggingThumb = false;
            if (GetCapture() == window) {
                ReleaseCapture();
            }
        }
        return 0;

    case WM_KEYDOWN:
        if (state) {
            const bool controlDown = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
            if (controlDown && wParam == 'C' && !state->selection.rows.empty()) {
                CopyTextToClipboard(window, SelectedLogText(state->lines, state->selection));
                return 0;
            }
        }
        break;

    case WM_PAINT:
        if (state) {
            PaintBuffered(window, [window, state](HDC dc, const RECT& client) {
                UiRenderer::DrawInputFrame(dc, client);

                HFONT font = CreateUiFont(-13, FW_NORMAL);
                HFONT levelFont = CreateUiFont(-11, FW_SEMIBOLD);
                RebuildLogLayout(dc, font, state, client);

                HRGN clip = CreateRectRgn(
                    client.left + 10,
                    client.top + kScrollTextClipTopPadding,
                    client.right - 16,
                    client.bottom - kScrollTextClipBottomPadding
                );
                SelectClipRgn(dc, clip);

                const int textLeft = client.left + 14;
                const int textRight = client.right - 28;
                const auto first = std::lower_bound(state->layouts.begin(), state->layouts.end(), state->scrollY,
                    [](const LogLineLayout& layout, int y) { return layout.rect.bottom <= y; });
                for (size_t index = static_cast<size_t>(first - state->layouts.begin()); index < state->layouts.size(); ++index) {
                    const RECT layout = state->layouts[index].rect;
                    if (layout.top - state->scrollY > client.bottom) { break; }
                    RECT visualRect = {
                        textLeft,
                        client.top + layout.top - state->scrollY,
                        textRight,
                        client.top + layout.bottom - state->scrollY
                    };
                    if (visualRect.bottom < client.top || visualRect.top > client.bottom) {
                        continue;
                    }
                    const LogLineParts& part = state->parts[index];
                    const bool selected = state->selection.rows.contains(static_cast<int>(index));
                    if (selected || part.error) {
                        Gdiplus::Graphics graphics(dc);
                        graphics.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
                        RECT row = {visualRect.left - 6, visualRect.top - 2, visualRect.right + 2, visualRect.bottom - 4};
                        Gdiplus::GraphicsPath path;
                        AddRoundedRect(path, row, 5);
                        Gdiplus::SolidBrush fill(selected ? Gdiplus::Color(255, 48, 48, 54) : Gdiplus::Color(255, 36, 26, 28));
                        graphics.FillPath(&fill, &path);
                    }

                    const int lineTop = visualRect.top;
                    if (!part.time.empty()) {
                        DrawTextBlock(dc, part.time, {visualRect.left, lineTop, visualRect.left + kLogTimeWidth, lineTop + 18},
                            RGB(124, 124, 132), font, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
                    }
                    if (!part.level.empty()) {
                        const RECT pill = {visualRect.left + kLogLevelLeft, lineTop + 1,
                            visualRect.left + kLogLevelLeft + kLogLevelWidth, lineTop + 18};
                        DrawRoundedPanel(dc, pill,
                            part.error ? Gdiplus::Color(255, 56, 37, 41) : Gdiplus::Color(255, 38, 38, 42),
                            part.error ? Gdiplus::Color(255, 56, 37, 41) : Gdiplus::Color(255, 38, 38, 42), 5);
                        DrawTextBlock(dc, part.level, pill, part.error ? RGB(255, 190, 198) : kMutedTextColor, levelFont,
                            DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                    }
                    RECT textRect = {
                        visualRect.left + kLogMessageLeft,
                        visualRect.top,
                        visualRect.right,
                        visualRect.bottom - 6
                    };
                    DrawTextBlock(
                        dc,
                        part.message,
                        textRect,
                        part.error ? RGB(255, 190, 198) : kTextColor,
                        font,
                        DT_LEFT | DT_WORDBREAK
                    );
                }
                SelectClipRgn(dc, nullptr);
                DeleteObject(clip);
                DeleteObject(levelFont);

                if (state->contentHeight > GetScrollVisibleEnd(client)) {
                    Gdiplus::Graphics graphics(dc);
                    graphics.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
                    RECT thumb = GetScrollbarThumb(client, state->contentHeight, state->scrollY);
                    Gdiplus::SolidBrush trackBrush(Gdiplus::Color(255, 39, 39, 43));
                    Gdiplus::SolidBrush thumbBrush(Gdiplus::Color(255, 86, 86, 92));
                    graphics.FillRectangle(
                        &trackBrush,
                        static_cast<INT>(client.right - 14),
                        static_cast<INT>(client.top + 8),
                        6,
                        static_cast<INT>(client.bottom - client.top - 16)
                    );
                    graphics.FillRectangle(
                        &thumbBrush,
                        static_cast<INT>(thumb.left),
                        static_cast<INT>(thumb.top),
                        static_cast<INT>(thumb.right - thumb.left),
                        static_cast<INT>(thumb.bottom - thumb.top)
                    );
                }

                DeleteObject(font);
            });
        }
        return 0;

    case WM_SIZE:
        if (state) {
            state->layouts.clear();
            InvalidateRect(window, nullptr, FALSE);
        }
        return 0;

    case WM_NCDESTROY:
        delete state;
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        return 0;
    }

    return DefWindowProcW(window, message, wParam, lParam);
}

// newVersion empty: "you're up to date"; otherwise asks to install it and returns the answer.
bool ShowAppVersionDialog(HWND owner, HINSTANCE instance, const std::wstring& newVersion) {
    auto* state = new DialogState{};
    state->instance = instance;
    state->owner = owner;
    state->currentVersion = YTD_APP_VERSION_WIDE;
    state->newVersion = newVersion;
    if (newVersion.empty()) {
        state->type = DialogType::Info;
        state->tone = MessageTone::Success;
        state->title = L"dialog.no_updates";
        state->subtitle = L"dialog.latest_version_installed";
    } else {
        state->type = DialogType::Confirmation;
        state->iconGlyph = L'\xE896';  // Download
        state->title = L"dialog.update_available";
        state->subtitle = L"tools.the_application_will_close_and_restart";
        state->primaryButtonText = L"dialog.update";
    }
    bool confirmed = false;
    state->savedResult = &confirmed;

    RECT frame = {0, 0, 520, VersionDialogClientHeight()};
    AdjustWindowRectEx(&frame, WS_POPUP | WS_CAPTION | WS_SYSMENU, FALSE, WS_EX_DLGMODALFRAME);
    ShowModal(state, frame.right - frame.left, frame.bottom - frame.top);
    return confirmed;
}

void SetToolDialogStatus(DialogState* state, wchar_t glyph, bool ready, const std::wstring& version,
    const std::filesystem::path& path) {
    state->iconGlyph = glyph;
    state->tone = ready ? MessageTone::Success : MessageTone::Warning;
    state->toolReady = ready;
    state->toolVersion = ready ? version : L"";
    state->toolPath = ready ? path : std::filesystem::path{};
}

bool ShowToolDialog(DialogState* state, int width) {
    bool saved = false;
    state->savedResult = &saved;
    RECT frame = {0, 0, width, ToolDialogClientHeight(state->type)};
    AdjustWindowRectEx(&frame, WS_POPUP | WS_CAPTION | WS_SYSMENU, FALSE, WS_EX_DLGMODALFRAME);
    ShowModal(state, frame.right - frame.left, frame.bottom - frame.top);
    return saved;
}

} // namespace

void ShowInfoDialog(HWND owner, HINSTANCE instance, const std::wstring& title, const std::wstring& message) {
    auto* state = new DialogState{};
    state->type = DialogType::Info;
    state->instance = instance;
    state->owner = owner;
    state->title = title;
    state->message = message;
    ShowModal(state, 560, 360);
}

void ShowErrorDialog(HWND owner, HINSTANCE instance, const std::wstring& title, const std::wstring& message) {
    auto* state = new DialogState{};
    state->type = DialogType::Error;
    state->instance = instance;
    state->owner = owner;
    state->title = title;
    state->message = ErrorDetails(message);
    ShowModal(state, 620, 420);
}

bool ShowToolReadinessDialog(HWND owner, HINSTANCE instance, ToolReadinessIssue issue) {
    const ToolReadinessDialogContent content = BuildToolReadinessDialogContent(issue);
    auto* state = new DialogState{};
    state->type = DialogType::Confirmation;
    state->instance = instance;
    state->owner = owner;
    state->title = content.title;
    state->subtitle = L"dialog.a_tool_required_for_this_action_is_missing";
    state->tone = MessageTone::Warning;
    state->message = content.message;
    state->primaryButtonText = content.openToolsText;
    state->cancelButtonText = content.cancelText;
    bool openTools = false;
    state->savedResult = &openTools;
    ShowModal(state, 620, 420);
    return openTools;
}

bool ShowAffectedFilesOverwriteDialog(
    HWND owner,
    HINSTANCE instance,
    const AffectedFilesPrompt& prompt,
    const std::vector<std::filesystem::path>& affectedFiles
) {
    if (affectedFiles.empty()) {
        return true;
    }

    auto* state = new DialogState{};
    state->type = DialogType::AffectedFiles;
    state->instance = instance;
    state->owner = owner;
    state->title = prompt.title;
    state->affectedPrompt = prompt;
    state->affectedFiles = affectedFiles;
    state->primaryButtonText = prompt.confirmText;
    state->cancelButtonText = L"dialog.cancel";
    bool confirmed = false;
    state->savedResult = &confirmed;

    HDC screen = GetDC(nullptr);
    RECT frame = {0, 0, kAffectedDialogWidth, AffectedDialogClientHeight(screen, state)};
    ReleaseDC(nullptr, screen);
    AdjustWindowRectEx(&frame, WS_POPUP | WS_CAPTION | WS_SYSMENU, FALSE, WS_EX_DLGMODALFRAME);
    ShowModal(state, frame.right - frame.left, frame.bottom - frame.top);
    return confirmed;
}

bool ShowAudioTracksDialog(
    HWND owner,
    HINSTANCE instance,
    const AudioTrackPickerSpec& spec,
    std::vector<bool>& selected
) {
    if (spec.items.empty()) {
        return false;
    }

    auto* state = new DialogState{};
    state->type = DialogType::AudioTracks;
    state->instance = instance;
    state->owner = owner;
    state->title = spec.windowTitle;
    state->audioTracksSpec = spec;
    if (selected.size() == spec.items.size()) {
        for (size_t i = 0; i < spec.items.size(); ++i) {
            state->audioTracksSpec.items[i].checked = selected[i];
        }
    }
    state->audioTracksSelection = &selected;
    bool confirmed = false;
    state->savedResult = &confirmed;

    const int clientWidth = spec.footerNote.empty() ? 540 : 570;
    RECT frame = {0, 0, clientWidth, AudioTracksDialogClientHeight(state)};
    AdjustWindowRectEx(&frame, WS_POPUP | WS_CAPTION | WS_SYSMENU, FALSE, WS_EX_DLGMODALFRAME);
    ShowModal(state, frame.right - frame.left, frame.bottom - frame.top);
    return confirmed;
}

void ShowLogsDialog(HWND owner, HINSTANCE instance, const std::wstring& logText) {
    auto* state = new DialogState{};
    state->type = DialogType::Logs;
    state->instance = instance;
    state->owner = owner;
    state->title = L"app.logs";
    state->iconGlyph = L'\xE8FD';  // BulletedList
    state->message = logText.empty() ? L"dialog.log_is_empty" : logText;
    ShowModal(state, 860, 560);
}

bool ShowSettingsDialog(
    HWND owner,
    HINSTANCE instance,
    const AppPaths& paths,
    AppConfig& config,
    SettingsInitialSection initialSection,
    Logger* logger
) {
    auto* state = new DialogState{};
    state->type = DialogType::Settings;
    state->logger = logger;
    state->instance = instance;
    state->owner = owner;
    state->title = L"app.settings";
    state->paths = paths.root().empty() ? nullptr : &paths;
    state->config = &config;
    state->workingConfig = config;
    state->originalUiLanguage = config.uiLanguage.empty() ? L"ru" : config.uiLanguage;
    state->uiLanguages = Localization::AvailableLanguages(paths);
    state->cookieBrowsers = DetectCookieBrowsers();
    state->settingsSection = ToSettingsSection(initialSection);
    bool saved = false;
    state->savedResult = &saved;
    ShowModal(state, kSettingsDialogWidth, kSettingsDialogHeight);
    return saved;
}

void ShowAboutDialog(HWND owner, HINSTANCE instance, const AppPaths& paths) {
    auto* state = new DialogState{};
    state->type = DialogType::About;
    state->instance = instance;
    state->owner = owner;
    state->paths = paths.root().empty() ? nullptr : &paths;
    state->title = L"dialog.about";
    state->message =
        L"YouTube Downloader\n\n"
        L"dialog.portable_win32_video_downloader_for_youtube"
        L"dialog.version_2" YTD_APP_VERSION_WIDE;
    ShowModal(state, 560, 360);
}

bool ShowFfmpegDialog(HWND owner, HINSTANCE instance, const AppPaths& paths, AppConfig& config) {
    auto* state = new DialogState{};
    state->type = DialogType::Ffmpeg;
    state->instance = instance;
    state->owner = owner;
    state->paths = paths.root().empty() ? nullptr : &paths;
    state->config = &config;
    const FfmpegStatus status = ResolveDialogFfmpegStatus(state);
    state->title = FfmpegDialogTitle(status);
    state->subtitle = L"dialog.ffmpeg_purpose";
    SetToolDialogStatus(state, L'\xE714', status.available, status.version, status.ffmpegExe);  // Video
    return ShowToolDialog(state, 620);
}

bool ShowWhisperDialog(HWND owner, HINSTANCE instance, const AppPaths& paths, AppConfig& config) {
    auto* state = new DialogState{};
    state->type = DialogType::Whisper;
    state->instance = instance;
    state->owner = owner;
    state->paths = paths.root().empty() ? nullptr : &paths;
    state->config = &config;
    const ToolInstallStatus status = state->paths ? WhisperManager::Resolve(*state->paths, config) : ToolInstallStatus{};
    const std::filesystem::path modelPath = ResolveDialogWhisperModelPath(state);
    const bool modelReady = IsRegularFile(modelPath);
    state->title = WhisperDialogTitle(status, modelReady);
    state->subtitle = L"dialog.whisper_purpose";
    SetToolDialogStatus(state, L'\xE720', status.installed, status.version, status.executable);  // Microphone
    state->tone = status.installed && modelReady ? MessageTone::Success : MessageTone::Warning;
    state->whisperModelPath = modelReady ? modelPath : std::filesystem::path{};
    if (status.installed) {
        state->whisperBackendText = WhisperStatusPillText(config, status, IsWhisperCudaCandidateAvailable());
    }
    return ShowToolDialog(state, 680);
}

bool ShowWhisperModelDialog(HWND owner, HINSTANCE instance, const AppPaths& paths, AppConfig& config) {
    auto* state = new DialogState{};
    state->type = DialogType::WhisperModel;
    state->instance = instance;
    state->owner = owner;
    state->paths = paths.root().empty() ? nullptr : &paths;
    state->config = &config;
    state->title = L"dialog.whisper_model";
    bool saved = false;
    state->savedResult = &saved;
    ShowModal(state, 760, 520);
    return saved;
}

bool ShowVotDialog(HWND owner, HINSTANCE instance, const AppPaths& paths, AppConfig& config) {
    auto* state = new DialogState{};
    state->type = DialogType::Vot;
    state->instance = instance;
    state->owner = owner;
    state->paths = paths.root().empty() ? nullptr : &paths;
    state->config = &config;
    const VotExeStatus status = state->paths
        ? VotExeManager::Resolve(*state->paths, config)
        : VotExeManager::ResolveUserPath(config.votExePath);
    state->title = VotDialogTitle(status);
    state->subtitle = L"dialog.vot_purpose";
    SetToolDialogStatus(state, L'\xE8C1', status.available, status.version, status.executable);  // Characters
    return ShowToolDialog(state, 620);
}

bool ShowDenoDialog(HWND owner, HINSTANCE instance, const AppPaths& paths, AppConfig& config) {
    auto* state = new DialogState{};
    state->type = DialogType::Deno;
    state->instance = instance;
    state->owner = owner;
    state->paths = paths.root().empty() ? nullptr : &paths;
    state->config = &config;
    const ToolInstallStatus status = state->paths ? DenoManager(*state->paths).Resolve(config) : ToolInstallStatus{};
    state->title = DenoDialogTitle(status);
    state->subtitle = L"dialog.deno_purpose";
    SetToolDialogStatus(state, L'\xE943', status.installed, status.version, status.executable);  // Code
    return ShowToolDialog(state, 620);
}

bool ShowDenoInstallProgress(HWND owner, HINSTANCE instance, const AppPaths& paths, AppConfig& config) {
    auto* state = new DialogState{};
    state->type = DialogType::Progress;
    state->progressMode = ProgressMode::DenoInstall;
    state->instance = instance;
    state->owner = owner;
    state->title = L"dialog.installing_deno";
    state->message = L"dialog.preparing";
    state->paths = &paths;
    state->config = &config;
    state->cancelEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    bool saved = false;
    state->savedResult = &saved;
    ShowModal(state, 560, 270);
    return saved;
}

bool ShowFfmpegInstallProgress(HWND owner, HINSTANCE instance, const AppPaths& paths, AppConfig& config) {
    auto* state = new DialogState{};
    state->type = DialogType::Progress;
    state->instance = instance;
    state->owner = owner;
    state->title = L"dialog.installing_ffmpeg";
    state->message = L"dialog.preparing";
    state->paths = &paths;
    state->config = &config;
    state->cancelEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    bool saved = false;
    state->savedResult = &saved;
    ShowModal(state, 560, 270);
    return saved;
}

bool ShowWhisperInstallProgress(HWND owner, HINSTANCE instance, const AppPaths& paths, AppConfig& config) {
    auto* state = new DialogState{};
    state->type = DialogType::Progress;
    state->progressMode = ProgressMode::WhisperInstall;
    state->instance = instance;
    state->owner = owner;
    state->title = L"dialog.installing_whisper_cpp";
    state->message = L"dialog.preparing";
    state->paths = &paths;
    state->config = &config;
    state->cancelEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    bool saved = false;
    state->savedResult = &saved;
    ShowModal(state, 560, 270);
    return saved;
}

bool ShowWhisperModelDownloadProgress(
    HWND owner,
    HINSTANCE instance,
    const AppPaths& paths,
    AppConfig& config,
    const WhisperModelInfo& model
) {
    auto* state = new DialogState{};
    state->type = DialogType::Progress;
    state->progressMode = ProgressMode::WhisperModelDownload;
    state->instance = instance;
    state->owner = owner;
    state->title = L"dialog.downloading_whisper_model";
    state->message = L"dialog.preparing";
    state->paths = &paths;
    state->config = &config;
    state->progressWhisperModel = model;
    state->cancelEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    bool saved = false;
    state->savedResult = &saved;
    ShowModal(state, 560, 270);
    return saved;
}

bool ShowVotInstallProgress(HWND owner, HINSTANCE instance, const AppPaths& paths, AppConfig& config) {
    auto* state = new DialogState{};
    state->type = DialogType::Progress;
    state->progressMode = ProgressMode::VotInstall;
    state->instance = instance;
    state->owner = owner;
    state->title = L"dialog.installing_vot_helper";
    state->message = L"dialog.preparing";
    state->paths = &paths;
    state->config = &config;
    state->cancelEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    bool saved = false;
    state->savedResult = &saved;
    ShowModal(state, 560, 270);
    return saved;
}

bool ShowAppUpdateProgress(HWND owner, HINSTANCE instance, const AppPaths& paths, const ReleaseAssetInfo& release) {
    auto* state = new DialogState{};
    state->type = DialogType::Progress;
    state->progressMode = ProgressMode::AppUpdate;
    state->instance = instance;
    state->owner = owner;
    state->title = L"dialog.application_update";
    state->message = L"dialog.preparing";
    state->paths = &paths;
    state->release = release;
    state->cancelEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    bool updated = false;
    state->savedResult = &updated;
    ShowModal(state, 560, 270);
    return updated;
}

bool OfferAppUpdate(HWND owner, HINSTANCE instance, const AppPaths& paths, const ReleaseAssetInfo& release, bool notifyWhenCurrent) {
    if (!release.found) {
        if (notifyWhenCurrent) {
            ShowInfoDialog(owner, instance, L"dialog.updates", L"dialog.youtubedownloader_exe_was_not_found_in_the_latest_releas");
        }
        return false;
    }

    if (!ShouldInstallAppUpdate(release)) {
        if (notifyWhenCurrent) {
            ShowAppVersionDialog(owner, instance, {});
        }
        return false;
    }

    if (!ShowAppVersionDialog(owner, instance, release.version)) {
        return false;
    }

    return ShowAppUpdateProgress(owner, instance, paths, release);
}

bool CheckAndOfferAppUpdate(HWND owner, HINSTANCE instance, const AppPaths& paths, bool notifyWhenCurrent) {
    try {
        const ReleaseAssetInfo release = AppUpdateService::CheckLatestRelease();
        return OfferAppUpdate(owner, instance, paths, release, notifyWhenCurrent);
    } catch (const std::exception& ex) {
        if (notifyWhenCurrent) {
            ShowErrorDialog(
                owner,
                instance,
                L"dialog.update_check_failed",
                LocalizedToolErrorText(ex.what())
            );
        }
    } catch (...) {
        if (notifyWhenCurrent) {
            ShowErrorDialog(owner, instance, L"dialog.update_check_failed", L"dialog.unknown_error");
        }
    }
    return false;
}
