#include "Application.h"

#include "AsyncWait.h"
#include "BackendText.h"
#include "DialogWindows.h"
#include "DownloadQueueStore.h"
#include "Localization.h"
#include "resource.h"
#include "TranscriptionClient.h"
#include "UiActions.h"
#include "UiRenderer.h"
#include "VoiceOverTranslationClient.h"
#include "YandexAuth.h"

#include <commctrl.h>
#include <dwmapi.h>
#include <gdiplus.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <windowsx.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <cwctype>
#include <filesystem>
#include <functional>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "gdiplus.lib")

namespace {

constexpr const wchar_t* kWindowClassName = L"YoutubeDownloaderWin32Class";
constexpr const wchar_t* kButtonClassName = L"YoutubeDownloaderButtonClass";
constexpr const wchar_t* kQueueErrorMenuClassName = L"YoutubeDownloaderQueueErrorMenu";
constexpr const wchar_t* kEditContextMenuClassName = L"YoutubeDownloaderEditContextMenu";
constexpr int kInitialWindowWidth = 1000;
constexpr int kInitialWindowHeight = 640;
constexpr COLORREF kBackgroundColor = RGB(20, 20, 22);
constexpr COLORREF kPanelColor = RGB(28, 28, 31);
constexpr COLORREF kInputColor = RGB(25, 25, 28);
constexpr COLORREF kTextColor = RGB(242, 242, 242);
constexpr COLORREF kMutedTextColor = RGB(172, 172, 178);
constexpr UINT kMsgToolCheckComplete = WM_APP + 1;
constexpr UINT kMsgPreviewComplete = WM_APP + 2;
constexpr UINT kMsgAppUpdateCheckComplete = WM_APP + 3;
constexpr UINT kMsgPostProcessingProgress = WM_APP + 4;
constexpr UINT kMsgPostProcessingComplete = WM_APP + 5;
constexpr UINT_PTR kQueueRefreshTimer = 1;
constexpr UINT_PTR kStatusRestoreTimer = 2;
constexpr UINT_PTR kPreviewLoadingTimer = 3;
constexpr UINT kStatusRestoreDelayMs = 3000;
constexpr UINT kPreviewLoadingDelayMs = 500;
constexpr int kQueueRowHeight = 92;
constexpr int kQueueRowGap = 10;
constexpr int kQueueActionCancel = 1;
constexpr int kQueueActionRetry = 2;
constexpr int kQueueActionDelete = 3;
constexpr int kQueueActionTranscribe = 4;
constexpr int kQueueActionTranslate = 5;

enum ControlId {
    IdUrlEdit = 1001,
    IdPasteButton = 1002,
    IdChooseFolderButton = 1003,
    IdDownloadButton = 1004,
    IdClearButton = 1005,
    IdSettingsButton = 1006,
    IdClearFinishedButton = 1007,
    IdLogsButton = 1008,
    IdOpenFolderButton = 1009
};

struct ButtonState {
    int commandId = 0;
    bool primary = false;
    bool onPanel = false;
    bool hot = false;
    bool pressed = false;
    bool enabled = true;
    std::wstring textKey;
    std::wstring text;
};

struct QueueErrorMenuState {
    HWND owner = nullptr;
    std::wstring errorText;
    bool hot = false;
};

struct EditContextMenuState {
    HWND owner = nullptr;
    HWND edit = nullptr;
    std::vector<EditContextMenuItem> items;
    UINT hotItemId = 0;
};

struct EditSubclassState {
    HWND owner = nullptr;
    HINSTANCE instance = nullptr;
};

enum class QueueIcon { Pause, Play, Stop, Close, Captions, Translate };

struct QueueActionRect {
    int action = 0;
    QueueIcon icon = QueueIcon::Close;
    const wchar_t* tooltip = L"";
    bool corner = false;        // the small remove cross in the row's top-right corner; other actions are accent icons
    RECT rect = {};
};

class UniqueHandle {
public:
    explicit UniqueHandle(HANDLE handle = nullptr) : m_handle(handle) {}
    ~UniqueHandle() {
        if (m_handle && m_handle != INVALID_HANDLE_VALUE) {
            CloseHandle(m_handle);
        }
    }

    UniqueHandle(const UniqueHandle&) = delete;
    UniqueHandle& operator=(const UniqueHandle&) = delete;

    HANDLE get() const { return m_handle; }

private:
    HANDLE m_handle = nullptr;
};

void StopAndJoin(std::jthread& worker) {
    if (!worker.joinable()) {
        return;
    }
    worker.request_stop();
    worker.join();
}

ButtonState* GetButtonState(HWND button) {
    return reinterpret_cast<ButtonState*>(GetWindowLongPtrW(button, GWLP_USERDATA));
}

void RelocalizeButton(HWND button) {
    ButtonState* state = GetButtonState(button);
    if (!state || state->textKey.empty()) {
        return;
    }
    state->text = Localization::UiText(state->textKey);
    InvalidateRect(button, nullptr, TRUE);
}

void UpdateTooltipText(HWND tooltip, HWND owner, HWND tool, const std::wstring& text) {
    if (!tooltip || !tool) {
        return;
    }
    TOOLINFOW info = {};
    info.cbSize = sizeof(info);
    info.uFlags = TTF_IDISHWND;
    info.hwnd = owner;
    info.uId = reinterpret_cast<UINT_PTR>(tool);
    info.lpszText = const_cast<LPWSTR>(text.c_str());
    SendMessageW(tooltip, TTM_UPDATETIPTEXTW, 0, reinterpret_cast<LPARAM>(&info));
}

HWND CreateChild(HWND parent, const wchar_t* className, const wchar_t* text, DWORD style, DWORD exStyle, int id) {
    const std::wstring translated = Localization::UiText(text);
    return CreateWindowExW(
        exStyle,
        className,
        translated.c_str(),
        WS_CHILD | WS_VISIBLE | style,
        0,
        0,
        10,
        10,
        parent,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
        GetModuleHandleW(nullptr),
        nullptr
    );
}

void EnableDarkTitleBar(HWND window) {
    BOOL enabled = TRUE;
    constexpr DWORD kDwmUseImmersiveDarkMode = 20;
    if (FAILED(DwmSetWindowAttribute(window, kDwmUseImmersiveDarkMode, &enabled, sizeof(enabled)))) {
        constexpr DWORD kDwmUseImmersiveDarkModeBefore20H1 = 19;
        DwmSetWindowAttribute(window, kDwmUseImmersiveDarkModeBefore20H1, &enabled, sizeof(enabled));
    }
}

std::filesystem::path GetExecutableRoot() {
    std::wstring buffer(MAX_PATH, L'\0');
    DWORD size = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    while (size == buffer.size()) {
        buffer.resize(buffer.size() * 2, L'\0');
        size = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    }
    buffer.resize(size);
    return std::filesystem::path(buffer).parent_path();
}

std::wstring TaskStateText(DownloadTaskState state) {
    switch (state) {
    case DownloadTaskState::Queued:
        return L"app.queued";
    case DownloadTaskState::Preparing:
        return L"app.preparing";
    case DownloadTaskState::Downloading:
        return L"app.downloading";
    case DownloadTaskState::Merging:
        return L"ytdlp.merging";
    case DownloadTaskState::Completed:
        return L"app.done";
    case DownloadTaskState::Failed:
        return L"app.error";
    case DownloadTaskState::Canceled:
        return L"app.paused";
    }
    return L"";
}

bool IsRunningTaskState(DownloadTaskState state) {
    return state == DownloadTaskState::Queued ||
           state == DownloadTaskState::Preparing ||
           state == DownloadTaskState::Downloading || state == DownloadTaskState::Merging;
}

std::filesystem::path FirstExistingMediaOutput(const DownloadTaskSnapshot& task) {
    return FindExistingMediaFileForTask(task.outputFiles, task.request.outputDirectory, task.request.url);
}

std::wstring BuildMissingMediaFileMessage(const DownloadTaskSnapshot& task) {
    std::wstring message =
        L"app.failed_to_find_the_downloaded_media_file_for_this_task"
        L"app.task" + (task.title.empty() ? task.request.url : task.title) + L"\n";
    if (!task.request.url.empty()) {
        message += L"app.url" + task.request.url + L"\n";
    }
    if (task.outputFiles.empty()) {
        message +=
            L"app.the_queue_entry_has_no_output_file_path_yt_dlp_may_have";
    } else {
        message += L"app.checked_paths";
        for (const std::filesystem::path& path : task.outputFiles) {
            message += L"- " + path.wstring() + L"\n";
        }
        message += L"app.check_that_the_file_was_not_deleted_moved_or_renamed_aft";
    }
    return message;
}

QueueTaskActionInput BuildQueueActionInputForTask(
    const DownloadTaskSnapshot& task,
    bool postProcessingBusy
) {
    QueueTaskActionInput input;
    input.completed = task.state == DownloadTaskState::Completed;
    input.failedOrCanceled = task.state == DownloadTaskState::Failed ||
        task.state == DownloadTaskState::Canceled;
    input.hasOutputFile = !FirstExistingMediaOutput(task).empty();
    input.hasSourceUrl = !task.request.url.empty();
    input.postProcessingBusy = postProcessingBusy;
    return input;
}

int QueueActionId(QueueTaskAction action) {
    switch (action) {
    case QueueTaskAction::Transcribe:
        return kQueueActionTranscribe;
    case QueueTaskAction::Translate:
        return kQueueActionTranslate;
    case QueueTaskAction::Retry:
        return kQueueActionRetry;
    case QueueTaskAction::Clear:
        return kQueueActionDelete;
    case QueueTaskAction::CancelPostProcessing:
        return kQueueActionCancel;
    case QueueTaskAction::None:
        return 0;
    }
    return 0;
}

QueueTaskAction QueueTaskActionFromId(int action) {
    switch (action) {
    case kQueueActionTranscribe:
        return QueueTaskAction::Transcribe;
    case kQueueActionTranslate:
        return QueueTaskAction::Translate;
    case kQueueActionRetry:
        return QueueTaskAction::Retry;
    case kQueueActionDelete:
        return QueueTaskAction::Clear;
    case kQueueActionCancel:
        return QueueTaskAction::CancelPostProcessing;
    default:
        return QueueTaskAction::None;
    }
}

std::vector<QueueActionRect> BuildQueueActionRects(
    const RECT& row,
    const DownloadTaskSnapshot& task,
    bool postProcessingBusy
) {
    std::vector<QueueActionRect> actions;
    if (IsRunningTaskState(task.state)) {
        // Canceling keeps partial files and Resume continues them, so it reads as a pause.
        actions.push_back({kQueueActionCancel, QueueIcon::Pause, L"app.pause_download_tip"});
    } else {
        const bool completed = task.state == DownloadTaskState::Completed;
        for (const QueueTaskActionItem& item : BuildQueueTaskActions(BuildQueueActionInputForTask(task, postProcessingBusy))) {
            switch (item.action) {
            case QueueTaskAction::Transcribe:
                actions.push_back({kQueueActionTranscribe, QueueIcon::Captions, L"app.transcribe_tip"});
                break;
            case QueueTaskAction::Translate:
                actions.push_back({kQueueActionTranslate, QueueIcon::Translate, L"app.translate_tip"});
                break;
            case QueueTaskAction::Retry:
                actions.push_back({kQueueActionRetry, QueueIcon::Play, L"app.resume_download_tip"});
                break;
            case QueueTaskAction::CancelPostProcessing:
                actions.push_back({kQueueActionCancel, QueueIcon::Stop, L"app.stop_processing_tip"});
                break;
            case QueueTaskAction::Clear:
                actions.push_back({kQueueActionDelete, QueueIcon::Close,
                    completed ? L"app.close_task_tip" : L"app.delete_task_tip", true});
                break;
            case QueueTaskAction::None:
                break;
            }
        }
    }

    // Icons end left of the corner cross even when it is absent, so they keep their place across states.
    constexpr int iconWidth = 30;
    constexpr int gap = 6;
    int iconCount = 0;
    for (const QueueActionRect& action : actions) {
        iconCount += action.corner ? 0 : 1;
    }
    int left = row.right - 38 - iconCount * iconWidth - std::max(0, iconCount - 1) * gap;
    for (QueueActionRect& action : actions) {
        if (action.corner) {
            action.rect = {row.right - 24, row.top + 4, row.right - 4, row.top + 24};
        } else {
            action.rect = {left, row.top + 5, left + iconWidth, row.top + 33};
            left += iconWidth + gap;
        }
    }
    return actions;
}

RECT QueueActionTextBounds(const RECT& row, const std::vector<QueueActionRect>& actions) {
    if (actions.empty()) {
        return {row.right - 12, row.top + 12, row.right - 12, row.top + 38};
    }
    int left = actions.front().rect.left;
    for (const QueueActionRect& action : actions) {
        left = std::min(left, static_cast<int>(action.rect.left));
    }
    return {left, row.top + 12, row.right - 12, row.top + 38};
}

void AddRoundedRect(Gdiplus::GraphicsPath& path, const RECT& rect, int radius) {
    const int diameter = radius * 2;
    path.AddArc(rect.left, rect.top, diameter, diameter, 180.0f, 90.0f);
    path.AddArc(rect.right - diameter, rect.top, diameter, diameter, 270.0f, 90.0f);
    path.AddArc(rect.right - diameter, rect.bottom - diameter, diameter, diameter, 0.0f, 90.0f);
    path.AddArc(rect.left, rect.bottom - diameter, diameter, diameter, 90.0f, 90.0f);
    path.CloseFigure();
}

void DrawTextBlock(HDC dc, const std::wstring& text, RECT rect, COLORREF color, HFONT font, UINT format) {
    const std::wstring translated = Localization::UiText(text);
    HFONT oldFont = reinterpret_cast<HFONT>(SelectObject(dc, font));
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color);
    DrawTextW(dc, translated.c_str(), -1, &rect, format | DT_NOPREFIX);
    SelectObject(dc, oldFont);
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

    paintContent(bufferDc, client);
    BitBlt(screenDc, 0, 0, width, height, bufferDc, 0, 0, SRCCOPY);

    SelectObject(bufferDc, oldBitmap);
    DeleteObject(bitmap);
    DeleteDC(bufferDc);
    EndPaint(window, &paint);
}

HFONT CreateUiFont(int height, int weight = FW_NORMAL) {
    LOGFONTW font = {};
    font.lfHeight = height;
    font.lfWeight = weight;
    wcscpy_s(font.lfFaceName, L"Segoe UI");
    return CreateFontIndirectW(&font);
}

std::wstring BuildTaskDetails(const DownloadTaskSnapshot& task, const DownloadStatistics& statistics) {
    if (task.state == DownloadTaskState::Merging) { return L"ytdlp.download_complete_100"; }
    std::vector<std::wstring> parts;
    if (!task.mediaKind.empty()) {
        parts.push_back(task.mediaKind == L"audio" ? L"app.audio" : L"app.video");
    }
    if (!task.extension.empty()) {
        parts.push_back(task.extension);
    }
    if (task.mediaKind == L"video" && !task.resolution.empty()) {
        parts.push_back(task.resolution);
    }
    if (statistics.totalBytes > 0) {
        parts.push_back(FormatBytes(task.downloadedBytes) + L" / " +
            (task.totalBytesEstimated ? L"≈ " : L"") + FormatBytes(std::max(task.downloadedBytes, statistics.totalBytes)));
    } else if (task.downloadedBytes > 0) {
        parts.push_back(FormatBytes(task.downloadedBytes));
    }
    if (statistics.speedBytesPerSecond > 0) {
        parts.push_back(FormatBytes(statistics.speedBytesPerSecond) + L"/s");
    }
    if (statistics.etaSeconds > 0) {
        parts.push_back(L"ETA " + FormatDuration(statistics.etaSeconds));
    }

    std::wstring details;
    for (const std::wstring& part : parts) {
        if (!details.empty()) {
            details += L" · ";
        }
        details += part;
    }
    return details;
}

std::wstring BuildToolReadyStatus(const ToolInstallStatus& ytDlpStatus, const FfmpegStatus& ffmpeg) {
    std::wstring status = ytDlpStatus.installed ? L"app.youtube_dlp_ready" : L"app.youtube_dlp_not_found";
    if (ytDlpStatus.installed && !ytDlpStatus.version.empty()) {
        status += L" (" + ytDlpStatus.version + L")";
    }
    if (ffmpeg.available) {
        status += L"app.ffmpeg_found";
    }
    return status;
}

std::wstring CurrentUtcTimestamp() {
    SYSTEMTIME now = {};
    GetSystemTime(&now);
    wchar_t buffer[32] = {};
    swprintf_s(
        buffer,
        L"%04u-%02u-%02uT%02u:%02u:%02uZ",
        now.wYear,
        now.wMonth,
        now.wDay,
        now.wHour,
        now.wMinute,
        now.wSecond
    );
    return buffer;
}

size_t CountTasksInState(const std::vector<DownloadTaskSnapshot>& tasks, DownloadTaskState state) {
    return static_cast<size_t>(std::count_if(tasks.begin(), tasks.end(), [state](const DownloadTaskSnapshot& task) {
        return task.state == state;
    }));
}

RECT QueuePanelRectForClient(const RECT& client) {
    return {20, 334, client.right - 20, client.bottom - 20};
}

RECT QueueRowRectAt(const RECT& queueRect, int index) {
    const int y = queueRect.top + 18 + (index * (kQueueRowHeight + kQueueRowGap));
    return {queueRect.left + 16, y, queueRect.right - 32, y + kQueueRowHeight};
}

int QueueVisibleRowCount(const RECT& queueRect) {
    const int availableHeight = std::max(0, static_cast<int>(queueRect.bottom - 16 - (queueRect.top + 18)));
    return std::max(1, (availableHeight + kQueueRowGap) / (kQueueRowHeight + kQueueRowGap));
}

int QueueMaxScrollOffset(const RECT& queueRect, size_t taskCount) {
    return std::max(0, static_cast<int>(taskCount) - QueueVisibleRowCount(queueRect));
}

RECT QueueScrollbarTrackRect(const RECT& queueRect) {
    return {queueRect.right - 20, queueRect.top + 18, queueRect.right - 12, queueRect.bottom - 16};
}

RECT QueueScrollbarThumbRect(const RECT& queueRect, size_t taskCount, int scrollOffset) {
    const RECT track = QueueScrollbarTrackRect(queueRect);
    const int trackHeight = std::max(1, static_cast<int>(track.bottom - track.top));
    const int visibleRows = QueueVisibleRowCount(queueRect);
    const int totalRows = std::max(1, static_cast<int>(taskCount));
    const int thumbHeight = std::clamp((trackHeight * visibleRows) / totalRows, 28, trackHeight);
    const int maxOffset = std::max(1, totalRows - visibleRows);
    const int maxTravel = std::max(0, trackHeight - thumbHeight);
    const int thumbTop = track.top + (std::clamp(scrollOffset, 0, maxOffset) * maxTravel) / maxOffset;
    return {track.left, thumbTop, track.right, thumbTop + thumbHeight};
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

// Outlines follow Tabler Icons (MIT) on their 24-unit grid (translate redrawn as a plainer 文A);
// play, pause and stop are filled to read bolder.
void DrawQueueIcon(Gdiplus::Graphics& graphics, QueueIcon icon, const RECT& box, float size, COLORREF color) {
    const Gdiplus::GraphicsState saved = graphics.Save();
    graphics.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    graphics.TranslateTransform(
        (box.left + box.right - size) / 2.0f,
        (box.top + box.bottom - size) / 2.0f);
    graphics.ScaleTransform(size / 24.0f, size / 24.0f);

    const Gdiplus::Color ink(255, GetRValue(color), GetGValue(color), GetBValue(color));
    Gdiplus::Pen pen(ink, icon == QueueIcon::Close ? 2.75f : 2.0f);
    pen.SetLineCap(Gdiplus::LineCapRound, Gdiplus::LineCapRound, Gdiplus::DashCapRound);
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    Gdiplus::SolidBrush brush(ink);
    Gdiplus::GraphicsPath path;
    auto roundedBox = [&path](float x, float y, float w, float h, float r) {
        path.StartFigure();
        path.AddArc(x, y, 2 * r, 2 * r, 180.0f, 90.0f);
        path.AddArc(x + w - 2 * r, y, 2 * r, 2 * r, 270.0f, 90.0f);
        path.AddArc(x + w - 2 * r, y + h - 2 * r, 2 * r, 2 * r, 0.0f, 90.0f);
        path.AddArc(x, y + h - 2 * r, 2 * r, 2 * r, 90.0f, 90.0f);
        path.CloseFigure();
    };
    auto letterC = [&path](float right) {  // "c" of the CC badge, 3 units wide
        path.StartFigure();
        path.AddArc(right - 3.0f, 9.0f, 3.0f, 3.0f, 0.0f, -180.0f);
        path.AddArc(right - 3.0f, 12.0f, 3.0f, 3.0f, 180.0f, -180.0f);
    };

    switch (icon) {
    case QueueIcon::Pause:
        roundedBox(6.0f, 5.0f, 4.0f, 14.0f, 1.0f);
        roundedBox(14.0f, 5.0f, 4.0f, 14.0f, 1.0f);
        graphics.FillPath(&brush, &path);
        break;
    case QueueIcon::Play: {
        const Gdiplus::PointF points[] = {{7.0f, 4.0f}, {7.0f, 20.0f}, {20.0f, 12.0f}};
        path.AddPolygon(points, 3);
        graphics.FillPath(&brush, &path);
        graphics.DrawPath(&pen, &path);  // rounds the corners
        break;
    }
    case QueueIcon::Stop:
        roundedBox(6.0f, 6.0f, 12.0f, 12.0f, 2.0f);
        graphics.FillPath(&brush, &path);
        break;
    case QueueIcon::Close:
        graphics.DrawLine(&pen, 18.0f, 6.0f, 6.0f, 18.0f);
        graphics.DrawLine(&pen, 6.0f, 6.0f, 18.0f, 18.0f);
        break;
    case QueueIcon::Captions:
        roundedBox(3.0f, 5.0f, 18.0f, 14.0f, 2.0f);
        letterC(10.0f);
        letterC(17.0f);
        graphics.DrawPath(&pen, &path);
        break;
    case QueueIcon::Translate:
        path.AddLine(8.0f, 2.5f, 8.0f, 5.0f);
        path.StartFigure();
        path.AddLine(3.0f, 5.0f, 13.0f, 5.0f);
        path.StartFigure();
        path.AddBezier(10.5f, 5.0f, 10.0f, 9.0f, 7.5f, 12.5f, 3.5f, 14.0f);
        path.StartFigure();
        path.AddBezier(5.5f, 5.0f, 6.0f, 9.0f, 8.5f, 12.5f, 12.5f, 14.0f);
        path.StartFigure();
        path.AddLine(12.0f, 21.0f, 16.5f, 11.0f);
        path.AddLine(16.5f, 11.0f, 21.0f, 21.0f);
        path.StartFigure();
        path.AddLine(13.8f, 17.0f, 19.2f, 17.0f);
        graphics.DrawPath(&pen, &path);
        break;
    }
    graphics.Restore(saved);
}

void DrawQueueActionButton(HDC dc, const QueueActionRect& action, bool hot) {
    Gdiplus::Graphics graphics(dc);
    graphics.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
    Gdiplus::GraphicsPath path;
    COLORREF iconColor = kTextColor;
    if (action.corner) {
        if (hot) {
            AddRoundedRect(path, action.rect, 5);
            Gdiplus::SolidBrush fill(Gdiplus::Color(255, 55, 55, 61));
            graphics.FillPath(&fill, &path);
        } else {
            iconColor = RGB(138, 138, 146);
        }
    } else {
        AddRoundedRect(path, action.rect, 7);
        Gdiplus::SolidBrush fill(hot ? Gdiplus::Color(255, 245, 91, 104) : Gdiplus::Color(255, 232, 72, 85));
        graphics.FillPath(&fill, &path);
    }

    DrawQueueIcon(graphics, action.icon, action.rect, action.corner ? 12.0f : 18.0f, iconColor);
}

bool DrawImageCover(HDC dc, const RECT& target, const std::filesystem::path& imagePath, int radius) {
    std::error_code ec;
    if (imagePath.empty() || !std::filesystem::is_regular_file(imagePath, ec)) {
        return false;
    }

    Gdiplus::Image image(imagePath.wstring().c_str());
    if (image.GetLastStatus() != Gdiplus::Ok || image.GetWidth() == 0 || image.GetHeight() == 0) {
        return false;
    }

    Gdiplus::Graphics graphics(dc);
    graphics.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    graphics.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);

    Gdiplus::GraphicsPath clipPath;
    AddRoundedRect(clipPath, target, radius);
    Gdiplus::Region clipRegion(&clipPath);
    graphics.SetClip(&clipRegion, Gdiplus::CombineModeReplace);

    const double targetWidth = static_cast<double>(target.right - target.left);
    const double targetHeight = static_cast<double>(target.bottom - target.top);
    const double sourceWidth = static_cast<double>(image.GetWidth());
    const double sourceHeight = static_cast<double>(image.GetHeight());
    const double targetRatio = targetWidth / targetHeight;
    const double sourceRatio = sourceWidth / sourceHeight;

    Gdiplus::REAL srcX = 0.0f;
    Gdiplus::REAL srcY = 0.0f;
    Gdiplus::REAL srcWidth = static_cast<Gdiplus::REAL>(sourceWidth);
    Gdiplus::REAL srcHeight = static_cast<Gdiplus::REAL>(sourceHeight);
    if (sourceRatio > targetRatio) {
        srcWidth = static_cast<Gdiplus::REAL>(sourceHeight * targetRatio);
        srcX = static_cast<Gdiplus::REAL>((sourceWidth - srcWidth) / 2.0);
    } else {
        srcHeight = static_cast<Gdiplus::REAL>(sourceWidth / targetRatio);
        srcY = static_cast<Gdiplus::REAL>((sourceHeight - srcHeight) / 2.0);
    }

    graphics.DrawImage(
        &image,
        Gdiplus::RectF(
            static_cast<Gdiplus::REAL>(target.left),
            static_cast<Gdiplus::REAL>(target.top),
            static_cast<Gdiplus::REAL>(target.right - target.left),
            static_cast<Gdiplus::REAL>(target.bottom - target.top)
        ),
        srcX,
        srcY,
        srcWidth,
        srcHeight,
        Gdiplus::UnitPixel
    );
    graphics.ResetClip();
    return true;
}

void DrawThumbnailPlaceholder(HDC dc, const RECT& rect) {
    Gdiplus::Graphics graphics(dc);
    graphics.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
    Gdiplus::GraphicsPath path;
    AddRoundedRect(path, rect, 8);
    Gdiplus::SolidBrush fill(Gdiplus::Color(255, 35, 35, 38));
    Gdiplus::Pen border(Gdiplus::Color(255, 46, 46, 50), 1.0f);
    graphics.FillPath(&fill, &path);
    graphics.DrawPath(&border, &path);
}

HWND CreateTooltipWindow(HWND parent) {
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
    SendMessageW(tooltip, TTM_SETDELAYTIME, TTDT_INITIAL, 500);
    SendMessageW(tooltip, TTM_SETDELAYTIME, TTDT_RESHOW, 100);
    SendMessageW(tooltip, TTM_SETDELAYTIME, TTDT_AUTOPOP, 10000);
    SendMessageW(tooltip, TTM_SETMAXTIPWIDTH, 0, 360);
    SendMessageW(tooltip, TTM_SETTIPBKCOLOR, RGB(35, 35, 38), 0);
    SendMessageW(tooltip, TTM_SETTIPTEXTCOLOR, kTextColor, 0);
    SendMessageW(tooltip, TTM_ACTIVATE, TRUE, 0);
    SetWindowPos(tooltip, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    return tooltip;
}

void AddTooltip(HWND tooltip, HWND parent, HWND tool, const wchar_t* text) {
    if (!tooltip || !tool || !text) {
        return;
    }
    TOOLINFOW info = {};
    info.cbSize = TooltipInfoSize();
    info.uFlags = TTF_IDISHWND | TTF_TRANSPARENT;
    info.hwnd = parent;
    info.uId = reinterpret_cast<UINT_PTR>(tool);
    info.lpszText = const_cast<LPWSTR>(text);
    SendMessageW(tooltip, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&info));
}

// One tooltip tool follows the hovered queue action; an empty rect hides it.
constexpr UINT_PTR kQueueActionToolId = 1;

void SetQueueActionTooltip(HWND tooltip, HWND owner, const RECT& rect, const std::wstring& text) {
    if (!tooltip) {
        return;
    }
    TOOLINFOW info = {};
    info.cbSize = TooltipInfoSize();
    info.hwnd = owner;
    info.uId = kQueueActionToolId;
    info.rect = rect;
    info.lpszText = const_cast<LPWSTR>(text.c_str());
    SendMessageW(tooltip, TTM_POP, 0, 0);
    SendMessageW(tooltip, TTM_NEWTOOLRECTW, 0, reinterpret_cast<LPARAM>(&info));
    SendMessageW(tooltip, TTM_UPDATETIPTEXTW, 0, reinterpret_cast<LPARAM>(&info));
}

void CachePreviewThumbnailTree(YtDlpClient& client, VideoPreview& preview, HANDLE cancelEvent, Logger* logger) {
    if (cancelEvent && WaitForSingleObject(cancelEvent, 0) == WAIT_OBJECT_0) {
        return;
    }
    if (!preview.id.empty()) {
        try {
            preview.cachedThumbnailPath = client.CacheThumbnail(preview, cancelEvent);
        } catch (const std::exception& ex) {
            preview.cachedThumbnailPath.clear();
            if (logger && (!cancelEvent || WaitForSingleObject(cancelEvent, 0) != WAIT_OBJECT_0)) {
                logger->Error(L"Thumbnail failed: id=" + preview.id + L" error=" + Utf8ToWide(ex.what()));
            }
        }
    }
    for (VideoPreview& entry : preview.entries) {
        if (cancelEvent && WaitForSingleObject(cancelEvent, 0) == WAIT_OBJECT_0) {
            return;
        }
        CachePreviewThumbnailTree(client, entry, cancelEvent, logger);
    }
}

LRESULT CALLBACK QueueErrorMenuProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    QueueErrorMenuState* state = reinterpret_cast<QueueErrorMenuState*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        const CREATESTRUCTW* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        state = static_cast<QueueErrorMenuState*>(create->lpCreateParams);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
        return TRUE;
    }

    switch (message) {
    case WM_ERASEBKGND:
        return 1;

    case WM_MOUSEMOVE:
        if (state && !state->hot) {
            state->hot = true;
            TRACKMOUSEEVENT track = {};
            track.cbSize = sizeof(track);
            track.dwFlags = TME_LEAVE;
            track.hwndTrack = window;
            TrackMouseEvent(&track);
            InvalidateRect(window, nullptr, FALSE);
        }
        return 0;

    case WM_MOUSELEAVE:
        if (state && state->hot) {
            state->hot = false;
            InvalidateRect(window, nullptr, FALSE);
        }
        return 0;

    case WM_PAINT:
        PaintBuffered(window, [state](HDC dc, const RECT& client) {
            const std::vector<UiRenderer::PopupMenuItem> items = {
                {1, L"app.copy_error", false}
            };
            UiRenderer::DrawPopupMenu(dc, client, items, state && state->hot ? 1 : 0);
        });
        return 0;

    case WM_LBUTTONUP:
        if (state && !state->errorText.empty()) {
            CopyTextToClipboard(state->owner ? state->owner : window, state->errorText);
        }
        DestroyWindow(window);
        return 0;

    case WM_KEYDOWN:
        if (wParam == VK_ESCAPE) {
            DestroyWindow(window);
            return 0;
        }
        if (wParam == VK_RETURN || wParam == VK_SPACE) {
            if (state && !state->errorText.empty()) {
                CopyTextToClipboard(state->owner ? state->owner : window, state->errorText);
            }
            DestroyWindow(window);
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

void ExecuteEditContextCommand(HWND edit, UINT commandId) {
    if (!IsWindow(edit)) {
        return;
    }

    switch (commandId) {
    case IdEditMenuUndo:
        SendMessageW(edit, EM_UNDO, 0, 0);
        break;
    case IdEditMenuCut:
        SendMessageW(edit, WM_CUT, 0, 0);
        break;
    case IdEditMenuCopy:
        SendMessageW(edit, WM_COPY, 0, 0);
        break;
    case IdEditMenuPaste:
        SendMessageW(edit, WM_PASTE, 0, 0);
        break;
    case IdEditMenuDelete:
        SendMessageW(edit, WM_CLEAR, 0, 0);
        break;
    case IdEditMenuSelectAll:
        SendMessageW(edit, EM_SETSEL, 0, -1);
        break;
    default:
        break;
    }
}

void ShowEditContextMenu(HWND owner, HINSTANCE instance, HWND edit, POINT screenPoint) {
    if (!IsWindow(edit)) {
        return;
    }

    DWORD selection = static_cast<DWORD>(SendMessageW(edit, EM_GETSEL, 0, 0));
    const bool hasSelection = LOWORD(selection) != HIWORD(selection);
    const bool hasText = GetWindowTextLengthW(edit) > 0;
    const bool canUndo = SendMessageW(edit, EM_CANUNDO, 0, 0) != 0;
    const bool canPaste = IsClipboardFormatAvailable(CF_UNICODETEXT) != 0;

    auto* state = new EditContextMenuState{};
    state->owner = owner;
    state->edit = edit;
    state->items = BuildEditContextMenuItems(canUndo, hasSelection, canPaste, hasText);

    constexpr int menuWidth = 180;
    const int menuHeight = EditContextMenuHeight(state->items);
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
        kEditContextMenuClassName,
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

LRESULT CALLBACK EditContextMenuProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    EditContextMenuState* state = reinterpret_cast<EditContextMenuState*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        const CREATESTRUCTW* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        state = static_cast<EditContextMenuState*>(create->lpCreateParams);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
        return TRUE;
    }

    switch (message) {
    case WM_ERASEBKGND:
        return 1;

    case WM_MOUSEMOVE:
        if (state) {
            const UINT hot = HitTestEditContextMenuItem(state->items, GET_Y_LPARAM(lParam));
            if (hot != state->hotItemId) {
                state->hotItemId = hot;
                InvalidateRect(window, nullptr, FALSE);
            }
            TRACKMOUSEEVENT track = {};
            track.cbSize = sizeof(track);
            track.dwFlags = TME_LEAVE;
            track.hwndTrack = window;
            TrackMouseEvent(&track);
        }
        return 0;

    case WM_MOUSELEAVE:
        if (state && state->hotItemId != 0) {
            state->hotItemId = 0;
            InvalidateRect(window, nullptr, FALSE);
        }
        return 0;

    case WM_PAINT:
        PaintBuffered(window, [state](HDC dc, const RECT& client) {
            std::vector<UiRenderer::PopupMenuItem> items;
            if (state) {
                items.reserve(state->items.size());
                for (const EditContextMenuItem& item : state->items) {
                    items.push_back({item.id, item.text, item.separator, item.enabled});
                }
            }
            UiRenderer::DrawPopupMenu(dc, client, items, state ? state->hotItemId : 0);
        });
        return 0;

    case WM_LBUTTONUP:
        if (state) {
            const UINT commandId = HitTestEditContextMenuItem(state->items, GET_Y_LPARAM(lParam));
            if (IsWindow(state->edit)) {
                SetFocus(state->edit);
            }
            if (commandId != 0) {
                ExecuteEditContextCommand(state->edit, commandId);
            }
        }
        DestroyWindow(window);
        return 0;

    case WM_KEYDOWN:
        if (wParam == VK_ESCAPE) {
            DestroyWindow(window);
            return 0;
        }
        if (wParam == VK_RETURN || wParam == VK_SPACE) {
            if (state && state->hotItemId != 0) {
                if (IsWindow(state->edit)) {
                    SetFocus(state->edit);
                }
                ExecuteEditContextCommand(state->edit, state->hotItemId);
            }
            DestroyWindow(window);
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

LRESULT CALLBACK EditControlSubclassProc(
    HWND window,
    UINT message,
    WPARAM wParam,
    LPARAM lParam,
    UINT_PTR subclassId,
    DWORD_PTR refData
) {
    UNREFERENCED_PARAMETER(subclassId);
    auto* state = reinterpret_cast<EditSubclassState*>(refData);

    if (message == WM_CONTEXTMENU && state) {
        SetFocus(window);
        POINT screenPoint = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        if (screenPoint.x == -1 && screenPoint.y == -1) {
            RECT rect = {};
            GetWindowRect(window, &rect);
            screenPoint = {rect.left + 16, rect.top + ((rect.bottom - rect.top) / 2)};
        }
        ShowEditContextMenu(state->owner, state->instance, window, screenPoint);
        return 0;
    }

    if (message == WM_NCDESTROY) {
        const LRESULT result = DefSubclassProc(window, message, wParam, lParam);
        RemoveWindowSubclass(window, EditControlSubclassProc, 1);
        delete state;
        return result;
    }

    return DefSubclassProc(window, message, wParam, lParam);
}

void InstallCustomEditContextMenu(HWND edit, HWND owner, HINSTANCE instance) {
    if (!IsWindow(edit)) {
        return;
    }
    auto* state = new EditSubclassState{};
    state->owner = owner;
    state->instance = instance;
    if (!SetWindowSubclass(edit, EditControlSubclassProc, 1, reinterpret_cast<DWORD_PTR>(state))) {
        delete state;
    }
}

void RegisterPopupMenuClasses(HINSTANCE instance) {
    WNDCLASSEXW menuClass = {};
    menuClass.cbSize = sizeof(menuClass);
    menuClass.lpfnWndProc = QueueErrorMenuProc;
    menuClass.hInstance = instance;
    menuClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    menuClass.hbrBackground = nullptr;
    menuClass.lpszClassName = kQueueErrorMenuClassName;
    RegisterClassExW(&menuClass);

    WNDCLASSEXW editMenuClass = {};
    editMenuClass.cbSize = sizeof(editMenuClass);
    editMenuClass.lpfnWndProc = EditContextMenuProc;
    editMenuClass.hInstance = instance;
    editMenuClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    editMenuClass.hbrBackground = nullptr;
    editMenuClass.lpszClassName = kEditContextMenuClassName;
    RegisterClassExW(&editMenuClass);
}

} // namespace

Application::Application() = default;

Application::~Application() {
    Shutdown();
}

bool Application::Initialize(HINSTANCE instance, int showCommand) {
    m_instance = instance;

    INITCOMMONCONTROLSEX controls = {};
    controls.dwSize = sizeof(controls);
    controls.dwICC = ICC_WIN95_CLASSES | ICC_STANDARD_CLASSES;
    InitCommonControlsEx(&controls);

    m_backgroundBrush = CreateSolidBrush(kBackgroundColor);
    m_panelBrush = CreateSolidBrush(kPanelColor);

    Gdiplus::GdiplusStartupInput gdiplusInput;
    if (Gdiplus::GdiplusStartup(&m_gdiplusToken, &gdiplusInput, nullptr) != Gdiplus::Ok) {
        const std::wstring message = Localization::UiText(L"app.failed_to_initialize_gdi");
        MessageBoxW(nullptr, message.c_str(), L"YouTube Downloader", MB_OK | MB_ICONERROR);
        return false;
    }

    if (!RegisterButtonClass()) {
        const std::wstring message = Localization::UiText(L"app.failed_to_register_the_button_class");
        MessageBoxW(nullptr, message.c_str(), L"YouTube Downloader", MB_OK | MB_ICONERROR);
        return false;
    }
    RegisterPopupMenuClasses(m_instance);

    WNDCLASSEXW windowClass = {};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.lpfnWndProc = Application::WindowProc;
    windowClass.hInstance = m_instance;
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.hbrBackground = m_backgroundBrush;
    windowClass.lpszClassName = kWindowClassName;
    windowClass.hIcon = LoadIconW(m_instance, MAKEINTRESOURCEW(IDI_MAIN_ICON));
    windowClass.hIconSm = LoadIconW(m_instance, MAKEINTRESOURCEW(IDI_MAIN_ICON));

    if (!RegisterClassExW(&windowClass) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        const std::wstring message = Localization::UiText(L"app.failed_to_register_the_window_class");
        MessageBoxW(nullptr, message.c_str(), L"YouTube Downloader", MB_OK | MB_ICONERROR);
        return false;
    }

    const int width = kInitialWindowWidth;
    const int height = kInitialWindowHeight;
    const int x = (GetSystemMetrics(SM_CXSCREEN) - width) / 2;
    const int y = (GetSystemMetrics(SM_CYSCREEN) - height) / 2;

    m_window = CreateWindowExW(
        0,
        kWindowClassName,
        L"YouTube Downloader",
        WS_OVERLAPPEDWINDOW,
        x,
        y,
        width,
        height,
        nullptr,
        nullptr,
        m_instance,
        this
    );
    if (!m_window) {
        const std::wstring message = Localization::UiText(L"app.failed_to_create_the_main_window");
        MessageBoxW(nullptr, message.c_str(), L"YouTube Downloader", MB_OK | MB_ICONERROR);
        return false;
    }
    EnableDarkTitleBar(m_window);

    m_paths = std::make_unique<AppPaths>(GetExecutableRoot());
    std::error_code ec;
    std::filesystem::create_directories(m_paths->stuffDir(), ec);
    std::filesystem::create_directories(m_paths->languagesDir(), ec);
    m_config = ConfigStore::Load(*m_paths);
    Localization::SetActive(Localization::Load(*m_paths, m_config.uiLanguage));

    CreateControls();
    UpdateUrlInputEnabled();
    InitializeBackend();

    ShowWindow(m_window, showCommand);
    UpdateWindow(m_window);
    if (m_config.autoUpdateApp) {
        StartAppUpdateCheck();
    }
    return true;
}

int Application::Run() {
    MSG message = {};
    while (GetMessageW(&message, nullptr, 0, 0)) {
        RelayTooltipMessage(message);
        if (HandleMainWindowShortcut(message)) {
            continue;
        }
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return static_cast<int>(message.wParam);
}

bool Application::HandleMainWindowShortcut(const MSG& message) {
    if (message.message != WM_KEYDOWN) {
        return false;
    }

    if (!m_ytDlpReady) {
        return false;  // links are accepted only once yt-dlp is ready
    }
    const bool controlDown = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    if (controlDown && (message.wParam == 'V' || message.wParam == 'v')) {
        PasteReplacingEditText(m_urlEdit);
        return true;
    }
    if (!controlDown && message.wParam == '\r') {
        EnqueueCurrentUrl();
        return true;
    }
    return false;
}

void Application::RelayTooltipMessage(const MSG& message) {
    if (m_tooltip && IsTooltipRelayMessage(message.message)) {
        MSG relayMessage = message;
        SendMessageW(m_tooltip, TTM_RELAYEVENT, 0, reinterpret_cast<LPARAM>(&relayMessage));
    }
}

void Application::Shutdown() {
    if (m_shutdownStarted) {
        return;
    }
    m_shutdownStarted = true;

    if (m_logger) {
        m_logger->Info(L"Application shutdown started");
    }

    StopAndJoin(m_previewWorker);
    StopAndJoin(m_toolCheckWorker);
    StopAndJoin(m_appUpdateWorker);
    m_postProcessingQueue.clear();
    StopAndJoin(m_postProcessingWorker);
    if (m_downloadQueue) {
        SaveDownloadQueue(true);
        m_downloadQueue->Shutdown();
    }
    if (m_logger) {
        m_logger->Info(L"Application shutdown completed");
    }

    if (m_font) {
        DeleteObject(m_font);
        m_font = nullptr;
    }
    if (m_boldFont) {
        DeleteObject(m_boldFont);
        m_boldFont = nullptr;
    }
    if (m_panelBrush) {
        DeleteObject(m_panelBrush);
        m_panelBrush = nullptr;
    }
    if (m_tooltip) {
        DestroyWindow(m_tooltip);
        m_tooltip = nullptr;
    }
    if (m_backgroundBrush) {
        DeleteObject(m_backgroundBrush);
        m_backgroundBrush = nullptr;
    }
    if (m_gdiplusToken != 0) {
        Gdiplus::GdiplusShutdown(m_gdiplusToken);
        m_gdiplusToken = 0;
    }
    if (m_comInitialized) {
        CoUninitialize();
        m_comInitialized = false;
    }
}

LRESULT CALLBACK Application::WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    Application* app = reinterpret_cast<Application*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        const CREATESTRUCTW* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        app = static_cast<Application*>(create->lpCreateParams);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
        if (app) {
            app->m_window = window;
        }
        return TRUE;
    }
    if (app) {
        return app->HandleMessage(message, wParam, lParam);
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

LRESULT CALLBACK Application::ButtonWindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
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

    case WM_ENABLE:
        if (state) {
            state->enabled = wParam != FALSE;
            state->hot = false;
            state->pressed = false;
            if (GetCapture() == window) {
                ReleaseCapture();
            }
            InvalidateRect(window, nullptr, TRUE);
        }
        return 0;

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
                HWND parent = GetParent(window);
                SendMessageW(parent, WM_COMMAND, MAKEWPARAM(state->commandId, BN_CLICKED), reinterpret_cast<LPARAM>(window));
            }
        }
        return 0;

    case WM_KEYDOWN:
        if (state && state->enabled && (wParam == VK_SPACE || wParam == VK_RETURN)) {
            HWND parent = GetParent(window);
            SendMessageW(parent, WM_COMMAND, MAKEWPARAM(state->commandId, BN_CLICKED), reinterpret_cast<LPARAM>(window));
            return 0;
        }
        break;

    case WM_PAINT:
        {
            PAINTSTRUCT paint = {};
            HDC dc = BeginPaint(window, &paint);
            RECT client = {};
            GetClientRect(window, &client);
            if (state) {
                UiRenderer::DrawButton(
                    dc,
                    client,
                    state->text.c_str(),
                    state->primary,
                    state->pressed,
                    state->hot,
                    state->onPanel,
                    state->enabled
                );
            }
            EndPaint(window, &paint);
        }
        return 0;

    case WM_NCDESTROY:
        delete state;
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        return 0;
    }

    return DefWindowProcW(window, message, wParam, lParam);
}

LRESULT Application::HandleMessage(UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_GETMINMAXINFO:
        {
            auto* minMaxInfo = reinterpret_cast<MINMAXINFO*>(lParam);
            minMaxInfo->ptMinTrackSize.x = kInitialWindowWidth;
            minMaxInfo->ptMinTrackSize.y = kInitialWindowHeight;
        }
        return 0;

    case WM_SIZE:
        LayoutControls(LOWORD(lParam), HIWORD(lParam));
        return 0;

    case WM_ERASEBKGND:
        return 1;

    case WM_LBUTTONUP:
        {
            POINT point = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            if (HandleQueueClick(point)) {
                return 0;
            }
        }
        break;

    case WM_RBUTTONUP:
        {
            POINT point = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            if (HandleQueueContextMenu(point)) {
                return 0;
            }
        }
        break;

    case WM_CONTEXTMENU:
        {
            POINT point = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            if (point.x != -1 || point.y != -1) {
                ScreenToClient(m_window, &point);
                if (HandleQueueContextMenu(point)) {
                    return 0;
                }
            }
        }
        break;

    case WM_MOUSEWHEEL:
        {
            POINT point = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            ScreenToClient(m_window, &point);
            if (ScrollQueue(GET_WHEEL_DELTA_WPARAM(wParam), point)) {
                return 0;
            }
        }
        break;

    case WM_MOUSEMOVE:
        {
            POINT point = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            UpdateQueueHover(point);
        }
        break;

    case WM_MOUSELEAVE:
        m_queueMouseTracking = false;
        ClearQueueHover();
        break;

    case WM_PAINT:
        PaintBuffered(m_window, [this](HDC dc, const RECT& client) {
            UiRenderer::DrawBackground(dc, client);

            RECT preview = {20, 72, client.right - 20, 218};
            UiRenderer::DrawPreviewCard(dc, preview);
            DrawPreviewContent(dc, preview);
            RECT queue = QueuePanelRectForClient(client);
            UiRenderer::DrawPanel(dc, queue);
            DrawQueueContent(dc, queue);
            DrawControlFrames(dc);
        });
        return 0;

    case WM_CTLCOLORSTATIC:
        {
            HDC dc = reinterpret_cast<HDC>(wParam);
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, kTextColor);
            if (reinterpret_cast<HWND>(lParam) == m_urlEdit) {
                // A disabled edit asks for static colours; keep it looking like the input field.
                SetBkMode(dc, OPAQUE);
                SetBkColor(dc, kInputColor);
                SetTextColor(dc, kMutedTextColor);
                return reinterpret_cast<INT_PTR>(m_panelBrush);
            }
            if (reinterpret_cast<HWND>(lParam) == m_previewTitle ||
                reinterpret_cast<HWND>(lParam) == m_queuePlaceholder) {
                SetBkColor(dc, kPanelColor);
                return reinterpret_cast<INT_PTR>(m_panelBrush);
            }
            return reinterpret_cast<INT_PTR>(m_backgroundBrush);
        }

    case WM_CTLCOLOREDIT:
        {
            HDC dc = reinterpret_cast<HDC>(wParam);
            SetBkColor(dc, kInputColor);
            SetTextColor(dc, kTextColor);
            return reinterpret_cast<INT_PTR>(m_panelBrush);
        }

    case WM_COMMAND:
        if (LOWORD(wParam) == IdUrlEdit && HIWORD(wParam) == EN_CHANGE) {
            StartPreviewFetch();
            return 0;
        }
        if (LOWORD(wParam) == IdPasteButton) {
            PasteReplacingEditText(m_urlEdit);
            return 0;
        }
        if (LOWORD(wParam) == IdChooseFolderButton) {
            IFileOpenDialog* dialog = nullptr;
            if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) {
                DWORD options = 0;
                if (SUCCEEDED(dialog->GetOptions(&options))) {
                    dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
                }
                if (SUCCEEDED(dialog->Show(m_window))) {
                    IShellItem* item = nullptr;
                    if (SUCCEEDED(dialog->GetResult(&item))) {
                        PWSTR path = nullptr;
                        if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
                            SetWindowTextW(m_folderEdit, path);
                            m_config.downloadDir = std::filesystem::path(path);
                            if (m_paths) {
                                ConfigStore::Save(*m_paths, m_config);
                            }
                            CoTaskMemFree(path);
                        }
                        item->Release();
                    }
                }
                dialog->Release();
            }
            return 0;
        }
        if (LOWORD(wParam) == IdDownloadButton) {
            EnqueueCurrentUrl();
            return 0;
        }
        if (LOWORD(wParam) == IdClearButton) {
            if (m_downloadQueue) {
                const size_t removed = m_downloadQueue->ClearQueued();
                if (m_logger) {
                    m_logger->Info(L"Queued tasks cleared: count=" + std::to_wstring(removed));
                }
                SetTransientStatus(L"app.queue_cleared_removed" + std::to_wstring(removed) + L"app.tasks");
                RefreshQueueText();
            }
            return 0;
        }
        if (LOWORD(wParam) == IdClearFinishedButton) {
            if (m_downloadQueue) {
                if (m_postProcessingTaskId != 0 || !m_postProcessingQueue.empty()) {
                    ShowInfoDialog(
                        m_window,
                        m_instance,
                        L"app.processing_is_still_running",
                        L"app.wait_for_transcription_translation_to_finish_or_cancel_i"
                    );
                    return 0;
                }
                const size_t removed = m_downloadQueue->ClearFinished();
                if (m_logger) {
                    m_logger->Info(L"Finished tasks cleared: count=" + std::to_wstring(removed));
                }
                SetTransientStatus(L"app.completed_tasks_cleared_removed" + std::to_wstring(removed) + L"app.tasks");
                RefreshQueueText();
            }
            return 0;
        }
        if (LOWORD(wParam) == IdOpenFolderButton) {
            std::filesystem::path folder = GetWindowTextString(m_folderEdit);
            if (folder.empty()) {
                folder = m_config.downloadDir;
            }
            if (folder.empty()) {
                ShowErrorDialog(m_window, m_instance, L"app.no_folder_selected", L"app.specify_the_downloads_folder");
                return 0;
            }
            std::error_code ec;
            if (!std::filesystem::exists(folder, ec)) {
                std::filesystem::create_directories(folder, ec);
            }
            if (ec || !std::filesystem::is_directory(folder, ec)) {
                ShowErrorDialog(m_window, m_instance, L"app.folder_unavailable", L"app.failed_to_open_or_create_the_downloads_folder");
                return 0;
            }
            ShellExecuteW(m_window, L"open", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            return 0;
        }
        if (LOWORD(wParam) == IdLogsButton) {
            const std::wstring logText = m_logger ? m_logger->ReadAll() : std::wstring{};
            ShowLogsDialog(m_window, m_instance, logText);
            return 0;
        }
        if (LOWORD(wParam) == IdSettingsButton) {
            ShowAndSaveSettings();
            return 0;
        }
        break;

    case WM_TIMER:
        if (wParam == kQueueRefreshTimer) {
            RefreshQueueText();
            if (m_postProcessingTaskId != 0 || !m_postProcessingQueue.empty() ||
                std::any_of(m_downloadProgressAnimations.begin(), m_downloadProgressAnimations.end(),
                    [](const auto& entry) { return entry.second.downloading; })) {
                RECT client = {};
                GetClientRect(m_window, &client);
                RECT queueRect = QueuePanelRectForClient(client);
                InvalidateRect(m_window, &queueRect, FALSE);
            }
            return 0;
        }
        if (wParam == kStatusRestoreTimer) {
            KillTimer(m_window, kStatusRestoreTimer);
            m_transientStatusActive = false;
            RestoreStatusText();
            return 0;
        }
        if (wParam == kPreviewLoadingTimer) {
            UpdatePreviewLoadingText();
            return 0;
        }
        break;

    case kMsgToolCheckComplete:
        {
            ToolCheckResult result;
            {
                std::lock_guard lock(m_asyncResultMutex);
                if (!m_toolCheckResult) {
                    return 0;
                }
                result = std::move(*m_toolCheckResult);
                m_toolCheckResult.reset();
            }
            m_ytDlpReady = result.ready;
            m_ytDlpStatus = result.status;
            UpdateUrlInputEnabled();
            if (m_paths && result.latestRelease.found && !result.latestCheckAt.empty()) {
                m_config.lastYtDlpCheckAt = result.latestCheckAt;
                m_config.lastYtDlpVersion = result.latestRelease.version;
                try {
                    ConfigStore::Save(*m_paths, m_config);
                } catch (...) {
                    // The tool check result should still be usable even if config persistence fails.
                }
            }
            SetStatus(result.ready ? BuildToolReadyStatus(result.status, m_ffmpeg) : result.message);
            if (m_logger) {
                if (result.ready) {
                    m_logger->Info(L"yt-dlp tool check completed: version=" + result.status.version);
                } else {
                    m_logger->Error(L"yt-dlp tool check failed: " + result.message);
                }
            }
        }
        return 0;

    case kMsgAppUpdateCheckComplete:
        {
            AppUpdateCheckResult result;
            {
                std::lock_guard lock(m_asyncResultMutex);
                if (!m_appUpdateCheckResult) {
                    return 0;
                }
                result = std::move(*m_appUpdateCheckResult);
                m_appUpdateCheckResult.reset();
            }
            if (m_paths && result.ok && ShouldInstallAppUpdate(result.release)) {
                if (OfferAppUpdate(m_window, m_instance, *m_paths, result.release, false)) {
                    PostMessageW(m_window, WM_CLOSE, 0, 0);
                }
            }
            if (m_logger) {
                if (result.ok) {
                    m_logger->Info(L"Application update check completed: version=" + result.release.version);
                } else {
                    m_logger->Error(L"Application update check failed: " + result.error);
                }
            }
        }
        return 0;

    case kMsgPostProcessingProgress:
        {
            PostProcessingProgressResult progress;
            {
                std::lock_guard lock(m_asyncResultMutex);
                if (!m_postProcessingProgressResult) {
                    return 0;
                }
                progress = std::move(*m_postProcessingProgressResult);
                m_postProcessingProgressResult.reset();
            }
            if (progress.taskId == m_postProcessingTaskId && progress.action == m_postProcessingAction) {
                m_postProcessingPercent = progress.percent;
                m_postProcessingIndeterminate = progress.indeterminate;
                m_postProcessingStatus = progress.status;
                RECT client = {};
                GetClientRect(m_window, &client);
                RECT queueRect = QueuePanelRectForClient(client);
                InvalidateRect(m_window, &queueRect, FALSE);
            }
        }
        return 0;

    case kMsgPostProcessingComplete:
        {
            PostProcessingCompleteResult result;
            {
                std::lock_guard lock(m_asyncResultMutex);
                if (!m_postProcessingCompleteResult) {
                    return 0;
                }
                result = std::move(*m_postProcessingCompleteResult);
                m_postProcessingCompleteResult.reset();
            }
            if (result.taskId == m_postProcessingTaskId && result.action == m_postProcessingAction) {
                m_postProcessingTaskId = 0;
                m_postProcessingAction = 0;
                m_postProcessingPercent = 0.0;
                m_postProcessingIndeterminate = false;
                m_postProcessingStatus.clear();
                m_postProcessingStartedTick = 0;
                StopAndJoin(m_postProcessingWorker);
                if (result.fallbackWhisperToCpu && m_paths) {
                    m_config.whisperBackend = WhisperBackend::Cpu;
                    ConfigStore::Save(*m_paths, m_config);
                    if (m_logger) {
                        m_logger->Info(L"CUDA Whisper fallback persisted: backend=cpu");
                    }
                }
                if (result.success) {
                    SetTransientStatus(result.status);
                    if (m_logger) {
                        m_logger->Info(L"Post-processing completed: task=" + std::to_wstring(result.taskId));
                    }
                } else if (!result.canceled) {
                    ShowErrorDialog(
                        m_window,
                        m_instance,
                        result.status.empty() ? L"app.operation_failed" : result.status,
                        result.error.empty() ? L"app.unknown_error" : result.error
                    );
                    if (m_logger) {
                        m_logger->Error(
                            L"Post-processing failed: task=" +
                            std::to_wstring(result.taskId) +
                            L" error=" +
                            result.error
                        );
                    }
                }
                RECT client = {};
                GetClientRect(m_window, &client);
                RECT queueRect = QueuePanelRectForClient(client);
                InvalidateRect(m_window, &queueRect, FALSE);
                StartNextQueuedPostProcessing();
            }
        }
        return 0;

    case kMsgPreviewComplete:
        {
            PreviewFetchResult result;
            {
                std::lock_guard lock(m_asyncResultMutex);
                if (!m_previewFetchResult) {
                    return 0;
                }
                result = std::move(*m_previewFetchResult);
                m_previewFetchResult.reset();
            }
            if (result.requestId != m_previewRequestId.load()) {
                return 0;
            }
            StopPreviewLoadingText();
            if (result.ok) {
                {
                    std::lock_guard lock(m_previewMutex);
                    m_preview = result.preview;
                }
                if (result.preview.title.empty()) {
                    std::wstring title = L"app.video_found";
                    if (result.preview.isPlaylist) {
                        title += L"app.playlist" + std::to_wstring(result.preview.entries.size()) + L"app.videos";
                    }
                    SetPreviewTitleKey(title);
                } else {
                    std::wstring title = result.preview.title;
                    if (result.preview.isPlaylist) {
                        title += Localization::UiText(L"app.playlist") +
                            std::to_wstring(result.preview.entries.size()) +
                            Localization::UiText(L"app.videos");
                    }
                    SetPreviewTitleRaw(title);
                }
                if (m_downloadQueue) {
                    bool enriched = m_downloadQueue->EnrichMetadata(
                        result.url,
                        result.preview.title,
                        result.preview.cachedThumbnailPath,
                        result.preview.durationSeconds
                    );
                    if (!result.preview.webpageUrl.empty() && result.preview.webpageUrl != result.url) {
                        enriched = m_downloadQueue->EnrichMetadata(
                            result.preview.webpageUrl,
                            result.preview.title,
                            result.preview.cachedThumbnailPath,
                            result.preview.durationSeconds
                        ) || enriched;
                    }
                    if (enriched) {
                        RefreshQueueText();
                    }
                }
                if (m_logger) {
                    m_logger->Info(L"Preview loaded: url=" + result.url);
                }
            } else {
                {
                    std::lock_guard lock(m_previewMutex);
                    m_preview = {};
                }
                if (result.error.empty()) {
                    SetPreviewTitleKey(L"app.failed_to_fetch_preview");
                } else {
                    SetPreviewTitleRaw(Localization::UiText(L"app.preview_unavailable") + ErrorSummary(result.error));
                }
                if (m_logger) {
                    m_logger->Error(L"Preview failed: url=" + result.url + L" error=" + result.error);
                }
            }
            InvalidateRect(m_window, nullptr, FALSE);
        }
        return 0;

    case WM_DESTROY:
        KillTimer(m_window, kQueueRefreshTimer);
        KillTimer(m_window, kStatusRestoreTimer);
        KillTimer(m_window, kPreviewLoadingTimer);
        PostQuitMessage(0);
        return 0;
    }

    return DefWindowProcW(m_window, message, wParam, lParam);
}

bool Application::RegisterButtonClass() {
    WNDCLASSEXW buttonClass = {};
    buttonClass.cbSize = sizeof(buttonClass);
    buttonClass.lpfnWndProc = Application::ButtonWindowProc;
    buttonClass.hInstance = m_instance;
    buttonClass.hCursor = LoadCursorW(nullptr, IDC_HAND);
    buttonClass.hbrBackground = nullptr;
    buttonClass.lpszClassName = kButtonClassName;

    if (!RegisterClassExW(&buttonClass) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return false;
    }
    m_buttonClassRegistered = true;
    return true;
}

HWND Application::CreateButton(const wchar_t* text, int id, bool primary, bool onPanel) {
    auto* state = new ButtonState{};
    state->commandId = id;
    state->primary = primary;
    state->onPanel = onPanel;
    state->textKey = text ? text : L"";
    state->text = Localization::UiText(text);

    HWND button = CreateWindowExW(
        0,
        kButtonClassName,
        state->text.c_str(),
        WS_CHILD | WS_VISIBLE | WS_TABSTOP,
        0,
        0,
        10,
        10,
        m_window,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
        m_instance,
        state
    );
    if (!button) {
        delete state;
    }
    return button;
}

void Application::CreateControls() {
    LOGFONTW font = {};
    font.lfHeight = -16;
    font.lfWeight = FW_NORMAL;
    wcscpy_s(font.lfFaceName, L"Segoe UI");
    m_font = CreateFontIndirectW(&font);
    font.lfWeight = FW_SEMIBOLD;
    m_boldFont = CreateFontIndirectW(&font);

    m_urlEdit = CreateChild(m_window, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, 0, IdUrlEdit);
    InstallCustomEditContextMenu(m_urlEdit, m_window, m_instance);
    const std::wstring urlCue = Localization::UiText(L"app.video_or_playlist_url");
    SendMessageW(m_urlEdit, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(urlCue.c_str()));
    SendMessageW(m_urlEdit, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(10, 10));
    m_pasteButton = CreateButton(L"app.paste", IdPasteButton, false, false);

    m_previewTitle = CreateChild(
        m_window,
        L"STATIC",
        L"app.paste_a_video_or_playlist_link_above",
        SS_LEFT,
        0,
        0
    );
    m_previewTitleKey = L"app.paste_a_video_or_playlist_link_above";
    m_folderEdit = CreateChild(m_window, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, 0, 0);
    InstallCustomEditContextMenu(m_folderEdit, m_window, m_instance);
    SendMessageW(m_folderEdit, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(10, 10));
    SetWindowTextW(m_folderEdit, L"Downloads");
    m_chooseFolderButton = CreateButton(L"app.choose", IdChooseFolderButton, false, true);

    m_downloadButton = CreateButton(L"app.download", IdDownloadButton, true, false);
    m_clearButton = CreateButton(L"app.clear_queue", IdClearButton, false, false);
    m_openFolderButton = CreateButton(OpenDownloadFolderButtonText().c_str(), IdOpenFolderButton, false, false);
    m_logsButton = CreateButton(L"app.logs", IdLogsButton, false, false);
    m_clearFinishedButton = CreateButton(L"X", IdClearFinishedButton, false, false);
    m_settingsButton = CreateButton(L"app.settings", IdSettingsButton, false, false);
    m_statusLabel = CreateChild(m_window, L"STATIC", L"app.preparing_interface", SS_LEFT, 0, 0);
    m_statusTextKey = L"app.preparing_interface";
    m_queueLabel = CreateChild(m_window, L"STATIC", L"app.download_queue", SS_LEFT, 0, 0);
    m_queuePlaceholder = CreateChild(m_window, L"STATIC", L"app.no_tasks_yet", SS_CENTER, 0, 0);

    SetControlFonts();
    m_tooltip = CreateTooltipWindow(m_window);
    const auto addTooltip = [this](HWND tool, const wchar_t* text) {
        m_tooltipTools.push_back(tool);
        m_tooltipKeys.push_back(text ? text : L"");
        m_tooltipTexts.push_back(Localization::UiText(text));
        AddTooltip(m_tooltip, m_window, tool, m_tooltipTexts.back().c_str());
    };
    addTooltip(m_urlEdit, L"app.paste_a_video_playlist_or_other_supported_source_url");
    addTooltip(m_pasteButton, L"app.pastes_a_link_from_the_clipboard");
    addTooltip(m_folderEdit, L"app.folder_where_downloaded_files_will_be_saved");
    addTooltip(m_chooseFolderButton, L"app.choose_the_folder_for_saved_downloads");
    addTooltip(m_downloadButton, L"app.adds_the_link_to_the_download_queue");
    addTooltip(m_clearButton, L"app.removes_tasks_that_have_not_started_downloading_yet_acti");
    addTooltip(m_openFolderButton, L"app.opens_the_current_downloads_folder");
    addTooltip(m_logsButton, L"app.opens_the_current_log_file");
    addTooltip(m_clearFinishedButton, L"app.clears_completed_and_failed_tasks_from_the_list_files_on");
    addTooltip(m_settingsButton, L"app.opens_quality_container_ffmpeg_and_application_behavior");
    if (m_tooltip) {
        TOOLINFOW queueTool = {};
        queueTool.cbSize = TooltipInfoSize();
        queueTool.hwnd = m_window;
        queueTool.uId = kQueueActionToolId;
        queueTool.lpszText = const_cast<LPWSTR>(L"");
        SendMessageW(m_tooltip, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&queueTool));
    }

    RECT client = {};
    GetClientRect(m_window, &client);
    LayoutControls(client.right - client.left, client.bottom - client.top);
}

void Application::LayoutControls(int width, int height) {
    UNREFERENCED_PARAMETER(height);
    constexpr int margin = 20;
    constexpr int inputButtonGap = 10;
    constexpr int inputHeight = 36;
    constexpr int editHeight = 24;
    constexpr int editPaddingX = 12;
    constexpr int actionButtonHeight = 34;
    constexpr int topY = 20;
    constexpr int folderY = 168;

    const int chooseWidth = 112;
    const int chooseRight = width - margin - 12;
    const int inputRight = chooseRight - chooseWidth - inputButtonGap;
    const int pasteRight = width - margin;
    const int buttonX = inputRight + inputButtonGap;
    const int urlEditY = topY + ((inputHeight - editHeight) / 2);

    m_urlFrameRect = {margin, topY, inputRight, topY + inputHeight};
    const int urlEditWidth = std::max(
        120,
        static_cast<int>(m_urlFrameRect.right - m_urlFrameRect.left) - (editPaddingX * 2)
    );
    MoveWindow(
        m_urlEdit,
        static_cast<int>(m_urlFrameRect.left) + editPaddingX,
        urlEditY,
        urlEditWidth,
        editHeight,
        TRUE
    );
    MoveWindow(m_pasteButton, buttonX, topY, std::max(90, pasteRight - buttonX), inputHeight, TRUE);

    MoveWindow(m_previewTitle, margin + 240, 100, width - margin - 280, 40, TRUE);
    const int folderFrameX = margin + 240;
    const int folderEditY = folderY + ((inputHeight - editHeight) / 2);
    m_folderFrameRect = {folderFrameX, folderY, inputRight, folderY + inputHeight};
    const int folderEditWidth = std::max(
        120,
        static_cast<int>(m_folderFrameRect.right - m_folderFrameRect.left) - (editPaddingX * 2)
    );
    MoveWindow(
        m_folderEdit,
        static_cast<int>(m_folderFrameRect.left) + editPaddingX,
        folderEditY,
        folderEditWidth,
        editHeight,
        TRUE
    );
    MoveWindow(m_chooseFolderButton, buttonX, folderY, chooseWidth, inputHeight, TRUE);

    MoveWindow(m_downloadButton, margin, 238, 120, actionButtonHeight, TRUE);
    MoveWindow(m_clearButton, margin + 130, 238, 170, actionButtonHeight, TRUE);
    MoveWindow(m_settingsButton, buttonX, 238, std::max(90, pasteRight - buttonX), actionButtonHeight, TRUE);
    MoveWindow(m_statusLabel, margin + 316, 246, width - (margin * 2) - 456, 22, TRUE);

    MoveWindow(m_queueLabel, margin, 298, 220, 22, TRUE);
    const int clearFinishedLeft = width - margin - 34;
    const int logsWidth = 76;
    const int folderButtonWidth = 132;
    const int logsLeft = clearFinishedLeft - 8 - logsWidth;
    MoveWindow(m_openFolderButton, logsLeft - 8 - folderButtonWidth, 292, folderButtonWidth, 30, TRUE);
    MoveWindow(m_logsButton, logsLeft, 292, logsWidth, 30, TRUE);
    MoveWindow(m_clearFinishedButton, width - margin - 34, 292, 34, 30, TRUE);
    MoveWindow(m_queuePlaceholder, margin + 24, 360, width - (margin * 2) - 48, 28, TRUE);
    InvalidateRect(m_window, nullptr, TRUE);
}

void Application::DrawControlFrames(HDC dc) {
    if (m_urlFrameRect.right > m_urlFrameRect.left && m_urlFrameRect.bottom > m_urlFrameRect.top) {
        UiRenderer::DrawInputFrame(dc, m_urlFrameRect);
    }

    if (m_folderFrameRect.right > m_folderFrameRect.left && m_folderFrameRect.bottom > m_folderFrameRect.top) {
        UiRenderer::DrawInputFrame(dc, m_folderFrameRect);
    }
}

void Application::DrawPreviewContent(HDC dc, const RECT& previewRect) {
    VideoPreview preview;
    {
        std::lock_guard lock(m_previewMutex);
        preview = m_preview;
    }

    RECT thumb = {previewRect.left + 14, previewRect.top + 14, previewRect.left + 224, previewRect.top + 132};
    if (!DrawImageCover(dc, thumb, preview.cachedThumbnailPath, 8)) {
        return;
    }
}

void Application::DrawQueueContent(HDC dc, const RECT& queueRect) {
    if (!m_downloadQueue) {
        return;
    }

    const std::vector<DownloadTaskSnapshot> tasks = m_downloadQueue->Snapshot();
    if (tasks.empty()) {
        m_queueScrollOffset = 0;
        m_downloadProgressAnimations.clear();
        return;
    }

    const ULONGLONG now = GetTickCount64();
    for (const DownloadTaskSnapshot& task : tasks) {
        UpdateDownloadProgressAnimation(m_downloadProgressAnimations[task.id], task, now);
        UpdateDownloadStatistics(m_downloadProgressAnimations[task.id].statistics, task, now);
    }

    HFONT titleFont = CreateUiFont(-15, FW_SEMIBOLD);
    HFONT textFont = CreateUiFont(-13, FW_NORMAL);
    HFONT smallFont = CreateUiFont(-12, FW_NORMAL);

    const int maxY = queueRect.bottom - 16;
    const int visibleRows = QueueVisibleRowCount(queueRect);
    const int maxOffset = QueueMaxScrollOffset(queueRect, tasks.size());
    m_queueScrollOffset = std::clamp(m_queueScrollOffset, 0, maxOffset);

    for (int visibleIndex = 0; visibleIndex < visibleRows; ++visibleIndex) {
        const int taskIndex = m_queueScrollOffset + visibleIndex;
        if (taskIndex >= static_cast<int>(tasks.size())) {
            break;
        }
        const DownloadTaskSnapshot& task = tasks[static_cast<size_t>(taskIndex)];
        RECT row = QueueRowRectAt(queueRect, visibleIndex);
        if (row.bottom > maxY) {
            break;
        }

        Gdiplus::Graphics graphics(dc);
        graphics.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
        Gdiplus::GraphicsPath rowPath;
        AddRoundedRect(rowPath, row, 8);
        Gdiplus::SolidBrush rowBrush(Gdiplus::Color(255, 35, 35, 38));
        Gdiplus::Pen rowBorder(Gdiplus::Color(255, 46, 46, 50), 1.0f);
        graphics.FillPath(&rowBrush, &rowPath);
        graphics.DrawPath(&rowBorder, &rowPath);

        RECT thumb = {row.left + 10, row.top + 10, row.left + 106, row.bottom - 10};
        if (!DrawImageCover(dc, thumb, task.thumbnailPath, 7)) {
            DrawThumbnailPlaceholder(dc, thumb);
        }

        const int textLeft = thumb.right + 14;
        const bool postProcessingActive = m_postProcessingTaskId == task.id;
        const bool postProcessingBusy = HasPostProcessingOperationForTask(task.id);
        const std::vector<QueueActionRect> actionRects = BuildQueueActionRects(row, task, postProcessingBusy);
        const RECT actionBounds = QueueActionTextBounds(row, actionRects);
        const int textRight = actionRects.empty() ? row.right - 14 : actionBounds.left - 12;

        RECT titleRect = {textLeft, row.top + 9, textRight, row.top + 31};
        const std::wstring title = task.title.empty() ? task.request.url : task.title;
        DrawTextBlock(dc, title, titleRect, kTextColor, titleFont, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

        std::wstring status = task.statusText.empty() ? TaskStateText(task.state) : task.statusText;
        if (postProcessingActive) {
            status = m_postProcessingAction == kQueueActionTranscribe
                ? L"dialog.transcription"
                : L"dialog.translation";
        } else if (postProcessingBusy) {
            status = PostProcessingQueueStatusText(PostProcessingActionForTask(task.id));
        }
        if (!postProcessingBusy && (task.state == DownloadTaskState::Failed || !task.errorText.empty())) {
            status += L" · " + ErrorSummary(task.errorText);
        }
        RECT statusRect = {textLeft, row.top + 34, textRight, row.top + 52};
        DrawTextBlock(dc, status, statusRect, kMutedTextColor, textFont, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

        const std::wstring details = BuildTaskDetails(task, m_downloadProgressAnimations.at(task.id).statistics);
        if (!details.empty()) {
            RECT detailsRect = {textLeft, row.top + 54, textRight, row.top + 72};
            DrawTextBlock(dc, details, detailsRect, kMutedTextColor, smallFont, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        }

        RECT progressBack = {textLeft, row.bottom - 13, row.right - 84, row.bottom - 5};
        double percent = m_downloadProgressAnimations.at(task.id).percent;
        if (postProcessingActive) {
            if (m_postProcessingIndeterminate) {
                const DWORD elapsedMs = GetTickCount() - m_postProcessingStartedTick;
                UiRenderer::DrawIndeterminateProgressBar(
                    dc,
                    progressBack,
                    PingPongProgressPhase(elapsedMs, 1800)
                );
            } else {
                percent = m_postProcessingPercent;
                percent = std::clamp(percent, 0.0, 100.0);
                UiRenderer::DrawProgressBar(dc, progressBack, percent);
            }
        } else if (postProcessingBusy) {
            UiRenderer::DrawIndeterminateProgressBar(
                dc,
                progressBack,
                PingPongProgressPhase(GetTickCount(), 1800)
            );
        } else if (task.state == DownloadTaskState::Merging && task.percent < 0) {
            UiRenderer::DrawIndeterminateProgressBar(dc, progressBack, PingPongProgressPhase(GetTickCount(), 1800));
        } else if (task.state == DownloadTaskState::Completed) {
            percent = 100.0;
            UiRenderer::DrawProgressBar(dc, progressBack, percent);
        } else {
            percent = std::clamp(percent, 0.0, 100.0);
            UiRenderer::DrawProgressBar(dc, progressBack, percent);
        }

        RECT percentRect = {row.right - 74, row.bottom - 19, row.right - 14, row.bottom - 1};
        if ((postProcessingActive && m_postProcessingIndeterminate) ||
            (task.state == DownloadTaskState::Merging && task.percent < 0)) {
            DrawTextBlock(dc, L"...", percentRect, kMutedTextColor, smallFont, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        } else if (postProcessingBusy) {
            DrawTextBlock(dc, L"...", percentRect, kMutedTextColor, smallFont, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        } else {
            DrawTextBlock(
                dc,
                std::to_wstring(static_cast<int>(percent)) + L"%",
                percentRect,
                kMutedTextColor,
                smallFont,
                DT_RIGHT | DT_VCENTER | DT_SINGLELINE
            );
        }

        for (const QueueActionRect& action : actionRects) {
            DrawQueueActionButton(dc, action, m_hotQueueTaskId == task.id && m_hotQueueAction == action.action);
        }

    }

    if (maxOffset > 0) {
        Gdiplus::Graphics graphics(dc);
        graphics.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
        const RECT track = QueueScrollbarTrackRect(queueRect);
        const RECT thumb = QueueScrollbarThumbRect(queueRect, tasks.size(), m_queueScrollOffset);
        Gdiplus::SolidBrush trackBrush(Gdiplus::Color(255, 39, 39, 43));
        Gdiplus::SolidBrush thumbBrush(Gdiplus::Color(255, 92, 92, 98));
        graphics.FillRectangle(
            &trackBrush,
            static_cast<INT>(track.left),
            static_cast<INT>(track.top),
            static_cast<INT>(track.right - track.left),
            static_cast<INT>(track.bottom - track.top)
        );
        graphics.FillRectangle(
            &thumbBrush,
            static_cast<INT>(thumb.left),
            static_cast<INT>(thumb.top),
            static_cast<INT>(thumb.right - thumb.left),
            static_cast<INT>(thumb.bottom - thumb.top)
        );
    }

    DeleteObject(titleFont);
    DeleteObject(textFont);
    DeleteObject(smallFont);
}

bool Application::HandleQueueClick(POINT point) {
    if (!m_downloadQueue) {
        return false;
    }

    RECT client = {};
    GetClientRect(m_window, &client);
    const RECT queueRect = QueuePanelRectForClient(client);
    if (!PtInRect(&queueRect, point)) {
        return false;
    }

    const std::vector<DownloadTaskSnapshot> tasks = m_downloadQueue->Snapshot();
    const int maxOffset = QueueMaxScrollOffset(queueRect, tasks.size());
    m_queueScrollOffset = std::clamp(m_queueScrollOffset, 0, maxOffset);
    const RECT scrollbarTrack = QueueScrollbarTrackRect(queueRect);
    if (maxOffset > 0 && PtInRect(&scrollbarTrack, point)) {
        const RECT thumb = QueueScrollbarThumbRect(queueRect, tasks.size(), m_queueScrollOffset);
        if (point.y < thumb.top) {
            m_queueScrollOffset = std::max(0, m_queueScrollOffset - QueueVisibleRowCount(queueRect));
        } else if (point.y > thumb.bottom) {
            m_queueScrollOffset = std::min(maxOffset, m_queueScrollOffset + QueueVisibleRowCount(queueRect));
        }
        InvalidateRect(m_window, &queueRect, FALSE);
        return true;
    }
    const int maxY = queueRect.bottom - 16;
    const int visibleRows = QueueVisibleRowCount(queueRect);
    for (int visibleIndex = 0; visibleIndex < visibleRows; ++visibleIndex) {
        const int taskIndex = m_queueScrollOffset + visibleIndex;
        if (taskIndex >= static_cast<int>(tasks.size())) {
            break;
        }
        const RECT row = QueueRowRectAt(queueRect, visibleIndex);
        if (row.bottom > maxY) {
            break;
        }
        if (!PtInRect(&row, point)) {
            continue;
        }

        const DownloadTaskSnapshot& task = tasks[static_cast<size_t>(taskIndex)];
        const bool postProcessingBusy = HasPostProcessingOperationForTask(task.id);
        const std::vector<QueueActionRect> actionRects = BuildQueueActionRects(row, task, postProcessingBusy);

        bool handled = false;
        bool removedRow = false;
        for (const QueueActionRect& action : actionRects) {
            if (!PtInRect(&action.rect, point)) {
                continue;
            }

            if (action.action == kQueueActionCancel) {
                handled = postProcessingBusy ? CancelPostProcessing(task.id) : m_downloadQueue->Cancel(task.id);
            } else if (action.action == kQueueActionRetry) {
                handled = m_downloadQueue->Retry(task.id);
            } else if (action.action == kQueueActionDelete) {
                handled = m_downloadQueue->DeleteFiles(task.id);
                removedRow = handled;
            } else if (action.action == kQueueActionTranscribe || action.action == kQueueActionTranslate) {
                StartPostProcessing(task.id, action.action);
                handled = true;
            }
            break;
        }

        if (handled) {
            if (removedRow && m_logger) {
                m_logger->Info(L"Task row removed: id=" + std::to_wstring(task.id));
            }
            RefreshQueueText();
            return true;
        }
        return false;
    }

    return false;
}

bool Application::HandleQueueContextMenu(POINT point) {
    if (!m_downloadQueue) {
        return false;
    }

    RECT client = {};
    GetClientRect(m_window, &client);
    const RECT queueRect = QueuePanelRectForClient(client);
    if (!PtInRect(&queueRect, point)) {
        return false;
    }

    const std::vector<DownloadTaskSnapshot> tasks = m_downloadQueue->Snapshot();
    const int maxOffset = QueueMaxScrollOffset(queueRect, tasks.size());
    m_queueScrollOffset = std::clamp(m_queueScrollOffset, 0, maxOffset);
    const int maxY = queueRect.bottom - 16;
    const int visibleRows = QueueVisibleRowCount(queueRect);
    for (int visibleIndex = 0; visibleIndex < visibleRows; ++visibleIndex) {
        const int taskIndex = m_queueScrollOffset + visibleIndex;
        if (taskIndex >= static_cast<int>(tasks.size())) {
            break;
        }
        const RECT row = QueueRowRectAt(queueRect, visibleIndex);
        if (row.bottom > maxY) {
            break;
        }
        if (!PtInRect(&row, point)) {
            continue;
        }

        const DownloadTaskSnapshot& task = tasks[static_cast<size_t>(taskIndex)];
        if (task.errorText.empty()) {
            return false;
        }

        auto* menuState = new QueueErrorMenuState{};
        menuState->owner = m_window;
        menuState->errorText = ErrorDetails(task.errorText);

        POINT screenPoint = point;
        ClientToScreen(m_window, &screenPoint);
        constexpr int menuWidth = 204;
        constexpr int menuHeight = 36;
        RECT workArea = {};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0);
        const int x = std::min(static_cast<int>(screenPoint.x), static_cast<int>(workArea.right) - menuWidth);
        const int y = std::min(static_cast<int>(screenPoint.y), static_cast<int>(workArea.bottom) - menuHeight);
        HWND menu = CreateWindowExW(
            WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
            kQueueErrorMenuClassName,
            L"",
            WS_POPUP,
            std::max(static_cast<int>(workArea.left), x),
            std::max(static_cast<int>(workArea.top), y),
            menuWidth,
            menuHeight,
            m_window,
            nullptr,
            m_instance,
            menuState
        );
        if (!menu) {
            delete menuState;
            return false;
        }
        ShowWindow(menu, SW_SHOW);
        SetFocus(menu);
        return true;
    }

    return false;
}

bool Application::UpdateQueueHover(POINT point) {
    int hotTaskId = 0;
    int hotAction = 0;
    RECT hotRect = {};
    const wchar_t* hotTooltip = L"";
    RECT client = {};
    GetClientRect(m_window, &client);
    const RECT queueRect = QueuePanelRectForClient(client);

    if (PtInRect(&queueRect, point) && !m_queueMouseTracking) {
        TRACKMOUSEEVENT track = {};
        track.cbSize = sizeof(track);
        track.dwFlags = TME_LEAVE;
        track.hwndTrack = m_window;
        if (TrackMouseEvent(&track)) {
            m_queueMouseTracking = true;
        }
    }

    if (m_downloadQueue && PtInRect(&queueRect, point)) {
        const std::vector<DownloadTaskSnapshot> tasks = m_downloadQueue->Snapshot();
        const int maxOffset = QueueMaxScrollOffset(queueRect, tasks.size());
        m_queueScrollOffset = std::clamp(m_queueScrollOffset, 0, maxOffset);
        const int maxY = queueRect.bottom - 16;
        const int visibleRows = QueueVisibleRowCount(queueRect);

        for (int visibleIndex = 0; visibleIndex < visibleRows; ++visibleIndex) {
            const int taskIndex = m_queueScrollOffset + visibleIndex;
            if (taskIndex >= static_cast<int>(tasks.size())) {
                break;
            }

            const RECT row = QueueRowRectAt(queueRect, visibleIndex);
            if (row.bottom > maxY) {
                break;
            }
            if (!PtInRect(&row, point)) {
                continue;
            }

            const DownloadTaskSnapshot& task = tasks[static_cast<size_t>(taskIndex)];
            const bool postProcessingBusy = HasPostProcessingOperationForTask(task.id);
            const std::vector<QueueActionRect> actionRects = BuildQueueActionRects(row, task, postProcessingBusy);
            for (const QueueActionRect& action : actionRects) {
                if (PtInRect(&action.rect, point)) {
                    hotTaskId = task.id;
                    hotAction = action.action;
                    hotRect = action.rect;
                    hotTooltip = action.tooltip;
                    break;
                }
            }
            break;
        }
    }

    if (m_hotQueueTaskId == hotTaskId && m_hotQueueAction == hotAction) {
        return hotAction != 0;
    }

    m_hotQueueTaskId = hotTaskId;
    m_hotQueueAction = hotAction;
    SetQueueActionTooltip(m_tooltip, m_window, hotRect, Localization::UiText(hotTooltip));
    InvalidateRect(m_window, &queueRect, FALSE);
    return hotAction != 0;
}

void Application::ClearQueueHover() {
    if (m_hotQueueTaskId == 0 && m_hotQueueAction == 0) {
        return;
    }

    m_hotQueueTaskId = 0;
    m_hotQueueAction = 0;
    SetQueueActionTooltip(m_tooltip, m_window, {}, L"");
    RECT client = {};
    GetClientRect(m_window, &client);
    const RECT queueRect = QueuePanelRectForClient(client);
    InvalidateRect(m_window, &queueRect, FALSE);
}

bool Application::ScrollQueue(int wheelDelta, POINT point) {
    if (!m_downloadQueue) {
        return false;
    }

    RECT client = {};
    GetClientRect(m_window, &client);
    const RECT queueRect = QueuePanelRectForClient(client);
    if (!PtInRect(&queueRect, point)) {
        return false;
    }

    const std::vector<DownloadTaskSnapshot> tasks = m_downloadQueue->Snapshot();
    const int maxOffset = QueueMaxScrollOffset(queueRect, tasks.size());
    if (maxOffset <= 0) {
        return false;
    }

    const int previousOffset = m_queueScrollOffset;
    const int direction = wheelDelta > 0 ? -1 : 1;
    m_queueScrollOffset = std::clamp(m_queueScrollOffset + direction, 0, maxOffset);
    if (m_queueScrollOffset != previousOffset) {
        InvalidateRect(m_window, &queueRect, FALSE);
    }
    return true;
}

void Application::SetControlFonts() {
    const std::array<HWND, 13> controls = {
        m_urlEdit,
        m_pasteButton,
        m_previewTitle,
        m_folderEdit,
        m_chooseFolderButton,
        m_downloadButton,
        m_clearButton,
        m_logsButton,
        m_clearFinishedButton,
        m_settingsButton,
        m_statusLabel,
        m_queueLabel,
        m_queuePlaceholder
    };
    for (HWND control : controls) {
        if (control) {
            SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(m_font), TRUE);
        }
    }
    if (m_previewTitle && m_boldFont) {
        SendMessageW(m_previewTitle, WM_SETFONT, reinterpret_cast<WPARAM>(m_boldFont), TRUE);
    }
    if (m_queueLabel && m_boldFont) {
        SendMessageW(m_queueLabel, WM_SETFONT, reinterpret_cast<WPARAM>(m_boldFont), TRUE);
    }
}

void Application::SetStatus(const std::wstring& text) {
    m_statusTextKey = text;
    if (m_statusLabel) {
        const std::wstring translated = Localization::UiText(text);
        SetWindowTextW(m_statusLabel, translated.c_str());
    }
}

void Application::SetTransientStatus(const std::wstring& text) {
    m_transientStatusActive = true;
    SetStatus(text);
    if (m_window) {
        SetTimer(m_window, kStatusRestoreTimer, kStatusRestoreDelayMs, nullptr);
    }
}

void Application::RestoreStatusText() {
    if (m_downloadQueue) {
        const std::vector<DownloadTaskSnapshot> tasks = m_downloadQueue->Snapshot();
        const size_t queuedCount = CountTasksInState(tasks, DownloadTaskState::Queued);
        if (queuedCount > 0) {
            SetStatus(L"app.remaining_in_queue" + std::to_wstring(queuedCount) + L"app.tasks");
            return;
        }
    }
    if (m_ytDlpReady) {
        SetStatus(BuildToolReadyStatus(m_ytDlpStatus, m_ffmpeg));
    } else {
        SetStatus(L"app.checking_yt_dlp");
    }
}

void Application::SetPreviewTitleKey(const std::wstring& key) {
    m_previewTitleKey = key;
    if (m_previewTitle) {
        const std::wstring translated = Localization::UiText(key);
        SetWindowTextW(m_previewTitle, translated.c_str());
    }
}

void Application::SetPreviewTitleRaw(const std::wstring& text) {
    m_previewTitleKey.clear();
    if (m_previewTitle) {
        SetWindowTextW(m_previewTitle, text.c_str());
    }
}

void Application::RelocalizeMainTooltips() {
    const size_t count = std::min({m_tooltipTools.size(), m_tooltipKeys.size(), m_tooltipTexts.size()});
    for (size_t i = 0; i < count; ++i) {
        m_tooltipTexts[i] = Localization::UiText(m_tooltipKeys[i]);
        UpdateTooltipText(m_tooltip, m_window, m_tooltipTools[i], m_tooltipTexts[i]);
    }
}

void Application::RelocalizeUi() {
    if (!m_window) {
        return;
    }

    const std::wstring urlCue = Localization::UiText(L"app.video_or_playlist_url");
    SendMessageW(m_urlEdit, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(urlCue.c_str()));
    for (HWND button : {
        m_pasteButton,
        m_chooseFolderButton,
        m_downloadButton,
        m_clearButton,
        m_openFolderButton,
        m_logsButton,
        m_clearFinishedButton,
        m_settingsButton
    }) {
        RelocalizeButton(button);
    }
    if (!m_statusTextKey.empty()) {
        SetStatus(m_statusTextKey);
    }
    if (!m_previewTitleKey.empty()) {
        SetPreviewTitleKey(m_previewTitleKey);
    }
    SetWindowTextW(m_queueLabel, Localization::UiText(L"app.download_queue").c_str());
    SetWindowTextW(m_queuePlaceholder, Localization::UiText(L"app.no_tasks_yet").c_str());
    RelocalizeMainTooltips();
    InvalidateRect(m_window, nullptr, FALSE);
}

void Application::StartPreviewLoadingText() {
    m_previewLoading = true;
    m_previewLoadingDots = 3;
    if (m_downloadButton) {
        EnableWindow(m_downloadButton, FALSE);
    }
    {
        std::lock_guard lock(m_previewMutex);
        m_preview = {};
    }
    UpdatePreviewLoadingText();
    if (m_window) {
        SetTimer(m_window, kPreviewLoadingTimer, kPreviewLoadingDelayMs, nullptr);
    }
    InvalidateRect(m_window, nullptr, FALSE);
}

void Application::StopPreviewLoadingText() {
    if (m_window) {
        KillTimer(m_window, kPreviewLoadingTimer);
    }
    m_previewLoading = false;
    UpdateUrlInputEnabled();
}

void Application::UpdateUrlInputEnabled() {
    for (HWND control : {m_urlEdit, m_pasteButton}) {
        if (control) {
            EnableWindow(control, m_ytDlpReady);
        }
    }
    if (m_downloadButton) {
        EnableWindow(m_downloadButton, m_ytDlpReady && !m_previewLoading);
    }
}

void Application::UpdatePreviewLoadingText() {
    if (!m_previewLoading || !m_previewTitle) {
        return;
    }

    std::wstring text = L"app.reading_information_please_wait";
    text.append(static_cast<size_t>(m_previewLoadingDots), L'.');
    SetPreviewTitleRaw(Localization::UiText(text));
    m_previewTitleKey = L"app.reading_information_please_wait";
    m_previewLoadingDots = m_previewLoadingDots <= 1 ? 3 : m_previewLoadingDots - 1;
}

void Application::InitializeBackend() {
    m_comInitialized = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));

    m_paths = std::make_unique<AppPaths>(GetExecutableRoot());
    std::error_code ec;
    std::filesystem::create_directories(m_paths->stuffDir(), ec);
    std::filesystem::create_directories(m_paths->languagesDir(), ec);
    std::filesystem::create_directories(m_paths->thumbCacheDir(), ec);
    std::filesystem::create_directories(m_paths->toolsDir(), ec);

    m_logger = std::make_unique<Logger>(*m_paths);
    m_logger->Info(L"Application started: root=" + m_paths->root().wstring());
    try {
        AppUpdateService::EnsureLocalSha256Sums(*m_paths);
    } catch (const std::exception& ex) {
        m_logger->Error(
            L"Local SHA256SUMS creation failed: " +
            std::wstring(ex.what(), ex.what() + std::strlen(ex.what()))
        );
    } catch (...) {
        m_logger->Error(L"Local SHA256SUMS creation failed: unknown error");
    }
    m_config = ConfigStore::Load(*m_paths);
    Localization::SetActive(Localization::Load(*m_paths, m_config.uiLanguage));
    if (m_folderEdit && !m_config.downloadDir.empty()) {
        SetWindowTextW(m_folderEdit, m_config.downloadDir.wstring().c_str());
    }

    m_ffmpeg = FfmpegManager::Resolve(*m_paths, m_config);
    bool toolVersionsChanged = false;
    auto updateToolVersion = [&toolVersionsChanged](std::wstring& stored, const std::wstring& resolved) {
        if (!resolved.empty() && stored != resolved) {
            stored = resolved;
            toolVersionsChanged = true;
        }
    };
    updateToolVersion(m_config.ffmpegVersion, m_ffmpeg.version);
    const ToolInstallStatus whisper = WhisperManager::Resolve(*m_paths, m_config);
    updateToolVersion(m_config.whisperVersion, whisper.version);
    const VotExeStatus vot = VotExeManager::Resolve(*m_paths, m_config);
    updateToolVersion(m_config.votExeVersion, vot.version);
    if (toolVersionsChanged) {
        try {
            ConfigStore::Save(*m_paths, m_config);
        } catch (const std::exception& ex) {
            m_logger->Error(
                L"Tool version migration failed: " +
                std::wstring(ex.what(), ex.what() + std::strlen(ex.what()))
            );
        } catch (...) {
            m_logger->Error(L"Tool version migration failed: unknown error");
        }
    }
    m_downloadQueue = std::make_unique<DownloadQueue>(m_config.maxParallelDownloads, m_logger.get());
    LoadDownloadQueue();

    SetTimer(m_window, kQueueRefreshTimer, 33, nullptr);
    SetStatus(L"app.checking_yt_dlp");
    StartToolCheck();
}

void Application::LoadDownloadQueue() {
    if (!m_paths || !m_downloadQueue) {
        return;
    }

    try {
        const std::vector<DownloadTaskSnapshot> tasks = DownloadQueueStore::Load(*m_paths);
        if (tasks.empty()) {
            return;
        }
        m_downloadQueue->ImportSnapshots(tasks);
        m_lastSavedQueueRevision = m_downloadQueue->Revision();
        if (m_logger) {
            m_logger->Info(L"Download queue restored: count=" + std::to_wstring(tasks.size()));
        }
    } catch (const std::exception& ex) {
        if (m_logger) {
            m_logger->Error(
                L"Download queue restore failed: " +
                std::wstring(ex.what(), ex.what() + std::strlen(ex.what()))
            );
        }
    } catch (...) {
        if (m_logger) {
            m_logger->Error(L"Download queue restore failed: unknown error");
        }
    }
}

void Application::SaveDownloadQueue(bool forShutdown) {
    if (!m_paths || !m_downloadQueue) {
        return;
    }

    m_lastQueueSaveAttemptTick = GetTickCount64();
    try {
        const auto revision = m_downloadQueue->Revision();
        const std::vector<DownloadTaskSnapshot> tasks = forShutdown
            ? m_downloadQueue->ExportSnapshotsForShutdown()
            : m_downloadQueue->ExportSnapshots();
        DownloadQueueStore::Save(*m_paths, tasks);
        m_lastSavedQueueRevision = revision;
        if (forShutdown && m_logger) {
            m_logger->Info(L"Download queue saved for shutdown: count=" + std::to_wstring(tasks.size()));
        }
    } catch (const std::exception& ex) {
        if (m_logger) {
            m_logger->Error(
                L"Download queue save failed: " +
                Utf8ToWide(ex.what())
            );
        }
    } catch (...) {
        if (m_logger) {
            m_logger->Error(L"Download queue save failed: unknown error");
        }
    }
}

void Application::StartToolCheck() {
    if (!m_paths) {
        return;
    }

    StopAndJoin(m_toolCheckWorker);
    if (m_logger) {
        m_logger->Info(L"yt-dlp tool check started");
    }
    const AppPaths paths = *m_paths;
    const AppConfig config = m_config;
    HWND window = m_window;
    m_toolCheckWorker = std::jthread([this, paths, config, window](std::stop_token stopToken) {
        ToolCheckResult result;
        UniqueHandle cancelEvent(CreateEventW(nullptr, TRUE, FALSE, nullptr));
        try {
            if (!cancelEvent.get()) {
                throw std::runtime_error("failed to create tool check cancellation event");
            }
            std::stop_callback stopCallback(stopToken, [handle = cancelEvent.get()]() {
                SetEvent(handle);
            });
            YtDlpManager manager(paths);
            result.status = manager.Status();
            try {
                result.latestRelease = manager.CheckLatestRelease(cancelEvent.get());
                result.latestCheckAt = CurrentUtcTimestamp();
                if (ShouldInstallYtDlpUpdate(result.status, result.latestRelease)) {
                    result.status = manager.InstallOrUpdate(result.latestRelease, cancelEvent.get());
                }
            } catch (...) {
                if (!result.status.installed) {
                    throw;
                }
            }
            result.ready = result.status.installed;
            result.message = result.ready
                ? L"app.yt_dlp_ready" + (result.status.version.empty() ? L"" : L" (" + result.status.version + L")")
                : L"app.yt_dlp_not_found";
        } catch (const std::exception& ex) {
            result.ready = false;
            result.message = L"app.yt_dlp_preparation_error" + std::wstring(ex.what(), ex.what() + std::strlen(ex.what()));
        } catch (...) {
            result.ready = false;
            result.message = L"app.yt_dlp_preparation_error_2";
        }
        if (stopToken.stop_requested()) {
            return;
        }
        {
            std::lock_guard lock(m_asyncResultMutex);
            m_toolCheckResult = std::move(result);
        }
        PostMessageW(window, kMsgToolCheckComplete, 0, 0);

        // After yt-dlp is reported ready: Deno is a one-time ~40 MB download, so it must not delay startup.
        // Updates are manual (Tools > Deno > Configure), so startup never re-downloads a working Deno.
        try {
            std::stop_callback stopCallback(stopToken, [handle = cancelEvent.get()]() { SetEvent(handle); });
            const DenoManager deno(paths);
            if (!deno.Resolve(config).installed && !stopToken.stop_requested()) {
                if (m_logger) { m_logger->Info(L"Deno installation started"); }
                const ToolInstallStatus status = deno.Install(deno.CheckLatestRelease(cancelEvent.get()), cancelEvent.get());
                if (m_logger) { m_logger->Info(L"Deno installation completed: version=" + status.version); }
            }
        } catch (const std::exception& ex) {
            if (m_logger && !stopToken.stop_requested()) {
                m_logger->Error(L"Deno installation failed: " + Utf8ToWide(ex.what()));
            }
        } catch (...) {}
    });
}

void Application::StartAppUpdateCheck() {
    if (!m_paths || !m_window) {
        return;
    }

    StopAndJoin(m_appUpdateWorker);
    if (m_logger) {
        m_logger->Info(L"Application update check started");
    }
    HWND window = m_window;
    m_appUpdateWorker = std::jthread([this, window](std::stop_token stopToken) {
        AppUpdateCheckResult result;
        UniqueHandle cancelEvent(CreateEventW(nullptr, TRUE, FALSE, nullptr));
        try {
            if (!cancelEvent.get()) {
                throw std::runtime_error("failed to create app update cancellation event");
            }
            std::stop_callback stopCallback(stopToken, [handle = cancelEvent.get()]() {
                SetEvent(handle);
            });
            result.release = AppUpdateService::CheckLatestRelease(cancelEvent.get());
            result.ok = true;
        } catch (const std::exception& ex) {
            result.ok = false;
            result.error = std::wstring(ex.what(), ex.what() + std::strlen(ex.what()));
        } catch (...) {
            result.ok = false;
            result.error = L"app.unknown_update_check_error";
        }
        if (stopToken.stop_requested()) {
            return;
        }
        {
            std::lock_guard lock(m_asyncResultMutex);
            m_appUpdateCheckResult = std::move(result);
        }
        PostMessageW(window, kMsgAppUpdateCheckComplete, 0, 0);
    });
}

void Application::StartPreviewFetch() {
    StopAndJoin(m_previewWorker);
    {
        std::lock_guard lock(m_asyncResultMutex);
        m_previewFetchResult.reset();
    }
    if (!m_ytDlpReady || !m_paths) {
        return;
    }

    const std::wstring url = GetWindowTextString(m_urlEdit);
    if (!ShouldStartPreviewFetchForText(url)) {
        ++m_previewRequestId;
        StopPreviewLoadingText();
        {
            std::lock_guard lock(m_previewMutex);
            m_preview = {};
        }
        if (m_previewTitle) {
            SetPreviewTitleKey(L"app.paste_a_link_to_fetch_the_title_and_preview");
        }
        InvalidateRect(m_window, nullptr, FALSE);
        return;
    }

    const unsigned long requestId = ++m_previewRequestId;
    StartPreviewLoadingText();
    if (m_logger) {
        m_logger->Info(L"Preview scheduled: url=" + url);
    }
    YtDlpClientOptions options;
    options.logger = m_logger.get();
    options.ytDlpExePath = m_ytDlpStatus.executable;
    options.denoExePath = DenoManager(*m_paths).Resolve(m_config).executable;
    options.thumbCacheDir = m_paths->thumbCacheDir();
    options.cookieSource = m_config.cookieSource;
    options.cookiesBrowser = m_config.cookiesBrowser;
    options.cookiesPath = m_config.cookiesPath;
    HWND window = m_window;
    m_previewWorker = std::jthread([this, requestId, url, options, window](std::stop_token stopToken) {
        if (!WaitForDelay(stopToken, std::chrono::milliseconds(300))) {
            return;
        }

        PreviewFetchResult result;
        result.requestId = requestId;
        result.url = url;
        UniqueHandle cancelEvent(CreateEventW(nullptr, TRUE, FALSE, nullptr));
        try {
            if (!cancelEvent.get()) {
                throw std::runtime_error("failed to create preview cancellation event");
            }
            std::stop_callback stopCallback(stopToken, [handle = cancelEvent.get()]() {
                SetEvent(handle);
            });
            YtDlpClient client(options);
            result.preview = client.FetchPreview(url, cancelEvent.get());
            CachePreviewThumbnailTree(client, result.preview, cancelEvent.get(), m_logger.get());
            result.ok = true;
        } catch (const std::exception& ex) {
            result.ok = false;
            try { result.error = Utf8ToWide(ex.what()); }
            catch (...) { result.error.assign(ex.what(), ex.what() + std::strlen(ex.what())); }
        } catch (...) {
            result.ok = false;
            result.error = L"app.preview_unavailable_2";
        }
        if (stopToken.stop_requested()) {
            return;
        }
        {
            std::lock_guard lock(m_asyncResultMutex);
            m_previewFetchResult = std::move(result);
        }
        PostMessageW(window, kMsgPreviewComplete, 0, 0);
    });
}

void Application::EnqueueCurrentUrl() {
    const DownloadAttemptAction action = ResolveDownloadAttempt(m_ytDlpReady, m_previewLoading);
    if (action == DownloadAttemptAction::ShowYtDlpNotReady || !m_downloadQueue) {
        ShowErrorDialog(
            m_window,
            m_instance,
            L"app.yt_dlp_is_not_ready_yet",
            L"app.wait_for_yt_dlp_check_installation_or_update_to_finish"
        );
        return;
    }
    if (action == DownloadAttemptAction::ShowPreviewLoading) {
        ShowInfoDialog(
            m_window,
            m_instance,
            L"app.information_is_still_loading",
            L"app.wait_until_the_application_fetches_the_title_playlist_it"
        );
        return;
    }

    const std::wstring url = GetWindowTextString(m_urlEdit);
    if (url.empty()) {
        ShowErrorDialog(m_window, m_instance, L"app.no_link", L"app.paste_a_video_or_playlist_url");
        return;
    }

    m_config.downloadDir = GetWindowTextString(m_folderEdit);
    if (m_paths) {
        ConfigStore::Save(*m_paths, m_config);
    }

    VideoPreview preview;
    {
        std::lock_guard lock(m_previewMutex);
        preview = m_preview;
    }

    if (m_paths) {
        m_ffmpeg = FfmpegManager::Resolve(*m_paths, m_config);
    }
    const std::filesystem::path denoExe = DenoManager(*m_paths).Resolve(m_config).executable;
    auto makeRequest = [&](const std::wstring& itemUrl) {
        YtDlpDownloadRequest request;
        request.ytDlpExePath = m_ytDlpStatus.executable;
        request.denoExePath = denoExe;
        request.url = itemUrl;
        request.outputDirectory = m_config.downloadDir;
        request.cookieSource = m_config.cookieSource;
        request.cookiesBrowser = m_config.cookiesBrowser;
        request.cookiesPath = m_config.cookiesPath;
        request.ffmpegExePath = m_ffmpeg.ffmpegExe;
        request.ffmpegAvailable = m_ffmpeg.available;
        request.quality = m_config.quality;
        request.container = m_config.container;
        request.sponsorBlockMode = m_config.sponsorBlockMode;
        return request;
    };

    const bool isPlaylist = preview.isPlaylist && !preview.entries.empty();
    const bool audioOnly = m_config.quality == L"audio";
    std::vector<AudioTrackChoice> singleVideoAudioTracks;
    std::vector<std::vector<AudioTrackChoice>> playlistEntryAudioTracks;

    if (m_config.youtubeAudioMode != YoutubeAudioMode::Original && !m_ffmpeg.available) {
        if (m_logger) {
            m_logger->Info(L"YouTube audio tracks mode requires FFmpeg; falling back to original track.");
        }
    } else if (m_config.youtubeAudioMode == YoutubeAudioMode::Dub) {
        if (isPlaylist) {
            playlistEntryAudioTracks.reserve(preview.entries.size());
            for (const VideoPreview& entry : preview.entries) {
                playlistEntryAudioTracks.push_back(ResolveAutomaticDubAudioTracks(entry, m_config.voiceOverLanguage));
            }
        } else {
            singleVideoAudioTracks = ResolveAutomaticDubAudioTracks(preview, m_config.voiceOverLanguage);
        }
    } else if (m_config.youtubeAudioMode == YoutubeAudioMode::Ask) {
        if (isPlaylist) {
            const std::vector<PlaylistAudioTrackOption> options =
                BuildPlaylistAudioTrackOptions(preview.entries, m_config.voiceOverLanguage);
            if (!options.empty()) {
                AudioTrackPickerSpec spec;
                spec.windowTitle = Localization::UiText(L"dialog.audio_tracks_playlist_title_prefix") +
                    std::to_wstring(preview.entries.size()) +
                    Localization::UiText(L"dialog.audio_tracks_playlist_title_suffix");
                spec.headerTitle = preview.title.empty() ? url : preview.title;
                spec.subtitle = Localization::UiText(
                    audioOnly ? L"dialog.audio_tracks_audio_only_hint" : L"dialog.audio_tracks_playlist_hint"
                );
                spec.footerNote = Localization::UiText(L"dialog.audio_tracks_playlist_fallback");
                spec.radioMode = audioOnly;
                spec.items.reserve(options.size());
                for (const PlaylistAudioTrackOption& option : options) {
                    AudioTrackPickerItem item;
                    if (option.isOriginal) {
                        item.label = Localization::UiText(L"dialog.audio_tracks_playlist_original");
                    } else {
                        item.label = NativeLanguageDisplayName(option.sampleLanguage);
                        const std::wstring kindKey = AudioTrackKindDisplayKey(option.kind);
                        if (!kindKey.empty()) {
                            item.tag = Localization::UiText(kindKey);
                        }
                        item.countBadge = Localization::UiText(L"dialog.audio_tracks_count_in") +
                            std::to_wstring(option.videoCount) +
                            Localization::UiText(L"dialog.audio_tracks_count_of") +
                            std::to_wstring(option.totalVideos);
                    }
                    spec.items.push_back(std::move(item));
                }
                std::vector<bool> selected = audioOnly
                    ? std::vector<bool>(options.size(), false)
                    : DefaultPlaylistTrackSelection(options, m_config.voiceOverLanguage);
                if (audioOnly && !selected.empty()) {
                    selected[0] = true;
                }
                if (!ShowAudioTracksDialog(m_window, m_instance, spec, selected)) {
                    return;
                }
                playlistEntryAudioTracks.reserve(preview.entries.size());
                for (const VideoPreview& entry : preview.entries) {
                    playlistEntryAudioTracks.push_back(ResolvePlaylistEntryAudioTracks(entry, options, selected));
                }
            }
        } else if (preview.audioTracks.size() >= 2) {
            const std::vector<AudioTrackInfo> sortedTracks =
                SortAudioTracksForDisplay(preview.audioTracks, m_config.voiceOverLanguage);
            AudioTrackPickerSpec spec;
            spec.windowTitle = Localization::UiText(L"dialog.audio_tracks_title");
            spec.headerTitle = preview.title.empty() ? url : preview.title;
            spec.subtitle = Localization::UiText(
                audioOnly ? L"dialog.audio_tracks_audio_only_hint" : L"dialog.audio_tracks_select_hint"
            );
            spec.radioMode = audioOnly;
            spec.items.reserve(sortedTracks.size());
            for (const AudioTrackInfo& track : sortedTracks) {
                AudioTrackPickerItem item;
                item.label = NativeLanguageDisplayName(track.language);
                const std::wstring kindKey = AudioTrackKindDisplayKey(track.kind);
                if (!kindKey.empty()) {
                    item.tag = Localization::UiText(kindKey);
                }
                spec.items.push_back(std::move(item));
            }
            std::vector<bool> selected =
                DefaultSingleVideoTrackSelection(sortedTracks, m_config.voiceOverLanguage, audioOnly);
            if (!ShowAudioTracksDialog(m_window, m_instance, spec, selected)) {
                return;
            }
            singleVideoAudioTracks = BuildSingleVideoAudioTrackChoices(sortedTracks, selected);
        }
    }

    if (isPlaylist) {
        size_t remaining = preview.entries.size();
        for (size_t i = 0; i < preview.entries.size(); ++i) {
            const VideoPreview& entry = preview.entries[i];
            const std::wstring itemUrl = entry.webpageUrl.empty() ? url : entry.webpageUrl;
            YtDlpDownloadRequest request = makeRequest(itemUrl);
            if (i < playlistEntryAudioTracks.size()) {
                request.audioTracks = std::move(playlistEntryAudioTracks[i]);
            }
            m_downloadQueue->Enqueue(
                request,
                entry.title.empty() ? itemUrl : entry.title,
                entry.cachedThumbnailPath,
                entry.durationSeconds
            );
            --remaining;
            if (remaining > 0) {
                SetTransientStatus(L"app.adding_playlist_items_remaining" + std::to_wstring(remaining));
            }
        }
        KillTimer(m_window, kStatusRestoreTimer);
        m_transientStatusActive = false;
    } else {
        YtDlpDownloadRequest request = makeRequest(url);
        request.audioTracks = std::move(singleVideoAudioTracks);
        m_downloadQueue->Enqueue(
            request,
            preview.title.empty() ? url : preview.title,
            preview.cachedThumbnailPath,
            preview.durationSeconds
        );
    }
    RefreshQueueText();
}

bool Application::ShowAndSaveSettings(SettingsInitialSection initialSection) {
    if (!m_paths || !ShowSettingsDialog(m_window, m_instance, *m_paths, m_config, initialSection, m_logger.get())) {
        return false;
    }

    ConfigStore::Save(*m_paths, m_config);
    Localization::SetActive(Localization::Load(*m_paths, m_config.uiLanguage));
    RelocalizeUi();
    m_ffmpeg = FfmpegManager::Resolve(*m_paths, m_config);
    if (m_downloadQueue) {
        m_downloadQueue->SetMaxParallelDownloads(m_config.maxParallelDownloads);
    }
    if (m_logger) {
        m_logger->Info(
            L"Settings saved: max_parallel_downloads=" +
            std::to_wstring(m_config.maxParallelDownloads)
        );
    }
    SetTransientStatus(L"app.settings_saved");
    if (m_config.cookieSource != L"off") {
        StartPreviewFetch();
    }
    return true;
}

void Application::StartPostProcessing(int taskId, int action) {
    if (!m_paths || !m_downloadQueue) {
        return;
    }
    if (HasPostProcessingOperationForTask(taskId)) {
        ShowInfoDialog(
            m_window,
            m_instance,
            L"app.operation_already_added",
            L"app.transcription_or_translation_is_already_running_or_queue"
        );
        return;
    }

    const DownloadTaskSnapshot task = m_downloadQueue->GetTask(taskId);
    if (task.state != DownloadTaskState::Completed) {
        return;
    }

    const std::filesystem::path mediaPath = FirstExistingMediaOutput(task);
    if (mediaPath.empty()) {
        ShowErrorDialog(m_window, m_instance, L"app.file_not_found", BuildMissingMediaFileMessage(task));
        return;
    }
    if (task.request.url.empty()) {
        ShowErrorDialog(m_window, m_instance, L"app.no_link", L"app.the_source_url_is_unavailable_for_this_task");
        return;
    }

    AppConfig config = m_config;
    const AppPaths paths = *m_paths;
    const FfmpegStatus ffmpeg = FfmpegManager::Resolve(paths, config);
    std::vector<std::filesystem::path> approvedAffectedFiles;
    std::error_code ec;
    if (action == kQueueActionTranscribe) {
        const SubtitleFfmpegMode requestedSubtitleMode = config.subtitleFfmpegMode;
        config.subtitleFfmpegMode = EffectiveSubtitleFfmpegModeForMedia(
            config.subtitleFfmpegMode,
            task.mediaKind,
            mediaPath,
            task.request.quality
        );
        if (requestedSubtitleMode != config.subtitleFfmpegMode) {
            SetTransientStatus(L"app.audio_file_subtitles_will_be_saved_as_separate_txt_srt_f");
        }
        if (config.transcriptionEngine == TranscriptionEngine::Whisper) {
            ToolInstallStatus whisper = WhisperManager::Resolve(paths, config);
            const std::filesystem::path modelPath = config.whisperModelPath.empty()
                ? paths.localWhisperModelPath()
                : config.whisperModelPath;
            const bool whisperModelReady = std::filesystem::is_regular_file(modelPath, ec);
            ec.clear();
            const ToolInstallStatus cpuWhisper = WhisperManager::ResolveBackend(paths, WhisperBackend::Cpu);
            const bool cpuWhisperSelfTestPassed = cpuWhisper.installed &&
                WhisperManager::SelfTestExecutable(cpuWhisper.executable);
            const bool whisperCudaSelfTestPassed = whisper.installed &&
                whisper.whisperBackend == WhisperBackend::Cuda &&
                WhisperManager::SelfTestExecutable(whisper.executable);
            const WhisperCudaReadinessAction cudaReadiness = whisper.installed
                ? ResolveWhisperCudaReadinessAction(
                    config.whisperBackend,
                    whisper.whisperBackend,
                    whisperCudaSelfTestPassed,
                    cpuWhisperSelfTestPassed,
                    whisperModelReady
                )
                : WhisperCudaReadinessAction::UseResolvedBackend;
            if (cudaReadiness == WhisperCudaReadinessAction::FallbackToCpu) {
                config.whisperBackend = WhisperBackend::Cpu;
                m_config.whisperBackend = WhisperBackend::Cpu;
                if (m_paths) {
                    ConfigStore::Save(*m_paths, m_config);
                }
                whisper = WhisperManager::Resolve(paths, config);
                SetTransientStatus(L"app.cuda_whisper_unavailable_switched_to_cpu");
            }
            const bool whisperCudaBlocked = cudaReadiness == WhisperCudaReadinessAction::BlockCuda;
            const int missingCount =
                (ffmpeg.available ? 0 : 1) +
                (whisper.installed ? 0 : 1) +
                (whisperModelReady ? 0 : 1) +
                (whisperCudaBlocked ? 1 : 0);
            if (missingCount > 0) {
                ToolReadinessIssue issue = ToolReadinessIssue::MissingWhisperSetup;
                if (missingCount == 1) {
                    if (!ffmpeg.available) {
                        issue = ToolReadinessIssue::MissingFfmpegForWhisper;
                    } else if (!whisper.installed) {
                        issue = ToolReadinessIssue::MissingWhisperExe;
                    } else if (!whisperModelReady) {
                        issue = ToolReadinessIssue::MissingWhisperModel;
                    } else {
                        issue = ToolReadinessIssue::MissingWhisperCuda;
                    }
                }
                if (ShowToolReadinessDialog(m_window, m_instance, issue)) {
                    ShowAndSaveSettings(SettingsInitialSection::Tools);
                }
                return;
            }
        } else {
            const VotExeStatus vot = VotExeManager::Resolve(paths, config);
            if (!vot.available) {
                if (ShowToolReadinessDialog(m_window, m_instance, ToolReadinessIssue::MissingVotExe)) {
                    ShowAndSaveSettings(SettingsInitialSection::Tools);
                }
                return;
            }
            if (config.subtitleFfmpegMode != SubtitleFfmpegMode::Off && !ffmpeg.available) {
                config.subtitleFfmpegMode = SubtitleFfmpegMode::Off;
                SetTransientStatus(L"app.ffmpeg_not_found_subtitles_will_be_saved_as_separate_fil");
            }
        }
        const std::wstring transcriptLanguage = config.transcriptionEngine == TranscriptionEngine::Vot
            ? config.votSubtitleLanguage
            : config.whisperLanguage;
        const TranscriptionPaths transcriptPaths = BuildTranscriptionPaths(
            mediaPath,
            paths.transcriptionTempDir(),
            0,
            config.transcriptionEngine,
            transcriptLanguage
        );
        const std::vector<std::filesystem::path> affectedFiles = BuildTranscriptionAffectedFiles(
            transcriptPaths,
            config.subtitleFfmpegMode
        );
        const AffectedFilesPrompt prompt = BuildTranscriptionPrompt(config.subtitleFfmpegMode, transcriptPaths.finalVideoPath);
        if (!ShowAffectedFilesOverwriteDialog(m_window, m_instance, prompt, affectedFiles)) {
            return;
        }
        approvedAffectedFiles = affectedFiles;
    } else if (action == kQueueActionTranslate) {
        if (ShouldBlockVoiceOverTranslationForDuration(task.durationSeconds)) {
            ShowErrorDialog(
                m_window,
                m_instance,
                L"app.video_is_too_long",
                L"app.voice_over_translation_does_not_translate_videos_longer"
            );
            return;
        }
        const VoiceOverFfmpegMode requestedVoiceMode = config.voiceOverFfmpegMode;
        config.voiceOverFfmpegMode = EffectiveVoiceOverFfmpegModeForMedia(
            config.voiceOverFfmpegMode,
            task.mediaKind,
            mediaPath,
            task.request.quality
        );
        if (requestedVoiceMode != config.voiceOverFfmpegMode) {
            SetTransientStatus(L"app.audio_file_translation_will_be_saved_as_a_separate_mp3");
        }
        const VotExeStatus vot = VotExeManager::Resolve(paths, config);
        if (!vot.available) {
            if (ShowToolReadinessDialog(m_window, m_instance, ToolReadinessIssue::MissingVotExe)) {
                ShowAndSaveSettings(SettingsInitialSection::Tools);
            }
            return;
        }
        if (config.voiceOverFfmpegMode != VoiceOverFfmpegMode::Off && !ffmpeg.available) {
            config.voiceOverFfmpegMode = VoiceOverFfmpegMode::Off;
            SetTransientStatus(L"app.ffmpeg_not_found_translation_will_be_saved_as_a_separate");
        }
        const VoiceOverTranslationPaths voicePaths = BuildVoiceOverPaths(mediaPath, paths.voiceOverTempDir(), config.voiceOverLanguage);
        const std::vector<std::filesystem::path> affectedFiles = BuildVoiceOverAffectedFiles(
            voicePaths,
            config.voiceOverFfmpegMode
        );
        const AffectedFilesPrompt prompt = BuildVoiceOverPrompt(config.voiceOverFfmpegMode, voicePaths.finalVideoPath);
        if (!ShowAffectedFilesOverwriteDialog(m_window, m_instance, prompt, affectedFiles)) {
            return;
        }
        approvedAffectedFiles = affectedFiles;
    } else {
        return;
    }

    PendingPostProcessingOperation operation{
        taskId,
        action,
        task,
        mediaPath,
        approvedAffectedFiles,
        paths,
        config,
        ffmpeg
    };

    if (m_postProcessingTaskId != 0) {
        m_postProcessingQueue.push_back(std::move(operation));
        ClearQueueHover();
        SetTransientStatus(L"app.operation_added_to_the_processing_queue");
        RECT client = {};
        GetClientRect(m_window, &client);
        RECT queueRect = QueuePanelRectForClient(client);
        InvalidateRect(m_window, &queueRect, FALSE);
        return;
    }

    StartPostProcessingWorker(std::move(operation));
}

void Application::StartPostProcessingWorker(PendingPostProcessingOperation operation) {
    StopAndJoin(m_postProcessingWorker);
    m_postProcessingTaskId = operation.taskId;
    m_postProcessingAction = operation.action;
    m_postProcessingPercent = 0.0;
    m_postProcessingIndeterminate = true;
    m_postProcessingStatus = operation.action == kQueueActionTranscribe ? L"app.transcribing" : L"app.translating";
    m_postProcessingStartedTick = GetTickCount();
    ClearQueueHover();

    RECT client = {};
    GetClientRect(m_window, &client);
    RECT queueRect = QueuePanelRectForClient(client);
    InvalidateRect(m_window, &queueRect, FALSE);

    HWND window = m_window;
    m_postProcessingWorker = std::jthread([this, window, operation = std::move(operation)](std::stop_token stopToken) {
        const DownloadTaskSnapshot task = operation.task;
        const std::filesystem::path mediaPath = operation.mediaPath;
        const AppPaths paths = operation.paths;
        const AppConfig config = operation.config;
        const FfmpegStatus ffmpeg = operation.ffmpeg;
        const std::vector<std::filesystem::path> approvedAffectedFiles = operation.approvedAffectedFiles;
        const int action = operation.action;
        PostProcessingCompleteResult complete;
        complete.taskId = task.id;
        complete.action = action;
        UniqueHandle cancelEvent(CreateEventW(nullptr, TRUE, FALSE, nullptr));

        auto requireRegularFile = [](const std::filesystem::path& path, const char* message) {
            std::error_code ec;
            if (path.empty() || !std::filesystem::is_regular_file(path, ec)) {
                throw std::runtime_error(message);
            }
        };

        auto publishProgress = [&](double percent, const std::wstring& status) {
            PostProcessingProgressResult progress;
            progress.taskId = task.id;
            progress.action = action;
            progress.percent = percent;
            progress.indeterminate = percent < 70.0;
            progress.status = status;
            {
                std::lock_guard lock(m_asyncResultMutex);
                m_postProcessingProgressResult = std::move(progress);
            }
            PostMessageW(window, kMsgPostProcessingProgress, 0, 0);
        };

        auto requireApprovedAffectedFiles = [&](const std::vector<std::filesystem::path>& currentAffectedFiles) {
            if (!FindUnapprovedAffectedFiles(currentAffectedFiles, approvedAffectedFiles).empty()) {
                throw std::runtime_error("post-processing output conflict is no longer approved");
            }
        };

        try {
            if (!cancelEvent.get()) {
                throw std::runtime_error("failed to create post-processing cancellation event");
            }
            std::stop_callback stopCallback(stopToken, [handle = cancelEvent.get()]() {
                SetEvent(handle);
            });

            requireRegularFile(mediaPath, "media file is no longer available");
            if (action == kQueueActionTranscribe) {
                const std::wstring transcriptLanguage = config.transcriptionEngine == TranscriptionEngine::Vot
                    ? config.votSubtitleLanguage
                    : config.whisperLanguage;
                const TranscriptionPaths transcriptPaths = BuildTranscriptionPaths(
                    mediaPath,
                    paths.transcriptionTempDir(),
                    0,
                    config.transcriptionEngine,
                    transcriptLanguage
                );
                requireApprovedAffectedFiles(BuildTranscriptionAffectedFiles(
                    transcriptPaths,
                    config.subtitleFfmpegMode
                ));
                const ToolInstallStatus whisper = WhisperManager::Resolve(paths, config);
                const VotExeStatus vot = VotExeManager::Resolve(paths, config);
                if (config.transcriptionEngine == TranscriptionEngine::Whisper) {
                    requireRegularFile(ffmpeg.ffmpegExe, "FFmpeg is no longer available");
                    requireRegularFile(whisper.executable, "whisper-cli.exe is no longer available");
                    requireRegularFile(
                        config.whisperModelPath.empty() ? paths.localWhisperModelPath() : config.whisperModelPath,
                        "Whisper model is no longer available"
                    );
                } else {
                    requireRegularFile(vot.executable, "vot-helper.exe is no longer available");
                    if (config.subtitleFfmpegMode != SubtitleFfmpegMode::Off) {
                        requireRegularFile(ffmpeg.ffmpegExe, "FFmpeg is no longer available");
                    }
                }
                TranscriptionRequest request;
                request.engine = config.transcriptionEngine;
                request.mediaPath = mediaPath;
                request.tempDirectory = paths.transcriptionTempDir();
                request.ffmpegExePath = ffmpeg.ffmpegExe;
                request.whisperExePath = whisper.executable;
                request.votExePath = vot.executable;
                request.youtubeUrl = task.request.url;
                request.whisperModelPath = config.whisperModelPath.empty()
                    ? paths.localWhisperModelPath()
                    : config.whisperModelPath;
                request.language = config.whisperLanguage;
                request.votTargetLanguage = config.votSubtitleLanguage;
                request.subtitleMode = config.subtitleFfmpegMode;

                TranscriptionCallbacks callbacks;
                callbacks.onProgress = [&](double percent, const std::wstring& status) {
                    publishProgress(percent, status);
                };
                TranscriptionResult result = TranscriptionClient::Transcribe(request, callbacks, cancelEvent.get());
                if (config.transcriptionEngine == TranscriptionEngine::Whisper) {
                    const ToolInstallStatus cpuWhisper = WhisperManager::ResolveBackend(paths, WhisperBackend::Cpu);
                    const bool modelReady = !request.whisperModelPath.empty() &&
                        std::filesystem::is_regular_file(request.whisperModelPath);
                    const bool cpuSelfTestPassed = cpuWhisper.installed &&
                        WhisperManager::SelfTestExecutable(cpuWhisper.executable, cancelEvent.get());
                    if (ShouldRetryWhisperCudaFailureWithCpu(
                            config.whisperBackend,
                            whisper.whisperBackend,
                            result.success,
                            result.canceled,
                            cpuWhisper.installed,
                            cpuSelfTestPassed,
                            modelReady
                        )) {
                        publishProgress(0.0, L"app.cuda_whisper_unavailable_retrying_on_cpu");
                        request.whisperExePath = cpuWhisper.executable;
                        result = TranscriptionClient::Transcribe(request, callbacks, cancelEvent.get());
                        complete.fallbackWhisperToCpu = true;
                    }
                }
                complete.success = result.success;
                complete.canceled = result.canceled;
                complete.error = result.errorText;
                complete.status = result.success ? L"app.transcription_completed" : L"app.transcription_failed";
            } else {
                const VoiceOverTranslationPaths voicePaths = BuildVoiceOverPaths(
                    mediaPath,
                    paths.voiceOverTempDir(),
                    config.voiceOverLanguage
                );
                requireApprovedAffectedFiles(BuildVoiceOverAffectedFiles(
                    voicePaths,
                    config.voiceOverFfmpegMode
                ));
                const VotExeStatus vot = VotExeManager::Resolve(paths, config);
                requireRegularFile(vot.executable, "vot-helper.exe is no longer available");
                if (config.voiceOverFfmpegMode != VoiceOverFfmpegMode::Off) {
                    requireRegularFile(ffmpeg.ffmpegExe, "FFmpeg is no longer available");
                }
                VoiceOverTranslationRequest request;
                request.mediaPath = mediaPath;
                request.tempDirectory = paths.voiceOverTempDir();
                request.ffmpegExePath = ffmpeg.ffmpegExe;
                request.votExePath = vot.executable;
                request.youtubeUrl = task.request.url;
                request.targetLanguage = config.voiceOverLanguage;
                request.ffmpegMode = config.voiceOverFfmpegMode;
                request.originalVolumePercent = config.voiceOverOriginalVolumePercent;
                request.livelyVoice = config.voiceOverLivelyVoice;
                if (request.livelyVoice) {
                    request.yandexToken = LoadYandexToken(paths);
                }

                VoiceOverTranslationCallbacks callbacks;
                callbacks.onProgress = [&](double percent, const std::wstring& status) {
                    publishProgress(percent, status);
                };
                const VoiceOverTranslationResult result = VoiceOverTranslationClient::Translate(request, callbacks, cancelEvent.get());
                complete.success = result.success;
                complete.canceled = result.canceled;
                complete.error = result.errorText;
                complete.status = result.success ? L"app.translation_completed" : L"app.translation_failed";
            }
        } catch (const std::exception& ex) {
            complete.success = false;
            complete.error = LocalizedToolErrorText(ex.what());
            complete.status = action == kQueueActionTranscribe ? L"app.transcription_failed" : L"app.translation_failed";
        } catch (...) {
            complete.success = false;
            complete.error = L"app.unknown_error";
            complete.status = action == kQueueActionTranscribe ? L"app.transcription_failed" : L"app.translation_failed";
        }

        if (stopToken.stop_requested()) {
            return;
        }
        {
            std::lock_guard lock(m_asyncResultMutex);
            m_postProcessingCompleteResult = std::move(complete);
        }
        PostMessageW(window, kMsgPostProcessingComplete, 0, 0);
    });
}

void Application::StartNextQueuedPostProcessing() {
    if (m_postProcessingTaskId != 0 || m_postProcessingQueue.empty()) {
        return;
    }

    PendingPostProcessingOperation operation = std::move(m_postProcessingQueue.front());
    m_postProcessingQueue.pop_front();
    StartPostProcessingWorker(std::move(operation));
}

bool Application::HasPostProcessingOperationForTask(int taskId) const {
    if (taskId <= 0) {
        return false;
    }
    if (m_postProcessingTaskId == taskId) {
        return true;
    }
    return std::any_of(
        m_postProcessingQueue.begin(),
        m_postProcessingQueue.end(),
        [taskId](const PendingPostProcessingOperation& operation) {
            return operation.taskId == taskId;
        }
    );
}

QueueTaskAction Application::PostProcessingActionForTask(int taskId) const {
    if (taskId <= 0) {
        return QueueTaskAction::None;
    }
    if (m_postProcessingTaskId == taskId) {
        return QueueTaskActionFromId(m_postProcessingAction);
    }

    const auto queued = std::find_if(
        m_postProcessingQueue.begin(),
        m_postProcessingQueue.end(),
        [taskId](const PendingPostProcessingOperation& operation) {
            return operation.taskId == taskId;
        }
    );
    return queued == m_postProcessingQueue.end()
        ? QueueTaskAction::None
        : QueueTaskActionFromId(queued->action);
}

bool Application::CancelPostProcessing(int taskId) {
    if (taskId <= 0) {
        return false;
    }

    const auto queued = std::find_if(
        m_postProcessingQueue.begin(),
        m_postProcessingQueue.end(),
        [taskId](const PendingPostProcessingOperation& operation) {
            return operation.taskId == taskId;
        }
    );
    if (queued != m_postProcessingQueue.end()) {
        m_postProcessingQueue.erase(queued);
        ClearQueueHover();
        SetTransientStatus(L"app.operation_removed_from_the_processing_queue");
        RECT client = {};
        GetClientRect(m_window, &client);
        RECT queueRect = QueuePanelRectForClient(client);
        InvalidateRect(m_window, &queueRect, FALSE);
        return true;
    }

    if (m_postProcessingTaskId != taskId) {
        return false;
    }

    StopAndJoin(m_postProcessingWorker);
    {
        std::lock_guard lock(m_asyncResultMutex);
        m_postProcessingProgressResult.reset();
        m_postProcessingCompleteResult.reset();
    }
    m_postProcessingTaskId = 0;
    m_postProcessingAction = 0;
    m_postProcessingPercent = 0.0;
    m_postProcessingIndeterminate = false;
    m_postProcessingStatus.clear();
    m_postProcessingStartedTick = 0;
    ClearQueueHover();
    SetTransientStatus(L"app.operation_canceled");
    RECT client = {};
    GetClientRect(m_window, &client);
    RECT queueRect = QueuePanelRectForClient(client);
    InvalidateRect(m_window, &queueRect, FALSE);
    StartNextQueuedPostProcessing();
    return true;
}

void Application::RefreshQueueText() {
    if (!m_downloadQueue || !m_queuePlaceholder) {
        return;
    }
    const std::uint64_t revision = m_downloadQueue->Revision();
    if (revision != m_lastSavedQueueRevision && GetTickCount64() - m_lastQueueSaveAttemptTick >= 1000) {
        SaveDownloadQueue(false);
    }
    if (revision == m_lastRenderedQueueRevision) {
        return;
    }
    m_lastRenderedQueueRevision = revision;
    std::erase_if(m_downloadProgressAnimations, [this](const auto& entry) {
        return m_downloadQueue->GetTask(entry.first).id == 0;
    });
    RECT client = {};
    GetClientRect(m_window, &client);
    RECT queueRect = QueuePanelRectForClient(client);

    const std::vector<DownloadTaskSnapshot> tasks = m_downloadQueue->Snapshot();
    const size_t queuedCount = CountTasksInState(tasks, DownloadTaskState::Queued);
    if (tasks.empty()) {
        if (!m_queuePlaceholderVisible) {
            ShowWindow(m_queuePlaceholder, SW_SHOW);
            m_queuePlaceholderVisible = true;
        }
        InvalidateRect(m_window, &queueRect, FALSE);
        return;
    }

    if (m_queuePlaceholderVisible) {
        ShowWindow(m_queuePlaceholder, SW_HIDE);
        m_queuePlaceholderVisible = false;
    }
    if (queuedCount > 0 && !m_transientStatusActive) {
        SetStatus(L"app.remaining_in_queue" + std::to_wstring(queuedCount) + L"app.tasks");
    } else if (queuedCount == 0 && !m_transientStatusActive) {
        RestoreStatusText();
    }
    InvalidateRect(m_window, &queueRect, FALSE);
}

std::wstring Application::GetWindowTextString(HWND control) const {
    if (!control) {
        return {};
    }
    const int length = GetWindowTextLengthW(control);
    std::wstring text(static_cast<size_t>(length) + 1, L'\0');
    GetWindowTextW(control, text.data(), length + 1);
    text.resize(static_cast<size_t>(length));
    return text;
}
