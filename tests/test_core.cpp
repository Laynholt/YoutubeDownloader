#include "AppPaths.h"
#include "AppVersion.h"
#include "AsyncWait.h"
#include "BackendText.h"
#include "BrowserCookies.h"
#include "Config.h"
#include "DownloadQueue.h"
#include "DownloadQueueStore.h"
#include "FileOperations.h"
#include "Logger.h"
#include "Localization.h"
#include "PostProcessingFileOps.h"
#include "ProcessRunner.h"
#include "TranscriptionClient.h"
#include "ToolManagers.h"
#include "UiActions.h"
#include "Version.h"
#include "VoiceOverTranslationClient.h"
#include "YandexAuth.h"
#include "YtDlpClient.h"

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <ranges>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

namespace fs = std::filesystem;

namespace {

void Require(bool ok, const char* message) {
    if (!ok) {
        std::cerr << message << "\n";
        std::exit(1);
    }
}

fs::path MakeTempRoot(const std::wstring& name) {
    std::error_code ec;
    fs::path root = fs::temp_directory_path(ec) / name;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    Require(!ec, "failed to create temp root");
    return root;
}

fs::path CurrentTestExecutablePath();

void TestAppPaths() {
    const fs::path root = fs::path(L"C:/Portable/YoutubeDownloader");
    const AppPaths paths(root);

    Require(paths.root() == root, "root path mismatch");
    Require(paths.stuffDir() == root / L"stuff", "stuff path mismatch");
    Require(paths.configPath() == root / L"stuff" / L"config.ini", "config path mismatch");
    Require(paths.logPath() == root / L"stuff" / L"ytdl.log", "log path mismatch");
    Require(paths.downloadQueuePath() == root / L"stuff" / L"download_queue.json", "download queue path mismatch");
    Require(paths.thumbCacheDir() == root / L"stuff" / L"thumb_cache", "thumb cache path mismatch");
    Require(paths.languagesDir() == root / L"stuff" / L"languages", "languages path mismatch");
    Require(paths.toolsDir() == root / L"tools", "tools path mismatch");
    Require(paths.ytDlpDir() == root / L"tools" / L"yt-dlp", "yt-dlp dir path mismatch");
    Require(paths.ytDlpExePath() == root / L"tools" / L"yt-dlp" / L"yt-dlp.exe", "yt-dlp path mismatch");
    Require(paths.ytDlpVersionPath() == root / L"tools" / L"yt-dlp" / L"version.txt", "yt-dlp version path mismatch");
    Require(paths.localFfmpegBinDir() == root / L"tools" / L"ffmpeg" / L"bin", "ffmpeg bin path mismatch");
    Require(paths.localFfmpegExePath() == root / L"tools" / L"ffmpeg" / L"bin" / L"ffmpeg.exe", "ffmpeg path mismatch");
    Require(paths.localFfprobeExePath() == root / L"tools" / L"ffmpeg" / L"bin" / L"ffprobe.exe", "ffprobe path mismatch");
    Require(paths.localFfmpegVersionPath() == root / L"tools" / L"ffmpeg" / L"version.txt", "ffmpeg version path mismatch");
    Require(paths.localWhisperDir() == root / L"tools" / L"whisper", "whisper dir path mismatch");
    Require(paths.localWhisperCpuDir() == root / L"tools" / L"whisper" / L"cpu", "whisper CPU dir path mismatch");
    Require(paths.localWhisperCudaDir() == root / L"tools" / L"whisper" / L"cuda", "whisper CUDA dir path mismatch");
    Require(paths.localWhisperCpuExePath() == root / L"tools" / L"whisper" / L"cpu" / L"whisper-cli.exe", "whisper CPU exe path mismatch");
    Require(paths.localWhisperCpuVersionPath() == root / L"tools" / L"whisper" / L"cpu" / L"version.txt", "whisper CPU version path mismatch");
    Require(paths.localWhisperCudaExePath() == root / L"tools" / L"whisper" / L"cuda" / L"whisper-cli.exe", "whisper CUDA exe path mismatch");
    Require(paths.localWhisperCudaVersionPath() == root / L"tools" / L"whisper" / L"cuda" / L"version.txt", "whisper CUDA version path mismatch");
    Require(paths.localWhisperModelsDir() == root / L"tools" / L"whisper" / L"models", "whisper models path mismatch");
    Require(paths.localWhisperModelPath() == root / L"tools" / L"whisper" / L"models" / L"ggml-large-v3-turbo.bin", "whisper default model path mismatch");
    Require(paths.localVotDir() == root / L"tools" / L"vot", "vot dir path mismatch");
    Require(paths.localVotExePath() == root / L"tools" / L"vot" / L"vot-helper.exe", "vot exe path mismatch");
    Require(paths.localVotVersionPath() == root / L"tools" / L"vot" / L"version.txt", "vot version path mismatch");
    Require(paths.transcriptionTempDir() == root / L"stuff" / L"transcription_tmp", "transcription temp path mismatch");
    Require(paths.voiceOverTempDir() == root / L"stuff" / L"voiceover_tmp", "voice-over temp path mismatch");
}

void TestConfigDefaultsAndRoundTrip() {
    const fs::path root = MakeTempRoot(L"YoutubeDownloaderTests_Config");
    const AppPaths paths(root);
    const AppConfig defaults = ConfigStore::Load(paths);

    Require(fs::is_regular_file(paths.configPath()), "default config should be created on first load");
    Require(defaults.quality == L"max", "default quality mismatch");
    Require(defaults.container == L"auto", "default container mismatch");
    Require(defaults.cookieSource == L"off", "default cookie source mismatch");
    Require(defaults.cookiesBrowser.empty(), "default cookie browser should be empty");
    Require(defaults.sponsorBlockMode == L"off", "default SponsorBlock mode mismatch");
    Require(defaults.uiLanguage == L"ru", "default UI language mismatch");
    Require(defaults.maxParallelDownloads == 3, "default max parallel mismatch");
    Require(defaults.autoUpdateApp == true, "default app auto update mismatch");
    Require(defaults.transcriptionEngine == TranscriptionEngine::Whisper, "default transcription engine mismatch");
    Require(defaults.whisperBackend == WhisperBackend::Auto, "default whisper backend mismatch");
    Require(defaults.whisperLanguage == L"auto", "default whisper language mismatch");
    Require(defaults.votSubtitleLanguage == L"ru", "default VOT subtitle language mismatch");
    Require(defaults.voiceOverLanguage == L"ru", "default voice-over language mismatch");
    Require(defaults.voiceOverOriginalVolumePercent == 25, "default voice-over original volume mismatch");
    Require(defaults.voiceOverFfmpegMode == VoiceOverFfmpegMode::Off, "default voice-over ffmpeg mode mismatch");
    Require(defaults.subtitleFfmpegMode == SubtitleFfmpegMode::Off, "default subtitle ffmpeg mode mismatch");
    Require(defaults.whisperPath.empty(), "default whisper path should be empty");
    Require(defaults.whisperModelPath.empty(), "default whisper model path should be empty");
    Require(defaults.votExePath.empty(), "default vot path should be empty");
    Require(!defaults.downloadDir.empty(), "default download dir is empty");

    AppConfig saved = defaults;
    saved.downloadDir = root / L"Downloads";
    saved.cookieSource = L"browser";
    saved.cookiesBrowser = L"edge";
    saved.cookiesPath = root / L"cookies.txt";
    saved.ffmpegPath = root / L"ffmpeg.exe";
    saved.ffmpegVersion = L"6.1";
    saved.transcriptionEngine = TranscriptionEngine::Vot;
    saved.whisperPath = root / L"whisper" / L"whisper-cli.exe";
    saved.whisperVersion = L"1.9.1";
    saved.whisperModelPath = root / L"models" / L"ggml-small.bin";
    saved.whisperBackend = WhisperBackend::Cuda;
    saved.whisperLanguage = L"ru";
    saved.votExePath = root / L"vot" / L"vot-helper.exe";
    saved.votExeVersion = L"2.4.12";
    saved.denoPath = root / L"deno" / L"deno.exe";
    saved.denoVersion = L"2.9.8";
    saved.votSubtitleLanguage = L"en";
    saved.voiceOverLanguage = L"en";
    saved.voiceOverOriginalVolumePercent = 40;
    saved.voiceOverFfmpegMode = VoiceOverFfmpegMode::AudioTrack;
    saved.subtitleFfmpegMode = SubtitleFfmpegMode::BurnIn;
    saved.quality = L"720p";
    saved.container = L"mp4";
    saved.sponsorBlockMode = L"sponsor_selfpromo";
    saved.uiLanguage = L"en";
    saved.maxParallelDownloads = 5;
    saved.autoUpdateApp = true;
    saved.lastYtDlpCheckAt = L"2026-06-17T20:00:00Z";
    saved.lastYtDlpVersion = L"2026.06.09";

    ConfigStore::Save(paths, saved);
    Require(fs::is_regular_file(paths.configPath()), "config file was not written");

    const AppConfig loaded = ConfigStore::Load(paths);
    Require(loaded.downloadDir == saved.downloadDir, "download dir round-trip mismatch");
    Require(loaded.cookieSource == L"browser", "cookie source round-trip mismatch");
    Require(loaded.cookiesBrowser == L"edge", "cookie browser round-trip mismatch");
    Require(loaded.cookiesPath == saved.cookiesPath, "cookies path round-trip mismatch");
    Require(loaded.ffmpegPath == saved.ffmpegPath, "ffmpeg path round-trip mismatch");
    Require(loaded.ffmpegVersion == saved.ffmpegVersion, "ffmpeg version round-trip mismatch");
    Require(loaded.transcriptionEngine == TranscriptionEngine::Vot, "transcription engine round-trip mismatch");
    Require(loaded.whisperPath == saved.whisperPath, "whisper path round-trip mismatch");
    Require(loaded.whisperVersion == saved.whisperVersion, "whisper version round-trip mismatch");
    Require(loaded.whisperModelPath == saved.whisperModelPath, "whisper model path round-trip mismatch");
    Require(loaded.whisperBackend == WhisperBackend::Cuda, "whisper backend round-trip mismatch");
    Require(loaded.whisperLanguage == L"ru", "whisper language round-trip mismatch");
    Require(loaded.votExePath == saved.votExePath, "vot path round-trip mismatch");
    Require(loaded.votExeVersion == saved.votExeVersion, "vot version round-trip mismatch");
    Require(loaded.denoPath == saved.denoPath, "deno path round-trip mismatch");
    Require(loaded.denoVersion == saved.denoVersion, "deno version round-trip mismatch");
    Require(loaded.votSubtitleLanguage == L"en", "VOT subtitle language round-trip mismatch");
    Require(loaded.voiceOverLanguage == L"en", "voice-over language round-trip mismatch");
    Require(loaded.voiceOverOriginalVolumePercent == 40, "voice-over original volume round-trip mismatch");
    Require(loaded.voiceOverFfmpegMode == VoiceOverFfmpegMode::AudioTrack, "voice-over ffmpeg mode round-trip mismatch");
    Require(loaded.subtitleFfmpegMode == SubtitleFfmpegMode::BurnIn, "subtitle ffmpeg mode round-trip mismatch");
    Require(loaded.quality == L"720p", "quality round-trip mismatch");
    Require(loaded.container == L"mp4", "container round-trip mismatch");
    Require(loaded.sponsorBlockMode == L"sponsor_selfpromo", "SponsorBlock mode round-trip mismatch");
    Require(loaded.uiLanguage == L"en", "UI language round-trip mismatch");
    Require(loaded.maxParallelDownloads == 5, "max parallel round-trip mismatch");
    Require(loaded.autoUpdateApp == true, "auto update round-trip mismatch");
    Require(loaded.lastYtDlpCheckAt == L"2026-06-17T20:00:00Z", "yt-dlp check timestamp mismatch");
    Require(loaded.lastYtDlpVersion == L"2026.06.09", "yt-dlp version mismatch");
}

void TestConfigNormalizesCookieSettings() {
    const fs::path root = MakeTempRoot(L"YoutubeDownloaderTests_ConfigCookies");
    const AppPaths paths(root);
    fs::create_directories(paths.stuffDir());

    {
        std::ofstream out(paths.configPath(), std::ios::trunc);
        out << R"json({"cookie_source":"unexpected","cookies_browser":"EDGE"})json";
    }
    AppConfig loaded = ConfigStore::Load(paths);
    Require(loaded.cookieSource == L"off", "unknown cookie source should normalize to off");
    Require(loaded.cookiesBrowser == L"edge", "supported cookie browser should normalize to lowercase");

    {
        std::ofstream out(paths.configPath(), std::ios::trunc);
        out << R"json({"cookie_source":"browser","cookies_browser":"unknown"})json";
    }
    loaded = ConfigStore::Load(paths);
    Require(loaded.cookieSource == L"browser", "valid browser cookie source should be preserved");
    Require(loaded.cookiesBrowser.empty(), "unknown cookie browser should normalize to empty");
}

void TestConfigNormalizesSponsorBlockMode() {
    const fs::path root = MakeTempRoot(L"YoutubeDownloaderTests_SponsorBlockMode");
    const AppPaths paths(root);
    fs::create_directories(paths.configPath().parent_path());
    {
        std::ofstream out(paths.configPath(), std::ios::binary | std::ios::trunc);
        out << R"json({"sponsorblock_mode":"unexpected"})json";
    }

    Require(
        ConfigStore::Load(paths).sponsorBlockMode == L"off",
        "unknown SponsorBlock mode should normalize to off"
    );
}

void TestConfigNormalizesPostProcessingLanguageOptions() {
    const fs::path root = MakeTempRoot(L"YoutubeDownloaderTests_PostProcessingLanguages");
    const AppPaths paths(root);

    fs::create_directories(paths.configPath().parent_path());
    {
        std::ofstream out(paths.configPath(), std::ios::binary | std::ios::trunc);
        out << R"json({"whisper_language":"XX","vot_subtitle_language":"ZZ","voice_over_language":"ZZ","voice_over_original_volume_percent":150})json";
    }

    AppConfig loaded = ConfigStore::Load(paths);
    Require(loaded.whisperLanguage == L"auto", "unknown transcription source language should normalize to auto");
    Require(loaded.votSubtitleLanguage == L"ru", "unknown VOT subtitle language should normalize to ru");
    Require(loaded.voiceOverLanguage == L"ru", "unknown voice-over language should normalize to ru");
    Require(loaded.voiceOverOriginalVolumePercent == 100, "voice-over original volume should clamp high values");

    loaded.whisperLanguage = L"FR";
    loaded.votSubtitleLanguage = L"EN";
    loaded.voiceOverLanguage = L"DE";
    ConfigStore::Save(paths, loaded);
    loaded = ConfigStore::Load(paths);
    Require(loaded.whisperLanguage == L"fr", "known VOT source language should lowercase");
    Require(loaded.votSubtitleLanguage == L"en", "known VOT subtitle language should lowercase");
    Require(loaded.voiceOverLanguage == L"ru", "unsupported voice-over TTS language should normalize to ru");
}

void TestDownloadAttemptResolution() {
    Require(
        ResolveDownloadAttempt(false, false) == DownloadAttemptAction::ShowYtDlpNotReady,
        "download should show a readiness message when yt-dlp is unavailable"
    );
    Require(
        ResolveDownloadAttempt(true, true) == DownloadAttemptAction::ShowPreviewLoading,
        "download should wait while preview metadata is loading"
    );
    Require(
        ResolveDownloadAttempt(true, false) == DownloadAttemptAction::Enqueue,
        "download should enqueue when yt-dlp is ready"
    );
}

void TestPreviewFetchInputValidation() {
    Require(
        ShouldStartPreviewFetchForText(L"https://youtu.be/aircAruvnKk?si=G3fqpLGT_bWn82cN"),
        "valid URL should schedule preview"
    );
    Require(
        !ShouldStartPreviewFetchForText(L"Не удалось найти скачанный медиафайл\n\nПроверенные пути:\n- C:/Video.webm"),
        "multiline error text should not schedule preview"
    );
    Require(!ShouldStartPreviewFetchForText(L"https:/"), "short URL-like text should not schedule preview");
}

void TestPingPongProgressPhase() {
    Require(PingPongProgressPhase(0, 1000) == 0.0, "ping-pong phase should start at left edge");
    Require(PingPongProgressPhase(500, 1000) == 1.0, "ping-pong phase should reach right edge halfway");
    Require(PingPongProgressPhase(1000, 1000) == 0.0, "ping-pong phase should return to left edge at period end");
    Require(PingPongProgressPhase(1250, 1000) == 0.5, "ping-pong phase should repeat smoothly");
}

void TestQueueTaskActionsForPostProcessing() {
    QueueTaskActionInput completed;
    completed.completed = true;
    completed.hasOutputFile = true;
    completed.hasSourceUrl = true;

    const std::vector<QueueTaskActionItem> actions = BuildQueueTaskActions(completed);
    Require(actions.size() == 3, "completed task should expose three actions");
    Require(actions[0].action == QueueTaskAction::Transcribe, "completed task first action should be transcribe");
    Require(actions[1].action == QueueTaskAction::Translate, "completed task second action should be translate");
    Require(actions[2].action == QueueTaskAction::Clear, "completed task third action should be clear");

    completed.postProcessingBusy = true;
    const std::vector<QueueTaskActionItem> busy = BuildQueueTaskActions(completed);
    Require(busy.size() == 1, "busy post-processing task should expose only cancel");
    Require(busy[0].action == QueueTaskAction::CancelPostProcessing, "busy post-processing action should cancel");

    completed.postProcessingBusy = false;
    completed.hasSourceUrl = false;
    const std::vector<QueueTaskActionItem> noUrl = BuildQueueTaskActions(completed);
    Require(noUrl.size() == 1, "completed task without source URL should only expose clear");
    Require(noUrl[0].action == QueueTaskAction::Clear, "completed task without source URL should expose clear action");

    QueueTaskActionInput failed;
    failed.failedOrCanceled = true;
    const std::vector<QueueTaskActionItem> failedActions = BuildQueueTaskActions(failed);
    Require(failedActions.size() == 2, "failed task should expose retry and clear");
    Require(failedActions[0].action == QueueTaskAction::Retry, "failed task first action should be retry");
    Require(failedActions[1].action == QueueTaskAction::Clear, "failed task second action should be clear");
}

void TestToolReadinessDialogContent() {
    const Localization ru;
    const ToolReadinessDialogContent whisper = BuildToolReadinessDialogContent(ToolReadinessIssue::MissingWhisperExe);
    Require(ru.Text(whisper.title) == L"Инструмент не готов", "readiness dialog title mismatch");
    const std::wstring whisperMessage = ru.Text(whisper.message);
    Require(
        whisperMessage.find(L"whisper-cli.exe") != std::wstring::npos,
        "readiness dialog should name the missing Whisper executable"
    );
    Require(
        whisperMessage.find(L"Инструменты") != std::wstring::npos,
        "readiness dialog should point to the tools section"
    );
    Require(ru.Text(whisper.openToolsText) == L"Открыть Инструменты", "readiness dialog primary action mismatch");
    Require(ru.Text(whisper.cancelText) == L"Отмена", "readiness dialog cancel action mismatch");

    const ToolReadinessDialogContent vot = BuildToolReadinessDialogContent(ToolReadinessIssue::MissingVotExe);
    Require(
        ru.Text(vot.message).find(L"vot-helper.exe") != std::wstring::npos,
        "readiness dialog should name the missing VOT executable"
    );

    const ToolReadinessDialogContent whisperSetup = BuildToolReadinessDialogContent(ToolReadinessIssue::MissingWhisperSetup);
    const std::wstring whisperSetupMessage = ru.Text(whisperSetup.message);
    Require(
        whisperSetupMessage.find(L"FFmpeg") != std::wstring::npos &&
        whisperSetupMessage.find(L"whisper-cli.exe") != std::wstring::npos &&
        whisperSetupMessage.find(L"модель") != std::wstring::npos,
        "aggregate Whisper readiness dialog should name all required components"
    );

    const ToolReadinessDialogContent whisperCuda = BuildToolReadinessDialogContent(ToolReadinessIssue::MissingWhisperCuda);
    const std::wstring whisperCudaMessage = ru.Text(whisperCuda.message);
    Require(
        whisperCudaMessage.find(L"CUDA") != std::wstring::npos &&
        whisperCudaMessage.find(L"CPU") != std::wstring::npos,
        "CUDA readiness dialog should explain CUDA fallback"
    );
}

void TestPostProcessingModeDisplayText() {
    const Localization ru;
    Require(
        ru.Text(VoiceOverFfmpegModeDisplayText(VoiceOverFfmpegMode::Off)) == L"Выкл",
        "voice-over off display text mismatch"
    );
    Require(
        ru.Text(VoiceOverFfmpegModeDisplayText(VoiceOverFfmpegMode::AudioTrack)) == L"Аудиодорожка",
        "voice-over audio track display text should be clear Russian"
    );
    Require(
        ru.Text(VoiceOverFfmpegModeDisplayText(VoiceOverFfmpegMode::Mix)) == L"Смешать",
        "voice-over mix display text mismatch"
    );
    Require(
        ru.Text(SubtitleFfmpegModeDisplayText(SubtitleFfmpegMode::Off)) == L"Выкл",
        "subtitle off display text mismatch"
    );
    Require(
        ru.Text(SubtitleFfmpegModeDisplayText(SubtitleFfmpegMode::SubtitleTrack)) == L"Дорожка субтитров",
        "subtitle track display text should be clear Russian"
    );
    Require(
        ru.Text(SubtitleFfmpegModeDisplayText(SubtitleFfmpegMode::BurnIn)) == L"Вшить в видео",
        "subtitle burn-in display text should be clear Russian"
    );
    Require(
        ru.Text(OpenDownloadFolderButtonText()) == L"Открыть папку",
        "main open-folder button text should be explicit"
    );
    Require(
        TranslationSettingsCollapsedIcon() == L"⇄",
        "collapsed translation settings icon should communicate voice-over"
    );
    Require(
        ru.Text(ToolSetupButtonText()) == L"Настроить",
        "tool setup button text should open setup dialogs"
    );
    Require(
        WhisperBackendStatusText(WhisperBackend::Cuda, WhisperBackend::Cuda, true) == L"CUDA",
        "ready selected CUDA backend should show CUDA status"
    );
    Require(
        ru.Text(WhisperBackendStatusText(WhisperBackend::Cuda, WhisperBackend::Cpu, false)) == L"CUDA нет",
        "missing selected CUDA backend should show unavailable CUDA status"
    );
    Require(
        WhisperBackendStatusText(WhisperBackend::Auto, WhisperBackend::Cpu, false) == L"CPU",
        "auto backend resolved to CPU should show CPU status"
    );
    Require(
        ru.Text(WhisperInstallButtonText(WhisperBackend::Cuda, true, true)) == L"Переустановить CUDA",
        "installed CUDA whisper should expose CUDA reinstall action"
    );
    Require(
        ru.Text(WhisperInstallButtonText(WhisperBackend::Cpu, true, false)) == L"Установить CUDA",
        "available CUDA candidate should offer CUDA install even when CPU is configured"
    );
    Require(
        !IsWhisperInstallTargetInstalled(WhisperBackend::Cuda, true, false),
        "installed CPU backend should not make the CUDA install target look installed"
    );
    Require(
        IsWhisperInstallTargetInstalled(WhisperBackend::Cuda, true, true),
        "installed CUDA backend should make the CUDA install target look installed"
    );
    Require(
        IsWhisperInstallTargetInstalled(WhisperBackend::Cpu, true, false),
        "installed CPU backend should make the CPU install target look installed"
    );
    Require(
        ru.Text(WhisperInstallButtonText(WhisperBackend::Cuda, false, false)) == L"Установить CPU",
        "missing CUDA candidate should offer CPU install"
    );
    const std::wstring ffmpegTooltip = FfmpegGatedOptionTooltip(L"Добавлять дорожку");
    Require(
        ffmpegTooltip == L"Добавлять дорожку",
        "FFmpeg gated tooltip should keep only the action text"
    );
    Require(
        ru.Text(LocalizedToolErrorText("operation canceled")) == L"Операция отменена",
        "tool cancellation error should be localized"
    );
    Require(
        ru.Text(LocalizedToolErrorText("media file is no longer available")) == L"Исходный медиафайл больше недоступен",
        "missing media revalidation error should be localized"
    );
    Require(
        ru.Text(LocalizedToolErrorText("whisper-cli.exe is no longer available")) == L"whisper-cli.exe больше недоступен",
        "missing whisper revalidation error should be localized"
    );
    Require(
        ru.Text(LocalizedToolErrorText("Whisper model is no longer available")) == L"Модель Whisper больше недоступна",
        "missing whisper model revalidation error should be localized"
    );
    Require(
        ru.Text(LocalizedToolErrorText("vot-helper.exe is no longer available")) == L"vot-helper.exe больше недоступен",
        "missing VOT revalidation error should be localized"
    );
    Require(
        ru.Text(LocalizedToolErrorText("installed VOT helper self-test failed")) == L"VOT helper установлен, но не прошёл проверку запуска",
        "VOT self-test install error should be localized"
    );
    Require(
        ru.Text(LocalizedToolErrorText("installed whisper.cpp self-test failed")) == L"Whisper.cpp установлен, но не прошёл проверку запуска",
        "Whisper self-test install error should be localized"
    );
    Require(
        ProgressTaskFailureMessage(ProgressTaskKind::FfmpegInstall) == L"dialog.failed_to_install_ffmpeg",
        "FFmpeg progress failure key mismatch"
    );
    Require(
        ProgressTaskFailureMessage(ProgressTaskKind::WhisperInstall) == L"dialog.failed_to_install_whisper_cpp",
        "Whisper progress failure key mismatch"
    );
    Require(
        ProgressTaskFailureMessage(ProgressTaskKind::WhisperModelDownload) == L"dialog.failed_to_download_the_whisper_model",
        "Whisper model progress failure key mismatch"
    );
    Require(
        ProgressTaskFailureMessage(ProgressTaskKind::VotInstall) == L"dialog.failed_to_install_vot_helper",
        "VOT progress failure key mismatch"
    );
    Require(ProgressTaskFailureMessage(ProgressTaskKind::DenoInstall) == L"dialog.failed_to_install_deno",
        "Deno progress failure key mismatch");
    Require(ProgressTaskUnknownErrorMessage(ProgressTaskKind::DenoInstall) == L"dialog.unknown_deno_installation_error",
        "Deno progress unknown error key mismatch");
    Require(ProgressTaskSuccessMessage(ProgressTaskKind::DenoInstall, true) == L"dialog.deno_installed",
        "Deno progress success key mismatch");
    Require(
        ProgressTaskFailureMessage(ProgressTaskKind::AppUpdate) == L"dialog.failed_to_update_the_application",
        "app update progress failure key mismatch"
    );
    Require(
        ProgressTaskUnknownErrorMessage(ProgressTaskKind::FfmpegInstall) == L"dialog.unknown_ffmpeg_installation_error",
        "FFmpeg unknown error key mismatch"
    );
    Require(
        ProgressTaskUnknownErrorMessage(ProgressTaskKind::WhisperInstall) == L"dialog.unknown_whisper_cpp_installation_error",
        "Whisper unknown error key mismatch"
    );
    Require(
        ProgressTaskUnknownErrorMessage(ProgressTaskKind::WhisperModelDownload) == L"dialog.unknown_whisper_model_download_error",
        "Whisper model unknown error key mismatch"
    );
    Require(
        ProgressTaskUnknownErrorMessage(ProgressTaskKind::VotInstall) == L"dialog.unknown_vot_helper_installation_error",
        "VOT unknown error key mismatch"
    );
    Require(
        ProgressTaskUnknownErrorMessage(ProgressTaskKind::AppUpdate) == L"dialog.unknown_application_update_error",
        "app update unknown error key mismatch"
    );
    Require(
        ProgressTaskSuccessMessage(ProgressTaskKind::FfmpegInstall, true) == L"dialog.ffmpeg_installed",
        "FFmpeg success key mismatch"
    );
    Require(
        ProgressTaskSuccessMessage(ProgressTaskKind::WhisperInstall, true) == L"dialog.whisper_cpp_installed",
        "Whisper success key should use installed text when model is ready"
    );
    Require(
        ProgressTaskSuccessMessage(ProgressTaskKind::WhisperInstall, false) ==
            L"dialog.whisper_cpp_installed_now_download_a_model_the_model_win",
        "Whisper success key should ask for model when missing"
    );
    Require(
        ProgressTaskSuccessMessage(ProgressTaskKind::WhisperModelDownload, true) == L"dialog.whisper_model_downloaded",
        "Whisper model success key mismatch"
    );
    Require(
        ProgressTaskSuccessMessage(ProgressTaskKind::VotInstall, true) == L"dialog.vot_helper_installed",
        "VOT success key mismatch"
    );
    Require(
        ProgressTaskSuccessMessage(ProgressTaskKind::AppUpdate, true) ==
            L"dialog.update_downloaded_the_application_will_close_and_restart",
        "app update success key mismatch"
    );
    Require(
        ProgressDoneButtonText(ProgressTaskKind::WhisperInstall, true, false) == L"dialog.models",
        "Whisper install without model should switch done button to models"
    );
    Require(
        ProgressDoneButtonText(ProgressTaskKind::WhisperInstall, true, true) == L"OK",
        "Whisper install with model should use OK"
    );
    Require(
        ProgressDoneButtonText(ProgressTaskKind::FfmpegInstall, true, false) == L"OK",
        "other progress modes should use OK"
    );
    Require(
        LocalizedToolErrorText("network failed") == L"network failed",
        "unknown tool errors should keep their original text"
    );
    Require(
        LocalizedToolErrorText("\xD0\xBE\xD1\x88\xD0\xB8\xD0\xB1\xD0\xBA\xD0\xB0 \xD0\xB0\xD1\x80\xD1\x85\xD0\xB8\xD0\xB2\xD0\xB0") == L"ошибка архива",
        "unknown UTF-8 tool errors should decode before display"
    );
}

void TestAffectedFilesPrompts() {
    const fs::path media = L"C:\\Videos\\clip.mp4";

    const AffectedFilesPrompt track = BuildVoiceOverPrompt(VoiceOverFfmpegMode::AudioTrack, media);
    Require(track.translation && track.confirmText == L"actions.translate", "translation prompt should confirm with Translate");
    Require(track.description == L"app.translation_adds_an_audio_track", "audio track translation description mismatch");
    Require(track.changedMedia == media, "audio track translation changes the video in place");
    Require(BuildVoiceOverPrompt(VoiceOverFfmpegMode::Mix, media).description == L"app.translation_mixes_with_the_original_sound",
        "mixed translation description mismatch");
    const AffectedFilesPrompt mp3Only = BuildVoiceOverPrompt(VoiceOverFfmpegMode::Off, media);
    Require(mp3Only.description == L"app.translation_saves_a_separate_mp3", "MP3-only translation description mismatch");
    Require(mp3Only.changedMedia.empty(), "MP3-only translation does not change the video");

    const AffectedFilesPrompt subtitles = BuildTranscriptionPrompt(SubtitleFfmpegMode::SubtitleTrack, media);
    Require(!subtitles.translation && subtitles.confirmText == L"actions.transcribe", "transcription prompt should confirm with Transcribe");
    Require(subtitles.description == L"app.transcription_adds_a_subtitle_track", "subtitle track description mismatch");
    Require(subtitles.changedMedia == media, "subtitle track changes the video in place");
    Require(BuildTranscriptionPrompt(SubtitleFfmpegMode::BurnIn, media).description == L"app.transcription_burns_subtitles_into_the_picture",
        "burn-in description mismatch");
    Require(BuildTranscriptionPrompt(SubtitleFfmpegMode::Off, media).changedMedia.empty(), "file-only transcription does not change the video");
}

void TestPostProcessingQueueStatusText() {
    const Localization ru;
    Require(
        ru.Text(PostProcessingQueueStatusText(QueueTaskAction::Transcribe)) == L"Ожидает транскрибации...",
        "queued transcription status should name the operation"
    );
    Require(
        ru.Text(PostProcessingQueueStatusText(QueueTaskAction::Translate)) == L"Ожидает перевода...",
        "queued translation status should name the operation"
    );
    Require(
        ru.Text(PostProcessingQueueStatusText(QueueTaskAction::None)) == L"Ожидает обработки...",
        "unknown queued post-processing status should fall back to generic text"
    );
}

void TestCompletedQueueTaskActionsDoNotDependOnOutputProbe() {
    QueueTaskActionInput completed;
    completed.completed = true;
    completed.hasSourceUrl = true;
    completed.hasOutputFile = false;

    const std::vector<QueueTaskActionItem> actions = BuildQueueTaskActions(completed);
    Require(actions.size() == 3, "completed task with source URL should expose post-processing actions");
    Require(actions[0].action == QueueTaskAction::Transcribe, "completed task first action should be transcribe");
    Require(actions[1].action == QueueTaskAction::Translate, "completed task second action should be translate");
    Require(actions[2].action == QueueTaskAction::Clear, "completed task third action should be clear");
}

void TestWhisperInstallBackendSelection() {
    Require(
        SelectWhisperInstallBackend(WhisperBackend::Auto, true) == WhisperBackend::Cuda,
        "auto whisper install should prefer CUDA when available"
    );
    Require(
        SelectWhisperInstallBackend(WhisperBackend::Auto, false) == WhisperBackend::Cpu,
        "auto whisper install should use CPU when CUDA is unavailable"
    );
    Require(
        SelectWhisperInstallBackend(WhisperBackend::Cuda, false) == WhisperBackend::Cpu,
        "explicit CUDA whisper install should fall back to CPU when CUDA is unavailable"
    );
    Require(
        SelectWhisperInstallBackend(WhisperBackend::Cpu, true) == WhisperBackend::Cuda,
        "whisper install should prefer CUDA when available even if CPU is configured"
    );
}

void TestWhisperCudaReadiness() {
    Require(
        !ShouldBlockWhisperCudaBackend(WhisperBackend::Auto, WhisperBackend::Cpu, false),
        "auto backend should not block when CPU is selected"
    );
    Require(
        !ShouldBlockWhisperCudaBackend(WhisperBackend::Cuda, WhisperBackend::Cuda, true),
        "selected CUDA backend should be ready when CUDA executable and runtime are available"
    );
    Require(
        ShouldBlockWhisperCudaBackend(WhisperBackend::Cuda, WhisperBackend::Cpu, true),
        "selected CUDA backend should block when resolver fell back to CPU"
    );
    Require(
        ShouldBlockWhisperCudaBackend(WhisperBackend::Cuda, WhisperBackend::Cuda, false),
        "selected CUDA backend should block when CUDA runtime candidate is unavailable"
    );
    Require(
        ResolveWhisperCudaReadinessAction(
            WhisperBackend::Cuda,
            WhisperBackend::Cuda,
            false,
            true,
            true
        ) == WhisperCudaReadinessAction::FallbackToCpu,
        "failed CUDA self-test should fall back to tested CPU when model is ready"
    );
    Require(
        ResolveWhisperCudaReadinessAction(
            WhisperBackend::Cuda,
            WhisperBackend::Cuda,
            false,
            false,
            true
        ) == WhisperCudaReadinessAction::BlockCuda,
        "failed CUDA self-test should block when CPU fallback is unavailable or untested"
    );
    Require(
        ResolveWhisperCudaReadinessAction(
            WhisperBackend::Cuda,
            WhisperBackend::Cpu,
            false,
            false,
            true
        ) == WhisperCudaReadinessAction::BlockCuda,
        "resolved CPU fallback should block when CPU self-test fails"
    );
    Require(
        ResolveWhisperCudaReadinessAction(
            WhisperBackend::Cuda,
            WhisperBackend::Cpu,
            true,
            true,
            true
        ) == WhisperCudaReadinessAction::FallbackToCpu,
        "resolved CPU fallback should be accepted and persisted for selected CUDA"
    );
    Require(
        ResolveWhisperCudaReadinessAction(
            WhisperBackend::Auto,
            WhisperBackend::Cpu,
            false,
            true,
            true
        ) == WhisperCudaReadinessAction::UseResolvedBackend,
        "auto backend should use resolved CPU without CUDA readiness handling"
    );
    Require(
        ShouldRetryWhisperCudaFailureWithCpu(
            WhisperBackend::Cuda,
            WhisperBackend::Cuda,
            false,
            false,
            true,
            true,
            true
        ),
        "failed CUDA transcription should retry with CPU when fallback is ready"
    );
    Require(
        !ShouldRetryWhisperCudaFailureWithCpu(
            WhisperBackend::Cuda,
            WhisperBackend::Cuda,
            false,
            true,
            true,
            true,
            true
        ),
        "canceled CUDA transcription should not retry with CPU"
    );
    Require(
        !ShouldRetryWhisperCudaFailureWithCpu(
            WhisperBackend::Auto,
            WhisperBackend::Cuda,
            false,
            false,
            true,
            true,
            true
        ),
        "auto-selected CUDA failure should not persist an explicit CPU fallback"
    );
    Require(
        !ShouldRetryWhisperCudaFailureWithCpu(
            WhisperBackend::Cuda,
            WhisperBackend::Cuda,
            false,
            false,
            true,
            false,
            true
        ),
        "failed CUDA transcription should not retry when CPU self-test fails"
    );
    Require(
        ShouldFallbackWhisperCudaInstallToCpu(
            WhisperBackend::Cuda,
            "installed whisper.cpp self-test failed",
            true,
            true,
            true
        ),
        "failed CUDA install self-test should fall back to tested CPU with model"
    );
    Require(
        !ShouldFallbackWhisperCudaInstallToCpu(
            WhisperBackend::Cpu,
            "installed whisper.cpp self-test failed",
            true,
            true,
            true
        ),
        "CPU install should not use CUDA setup fallback"
    );
    Require(
        !ShouldFallbackWhisperCudaInstallToCpu(
            WhisperBackend::Cuda,
            "whisper.cpp release asset was not found",
            true,
            true,
            true
        ),
        "CUDA install should not fall back to CPU for unrelated setup failures"
    );
    Require(
        !ShouldFallbackWhisperCudaInstallToCpu(
            WhisperBackend::Cuda,
            "installed whisper.cpp self-test failed",
            true,
            true,
            false
        ),
        "CUDA install fallback should require a ready model"
    );
}

void TestAffectedFileOverwriteLists() {
    const fs::path root = MakeTempRoot(L"YoutubeDownloaderTests_AffectedFiles");
    const fs::path media = root / L"Downloads" / L"Video One.mp4";
    fs::create_directories(media.parent_path());
    {
        std::ofstream out(media, std::ios::binary);
        out << "media";
    }

    const fs::path transcriptTxt = root / L"Downloads" / L"Video One.txt";
    {
        std::ofstream out(transcriptTxt, std::ios::binary);
        out << "existing transcript";
    }

    TranscriptionPaths transcriptionPaths;
    transcriptionPaths.finalTextPath = transcriptTxt;
    transcriptionPaths.finalSrtPath = root / L"Downloads" / L"Video One.srt";
    transcriptionPaths.finalVideoPath = media;

    std::vector<fs::path> affected = BuildTranscriptionAffectedFiles(
        transcriptionPaths,
        SubtitleFfmpegMode::SubtitleTrack
    );
    Require(affected.size() == 2, "subtitle track should list existing transcript and original video");
    Require(affected[0] == transcriptTxt, "transcription affected sidecar mismatch");
    Require(affected[1] == media, "transcription affected video mismatch");

    affected = BuildTranscriptionAffectedFiles(transcriptionPaths, SubtitleFfmpegMode::Off);
    Require(affected.size() == 1, "subtitle off should list only existing sidecars");
    Require(affected[0] == transcriptTxt, "subtitle off affected sidecar mismatch");

    VoiceOverTranslationPaths voicePaths;
    voicePaths.finalAudioPath = root / L"Downloads" / L"Video One.vot.ru.mp3";
    voicePaths.finalVideoPath = media;
    affected = BuildVoiceOverAffectedFiles(voicePaths, VoiceOverFfmpegMode::Mix);
    Require(affected.size() == 1, "voice-over mix should list original video even before MP3 exists");
    Require(affected[0] == media, "voice-over mix affected video mismatch");

    {
        std::ofstream out(voicePaths.finalAudioPath, std::ios::binary);
        out << "existing mp3";
    }
    affected = BuildVoiceOverAffectedFiles(voicePaths, VoiceOverFfmpegMode::Off);
    Require(affected.size() == 1, "voice-over off should list existing MP3 only");
    Require(affected[0] == voicePaths.finalAudioPath, "voice-over affected MP3 mismatch");
}

void TestPostProcessingAffectedFileApprovalRevalidation() {
    const fs::path root = MakeTempRoot(L"YoutubeDownloaderTests_AffectedApproval");
    const fs::path media = root / L"Downloads" / L"Video One.mp4";
    const fs::path transcriptTxt = root / L"Downloads" / L"Video One.txt";
    const fs::path transcriptSrt = root / L"Downloads" / L"Video One.srt";

    const std::vector<fs::path> approved{media, transcriptTxt};
    const std::vector<fs::path> current{media, transcriptTxt, transcriptSrt};
    const std::vector<fs::path> unapproved = FindUnapprovedAffectedFiles(current, approved);

    Require(unapproved.size() == 1, "new affected output should require fresh approval");
    Require(unapproved[0] == transcriptSrt, "unapproved affected output mismatch");
    Require(
        FindUnapprovedAffectedFiles(approved, current).empty(),
        "previously approved affected outputs should not be rejected"
    );
    Require(
        Localization().Text(LocalizedToolErrorText("post-processing output conflict is no longer approved")) ==
            L"Появился новый конфликт вывода. Повторите операцию и подтвердите перезапись.",
        "new output conflict revalidation error should be localized"
    );
}

void TestPostProcessingOriginalMediaReplacement() {
    const fs::path root = MakeTempRoot(L"YoutubeDownloaderTests_PostProcessingReplaceMedia");
    const fs::path original = root / L"video.mp4";
    const fs::path replacement = root / L"video.tmp.mp4";
    const fs::path missingReplacement = root / L"missing.tmp.mp4";

    auto writeText = [](const fs::path& path, const std::string& text) {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out << text;
    };
    auto readText = [](const fs::path& path) {
        std::ifstream in(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    };

    writeText(original, "original video");
    writeText(replacement, "processed video");

    Require(
        ReplaceOriginalMediaWithPostProcessedFile(replacement, original),
        "post-processing replacement should commit a valid temp media file"
    );
    Require(readText(original) == "processed video", "original media should contain processed content after replacement");
    Require(!fs::exists(replacement), "committed post-processing temp media should be removed");

    Require(
        !ReplaceOriginalMediaWithPostProcessedFile(missingReplacement, original),
        "post-processing replacement should reject a missing temp media file"
    );
    Require(readText(original) == "processed video", "failed post-processing replacement should keep original media untouched");

    writeText(original, "stable video");
    writeText(replacement, "locked processed video");
    HANDLE lockedReplacement = CreateFileW(
        replacement.c_str(),
        GENERIC_READ,
        FILE_SHARE_READ,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr
    );
    Require(lockedReplacement != INVALID_HANDLE_VALUE, "fixture should lock replacement media file");
    const bool lockedReplaced = ReplaceOriginalMediaWithPostProcessedFile(replacement, original);
    CloseHandle(lockedReplacement);

    Require(!lockedReplaced, "locked post-processing temp media should not be committed");
    Require(fs::is_regular_file(original), "failed locked replacement should keep original media file");
    Require(readText(original) == "stable video", "failed locked replacement should preserve original media content");
}

// Set YOUTUBEDOWNLOADER_TEST_OTHER_DRIVE_DIR to a folder on another drive than %TEMP% to run this.
void TestPostProcessingOriginalMediaReplacementAcrossDrives() {
    wchar_t otherDrive[MAX_PATH] = {};
    if (GetEnvironmentVariableW(L"YOUTUBEDOWNLOADER_TEST_OTHER_DRIVE_DIR", otherDrive, MAX_PATH) == 0) {
        return;
    }
    const fs::path tempRoot = MakeTempRoot(L"YoutubeDownloaderTests_PostProcessingReplaceAcrossDrives");
    const fs::path otherRoot = fs::path(otherDrive) / L"YoutubeDownloaderTests_ReplaceAcrossDrives";
    Require(tempRoot.root_name() != otherRoot.root_name(), "cross-drive fixture must be on another drive than TEMP");
    fs::remove_all(otherRoot);
    fs::create_directories(otherRoot);

    auto writeText = [](const fs::path& path, const std::string& text) {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out << text;
    };
    auto readText = [](const fs::path& path) {
        std::ifstream in(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    };

    const fs::path original = otherRoot / L"video.mp4";
    const fs::path replacement = tempRoot / L"video.tmp.mp4";
    writeText(original, "original video");
    writeText(replacement, "processed video");
    Require(ReplaceOriginalMediaWithPostProcessedFile(replacement, original), "cross-drive replacement should succeed");
    Require(readText(original) == "processed video", "cross-drive replacement should write processed content");
    Require(!fs::exists(replacement), "cross-drive replacement should remove the temp media");

    const fs::path missingOriginal = otherRoot / L"new.mp4";
    writeText(replacement, "new video");
    Require(ReplaceOriginalMediaWithPostProcessedFile(replacement, missingOriginal), "cross-drive move should succeed");
    Require(readText(missingOriginal) == "new video", "cross-drive move should write the media");

    std::size_t leftovers = 0;
    for (const auto& entry : fs::directory_iterator(otherRoot)) {
        leftovers += entry.path().extension() == L".tmp" ? 1 : 0;
    }
    Require(leftovers == 0, "cross-drive replacement should not leave temp files next to the original");
    fs::remove_all(otherRoot);
}

void TestPostProcessingSidecarCommitPreservesExistingDestinationOnFailure() {
    const fs::path root = MakeTempRoot(L"YoutubeDownloaderTests_PostProcessingSidecarCommit");
    const fs::path existing = root / L"video.vot.ru.mp3";
    const fs::path staged = root / L"tmp" / L"video.vot.ru.mp3";

    auto writeText = [](const fs::path& path, const std::string& text) {
        fs::create_directories(path.parent_path());
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out << text;
    };
    auto readText = [](const fs::path& path) {
        std::ifstream in(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    };

    writeText(existing, "previous mp3");
    writeText(staged, "new mp3");

    HANDLE lockedStaged = CreateFileW(
        staged.c_str(),
        GENERIC_READ,
        0,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr
    );
    Require(lockedStaged != INVALID_HANDLE_VALUE, "fixture should lock staged sidecar file");
    const bool committed = CommitPostProcessingSidecarFile(staged, existing);
    CloseHandle(lockedStaged);

    Require(!committed, "locked staged sidecar should not be committed");
    Require(fs::is_regular_file(existing), "failed sidecar commit should keep existing sidecar file");
    Require(readText(existing) == "previous mp3", "failed sidecar commit should preserve existing sidecar content");
}

void TestEditContextMenuModel() {
    const std::vector<EditContextMenuItem> emptyItems = BuildEditContextMenuItems(false, false, false, false);
    Require(emptyItems.size() == 8, "edit menu should keep a stable command layout");
    Require(emptyItems[0].id == IdEditMenuUndo && !emptyItems[0].enabled, "undo should be disabled without undo state");
    Require(emptyItems[2].id == IdEditMenuCut && !emptyItems[2].enabled, "cut should be disabled without selection");
    Require(emptyItems[4].id == IdEditMenuPaste && !emptyItems[4].enabled, "paste should be disabled without clipboard text");
    Require(emptyItems[7].id == IdEditMenuSelectAll && !emptyItems[7].enabled, "select all should be disabled without text");
    Require(EditContextMenuHeight(emptyItems) == 228, "edit menu height mismatch");
    Require(HitTestEditContextMenuItem(emptyItems, 2 + 34 + 10 + 1) == 0, "disabled cut command should not hit");

    const std::vector<EditContextMenuItem> activeItems = BuildEditContextMenuItems(true, true, true, true);
    Require(activeItems[0].enabled, "undo should be enabled when edit can undo");
    Require(activeItems[2].enabled, "cut should be enabled when text is selected");
    Require(activeItems[3].enabled, "copy should be enabled when text is selected");
    Require(activeItems[4].enabled, "paste should be enabled when clipboard has text");
    Require(activeItems[7].enabled, "select all should be enabled when edit has text");
    Require(HitTestEditContextMenuItem(activeItems, 2 + 34 + 10 + 1) == IdEditMenuCut, "active cut command hit mismatch");
    Require(HitTestEditContextMenuItem(activeItems, EditContextMenuHeight(activeItems) + 5) == 0, "outside menu should not hit");
}

struct PasteEditSubclassState {
    WNDPROC originalWindowProc = nullptr;
    const wchar_t* replacementText = nullptr;
    bool pasteReceived = false;
};

LRESULT CALLBACK PasteEditSubclassProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* state = reinterpret_cast<PasteEditSubclassState*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (state != nullptr && message == WM_PASTE) {
        state->pasteReceived = true;
        SendMessageW(
            window,
            EM_REPLACESEL,
            TRUE,
            reinterpret_cast<LPARAM>(state->replacementText)
        );
        return 0;
    }

    if (state != nullptr && state->originalWindowProc != nullptr) {
        return CallWindowProcW(state->originalWindowProc, window, message, wParam, lParam);
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

void TestPasteReplacesExistingEditText() {
    const std::wstring existingUrl = L"https://example.invalid/old";
    const std::wstring replacementUrl = L"https://www.youtube.com/watch?v=unicode_тест";

    HWND edit = CreateWindowExW(
        0,
        L"EDIT",
        existingUrl.c_str(),
        WS_POPUP | ES_AUTOHSCROLL,
        0,
        0,
        320,
        24,
        nullptr,
        nullptr,
        GetModuleHandleW(nullptr),
        nullptr
    );
    Require(edit != nullptr, "failed to create hidden edit control");

    PasteEditSubclassState state;
    state.replacementText = replacementUrl.c_str();
    SetWindowLongPtrW(edit, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&state));
    state.originalWindowProc = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(
        edit,
        GWLP_WNDPROC,
        reinterpret_cast<LONG_PTR>(PasteEditSubclassProc)
    ));
    const bool subclassInstalled = state.originalWindowProc != nullptr;
    std::wstring pastedText;
    bool editFocused = false;
    if (subclassInstalled) {
        PasteReplacingEditText(edit);

        const int textLength = GetWindowTextLengthW(edit);
        std::vector<wchar_t> textBuffer(static_cast<std::size_t>(textLength) + 1);
        GetWindowTextW(edit, textBuffer.data(), static_cast<int>(textBuffer.size()));
        pastedText = textBuffer.data();
        editFocused = GetFocus() == edit;

        SetWindowLongPtrW(edit, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(state.originalWindowProc));
    }
    SetWindowLongPtrW(edit, GWLP_USERDATA, 0);
    DestroyWindow(edit);

    Require(subclassInstalled, "failed to subclass hidden edit control");
    Require(state.pasteReceived, "paste action should send WM_PASTE to the edit control");
    Require(editFocused, "paste should focus the edit control");
    Require(pastedText == replacementUrl, "paste should replace the complete edit text");
}

void TestPasteReplacingEditTextIgnoresInvalidHandles() {
    PasteReplacingEditText(nullptr);
    PasteReplacingEditText(reinterpret_cast<HWND>(static_cast<std::uintptr_t>(1)));
}

void TestModalOwnerRestorationPreservesEnabledState() {
    HWND owner = CreateWindowExW(
        0,
        L"STATIC",
        L"Hidden owner",
        WS_OVERLAPPEDWINDOW,
        -32000,
        -32000,
        320,
        200,
        nullptr,
        nullptr,
        GetModuleHandleW(nullptr),
        nullptr
    );
    Require(owner != nullptr, "failed to create hidden owner window");

    EnableWindow(owner, FALSE);
    RestoreModalOwner(owner, false);
    Require(IsWindowEnabled(owner) == FALSE, "owner should stay disabled when it was not previously enabled");

    ShowWindow(owner, SW_SHOWMINNOACTIVE);
    const bool wasIconic = IsIconic(owner) != FALSE;
    RestoreModalOwner(owner, true);
    const bool ownerEnabled = IsWindowEnabled(owner) != FALSE;
    const bool ownerRestored = IsIconic(owner) == FALSE;
    const bool ownerActivated = GetActiveWindow() == owner;

    ShowWindow(owner, SW_HIDE);
    DestroyWindow(owner);

    Require(wasIconic, "owner fixture should start minimized");
    Require(ownerEnabled, "owner should be re-enabled when it was previously enabled");
    Require(ownerRestored, "iconic owner should be restored");
    Require(ownerActivated, "restored owner should become the active window on its creating thread");
}

void TestRestoreModalOwnerIgnoresInvalidHandles() {
    RestoreModalOwner(nullptr, true);
    RestoreModalOwner(reinterpret_cast<HWND>(static_cast<std::uintptr_t>(1)), true);
}

void TestConfigParallelDownloadBounds() {
    const fs::path root = MakeTempRoot(L"YoutubeDownloaderTests_ConfigBounds");
    const AppPaths paths(root);

    {
        fs::create_directories(paths.configPath().parent_path());
        std::ofstream out(paths.configPath());
        out << R"json({"max_parallel_downloads": 1})json";
    }
    Require(ConfigStore::Load(paths).maxParallelDownloads == 1, "parallel downloads should clamp to minimum 1");

    {
        std::ofstream out(paths.configPath(), std::ios::trunc);
        out << R"json({"max_parallel_downloads": 99})json";
    }
    Require(ConfigStore::Load(paths).maxParallelDownloads == 10, "parallel downloads should clamp to maximum 10");
}

void TestConfigUtf8RoundTrip() {
    const fs::path root = MakeTempRoot(L"YoutubeDownloaderTests_ConfigUtf8");
    const AppPaths paths(root);

    AppConfig saved = ConfigStore::Load(paths);
    saved.downloadDir = root / L"Загрузки";
    saved.cookiesPath = root / L"куки.txt";
    saved.ffmpegPath = root / L"инструменты" / L"ffmpeg.exe";
    saved.quality = L"1080p";
    saved.container = L"mkv";
    saved.lastYtDlpVersion = L"2026.06.17";

    ConfigStore::Save(paths, saved);
    const AppConfig loaded = ConfigStore::Load(paths);

    Require(loaded.downloadDir == saved.downloadDir, "utf8 download dir round-trip mismatch");
    Require(loaded.cookiesPath == saved.cookiesPath, "utf8 cookies path round-trip mismatch");
    Require(loaded.ffmpegPath == saved.ffmpegPath, "utf8 ffmpeg path round-trip mismatch");
    Require(loaded.quality == L"1080p", "utf8 quality round-trip mismatch");
    Require(loaded.container == L"mkv", "utf8 container round-trip mismatch");
    Require(loaded.lastYtDlpVersion == L"2026.06.17", "utf8 version round-trip mismatch");
}

template <typename Predicate>
bool WaitUntil(Predicate predicate, std::chrono::milliseconds timeout = std::chrono::seconds(2)) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline) {
        if (predicate()) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return predicate();
}

void TestHumanReadableErrors() {
    Localization::SetActive(Localization{});
    const Localization russian;
    const struct { const char* raw; const wchar_t* key; } cases[] = {
        {"HTTP request failed (Win32 error 12007)", L"errors.dns"},
        {"ERROR: [WinError 10051] A socket operation was attempted to an unreachable network", L"errors.connection"},
        {"ERROR: [Errno 11001] getaddrinfo failed", L"errors.dns"},
        {"HTTP request failed (Win32 error 12002)", L"errors.timeout"},
        {"ERROR: [WinError 10054] connection reset by peer", L"errors.connection_lost"},
        {"HTTP request failed (Win32 error 12175)", L"errors.tls"},
        {"ERROR: HTTP Error 401: Unauthorized", L"errors.authentication"},
        {"unexpected HTTP status 403", L"errors.forbidden"},
        {"HTTP Error 404: Not Found", L"errors.not_found"},
        {"HTTP Error 429: Too Many Requests", L"errors.rate_limit"},
        {"HTTP Error 503: Service Unavailable", L"errors.server"},
        {"ERROR: Sign in to confirm you're not a bot", L"errors.authentication"},
        {"ERROR: Video unavailable. This video is private", L"errors.media_unavailable"},
        {"Requested format is not available", L"errors.format_unavailable"},
        {"WARNING: [youtube] x: n challenge solving failed: Some formats may be missing. "
         "Ensure you have a supported JavaScript runtime\nERROR: [youtube] x: Requested format is not available",
         L"errors.js_runtime_missing"},
        {"[Errno 28] No space left on device", L"errors.disk_full"},
        {"[WinError 5] Access is denied", L"errors.file_access"},
        {"[Errno 32] Broken pipe", L"errors.connection_lost"},
        {"[Errno 5] Input/output error", L"errors.file_io"},
        {"[WinError 32] Sharing violation", L"errors.file_access"},
        {"HTTP request failed with status 401", L"errors.authentication"},
        {"failed to create process", L"errors.process_start"},
        {"unknown failure in video-401-10051.mp4", L"errors.operation_failed"},
        {"HTTP Error 4010; Win32 error 120070", L"errors.operation_failed"},
        {"", L"errors.operation_failed"},
    };
    for (const auto& item : cases) {
        const auto explanation = russian.Text(item.key);
        const auto text = ErrorDetails(Utf8ToWide(item.raw));
        Require(text.starts_with(explanation), "error should start with a human-readable explanation");
        if (*item.raw) {
            Require(text.find(Utf8ToWide(item.raw)) != std::wstring::npos, "detailed error should preserve the original diagnostic");
        }
    }
    Require(LocalizedToolErrorText("dialog.cookies_login_failed") == L"dialog.cookies_login_failed",
        "existing localized errors should keep their keys");

    const fs::path root = MakeTempRoot(L"YoutubeDownloaderTests_ErrorDescriptions");
    Logger logger{AppPaths(root)};
    const std::wstring raw = L"Download task failed: id=7 error=HTTP Error 401: Unauthorized\noriginal detail";
    logger.Error(raw);
    logger.Info(L"ordinary progress");
    const auto log = logger.ReadAll();
    Require(log.find(L"[ERROR] " + russian.Text(L"errors.authentication")) != std::wstring::npos,
        "logger should put the explanation before technical context");
    Require(log.find(raw) != std::wstring::npos, "logger should preserve the full diagnostic and task context");
    Require(log.find(L"[INFO] ordinary progress") != std::wstring::npos, "info logging should stay unchanged");

    fs::create_directories(AppPaths(root).languagesDir());
    fs::copy_file(fs::path(__FILE__).parent_path().parent_path() / L"stuff/languages/en.json",
        AppPaths(root).languagesDir() / L"en.json");
    const auto english = Localization::Load(AppPaths(root), L"en");
    for (const auto& item : cases) {
        Require(english.Text(item.key) != russian.Text(item.key), "every error explanation should have an English translation");
    }
    Localization::SetActive(english);
    Require(ErrorSummary(L"HTTP Error 401: Unauthorized") == english.Text(L"errors.authentication"),
        "task summary should use the active language and omit technical details");
    logger.Error(raw);
    Require(logger.ReadAll().find(L"[ERROR] " + english.Text(L"errors.authentication")) != std::wstring::npos,
        "new log entries should use the active language");
    Require(ErrorSummary(L"app.unknown_error") == english.Text(L"app.unknown_error"),
        "existing localized errors should still translate");
    Localization::SetActive(Localization{});
    const auto detailed = ErrorDetails(L"HTTP Error 401: Unauthorized");
    Require(ErrorDetails(detailed) == detailed, "formatting an error twice should not duplicate its explanation");

    const std::wstring networkError = std::wstring(1200, L'x') + L"\n[WinError 10051] Network is unreachable";
    DownloadQueue queue(1, &logger);
    queue.SetExecutor([&](const auto&, auto, const auto&) {
        return DownloadTaskResult{false, networkError, {}};
    });
    YtDlpDownloadRequest request;
    request.url = L"https://example.invalid/network-error";
    const auto id = queue.Enqueue(request, L"Network failure");
    queue.WaitForIdle();
    Require(queue.GetTask(id).state == DownloadTaskState::Failed, "network failure should mark the task failed");
    Require(queue.GetTask(id).errorText == networkError, "task should retain the raw diagnostic for persistence and copying");
    Require(ErrorSummary(queue.GetTask(id).errorText) == russian.Text(L"errors.connection"), "task should show a short network explanation");
    Require(logger.ReadAll().find(networkError) != std::wstring::npos, "queue logging should not truncate the diagnostic");
}

void TestLoggerTruncatesAtStartupAndAppendsWithinRun() {
    const fs::path root = MakeTempRoot(L"YoutubeDownloaderTests_Logger");
    const AppPaths paths(root);
    fs::create_directories(paths.stuffDir());
    {
        std::ofstream old(paths.logPath(), std::ios::binary | std::ios::trunc);
        old << "old-run";
    }

    Logger logger(paths);
    {
        std::ifstream truncated(paths.logPath(), std::ios::binary);
        const std::string text{
            std::istreambuf_iterator<char>(truncated),
            std::istreambuf_iterator<char>()
        };
        Require(text.empty(), "logger should truncate the previous run");
    }

    logger.Info(L"startup");
    logger.Error(L"failure");

    std::ifstream current(paths.logPath(), std::ios::binary);
    const std::string text{
        std::istreambuf_iterator<char>(current),
        std::istreambuf_iterator<char>()
    };
    Require(text.find("old-run") == std::string::npos, "old log content should be removed");
    Require(text.find("startup") != std::string::npos, "startup log entry missing");
    Require(text.find("failure") != std::string::npos, "error log entry missing");
}

void TestLoggerReadsCurrentLogText() {
    const fs::path root = MakeTempRoot(L"YoutubeDownloaderTests_LoggerRead");
    const AppPaths paths(root);
    Logger logger(paths);

    logger.Info(L"first line");
    logger.Error(L"second line");

    const std::wstring text = logger.ReadAll();
    Require(text.find(L"first line") != std::wstring::npos, "log reader should include info entries");
    Require(text.find(L"second line") != std::wstring::npos, "log reader should include error entries");
    Require(text.find(L"[INFO]") != std::wstring::npos, "log reader should preserve levels");
    Require(text.find(L"[ERROR]") != std::wstring::npos, "log reader should preserve error levels");
}

void TestCommitDownloadedFilePreservesTargetUntilValidated() {
    const fs::path root = MakeTempRoot(L"YoutubeDownloaderTests_FileCommit");
    const fs::path target = root / L"tool.exe";
    const fs::path staged = root / L"tool.exe.new";

    auto writeText = [](const fs::path& path, const std::string& text) {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out << text;
    };
    auto readText = [](const fs::path& path) {
        std::ifstream in(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    };

    writeText(target, "working");
    writeText(staged, "bad");
    bool rejectedShortFile = false;
    try {
        CommitDownloadedFile(staged, target, 3, 4);
    } catch (const std::exception&) {
        rejectedShortFile = true;
    }
    Require(rejectedShortFile, "short download should be rejected");
    Require(readText(target) == "working", "short download should preserve the working target");
    Require(!fs::exists(staged), "rejected staged file should be removed");

    writeText(staged, "replacement");
    CommitDownloadedFile(staged, target, 11, 11);
    Require(readText(target) == "replacement", "validated download should replace the target");
    Require(!fs::exists(staged), "committed staged file should be consumed");
}

void TestWaitForDelayCompletesOrStopsPromptly() {
    std::stop_source running;
    const auto startedAt = std::chrono::steady_clock::now();
    Require(
        WaitForDelay(running.get_token(), std::chrono::milliseconds(20)),
        "delay should complete when no stop is requested"
    );
    const auto elapsed = std::chrono::steady_clock::now() - startedAt;
    Require(elapsed >= std::chrono::milliseconds(15), "delay returned before its timeout");

    std::stop_source stopped;
    stopped.request_stop();
    const auto canceledAt = std::chrono::steady_clock::now();
    Require(
        !WaitForDelay(stopped.get_token(), std::chrono::seconds(2)),
        "delay should report a stop request"
    );
    Require(
        std::chrono::steady_clock::now() - canceledAt < std::chrono::milliseconds(100),
        "stopped delay should return promptly"
    );
}

void TestProgressPresentation() {
    Require(FormatBytes(0).empty(), "zero bytes should format as empty text");
    Require(FormatBytes(512) == L"512 B", "byte formatting mismatch");
    Require(FormatBytes(1536) == L"1.5 KB", "kilobyte formatting mismatch");
    Require(FormatBytes(10 * 1024) == L"10 KB", "whole kilobyte formatting mismatch");
    Require(FormatBytes(1024 * 1024) == L"1.0 MB", "megabyte formatting mismatch");

    Require(FormatProgressBytes(1024, 2048) == L"1.0 KB / 2.0 KB", "known-total progress text mismatch");
    Require(FormatProgressBytes(0, 2048) == L"0 B / 2.0 KB", "zero-downloaded progress text mismatch");
    Require(FormatProgressBytes(1024, 0) == L"1.0 KB", "downloaded-only progress text mismatch");
    Require(FormatProgressBytes(0, 0).empty(), "unknown progress sizes should be hidden");

    const Localization ru;
    Require(FormatDuration(0).empty(), "zero duration should be hidden");
    Require(ru.Text(FormatDuration(7)) == L"7 с", "seconds duration mismatch");
    Require(ru.Text(FormatDuration(75)) == L"1 мин 15 с", "minute duration mismatch");
    Require(ru.Text(FormatDuration(3600)) == L"1 ч", "hour duration mismatch");
    Require(ru.Text(FormatDuration(9000)) == L"2 ч 30 мин", "large second count should become hours and minutes");
    Require(ru.Text(FormatDuration(172861)) == L"2 д 1 мин", "multi-day duration mismatch");

    Require(CalculateProgressPercent(0, 0) == 0, "unknown-total percent should be zero");
    Require(CalculateProgressPercent(50, 100) == 50, "half progress percent mismatch");
    Require(CalculateProgressPercent(200, 100) == 100, "progress percent should clamp to 100");
}

void TestVersionCompare() {
    Require(CompareVersions(L"2026.06.09", L"2026.06.10") < 0, "date version compare mismatch");
    Require(CompareVersions(L"1.2.0", L"1.2") == 0, "missing patch compare mismatch");
    Require(CompareVersions(L"v1.10.0", L"1.2.99") > 0, "numeric compare mismatch");
    Require(CompareVersions(L"2025.01.01", L"2025.01.01") == 0, "equal compare mismatch");
}

bool ContainsArg(const std::vector<std::wstring>& args, const std::wstring& value) {
    return std::ranges::find(args, value) != args.end();
}

size_t ArgIndex(const std::vector<std::wstring>& args, const std::wstring& value) {
    const auto it = std::ranges::find(args, value);
    Require(it != args.end(), "argument not found");
    return static_cast<size_t>(std::distance(args.begin(), it));
}

void TestExtractZipProcessOptions() {
    const ProcessRunOptions options = BuildExtractZipOptions(
        fs::path(L"C:/Temp/archive's.zip"),
        fs::path(L"C:/Temp/out dir"),
        nullptr
    );

    Require(options.timeoutMs == 120000, "zip extraction timeout mismatch");
    Require(ContainsArg(options.arguments, L"-NoProfile"), "zip extraction should disable profile loading");
    Require(ContainsArg(options.arguments, L"-ExecutionPolicy"), "zip extraction execution policy argument missing");
    Require(ContainsArg(options.arguments, L"Bypass"), "zip extraction execution policy value missing");
    Require(ContainsArg(options.arguments, L"-Command"), "zip extraction command argument missing");

    const std::wstring command = options.arguments.at(ArgIndex(options.arguments, L"-Command") + 1);
    Require(command.find(L"Expand-Archive -LiteralPath 'C:/Temp/archive''s.zip'") != std::wstring::npos, "zip archive path should be PowerShell-quoted");
    Require(command.find(L"-DestinationPath 'C:/Temp/out dir' -Force") != std::wstring::npos, "zip destination path should be PowerShell-quoted");
}

void TestProcessFailureMessageIncludesExitCodeAndOutput() {
    ProcessRunResult result;
    result.exitCode = 9;
    result.stderrText = L"bad archive\r\n";

    const std::string message = BuildProcessFailureMessage("failed to extract archive", result);

    Require(message.find("failed to extract archive") != std::string::npos, "process failure should keep context");
    Require(message.find("exit code 9") != std::string::npos, "process failure should include exit code");
    Require(message.find("bad archive") != std::string::npos, "process failure should include stderr");
}

void TestYtDlpDownloadArguments() {
    const fs::path root = MakeTempRoot(L"YoutubeDownloaderTests_YtDlpArgs");
    const fs::path cookies = root / L"cookies.txt";
    {
        std::ofstream out(cookies);
        out << "# Netscape HTTP Cookie File\n";
    }

    YtDlpDownloadRequest request;
    request.url = L"https://www.youtube.com/watch?v=test";
    request.outputDirectory = root / L"Downloads";
    request.quality = L"720p";
    request.container = L"mp4";
    request.cookieSource = L"file";
    request.cookiesPath = cookies;
    request.ffmpegExePath = root / L"tools" / L"ffmpeg" / L"bin" / L"ffmpeg.exe";
    request.ffmpegAvailable = true;

    const std::vector<std::wstring> args = BuildDownloadArguments(request);

    Require(ContainsArg(args, L"--cookies"), "cookies argument missing");
    Require(args.at(ArgIndex(args, L"--cookies") + 1) == cookies.wstring(), "cookies path argument mismatch");
    Require(ContainsArg(args, L"--ffmpeg-location"), "ffmpeg location argument missing");
    Require(args.at(ArgIndex(args, L"--ffmpeg-location") + 1) == request.ffmpegExePath.parent_path().wstring(), "ffmpeg location mismatch");
    Require(ContainsArg(args, L"--merge-output-format"), "merge output format missing");
    Require(args.at(ArgIndex(args, L"--merge-output-format") + 1) == L"mp4", "merge output format value mismatch");
    Require(ContainsArg(args, L"--progress-template"), "progress template missing");
    Require(ContainsArg(args, L"--output"), "output template missing");
    Require(args.at(ArgIndex(args, L"--output") + 1).find(L"%(title).200s [%(id)s].%(ext)s") != std::wstring::npos, "output template mismatch");
    Require(
        args.at(ArgIndex(args, L"--format") + 1) ==
            L"bestvideo[height<=720][ext=mp4]+bestaudio[ext=m4a]/best[height<=720][ext=mp4]",
        "mp4 container should request mp4-compatible streams"
    );
    Require(ContainsArg(args, L"--embed-chapters"), "chapters should be embedded when ffmpeg is available");
    Require(args.at(ArgIndex(args, L"--js-runtimes") + 1) == L"node", "download must allow Node.js for YouTube challenges");
    {
        const AppPaths denoPaths(root);
        fs::create_directories(denoPaths.localDenoDir());
        { std::ofstream out(denoPaths.localDenoExePath()); }
        YtDlpDownloadRequest denoRequest = request;
        denoRequest.denoExePath = denoPaths.localDenoExePath();
        const auto denoArgs = BuildDownloadArguments(denoRequest);
        Require(denoArgs.at(ArgIndex(denoArgs, L"--js-runtimes") + 1) == L"deno:" + denoPaths.localDenoExePath().wstring(),
            "download must use the app's Deno for YouTube challenges");
    }
    Require(
        !ContainsArg(args, L"--sponsorblock-remove"),
        "SponsorBlock should be disabled by default"
    );
    Require(args.back() == request.url, "url should be last argument");

    request.cookieSource = L"file";
    request.cookiesPath = cookies;
    const std::vector<std::wstring> fileArgs = BuildDownloadArguments(request);
    Require(ContainsArg(fileArgs, L"--cookies"), "file cookie argument missing");
    Require(fileArgs.at(ArgIndex(fileArgs, L"--cookies") + 1) == cookies.wstring(), "file cookie path mismatch");
    Require(!ContainsArg(fileArgs, L"--cookies-from-browser"), "file mode should not use browser cookies");

    request.cookieSource = L"browser";
    request.cookiesBrowser = L"edge";
    const std::vector<std::wstring> browserArgs = BuildDownloadArguments(request);
    Require(ContainsArg(browserArgs, L"--cookies-from-browser"), "browser cookie argument missing");
    Require(browserArgs.at(ArgIndex(browserArgs, L"--cookies-from-browser") + 1) == L"edge", "browser cookie value mismatch");
    Require(!ContainsArg(browserArgs, L"--cookies"), "browser mode should not use cookie file");

    const std::vector<std::wstring> metadataArgs =
        BuildMetadataArguments(request.url, L"browser", L"edge", cookies);
    Require(
        ContainsArg(metadataArgs, L"--cookies-from-browser"),
        "metadata browser cookie argument missing"
    );
    Require(ContainsArg(metadataArgs, L"--js-runtimes"), "preview must allow Node.js for YouTube challenges");
    Require(
        metadataArgs.at(ArgIndex(metadataArgs, L"--cookies-from-browser") + 1) == L"edge",
        "metadata should use the same browser cookie source"
    );

    request.cookieSource = L"off";
    const std::vector<std::wstring> offArgs = BuildDownloadArguments(request);
    Require(!ContainsArg(offArgs, L"--cookies"), "off mode should omit cookie file");
    Require(!ContainsArg(offArgs, L"--cookies-from-browser"), "off mode should omit browser cookies");

    request.sponsorBlockMode = L"sponsor";
    const std::vector<std::wstring> sponsorArgs = BuildDownloadArguments(request);
    Require(
        sponsorArgs.at(ArgIndex(sponsorArgs, L"--sponsorblock-remove") + 1) == L"sponsor",
        "sponsor mode argument mismatch"
    );

    request.sponsorBlockMode = L"sponsor_selfpromo";
    const std::vector<std::wstring> allPromoArgs = BuildDownloadArguments(request);
    Require(
        allPromoArgs.at(ArgIndex(allPromoArgs, L"--sponsorblock-remove") + 1) ==
            L"sponsor,selfpromo",
        "sponsor and self-promotion argument mismatch"
    );

    request.container = L"webm";
    const std::vector<std::wstring> webmArgs = BuildDownloadArguments(request);
    Require(
        webmArgs.at(ArgIndex(webmArgs, L"--format") + 1) ==
            L"bestvideo[height<=720][ext=webm]+bestaudio[ext=webm]/best[height<=720][ext=webm]",
        "webm container should request webm-compatible streams"
    );
    Require(webmArgs.at(ArgIndex(webmArgs, L"--merge-output-format") + 1) == L"webm", "webm merge format mismatch");

    request.container = L"mkv";
    const std::vector<std::wstring> mkvArgs = BuildDownloadArguments(request);
    Require(
        mkvArgs.at(ArgIndex(mkvArgs, L"--format") + 1) ==
            L"bestvideo[height<=720]+bestaudio/best[height<=720]/best[height<=720]",
        "mkv container should keep flexible stream selection"
    );

    request.quality = L"audio";
    request.container = L"auto";
    request.cookiesPath.clear();
    const std::vector<std::wstring> audioArgs = BuildDownloadArguments(request);
    Require(args.at(ArgIndex(args, L"--format") + 1) != audioArgs.at(ArgIndex(audioArgs, L"--format") + 1), "audio format did not change");
    Require(audioArgs.at(ArgIndex(audioArgs, L"--format") + 1) == L"bestaudio/best", "audio format mismatch");
    Require(!ContainsArg(audioArgs, L"--cookies"), "cookies should be omitted when path is empty");
    Require(!ContainsArg(audioArgs, L"--merge-output-format"), "auto container should not force remux");
}

void TestYtDlpOutputPathParsing() {
    const fs::path destination = L"C:/Downloads/Video One [abc123].mp4";
    Require(
        ExtractYtDlpOutputPath(L"[download] Destination: " + destination.wstring()) == destination,
        "download destination output path mismatch"
    );
    Require(
        ExtractYtDlpOutputPath(L"  [download] Destination: " + destination.wstring()) == destination,
        "indented download destination output path mismatch"
    );

    const fs::path merged = L"C:/Downloads/Video One [abc123].mkv";
    Require(
        ExtractYtDlpOutputPath(L"[Merger] Merging formats into \"" + merged.wstring() + L"\"") == merged,
        "merger output path mismatch"
    );
    Require(
        ExtractYtDlpOutputPath(L"[download] " + destination.wstring() + L" has already been downloaded") == destination,
        "already-downloaded output path mismatch"
    );

    Require(
        ExtractYtDlpOutputPath(L"[download] 50.0% of 10.00MiB").empty(),
        "plain progress line should not produce an output path"
    );
}

void TestYtDlpOutputFileFallbackFindsNewMedia() {
    const fs::path root = MakeTempRoot(L"YoutubeDownloaderTests_OutputFallback");
    const fs::path oldVideo = root / L"old.mp4";
    const fs::path note = root / L"note.txt";
    {
        std::ofstream out(oldVideo, std::ios::binary);
        out << "old video";
    }
    {
        std::ofstream out(note, std::ios::binary);
        out << "not media";
    }

    const std::vector<OutputDirectoryFile> before = SnapshotOutputDirectory(root);

    const fs::path newVideo = root / L"new.mkv";
    {
        std::ofstream out(newVideo, std::ios::binary);
        out << "new video";
    }

    Require(
        FindDownloadedMediaFile({}, root, before) == newVideo,
        "fallback should choose the new media file"
    );

    const fs::path reportedAudio = root / L"audio.opus";
    {
        std::ofstream out(reportedAudio, std::ios::binary);
        out << "audio";
    }
    Require(
        FindDownloadedMediaFile({reportedAudio, note}, root, before) == reportedAudio,
        "reported media output should take precedence over directory fallback"
    );
}

void TestYtDlpExistingMediaFallbackFindsFileByVideoId() {
    const fs::path root = MakeTempRoot(L"YoutubeDownloaderTests_ExistingById");
    const fs::path storedPath = root / L"But what is a neural network  Deep learning chapter 1 [aircAruvnKk].webm";
    const fs::path actualPath = root / L"But what is a neural network？ ｜ Deep learning chapter 1 [aircAruvnKk].webm";
    {
        std::ofstream out(actualPath, std::ios::binary);
        out << "actual media";
    }

    const fs::path resolved = FindExistingMediaFileForTask(
        {storedPath},
        root,
        L"https://youtu.be/aircAruvnKk?si=Rq6hEfYBGzeGnJul"
    );

    Require(resolved == actualPath, "existing media fallback should find file by video id");
}

void TestDownloadQueueDefaultExecutorRecordsMergedOutputFallback() {
    const fs::path root = MakeTempRoot(L"YoutubeDownloaderTests_MergedFallback");
    const fs::path fakeYtDlp = root / L"fake-yt-dlp.cmd";
    const fs::path videoPart = root / L"But what is a neural network  Deep learning chapter 1 [aircAruvnKk].f396.mp4";
    const fs::path audioPart = root / L"But what is a neural network  Deep learning chapter 1 [aircAruvnKk].f251.webm";
    const fs::path merged = root / L"But what is a neural network  Deep learning chapter 1 [aircAruvnKk].webm";

    {
        std::ofstream script(fakeYtDlp);
        script << "@echo off\n";
        script << "echo [download] Destination: \"" << videoPart.string() << "\"\n";
        script << "echo [download] Destination: \"" << audioPart.string() << "\"\n";
        script << "echo merged>\"" << merged.string() << "\"\n";
        script << "exit /b 0\n";
    }

    DownloadQueue queue(1);
    YtDlpDownloadRequest request;
    request.ytDlpExePath = fakeYtDlp;
    request.url = L"https://youtu.be/aircAruvnKk";
    request.outputDirectory = root;
    request.ffmpegAvailable = true;

    const int id = queue.Enqueue(request, L"But what is a neural network? | Deep learning chapter 1");
    queue.WaitForIdle();

    const DownloadTaskSnapshot task = queue.GetTask(id);
    Require(task.state == DownloadTaskState::Completed, "fake yt-dlp task should complete");
    Require(
        !task.outputFiles.empty() && task.outputFiles.front() == merged,
        "merged output fallback should be the preferred output file"
    );
}

void TestYtDlpProcessLineParsing() {
    const fs::path output = L"C:/Downloads/Video [id].webm";
    const YtDlpProcessLine parsed = ParseYtDlpProcessLine(
        L"[download] " + output.wstring() + L" has already been downloaded"
    );
    Require(parsed.outputPath == output, "process line output path mismatch");
    Require(!parsed.progress.recognized, "already-downloaded line should not be parsed as progress");
}

void TestYtDlpProgressParsing() {
    const std::wstring line =
        L"__YTDLP_PROGRESS__ status=downloading downloaded=512 total=1024 total_estimate=1024 speed=2048 eta=5 part=video vcodec=av01 acodec=none ext=mp4 format=399 height=1080";
    const YtDlpProgress progress = ParseYtDlpProgressLine(line);

    Require(progress.recognized, "progress line was not recognized");
    Require(progress.rawStatus == L"downloading", "progress status mismatch");
    Require(progress.stage == L"ytdlp.downloading_video", "progress stage mismatch");
    Require(progress.percent == 50.0, "progress percent mismatch");
    Require(progress.speedBytesPerSecond == 2048, "progress speed mismatch");
    Require(progress.etaSeconds == 5, "progress eta mismatch");
    Require(progress.totalBytes == 1024, "progress total mismatch");
    Require(progress.mediaKind == L"video", "progress media kind mismatch");
    Require(progress.extension == L"mp4", "progress extension mismatch");
    Require(progress.formatId == L"399", "progress format id mismatch");
    Require(progress.resolution == L"1080p", "progress resolution mismatch");

    const YtDlpProgress ignored = ParseYtDlpProgressLine(L"[download] 50.0% of 1.00MiB");
    Require(!ignored.recognized, "plain yt-dlp line should not be recognized as machine progress");

    const std::wstring audioLine =
        L"__YTDLP_PROGRESS__ status=downloading downloaded=256 total=1024 total_estimate=1024 speed=1024 eta=7 part=medium vcodec=none acodec=mp4a.40.2 ext=m4a format=140";
    const YtDlpProgress audio = ParseYtDlpProgressLine(audioLine);
    Require(audio.recognized, "audio progress line was not recognized");
    Require(audio.mediaKind == L"audio", "audio media kind mismatch");
    Require(audio.stage == L"ytdlp.downloading_audio", "audio progress stage mismatch");
    Require(audio.extension == L"m4a", "audio extension mismatch");
    Require(audio.formatId == L"140", "audio format id mismatch");

    const std::wstring finishedLine =
        L"__YTDLP_PROGRESS__ status=finished downloaded=900 total=1000 total_estimate=1000 speed=0 eta=0 part=video vcodec=av01 acodec=none ext=mp4 format=399 height=720";
    const YtDlpProgress finished = ParseYtDlpProgressLine(finishedLine);
    Require(finished.recognized, "finished progress line was not recognized");
    Require(finished.percent == 100.0, "finished video progress should be 100 percent");
    Require(finished.resolution == L"720p", "finished video resolution mismatch");
}

void TestGitHubReleaseParsing() {
    const std::string ytDlpRelease = R"json(
{
  "tag_name": "2026.06.09",
  "html_url": "https://github.com/yt-dlp/yt-dlp/releases/tag/2026.06.09",
  "assets": [
    {"name": "SHA2-256SUMS", "browser_download_url": "https://example.invalid/sums"},
    {"name": "yt-dlp.exe", "browser_download_url": "https://example.invalid/yt-dlp.exe"}
  ]
}
)json";

    const ReleaseAssetInfo ytDlp = ParseGitHubReleaseAsset(ytDlpRelease, "yt-dlp.exe");
    Require(ytDlp.found, "yt-dlp asset not found");
    Require(ytDlp.version == L"2026.06.09", "yt-dlp release version mismatch");
    Require(ytDlp.downloadUrl == L"https://example.invalid/yt-dlp.exe", "yt-dlp asset url mismatch");

    const std::string appRelease = R"json(
{
  "tag_name": "v1.0.4",
  "html_url": "https://github.com/Laynholt/YoutubeDownloader/releases/tag/v1.0.4",
  "assets": [
    {"name": "SHA256SUMS.txt", "browser_download_url": "https://example.invalid/SHA256SUMS.txt"},
    {"name": "YoutubeDownloader.exe", "browser_download_url": "https://example.invalid/YoutubeDownloader.exe"}
  ]
}
)json";

    const ReleaseAssetInfo app = ParseGitHubReleaseAsset(appRelease, AppUpdateService::ExeAssetName());
    Require(app.found, "app update asset not found");
    Require(app.version == L"1.0.4", "app release version should be normalized");
    Require(app.downloadUrl == L"https://example.invalid/YoutubeDownloader.exe", "app asset url mismatch");
    const ReleaseAssetInfo appSums = ParseGitHubReleaseAsset(appRelease, AppUpdateService::Sha256SumsAssetName());
    Require(appSums.found, "app update checksum asset not found");
    Require(appSums.downloadUrl == L"https://example.invalid/SHA256SUMS.txt", "app checksum asset url mismatch");

    const ReleaseAssetInfo missing = ParseGitHubReleaseAsset(appRelease, "missing.exe");
    Require(!missing.found, "missing asset should not be found");

    // Deno's .sha256sum is PowerShell Get-FileHash output.
    const std::string denoSum =
        "\r\nAlgorithm : SHA256\r\nHash      : CBA84B26A1F3C5E8A1F3C5E8A1F3C5E8A1F3C5E8A1F3C5E8A1F3C5E8A1F3C5E8\r\n"
        "Path      : D:\\a\\deno\\deno\\target\\release\\deno-x86_64-pc-windows-msvc.zip\r\n";
    Require(ParseSha256Digest(denoSum) == L"cba84b26a1f3c5e8a1f3c5e8a1f3c5e8a1f3c5e8a1f3c5e8a1f3c5e8a1f3c5e8",
        "Deno checksum must be parsed from Get-FileHash output");
    Require(ParseSha256Digest("Hash : abc").empty(), "a short hash must be rejected");
}

void TestYtDlpUpdateDecision() {
    ReleaseAssetInfo latest;
    latest.found = true;
    latest.version = L"2026.06.10";

    ToolInstallStatus current;
    current.installed = true;
    current.version = L"2026.06.09";
    Require(ShouldInstallYtDlpUpdate(current, latest), "older yt-dlp should be updated");

    current.version = L"2026.06.10";
    Require(!ShouldInstallYtDlpUpdate(current, latest), "current yt-dlp should not be updated");

    current.installed = false;
    current.version.clear();
    Require(ShouldInstallYtDlpUpdate(current, latest), "missing yt-dlp should be installed");

    latest.found = false;
    Require(!ShouldInstallYtDlpUpdate(current, latest), "missing release metadata should not trigger update");
}

void TestAppUpdateDecision() {
    ReleaseAssetInfo latest;
    latest.found = true;
    latest.version = L"9.9.9";
    Require(ShouldInstallAppUpdate(latest), "newer app version should be offered");

    latest.version = YTD_APP_VERSION_WIDE;
    Require(!ShouldInstallAppUpdate(latest), "current app version should not be offered");

    latest.version = L"1.0.0";
    Require(!ShouldInstallAppUpdate(latest), "older app version should not be offered");

    latest.found = false;
    latest.version = L"9.9.9";
    Require(!ShouldInstallAppUpdate(latest), "missing app asset should not trigger update");
}

void TestAppUpdateLocalSha256SumsCreation() {
    const fs::path root = MakeTempRoot(L"YoutubeDownloaderTests_AppSha256Sums");
    const AppPaths paths(root);
    const fs::path sumsPath = paths.stuffDir() / L"SHA256SUMS.txt";

    AppUpdateService::EnsureLocalSha256Sums(paths);

    std::ifstream in(sumsPath, std::ios::binary);
    const std::string text{
        std::istreambuf_iterator<char>(in),
        std::istreambuf_iterator<char>()
    };
    Require(text.size() >= 86, "local app checksum file should include hash and filename");
    for (size_t index = 0; index < 64; ++index) {
        const char ch = text[index];
        Require(
            (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f'),
            "local app checksum should be lowercase hex"
        );
    }
    Require(
        text.find("  YoutubeDownloader.exe\n") == 64,
        "local app checksum should use release asset filename"
    );

    {
        std::ofstream out(sumsPath, std::ios::binary | std::ios::trunc);
        out << "sentinel\n";
    }
    AppUpdateService::EnsureLocalSha256Sums(paths);

    std::ifstream overwritten(sumsPath, std::ios::binary);
    const std::string overwrittenText{
        std::istreambuf_iterator<char>(overwritten),
        std::istreambuf_iterator<char>()
    };
    Require(overwrittenText != "sentinel\n", "existing local checksum file should be overwritten");
    Require(
        overwrittenText.find("  YoutubeDownloader.exe\n") == 64,
        "overwritten local checksum should use release asset filename"
    );
}

void TestLocalizationLoadsExternalLanguageWithRussianFallback() {
    const fs::path root = MakeTempRoot(L"YoutubeDownloaderTests_Localization");
    const AppPaths paths(root);
    fs::create_directories(paths.languagesDir());
    {
        std::ofstream out(paths.languagesDir() / L"en.json", std::ios::binary | std::ios::trunc);
        out << R"json({
  "version": 1,
  "id": "EN",
  "name": "English",
  "strings": {
    "dialog.application_language": "Application language",
    "app.queue_cleared_removed": "Queue cleared: removed ",
    "app.tasks": " tasks",
    "dialog.sponsorblock": "SponsorBlock",
    "dialog.sponsorblock_segments_to_remove": "Which promotional segments to remove after downloading.",
    "dialog.sponsorblock_off": "Do not remove",
    "dialog.sponsorblock_sponsor": "Sponsor integrations only",
    "dialog.sponsorblock_sponsor_selfpromo": "Integrations and self-promotion",
    "dialog.selects_sponsorblock_segments_for_new_downloads": "Selects SponsorBlock segments for new downloads.",
    "dialog.cookies": "Cookies",
    "dialog.cookies_description": "Authentication for videos with restricted access.",
    "dialog.cookies_off": "Do not use",
    "dialog.cookies_browser": "From browser",
    "dialog.cookies_file": "File",
    "dialog.cookies_browse": "Browse",
    "dialog.cookies_browser_required": "Select an available browser.",
    "dialog.cookies_file_required": "Select an existing cookie file.",
    "Настройки": "Settings"
  }
})json";
    }
    {
        std::ofstream out(paths.languagesDir() / L"bad.json", std::ios::binary | std::ios::trunc);
        out << R"json({"id":"bad","name":"Broken","strings":"nope"})json";
    }

    const std::vector<UiLanguage> languages = Localization::AvailableLanguages(paths);
    Require(languages.size() == 2, "built-in Russian and valid English should be available");
    Require(languages[0].id == L"ru", "built-in Russian should be first");
    Require(languages[1].id == L"en", "external language id should normalize to lowercase");
    Require(languages[1].name == L"English", "external language name mismatch");

    const Localization english = Localization::Load(paths, L"en");
    Require(english.currentLanguageId() == L"en", "selected external language mismatch");
    Require(english.Text(L"dialog.application_language") == L"Application language", "external text mismatch");
    Require(english.Text(L"dialog.sponsorblock") == L"SponsorBlock", "external SponsorBlock label mismatch");
    Require(
        english.Text(L"dialog.sponsorblock_segments_to_remove") ==
            L"Which promotional segments to remove after downloading.",
        "external SponsorBlock description mismatch"
    );
    Require(english.Text(L"dialog.sponsorblock_off") == L"Do not remove", "external SponsorBlock off mode mismatch");
    Require(
        english.Text(L"dialog.sponsorblock_sponsor") == L"Sponsor integrations only",
        "external SponsorBlock sponsor mode mismatch"
    );
    Require(
        english.Text(L"dialog.sponsorblock_sponsor_selfpromo") == L"Integrations and self-promotion",
        "external SponsorBlock self-promotion mode mismatch"
    );
    Require(
        english.Text(L"dialog.selects_sponsorblock_segments_for_new_downloads") ==
            L"Selects SponsorBlock segments for new downloads.",
        "external SponsorBlock tooltip mismatch"
    );
    Require(english.Text(L"dialog.cookies") == L"Cookies", "external cookie label mismatch");
    Require(
        english.Text(L"dialog.cookies_description") == L"Authentication for videos with restricted access.",
        "external cookie description mismatch"
    );
    Require(english.Text(L"dialog.cookies_off") == L"Do not use", "external cookie off mode mismatch");
    Require(english.Text(L"dialog.cookies_browser") == L"From browser", "external cookie browser mode mismatch");
    Require(english.Text(L"dialog.cookies_file") == L"File", "external cookie file mode mismatch");
    Require(english.Text(L"dialog.cookies_browse") == L"Browse", "external cookie browse mismatch");
    Require(
        english.Text(L"dialog.cookies_browser_required") == L"Select an available browser.",
        "external cookie browser validation mismatch"
    );
    Require(
        english.Text(L"dialog.cookies_file_required") == L"Select an existing cookie file.",
        "external cookie file validation mismatch"
    );
    Require(english.Text(L"dialog.language_will_apply_after_restart") == L"Язык будет применён сразу после сохранения.", "missing key should fall back to Russian");
    Require(english.Text(L"app.queue_cleared_removed2app.tasks") == L"Queue cleared: removed 2 tasks", "dynamic UI text should translate known key fragments");
    Require(english.Text(L"Настройки") == L"Настройки", "legacy Russian-key translation should be ignored");
    const Localization russian;
    Require(russian.Text(L"dialog.sponsorblock") == L"SponsorBlock", "Russian SponsorBlock label mismatch");
    Require(
        russian.Text(L"dialog.sponsorblock_segments_to_remove") == L"Какие рекламные сегменты удалять после загрузки.",
        "Russian SponsorBlock description mismatch"
    );
    Require(russian.Text(L"dialog.sponsorblock_off") == L"Ничего не вырезать", "Russian SponsorBlock off mode mismatch");
    Require(
        russian.Text(L"dialog.sponsorblock_sponsor") == L"Только спонсорские интеграции",
        "Russian SponsorBlock sponsor mode mismatch"
    );
    Require(
        russian.Text(L"dialog.sponsorblock_sponsor_selfpromo") == L"Интеграции и самореклама",
        "Russian SponsorBlock self-promotion mode mismatch"
    );
    Require(
        russian.Text(L"dialog.selects_sponsorblock_segments_for_new_downloads") ==
            L"Выбирает сегменты SponsorBlock для новых загрузок.",
        "Russian SponsorBlock tooltip mismatch"
    );
    Require(russian.Text(L"dialog.cookies") == L"Cookies", "Russian cookie label mismatch");
    Require(
        russian.Text(L"dialog.cookies_description") == L"Войдите один раз — cookies сохранятся автоматически.",
        "Russian cookie description mismatch"
    );
    Require(russian.Text(L"dialog.cookies_off") == L"Не использовать", "Russian cookie off mode mismatch");
    Require(russian.Text(L"dialog.cookies_browser") == L"Из браузера", "Russian cookie browser mode mismatch");
    Require(russian.Text(L"dialog.cookies_file") == L"Файл", "Russian cookie file mode mismatch");
    Require(russian.Text(L"dialog.cookies_browse") == L"Обзор", "Russian cookie browse mismatch");
    Require(
        russian.Text(L"dialog.cookies_browser_required") == L"Выберите доступный браузер.",
        "Russian cookie browser validation mismatch"
    );
    Require(
        russian.Text(L"dialog.cookies_file_required") == L"Выберите существующий cookie-файл.",
        "Russian cookie file validation mismatch"
    );

    const Localization missing = Localization::Load(paths, L"zz");
    Require(missing.currentLanguageId() == L"ru", "missing language should fall back to Russian");
}

void TestFfmpegResolutionPrecedence() {
    const fs::path root = MakeTempRoot(L"YoutubeDownloaderTests_Ffmpeg");
    const AppPaths paths(root);

    AppConfig config;
    config.ffmpegPath = root / L"chosen" / L"ffmpeg.exe";
    config.ffmpegVersion = L"ffmpeg version 7.0-custom";
    fs::create_directories(config.ffmpegPath.parent_path());
    {
        std::ofstream out(config.ffmpegPath);
        out << "fake";
    }

    fs::create_directories(paths.localFfmpegBinDir());
    {
        std::ofstream out(paths.localFfmpegExePath());
        out << "local fake";
    }

    const FfmpegStatus chosen = FfmpegManager::Resolve(paths, config);
    Require(chosen.available, "saved ffmpeg path should resolve");
    Require(chosen.source == FfmpegSource::ConfiguredPath, "saved ffmpeg path should take precedence");
    Require(chosen.ffmpegExe == config.ffmpegPath, "configured ffmpeg path mismatch");
    Require(chosen.version == L"7.0", "configured ffmpeg version mismatch");

    config.ffmpegPath.clear();
    {
        std::ofstream out(paths.localFfmpegVersionPath());
        out << "8.0.1-essentials_build-www.gyan.dev";
    }
    const FfmpegStatus local = FfmpegManager::Resolve(paths, config);
    Require(local.available, "local ffmpeg path should resolve");
    Require(local.source == FfmpegSource::LocalTools, "local ffmpeg source mismatch");
    Require(local.ffmpegExe == paths.localFfmpegExePath(), "local ffmpeg path mismatch");
    Require(local.version == L"8.0.1", "local ffmpeg version mismatch");
}

void TestFfmpegUserPathAndExtractedTreeResolution() {
    const fs::path root = MakeTempRoot(L"YoutubeDownloaderTests_FfmpegUserPath");

    const fs::path directExe = root / L"direct" / L"ffmpeg.exe";
    fs::create_directories(directExe.parent_path());
    {
        std::ofstream out(directExe);
        out << "fake";
    }
    const FfmpegStatus direct = FfmpegManager::ResolveUserPath(directExe);
    Require(direct.available, "direct ffmpeg.exe should resolve");
    Require(direct.ffmpegExe == directExe, "direct ffmpeg.exe path mismatch");

    const fs::path plainDir = root / L"plain";
    fs::create_directories(plainDir);
    {
        std::ofstream out(plainDir / L"ffmpeg.exe");
        out << "fake";
    }
    const FfmpegStatus plain = FfmpegManager::ResolveUserPath(plainDir);
    Require(plain.available, "folder containing ffmpeg.exe should resolve");
    Require(plain.ffmpegExe == plainDir / L"ffmpeg.exe", "plain folder ffmpeg path mismatch");

    const fs::path extractedBin = root / L"extract" / L"ffmpeg-8.1.1-essentials_build" / L"bin";
    fs::create_directories(extractedBin);
    {
        std::ofstream out(extractedBin / L"ffmpeg.exe");
        out << "fake";
    }
    Require(
        FfmpegManager::FindExtractedBinDir(root / L"extract") == extractedBin,
        "extracted ffmpeg bin directory mismatch"
    );
}

void TestWhisperModelCatalogAndPaths() {
    const std::vector<WhisperModelInfo> models = WhisperManager::ModelCatalog();
    Require(models.size() >= 4, "whisper model catalog should include common model choices");

    const auto turbo = std::ranges::find_if(models, [](const WhisperModelInfo& model) {
        return model.id == L"large-v3-turbo";
    });
    Require(turbo != models.end(), "large-v3-turbo model should be present");
    Require(turbo->recommended, "large-v3-turbo should be the recommended model");
    Require(turbo->fileName == L"ggml-large-v3-turbo.bin", "large-v3-turbo filename mismatch");
    Require(
        turbo->downloadUrl.find(L"https://huggingface.co/ggerganov/whisper.cpp/resolve/main/ggml-large-v3-turbo.bin") == 0,
        "large-v3-turbo download URL mismatch"
    );
    Require(turbo->sizeBytes > 1024ull * 1024ull * 1024ull, "large-v3-turbo should be larger than 1 GiB");
    Require(turbo->sha256.empty(), "official models are not hash-pinned");

    const auto russian = std::ranges::find_if(models, [](const WhisperModelInfo& model) {
        return model.id == L"ru-turbo-q8_0";
    });
    Require(russian != models.end(), "Russian turbo fine-tune should be present");
    Require(!russian->recommended, "Russian turbo must not replace the recommended model");
    Require(
        russian->downloadUrl.find(L"/resolve/3c34e5b0bf3fd8da9efc0e00a4c72ca1fc91b82f/") != std::wstring::npos,
        "third-party model URL should be pinned to a commit"
    );
    Require(russian->sha256.size() == 64, "third-party model should carry a SHA-256");

    const fs::path root = fs::path(L"C:/Portable/YoutubeDownloader");
    const AppPaths paths(root);
    Require(
        WhisperManager::ModelPath(paths, *turbo) == paths.localWhisperModelsDir() / L"ggml-large-v3-turbo.bin",
        "whisper model path mismatch"
    );
}

void TestWhisperReleaseParsing() {
    const std::string release = R"json(
{
  "tag_name": "v1.9.1",
  "assets": [
    {
      "name": "whisper-bin-x64.zip",
      "browser_download_url": "https://github.com/ggml-org/whisper.cpp/releases/download/v1.9.1/whisper-bin-x64.zip"
    },
    {
      "name": "whisper-cublas-12.4.0-bin-x64.zip",
      "browser_download_url": "https://github.com/ggml-org/whisper.cpp/releases/download/v1.9.1/whisper-cublas-12.4.0-bin-x64.zip"
    }
  ]
}
)json";

    const ReleaseAssetInfo cpu = ParseGitHubReleaseAsset(release, WhisperManager::WindowsCpuAssetName());
    Require(cpu.found, "whisper CPU release asset should be found");
    Require(cpu.version == L"1.9.1", "whisper CPU release version mismatch");
    Require(
        cpu.downloadUrl == L"https://github.com/ggml-org/whisper.cpp/releases/download/v1.9.1/whisper-bin-x64.zip",
        "whisper CPU release download URL mismatch"
    );

    const ReleaseAssetInfo cuda = ParseGitHubReleaseAsset(release, WhisperManager::WindowsCudaAssetName());
    Require(cuda.found, "whisper CUDA release asset should be found");
    Require(cuda.version == L"1.9.1", "whisper CUDA release version mismatch");
    Require(
        cuda.downloadUrl == L"https://github.com/ggml-org/whisper.cpp/releases/download/v1.9.1/whisper-cublas-12.4.0-bin-x64.zip",
        "whisper CUDA release download URL mismatch"
    );

    Require(
        std::string(WhisperManager::BackendAssetName(WhisperBackend::Cpu)) == "whisper-bin-x64.zip",
        "whisper CPU backend asset mismatch"
    );
    Require(
        std::string(WhisperManager::BackendAssetName(WhisperBackend::Cuda)) == "whisper-cublas-12.4.0-bin-x64.zip",
        "whisper CUDA backend asset mismatch"
    );
}

void TestWhisperBackendResolution() {
    const fs::path root = MakeTempRoot(L"YoutubeDownloaderTests_WhisperResolution");
    const AppPaths paths(root);

    AppConfig config;
    ToolInstallStatus missing = WhisperManager::Resolve(paths, config);
    Require(!missing.installed, "missing whisper should not resolve");

    fs::create_directories(paths.localWhisperCpuExePath().parent_path());
    {
        std::ofstream out(paths.localWhisperCpuExePath());
        out << "cpu";
    }
    {
        std::ofstream out(paths.localWhisperCpuVersionPath());
        out << "1.9.1";
    }

    ToolInstallStatus cpu = WhisperManager::Resolve(paths, config);
    Require(cpu.installed, "local CPU whisper should resolve");
    Require(cpu.executable == paths.localWhisperCpuExePath(), "local CPU whisper path mismatch");
    Require(cpu.version == L"1.9.1", "local CPU whisper version mismatch");
    Require(cpu.whisperBackend == WhisperBackend::Cpu, "local CPU whisper backend mismatch");

    config.whisperPath = paths.localWhisperCpuExePath();
    cpu = WhisperManager::Resolve(paths, config);
    Require(cpu.installed, "configured local CPU whisper path should resolve");
    Require(cpu.executable == paths.localWhisperCpuExePath(), "configured local CPU whisper path mismatch");
    Require(cpu.whisperBackend == WhisperBackend::Cpu, "configured local CPU path should keep CPU backend");
    config.whisperPath.clear();

    fs::create_directories(paths.localWhisperCudaExePath().parent_path());
    {
        std::ofstream out(paths.localWhisperCudaExePath());
        out << "cuda";
    }
    {
        std::ofstream out(paths.localWhisperCudaVersionPath());
        out << "1.9.2";
    }
    config.whisperBackend = WhisperBackend::Cuda;
    ToolInstallStatus cuda = WhisperManager::Resolve(paths, config);
    Require(cuda.installed, "selected CUDA whisper should resolve");
    Require(cuda.executable == paths.localWhisperCudaExePath(), "selected CUDA whisper path mismatch");
    Require(cuda.version == L"1.9.2", "selected CUDA whisper version mismatch");
    Require(cuda.whisperBackend == WhisperBackend::Cuda, "selected CUDA whisper backend mismatch");

    config.whisperPath = paths.localWhisperCudaExePath();
    cuda = WhisperManager::Resolve(paths, config);
    Require(cuda.installed, "configured local CUDA whisper path should resolve");
    Require(cuda.executable == paths.localWhisperCudaExePath(), "configured local CUDA whisper path mismatch");
    Require(cuda.whisperBackend == WhisperBackend::Cuda, "configured local CUDA path should keep CUDA backend");

    config.whisperPath = root / L"custom" / L"whisper-cli.exe";
    config.whisperVersion = L"whisper.cpp version: 1.9.1";
    fs::create_directories(config.whisperPath.parent_path());
    {
        std::ofstream out(config.whisperPath);
        out << "custom";
    }
    ToolInstallStatus custom = WhisperManager::Resolve(paths, config);
    Require(custom.installed, "custom whisper path should resolve");
    Require(custom.executable == config.whisperPath, "custom whisper path mismatch");
    Require(custom.version == L"1.9.1", "custom whisper version mismatch");
    Require(custom.whisperBackend == WhisperBackend::Custom, "custom whisper backend mismatch");
}

void TestWhisperSelectedBackendFallsBackToInstalledAlternative() {
    const fs::path root = MakeTempRoot(L"YoutubeDownloaderTests_WhisperBackendFallback");
    const AppPaths paths(root);
    const fs::path fixture = CurrentTestExecutablePath();

    fs::create_directories(paths.localWhisperCpuExePath().parent_path());
    fs::copy_file(fixture, paths.localWhisperCpuExePath(), fs::copy_options::overwrite_existing);

    AppConfig config;
    config.whisperBackend = WhisperBackend::Cuda;
    const ToolInstallStatus fallback = WhisperManager::Resolve(paths, config);
    Require(fallback.installed, "selected missing CUDA whisper should fall back to installed CPU whisper");
    Require(fallback.executable == paths.localWhisperCpuExePath(), "fallback CPU whisper path mismatch");
    Require(fallback.whisperBackend == WhisperBackend::Cpu, "fallback CPU whisper backend mismatch");
}

void TestWhisperExecutableDiscovery() {
    const fs::path root = MakeTempRoot(L"YoutubeDownloaderTests_WhisperFindExe");
    const fs::path binDir = root / L"whisper-bin-x64";
    fs::create_directories(binDir);
    {
        std::ofstream out(binDir / L"whisper-cli.exe");
        out << "exe";
    }

    Require(WhisperManager::FindExecutableDir(root) == binDir, "whisper executable directory mismatch");
}

void TestVotExeResolutionAndChecksumParsing() {
    const fs::path root = MakeTempRoot(L"YoutubeDownloaderTests_VotExeResolution");
    const AppPaths paths(root);

    AppConfig config;
    VotExeStatus missing = VotExeManager::Resolve(paths, config);
    Require(!missing.available, "missing VOT exe should not resolve");

    fs::create_directories(paths.localVotExePath().parent_path());
    {
        std::ofstream out(paths.localVotExePath());
        out << "vot";
    }
    {
        std::ofstream out(paths.localVotVersionPath());
        out << "vot-2.4.12-r2";
    }
    VotExeStatus local = VotExeManager::Resolve(paths, config);
    Require(local.available, "local VOT exe should resolve");
    Require(local.executable == paths.localVotExePath(), "local VOT exe path mismatch");
    Require(local.version == L"2.4.12", "local VOT version mismatch");

    config.votExePath = root / L"custom" / L"vot-helper.exe";
    config.votExeVersion = L"vot-helper 0.1.0";
    fs::create_directories(config.votExePath.parent_path());
    {
        std::ofstream out(config.votExePath);
        out << "custom vot";
    }
    VotExeStatus custom = VotExeManager::Resolve(paths, config);
    Require(custom.available, "custom VOT exe should resolve");
    Require(custom.executable == config.votExePath, "custom VOT exe path mismatch");
    Require(custom.version == L"0.1.0", "custom VOT version mismatch");

    const DenoManager deno(paths);
    Require(!deno.Resolve(config).installed, "Deno must be missing before it is installed");
    fs::create_directories(paths.localDenoDir());
    { std::ofstream out(paths.localDenoExePath()); out << "local deno"; }
    { std::ofstream out(paths.localDenoVersionPath()); out << "2.9.8"; }
    Require(deno.Resolve(config).executable == paths.localDenoExePath(), "local Deno must resolve");
    config.denoPath = root / L"custom" / L"deno.exe";
    config.denoVersion = L"2.1.0";
    Require(deno.Resolve(config).executable == paths.localDenoExePath(), "a missing chosen deno.exe must fall back to the local copy");
    { std::ofstream out(config.denoPath); out << "custom deno"; }
    const ToolInstallStatus customDeno = deno.Resolve(config);
    Require(customDeno.executable == config.denoPath && customDeno.version == L"2.1.0", "the chosen deno.exe must win");

    const fs::path selectedDir = root / L"selected";
    fs::create_directories(selectedDir);
    {
        std::ofstream out(selectedDir / L"vot-helper.exe");
        out << "selected vot";
    }
    VotExeStatus selected = VotExeManager::ResolveUserPath(selectedDir);
    Require(selected.available, "folder containing vot-helper.exe should resolve");
    Require(selected.executable == selectedDir / L"vot-helper.exe", "selected VOT folder path mismatch");

    const fs::path multipleDir = root / L"multiple";
    const fs::path firstVot = multipleDir / L"vot-helper.exe";
    const fs::path secondVot = multipleDir / L"nested" / L"vot-helper.exe";
    const fs::path unrelatedDeepVot = multipleDir / L"unrelated" / L"cache" / L"package" / L"bin" / L"vot-helper.exe";
    fs::create_directories(secondVot.parent_path());
    fs::create_directories(unrelatedDeepVot.parent_path());
    {
        std::ofstream out(firstVot);
        out << "first vot";
    }
    {
        std::ofstream out(secondVot);
        out << "second vot";
    }
    {
        std::ofstream out(unrelatedDeepVot);
        out << "unrelated deep vot";
    }
    const std::vector<fs::path> candidates = VotExeManager::FindExecutables(multipleDir);
    Require(candidates.size() == 2, "only nearby VOT helper candidates should be reported");
    Require(candidates[0] == firstVot, "direct VOT helper candidate should be first");
    Require(candidates[1] == secondVot, "nested VOT helper candidate should be preserved");

    const std::string sums =
        "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa  vot-helper.exe\n"
        "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb *vot-helper-windows-x64.zip\n";
    Require(
        VotExeManager::Sha256ForFile(sums, "vot-helper-windows-x64.zip") ==
            L"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb",
        "VOT zip checksum mismatch"
    );
    const std::string uppercaseSums =
        "ABCDEFABCDEFABCDEFABCDEFABCDEFABCDEFABCDEFABCDEFABCDEFABCDEFABCD  vot-helper-windows-x64.zip\n";
    Require(
        VotExeManager::Sha256ForFile(uppercaseSums, "vot-helper-windows-x64.zip") ==
            L"abcdefabcdefabcdefabcdefabcdefabcdefabcdefabcdefabcdefabcdefabcd",
        "VOT zip checksum should normalize uppercase hex"
    );
    const std::string invalidSums =
        "zzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzz  vot-helper-windows-x64.zip\n";
    Require(
        VotExeManager::Sha256ForFile(invalidSums, "vot-helper-windows-x64.zip").empty(),
        "VOT zip checksum parser should reject non-hex hashes"
    );
}

void TestVotExeReleaseParsing() {
    const std::string release = R"json(
{
  "tag_name": "vot-2.4.12-r2",
  "assets": [
    {
      "name": "SHA256SUMS.txt",
      "browser_download_url": "https://github.com/Laynholt/vot_exe/releases/download/vot-2.4.12-r2/SHA256SUMS.txt"
    },
    {
      "name": "vot-helper-windows-x64.zip",
      "browser_download_url": "https://github.com/Laynholt/vot_exe/releases/download/vot-2.4.12-r2/vot-helper-windows-x64.zip"
    },
    {
      "name": "vot-helper.exe",
      "browser_download_url": "https://github.com/Laynholt/vot_exe/releases/download/vot-2.4.12-r2/vot-helper.exe"
    }
  ]
}
)json";

    const ReleaseAssetInfo zip = ParseGitHubReleaseAsset(release, VotExeManager::WindowsZipAssetName());
    Require(zip.found, "VOT helper zip asset should be found");
    Require(zip.version == L"2.4.12", "VOT helper zip release version mismatch");
    Require(
        zip.downloadUrl == L"https://github.com/Laynholt/vot_exe/releases/download/vot-2.4.12-r2/vot-helper-windows-x64.zip",
        "VOT helper zip download URL mismatch"
    );

    const ReleaseAssetInfo sums = ParseGitHubReleaseAsset(release, VotExeManager::Sha256SumsAssetName());
    Require(sums.found, "VOT helper SHA256SUMS asset should be found");
    Require(
        sums.downloadUrl == L"https://github.com/Laynholt/vot_exe/releases/download/vot-2.4.12-r2/SHA256SUMS.txt",
        "VOT helper SHA256SUMS download URL mismatch"
    );
}

void TestTranscriptionPathsAndArguments() {
    const fs::path root = MakeTempRoot(L"YoutubeDownloaderTests_TranscriptionPaths");
    const fs::path media = root / L"Downloads" / L"Video One.mp4";
    const fs::path temp = root / L"stuff" / L"transcription_tmp";

    const TranscriptionPaths paths = BuildTranscriptionPaths(media, temp, 42, TranscriptionEngine::Whisper, L"auto");
    Require(paths.wavPath == temp / L"audio-42.wav", "temporary transcription wav path mismatch");
    Require(paths.whisperOutputBase == temp / L"transcript-42", "temporary whisper output base should be ASCII");
    Require(paths.tempTextPath == temp / L"transcript-42.txt", "temporary transcription txt path mismatch");
    Require(paths.tempSrtPath == temp / L"transcript-42.srt", "temporary transcription srt path mismatch");
    Require(paths.finalTextPath == root / L"Downloads" / L"Video One.whisper.auto.txt", "final transcription txt path mismatch");
    Require(paths.finalSrtPath == root / L"Downloads" / L"Video One.whisper.auto.srt", "final transcription srt path mismatch");
    Require(paths.tempVideoPath == temp / L"transcript-42.mp4", "temporary transcription video path mismatch");
    Require(paths.finalVideoPath == media, "transcription final video should be the original media path");

    const fs::path wav = temp / L"audio-42.wav";
    const std::vector<std::wstring> ffmpegArgs = BuildFfmpegAudioExtractionArguments(media, wav);
    Require(ContainsArg(ffmpegArgs, L"-i"), "ffmpeg input argument missing");
    Require(ffmpegArgs.at(ArgIndex(ffmpegArgs, L"-i") + 1) == media.wstring(), "ffmpeg input path mismatch");
    Require(ContainsArg(ffmpegArgs, L"-vn"), "ffmpeg should disable video stream");
    Require(ContainsArg(ffmpegArgs, L"-ar"), "ffmpeg sample-rate argument missing");
    Require(ffmpegArgs.at(ArgIndex(ffmpegArgs, L"-ar") + 1) == L"16000", "ffmpeg sample-rate mismatch");
    Require(ffmpegArgs.back() == wav.wstring(), "ffmpeg wav output should be the last argument");

    TranscriptionRequest request;
    request.whisperModelPath = root / L"models" / L"ggml-large-v3-turbo.bin";
    request.language = L"auto";
    const std::vector<std::wstring> whisperArgs = BuildWhisperArguments(request, wav, paths.whisperOutputBase);
    Require(ContainsArg(whisperArgs, L"-m"), "whisper model argument missing");
    Require(whisperArgs.at(ArgIndex(whisperArgs, L"-m") + 1) == request.whisperModelPath.wstring(), "whisper model path mismatch");
    Require(ContainsArg(whisperArgs, L"-f"), "whisper input argument missing");
    Require(whisperArgs.at(ArgIndex(whisperArgs, L"-f") + 1) == wav.wstring(), "whisper wav path mismatch");
    Require(ContainsArg(whisperArgs, L"-otxt"), "whisper txt output flag missing");
    Require(ContainsArg(whisperArgs, L"-osrt"), "whisper srt output flag missing");
    Require(ContainsArg(whisperArgs, L"-of"), "whisper output base argument missing");
    Require(whisperArgs.at(ArgIndex(whisperArgs, L"-of") + 1) == paths.whisperOutputBase.wstring(), "whisper output base mismatch");
    Require(ContainsArg(whisperArgs, L"-l"), "whisper language argument missing");
    Require(whisperArgs.at(ArgIndex(whisperArgs, L"-l") + 1) == L"auto", "whisper language mismatch");

    request.youtubeUrl = L"https://www.youtube.com/watch?v=test";
    request.language = L"en";
    request.votTargetLanguage = L"de";
    const std::vector<std::wstring> votArgs = BuildVotHelperSubtitlesArguments(request, paths.tempSrtPath);
    Require(votArgs.at(0) == L"subtitles", "vot-helper subtitles command mismatch");
    Require(ContainsArg(votArgs, L"--url"), "vot-helper subtitles url argument missing");
    Require(votArgs.at(ArgIndex(votArgs, L"--url") + 1) == request.youtubeUrl, "vot-helper subtitles url mismatch");
    Require(ContainsArg(votArgs, L"--source-lang"), "vot-helper subtitles source language argument missing");
    Require(votArgs.at(ArgIndex(votArgs, L"--source-lang") + 1) == L"en", "vot-helper subtitles source language mismatch");
    Require(ContainsArg(votArgs, L"--target-lang"), "vot-helper subtitles target language argument missing");
    Require(votArgs.at(ArgIndex(votArgs, L"--target-lang") + 1) == L"de", "vot-helper subtitles target language mismatch");
    Require(ContainsArg(votArgs, L"--format"), "vot-helper subtitles format argument missing");
    Require(votArgs.at(ArgIndex(votArgs, L"--format") + 1) == L"srt", "vot-helper subtitles format mismatch");
    Require(ContainsArg(votArgs, L"--output"), "vot-helper subtitles output argument missing");
    Require(votArgs.at(ArgIndex(votArgs, L"--output") + 1) == paths.tempSrtPath.wstring(), "vot-helper subtitles output path mismatch");
    Require(ContainsArg(votArgs, L"--force"), "vot-helper subtitles force argument missing");

    const TranscriptionPaths votPaths = BuildTranscriptionPaths(media, temp, 43, TranscriptionEngine::Vot, L"RU");
    Require(votPaths.finalTextPath == root / L"Downloads" / L"Video One.vot.ru.txt", "final VOT transcription txt path mismatch");
    Require(votPaths.finalSrtPath == root / L"Downloads" / L"Video One.vot.ru.srt", "final VOT transcription srt path mismatch");
}

void TestSubtitleFfmpegArguments() {
    const fs::path root = MakeTempRoot(L"YoutubeDownloaderTests_SubtitleFfmpegArgs");
    const fs::path media = root / L"Downloads" / L"Video One.mp4";
    const fs::path srt = root / L"Downloads" / L"Video One.srt";
    const fs::path tempVideo = root / L"stuff" / L"transcription_tmp" / L"transcript-42.mp4";

    const std::vector<std::wstring> trackArgs = BuildSubtitleTrackArguments(media, srt, tempVideo);
    Require(ContainsArg(trackArgs, L"-i"), "subtitle track input argument missing");
    Require(trackArgs.at(ArgIndex(trackArgs, L"-i") + 1) == media.wstring(), "subtitle track media path mismatch");
    Require(ContainsArg(trackArgs, L"-map"), "subtitle track map argument missing");
    Require(!ContainsArg(trackArgs, L"0"), "subtitle track should not copy old subtitle streams");
    Require(ContainsArg(trackArgs, L"0:v?"), "subtitle track should map original video streams");
    Require(ContainsArg(trackArgs, L"0:a?"), "subtitle track should map original audio streams");
    Require(ContainsArg(trackArgs, L"1:0"), "subtitle track should map subtitle stream");
    Require(ContainsArg(trackArgs, L"-c:s"), "subtitle track codec argument missing");
    Require(trackArgs.back() == tempVideo.wstring(), "subtitle track output should be temporary video");

    const std::vector<std::wstring> namedTrackArgs = BuildSubtitleTrackArguments(
        media,
        srt,
        tempVideo,
        TranscriptionEngine::Vot,
        L"ru"
    );
    Require(ContainsArg(namedTrackArgs, L"-metadata:s:s:0"), "subtitle track title metadata argument missing");
    Require(
        namedTrackArgs.at(ArgIndex(namedTrackArgs, L"-metadata:s:s:0") + 1) == L"title=VOT Russian",
        "subtitle track title metadata mismatch"
    );
    Require(ContainsArg(namedTrackArgs, L"language=rus"), "subtitle track language metadata mismatch");

    const std::vector<std::wstring> burnArgs = BuildSubtitleBurnInArguments(media, srt, tempVideo);
    Require(ContainsArg(burnArgs, L"-vf"), "subtitle burn-in video filter argument missing");
    Require(
        burnArgs.at(ArgIndex(burnArgs, L"-vf") + 1).find(L"subtitles=") == 0,
        "subtitle burn-in filter mismatch"
    );
    Require(ContainsArg(burnArgs, L"-c:a"), "subtitle burn-in audio codec argument missing");
    Require(ContainsArg(burnArgs, L"copy"), "subtitle burn-in should copy audio");
    Require(burnArgs.back() == tempVideo.wstring(), "subtitle burn-in output should be temporary video");

    const fs::path mkvOutput = root / L"stuff" / L"transcription_tmp" / L"transcript-42.mkv";
    const std::vector<std::wstring> mkvTrackArgs = BuildSubtitleTrackArguments(media, srt, mkvOutput);
    Require(
        mkvTrackArgs.at(ArgIndex(mkvTrackArgs, L"-c:s") + 1) == L"srt",
        "MKV subtitle track should use an MKV-compatible subtitle codec"
    );

    const fs::path webmOutput = root / L"stuff" / L"transcription_tmp" / L"transcript-42.webm";
    const std::vector<std::wstring> webmTrackArgs = BuildSubtitleTrackArguments(media, srt, webmOutput);
    Require(
        webmTrackArgs.at(ArgIndex(webmTrackArgs, L"-c:s") + 1) == L"webvtt",
        "WebM subtitle track should use WebVTT"
    );
    const std::vector<std::wstring> webmBurnArgs = BuildSubtitleBurnInArguments(media, srt, webmOutput);
    Require(
        webmBurnArgs.at(ArgIndex(webmBurnArgs, L"-c:a") + 1) == L"libopus",
        "WebM subtitle burn-in should use an audio codec supported by WebM"
    );
}

void TestWhisperProgressAndErrorParsing() {
    const std::optional<double> bracketed = ParseWhisperProgressPercent(L"whisper: [ 42%] audio processed");
    Require(bracketed && *bracketed == 42.0, "bracketed whisper progress mismatch");

    const std::optional<double> named = ParseWhisperProgressPercent(L"whisper_print_progress_callback: progress = 87%");
    Require(named && *named == 87.0, "named whisper progress mismatch");

    const std::optional<double> decimal = ParseWhisperProgressPercent(L"progress = 12.5%");
    Require(decimal && *decimal == 12.5, "decimal whisper progress mismatch");

    Require(!ParseWhisperProgressPercent(L"no percentage here"), "plain whisper line should not produce progress");
    Require(ParseWhisperProgressPercent(L"progress = 140%").value_or(0.0) == 100.0, "whisper progress should be clamped");

    Require(
        BuildProcessErrorSummary(
            L"load_backend: loaded CPU backend\r\nwhisper: failed to open output file\r\n",
            L"",
            L"fallback"
        ) == L"whisper: failed to open output file",
        "stderr last line should be preferred for process errors"
    );
    Require(
        BuildProcessErrorSummary(L"", L"stdout detail\r\n", L"fallback") == L"stdout detail",
        "stdout last line should be used when stderr is empty"
    );
    Require(
        BuildProcessErrorSummary(L"", L"", L"fallback") == L"fallback",
        "fallback process error mismatch"
    );

    const std::wstring plainText = PlainTextFromSrtContent(
        L"1\r\n"
        L"00:00:00,000 --> 00:00:01,000\r\n"
        L"Hello world\r\n"
        L"\r\n"
        L"2\r\n"
        L"00:00:01,000 --> 00:00:02,000\r\n"
        L"2026\r\n"
    );
    Require(plainText == L"Hello world\n2026", "SRT plain text conversion mismatch");
}

void TestVoiceOverPathsAndVotHelperArguments() {
    const fs::path root = MakeTempRoot(L"YoutubeDownloaderTests_VoiceOverPaths");
    const fs::path media = root / L"Downloads" / L"Video One.mp4";
    const fs::path temp = root / L"stuff" / L"voiceover_tmp";

    const VoiceOverTranslationPaths paths = BuildVoiceOverPaths(media, temp, L"RU");
    Require(paths.tempAudioPath == temp / L"Video One.vot.ru.mp3", "temporary voice-over audio path mismatch");
    Require(paths.finalAudioPath == root / L"Downloads" / L"Video One.vot.ru.mp3", "final voice-over audio path mismatch");
    Require(paths.tempVideoPath == temp / L"Video One.vot.ru.mp4", "temporary voice-over video path mismatch");
    Require(paths.finalVideoPath == media, "voice-over final video should be the original media path");

    VoiceOverTranslationRequest request;
    request.youtubeUrl = L"https://www.youtube.com/watch?v=test";
    request.sourceLanguage = L"en";
    request.targetLanguage = L"de";
    request.timeoutSeconds = 45;

    const std::vector<std::wstring> args = BuildVotHelperTranslateArguments(request, paths.tempAudioPath);
    Require(args.at(0) == L"translate", "vot-helper command mismatch");
    Require(ContainsArg(args, L"--url"), "vot-helper url argument missing");
    Require(args.at(ArgIndex(args, L"--url") + 1) == request.youtubeUrl, "vot-helper url mismatch");
    Require(ContainsArg(args, L"--source-lang"), "vot-helper source language argument missing");
    Require(args.at(ArgIndex(args, L"--source-lang") + 1) == L"en", "vot-helper source language mismatch");
    Require(ContainsArg(args, L"--target-lang"), "vot-helper target language argument missing");
    Require(args.at(ArgIndex(args, L"--target-lang") + 1) == L"de", "vot-helper target language mismatch");
    Require(ContainsArg(args, L"--timeout"), "vot-helper timeout argument missing");
    Require(args.at(ArgIndex(args, L"--timeout") + 1) == L"45", "vot-helper timeout mismatch");
    Require(ContainsArg(args, L"--output"), "vot-helper output argument missing");
    Require(args.at(ArgIndex(args, L"--output") + 1) == paths.tempAudioPath.wstring(), "vot-helper output path mismatch");
    Require(ContainsArg(args, L"--force"), "vot-helper force argument missing");
    Require(!ContainsArg(args, L"--lively-voice"), "lively voice must be off by default");

    request.livelyVoice = true;
    Require(!UsesLivelyVoice(request), "lively voice needs a Yandex token");
    request.yandexToken = L"token";
    Require(!UsesLivelyVoice(request), "lively voice is only for Russian");
    request.targetLanguage = L"RU";
    Require(UsesLivelyVoice(request), "lively voice should be used for Russian with a token");
    Require(
        ContainsArg(BuildVotHelperTranslateArguments(request, paths.tempAudioPath), L"--lively-voice"),
        "vot-helper lively voice argument missing"
    );

    Require(paths.uploadAudioPath == temp / L"Video One.vot-upload.webm", "vot upload audio path mismatch");
    Require(!ContainsArg(args, L"--audio-file"), "vot-helper should not get --audio-file without extracted audio");
    const std::vector<std::wstring> uploadArgs = BuildVotHelperTranslateArguments(request, paths.tempAudioPath, paths.uploadAudioPath);
    Require(ContainsArg(uploadArgs, L"--audio-file"), "vot-helper audio file argument missing");
    Require(uploadArgs.at(ArgIndex(uploadArgs, L"--audio-file") + 1) == paths.uploadAudioPath.wstring(), "vot-helper audio file path mismatch");
    const std::vector<std::wstring> extractArgs = BuildVotUploadAudioArguments(media, paths.uploadAudioPath);
    Require(extractArgs.at(ArgIndex(extractArgs, L"-i") + 1) == media.wstring(), "vot upload audio input mismatch");
    Require(ContainsArg(extractArgs, L"-vn") && ContainsArg(extractArgs, L"libopus"), "vot upload audio should be Opus without video");
    Require(extractArgs.back() == paths.uploadAudioPath.wstring(), "vot upload audio output mismatch");

    const fs::path webm = root / L"Downloads" / L"Video One.webm";
    const VoiceOverTranslationPaths webmPaths = BuildVoiceOverPaths(webm, temp, L"RU");
    Require(webmPaths.tempVideoPath == temp / L"Video One.vot.ru.webm", "temporary WebM voice-over video path mismatch");
}

void TestVoiceOverFfmpegArguments() {
    const fs::path root = MakeTempRoot(L"YoutubeDownloaderTests_VoiceOverFfmpegArgs");
    const fs::path media = root / L"Downloads" / L"Video One.mp4";
    const fs::path audio = root / L"Downloads" / L"Video One.vot.ru.mp3";
    const fs::path tempVideo = root / L"stuff" / L"voiceover_tmp" / L"Video One.vot.ru.mp4";

    const std::vector<std::wstring> trackArgs = BuildVoiceOverAudioTrackArguments(media, audio, tempVideo, L"ru");
    Require(ContainsArg(trackArgs, L"-map"), "voice-over track ffmpeg map argument missing");
    Require(ContainsArg(trackArgs, L"0:v"), "voice-over track should map original video");
    Require(ContainsArg(trackArgs, L"0:a?"), "voice-over track should keep optional original audio");
    Require(ContainsArg(trackArgs, L"1:a"), "voice-over track should map translated audio");
    const size_t firstTrackMap = ArgIndex(trackArgs, L"0:a?");
    const size_t translatedTrackMap = ArgIndex(trackArgs, L"1:a");
    Require(firstTrackMap < translatedTrackMap, "voice-over track should keep original audio before translated audio");
    Require(ContainsArg(trackArgs, L"-metadata:s:a:1"), "voice-over translated track metadata missing");
    Require(ContainsArg(trackArgs, L"language=rus"), "voice-over track language code mismatch");
    Require(trackArgs.back() == tempVideo.wstring(), "voice-over track output should be temporary video");

    const std::vector<std::wstring> mixArgs = BuildVoiceOverMixArguments(media, audio, tempVideo, 25);
    Require(ContainsArg(mixArgs, L"-filter_complex"), "voice-over mix filter argument missing");
    Require(
        mixArgs.at(ArgIndex(mixArgs, L"-filter_complex") + 1).find(L"volume=0.25") != std::wstring::npos,
        "voice-over mix original volume mismatch"
    );
    Require(ContainsArg(mixArgs, L"[a]"), "voice-over mix output audio map missing");
    Require(mixArgs.back() == tempVideo.wstring(), "voice-over mix output should be temporary video");

    const fs::path webmOutput = root / L"stuff" / L"voiceover_tmp" / L"Video One.vot.ru.webm";
    const std::vector<std::wstring> webmTrackArgs = BuildVoiceOverAudioTrackArguments(media, audio, webmOutput, L"ru");
    Require(
        webmTrackArgs.at(ArgIndex(webmTrackArgs, L"-c:a") + 1) == L"libopus",
        "WebM voice-over track should use an audio codec supported by WebM"
    );
    const std::vector<std::wstring> webmMixArgs = BuildVoiceOverMixArguments(media, audio, webmOutput, 25);
    Require(
        webmMixArgs.at(ArgIndex(webmMixArgs, L"-c:a") + 1) == L"libopus",
        "WebM voice-over mix should use an audio codec supported by WebM"
    );
}

void TestPostProcessingFfmpegModesAreDisabledForAudioOnlyMedia() {
    const fs::path audioPath = L"C:/Downloads/Song.webm";

    Require(
        EffectiveSubtitleFfmpegModeForMedia(SubtitleFfmpegMode::BurnIn, L"audio", audioPath, L"audio") == SubtitleFfmpegMode::Off,
        "audio-only transcription should not try to write subtitles into media"
    );
    Require(
        EffectiveVoiceOverFfmpegModeForMedia(VoiceOverFfmpegMode::Mix, L"audio", audioPath, L"audio") == VoiceOverFfmpegMode::Off,
        "audio-only voice-over should be saved as a separate MP3"
    );
    Require(
        EffectiveSubtitleFfmpegModeForMedia(SubtitleFfmpegMode::BurnIn, L"video", L"C:/Downloads/Video.mp4", L"720p") == SubtitleFfmpegMode::BurnIn,
        "video transcription should keep the selected subtitle mode"
    );
    Require(
        EffectiveVoiceOverFfmpegModeForMedia(VoiceOverFfmpegMode::AudioTrack, L"audio", L"C:/Downloads/Video.webm", L"720p") == VoiceOverFfmpegMode::AudioTrack,
        "video downloads must keep voice-over audio track mode even when the last yt-dlp progress segment was audio"
    );
    Require(!ShouldBlockVoiceOverTranslationForDuration(0), "unknown duration should not block VOT translation");
    Require(!ShouldBlockVoiceOverTranslationForDuration(14400), "4 hour video should still be allowed for VOT translation");
    Require(ShouldBlockVoiceOverTranslationForDuration(14401), "videos longer than 4 hours should be blocked before VOT translation");
}

void TestProcessRunnerCapturesOutputAndExitCode() {
    ProcessRunOptions options;
    options.executable = L"C:\\Windows\\System32\\cmd.exe";
    options.arguments = {L"/C", L"echo stdout-line && echo stderr-line 1>&2 && exit /b 7"};
    options.timeoutMs = 5000;

    const ProcessRunResult result = ProcessRunner::Run(options);

    Require(!result.timedOut, "process should not time out");
    Require(!result.canceled, "process should not be canceled");
    Require(result.exitCode == 7, "process exit code mismatch");
    Require(result.stdoutText.find(L"stdout-line") != std::wstring::npos, "stdout was not captured");
    Require(result.stderrText.find(L"stderr-line") != std::wstring::npos, "stderr was not captured");
}

void TestProcessRunnerPassesExtraEnvironment() {
    ProcessRunOptions options;
    options.executable = L"C:\\Windows\\System32\\cmd.exe";
    options.arguments = {L"/C", L"echo [%YTD_TEST_VAR%] [%SystemRoot%]"};
    options.timeoutMs = 5000;
    options.environment = {L"YTD_TEST_VAR=hello"};

    const ProcessRunResult result = ProcessRunner::Run(options);

    Require(result.exitCode == 0, "environment fixture process failed");
    Require(result.stdoutText.find(L"[hello]") != std::wstring::npos, "extra environment variable was not passed");
    Require(result.stdoutText.find(L"[%SystemRoot%]") == std::wstring::npos, "inherited environment was lost");
}

void TestYandexAuthHelpers() {
    // Expected value: base64url(sha256(verifier)) without padding, computed with Python hashlib.
    Require(
        YandexCodeChallenge("dBjftJeZ4CVP-mJ92K0kG-7aeqhLpyTdrtCnUJyHmXJXPh") == "imkY-WA_m8Wzmb9s8edTsCKJYMMm6SJWtC8M4KfQHtE",
        "PKCE S256 challenge mismatch"
    );
    const YandexAuthLink link = CreateYandexAuthLink();
    Require(link.codeVerifier.size() >= 43, "PKCE verifier too short");
    Require(link.url.find(L"code_challenge=") != std::wstring::npos, "auth link should carry the PKCE challenge");
    Require(CreateYandexAuthLink().codeVerifier != link.codeVerifier, "PKCE verifiers should be random");

    Require(ExtractYandexConfirmationCode(L"  1234567 \r\n") == L"1234567", "plain code should be trimmed");
    Require(
        ExtractYandexConfirmationCode(L"https://oauth.yandex.ru/verification_code?state=x&code=abc123&cid=1") == L"abc123",
        "code should be read from the verification URL"
    );
    Require(ExtractYandexConfirmationCode(L"not a code!") == L"", "invalid input should give an empty code");
}

void TestProcessRunnerEmitsEachOutputLineOnce() {
    std::vector<std::wstring> lines;
    ProcessRunOptions options;
    options.executable = L"C:\\Windows\\System32\\cmd.exe";
    options.arguments = {L"/C", L"for /L %i in (1,1,1000) do @echo line-%i"};
    options.timeoutMs = 10000;
    options.onStdoutLine = [&](const std::wstring& line) {
        if (!line.empty()) {
            lines.push_back(line);
        }
    };

    const ProcessRunResult result = ProcessRunner::Run(options);

    Require(result.exitCode == 0, "line fixture process failed");
    Require(lines.size() == 1000, "stdout callback should emit each line once");
    Require(std::ranges::count(lines, L"line-1") == 1, "first line was duplicated");
    Require(std::ranges::count(lines, L"line-1000") == 1, "last line was duplicated");
}

void TestDownloadQueueStoreRecoversFromSharingViolation() {
    const AppPaths paths(MakeTempRoot(L"YoutubeDownloaderTests_QueueLock"));
    DownloadTaskSnapshot original;
    original.id = 1;
    original.request.url = L"https://example.invalid/original";
    DownloadQueueStore::Save(paths, {original});
    HANDLE locked = CreateFileW(paths.downloadQueuePath().c_str(), GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    Require(locked != INVALID_HANDLE_VALUE, "could not create sharing violation fixture");
    std::jthread release([locked] { std::this_thread::sleep_for(std::chrono::milliseconds(120)); CloseHandle(locked); });
    auto updated = original;
    updated.id = 2;
    try { DownloadQueueStore::Save(paths, {updated}); }
    catch (...) { release.join(); Require(false, "queue save must recover when a temporary reader releases the file"); }
    release.join();
    Require(DownloadQueueStore::Load(paths).front().id == 2, "recovered save did not commit the new snapshot");

    locked = CreateFileW(paths.downloadQueuePath().c_str(), GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    Require(locked != INVALID_HANDLE_VALUE, "could not create persistent sharing violation");
    std::string failure;
    try { DownloadQueueStore::Save(paths, {original}); }
    catch (const std::exception& ex) {
        failure = ex.what();
    }
    CloseHandle(locked);
    Require(!failure.empty(), "persistent lock must be reported");
    Require(failure.find("Win32 error 5)") != std::string::npos ||
        failure.find("Win32 error 32)") != std::string::npos ||
        failure.find("Win32 error 33)") != std::string::npos, "save failure must contain the Windows lock/access error code");
    Require(WideToUtf8(Utf8ToWide(failure)) == failure, "Windows error text must be UTF-8");
    Require(DownloadQueueStore::Load(paths).front().id == 2, "failed save must preserve the previous queue");
    for (const auto& file : fs::directory_iterator(paths.stuffDir())) {
        Require(file.path() == paths.downloadQueuePath(), "temporary queue files must be cleaned up");
    }
}

void TestDownloadQueueStoreRoundTripSnapshots() {
    const fs::path root = MakeTempRoot(L"YoutubeDownloaderTests_QueueStore");
    const AppPaths paths(root);

    DownloadTaskSnapshot task;
    task.id = 42;
    task.request.ytDlpExePath = root / L"tools" / L"yt-dlp.exe";
    task.request.url = L"https://www.youtube.com/watch?v=roundtrip";
    task.request.outputDirectory = root / L"Downloads";
    task.request.cookieSource = L"browser";
    task.request.cookiesBrowser = L"firefox";
    task.request.cookiesPath = root / L"cookies.txt";
    task.request.ffmpegExePath = root / L"tools" / L"ffmpeg.exe";
    task.request.quality = L"1080p";
    task.request.container = L"mp4";
    task.request.sponsorBlockMode = L"sponsor_selfpromo";
    task.request.ffmpegAvailable = true;
    task.title = L"Round Trip";
    task.thumbnailPath = root / L"stuff" / L"thumb_cache" / L"thumb.jpg";
    task.state = DownloadTaskState::Canceled;
    task.percent = 37.5;
    task.statusText = L"download_queue.stopped";
    task.errorText = L"Manual stop";
    task.downloadedBytes = 1234;
    task.totalBytes = 9999;
    task.speedBytesPerSecond = 456;
    task.etaSeconds = 78;
    task.mediaKind = L"video";
    task.formatId = L"137";
    task.extension = L"mp4";
    task.resolution = L"1080p";
    task.outputFiles = {root / L"Downloads" / L"Round Trip.mp4"};

    DownloadQueueStore::Save(paths, {task});
    const std::vector<DownloadTaskSnapshot> loaded = DownloadQueueStore::Load(paths);

    Require(loaded.size() == 1, "queue store should load one task");
    const DownloadTaskSnapshot& restored = loaded.front();
    Require(restored.id == 42, "restored task id mismatch");
    Require(restored.request.ytDlpExePath == task.request.ytDlpExePath, "restored yt-dlp path mismatch");
    Require(restored.request.url == task.request.url, "restored url mismatch");
    Require(restored.request.outputDirectory == task.request.outputDirectory, "restored output directory mismatch");
    Require(restored.request.cookieSource == L"browser", "restored cookie source mismatch");
    Require(restored.request.cookiesBrowser == L"firefox", "restored cookie browser mismatch");
    Require(restored.request.cookiesPath == task.request.cookiesPath, "restored cookies path mismatch");
    Require(restored.request.ffmpegExePath == task.request.ffmpegExePath, "restored ffmpeg path mismatch");
    Require(restored.request.quality == L"1080p", "restored quality mismatch");
    Require(restored.request.container == L"mp4", "restored container mismatch");
    Require(
        restored.request.sponsorBlockMode == L"sponsor_selfpromo",
        "restored SponsorBlock mode mismatch"
    );
    Require(restored.request.ffmpegAvailable, "restored ffmpeg flag mismatch");
    Require(restored.title == L"Round Trip", "restored title mismatch");
    Require(restored.thumbnailPath == task.thumbnailPath, "restored thumbnail path mismatch");
    Require(restored.state == DownloadTaskState::Canceled, "restored state mismatch");
    Require(restored.percent == 37.5, "restored percent mismatch");
    Require(restored.statusText == L"download_queue.stopped", "restored status mismatch");
    Require(restored.errorText == L"Manual stop", "restored error mismatch");
    Require(restored.downloadedBytes == 1234, "restored downloaded bytes mismatch");
    Require(restored.totalBytes == 9999, "restored total bytes mismatch");
    Require(restored.speedBytesPerSecond == 456, "restored speed mismatch");
    Require(restored.etaSeconds == 78, "restored eta mismatch");
    Require(restored.mediaKind == L"video", "restored media kind mismatch");
    Require(restored.formatId == L"137", "restored format id mismatch");
    Require(restored.extension == L"mp4", "restored extension mismatch");
    Require(restored.resolution == L"1080p", "restored resolution mismatch");
    Require(restored.outputFiles == task.outputFiles, "restored output files mismatch");
}

void TestDownloadQueueStoreNormalizesSponsorBlockMode() {
    const fs::path root = MakeTempRoot(L"YoutubeDownloaderTests_QueueStoreSponsorBlockMode");
    const AppPaths paths(root);
    fs::create_directories(paths.stuffDir());
    {
        std::ofstream out(paths.downloadQueuePath(), std::ios::binary | std::ios::trunc);
        out << R"json({"version":1,"tasks":[{"id":1,"url":"https://example.invalid/default"},{"id":2,"url":"https://example.invalid/unknown","sponsorblock_mode":"unexpected"}]})json";
    }

    const std::vector<DownloadTaskSnapshot> loaded = DownloadQueueStore::Load(paths);

    Require(loaded.size() == 2, "queue store should load SponsorBlock compatibility fixtures");
    Require(
        loaded[0].request.sponsorBlockMode == L"off",
        "missing SponsorBlock mode should default to off"
    );
    Require(
        loaded[1].request.sponsorBlockMode == L"off",
        "unknown SponsorBlock mode should normalize to off"
    );
}

void TestDownloadQueueStoreMigratesDenoPath() {
    const fs::path root = MakeTempRoot(L"YoutubeDownloaderTests_QueueStoreDeno");
    const AppPaths paths(root);
    fs::create_directories(paths.stuffDir());
    {
        std::ofstream out(paths.downloadQueuePath(), std::ios::binary | std::ios::trunc);
        out << R"json({"version":1,"tasks":[{"id":1,"url":"https://example.invalid/a","yt_dlp_exe_path":")json"
            << WideToUtf8(paths.ytDlpExePath().generic_wstring()) << R"json("}]})json";
    }
    const std::vector<DownloadTaskSnapshot> loaded = DownloadQueueStore::Load(paths);
    Require(loaded.size() == 1, "queue store should load the 1.4.0 task");
    Require(loaded[0].request.denoExePath == paths.localDenoExePath(), "1.4.0 tasks must find the local Deno");
}

void TestDownloadQueueStoreSkipsInvalidEntries() {
    const fs::path root = MakeTempRoot(L"YoutubeDownloaderTests_QueueStoreInvalid");
    const AppPaths paths(root);
    fs::create_directories(paths.stuffDir());
    {
        std::ofstream out(paths.downloadQueuePath(), std::ios::binary | std::ios::trunc);
        out << R"json({"version":1,"tasks":[{"id":1},{"id":2,"url":"https://example.invalid/ok","state":"Canceled","title":"OK"}]})json";
    }

    const std::vector<DownloadTaskSnapshot> loaded = DownloadQueueStore::Load(paths);

    Require(loaded.size() == 1, "queue store should skip invalid entries only");
    Require(loaded.front().id == 2, "valid queue entry id mismatch");
    Require(loaded.front().request.url == L"https://example.invalid/ok", "valid queue entry url mismatch");
}

bool WaitForProcessExit(DWORD processId, std::chrono::milliseconds timeout) {
    HANDLE process = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processId);
    if (!process) {
        return true;
    }
    const DWORD wait = WaitForSingleObject(process, static_cast<DWORD>(timeout.count()));
    CloseHandle(process);
    return wait == WAIT_OBJECT_0;
}

void TerminateProcessIfStillRunning(DWORD processId) {
    HANDLE process = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, processId);
    if (!process) {
        return;
    }
    if (WaitForSingleObject(process, 0) == WAIT_TIMEOUT) {
        TerminateProcess(process, 1);
        WaitForSingleObject(process, 5000);
    }
    CloseHandle(process);
}

std::filesystem::path CurrentTestExecutablePath() {
    std::wstring buffer(MAX_PATH, L'\0');
    DWORD length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    while (length == buffer.size()) {
        buffer.resize(buffer.size() * 2, L'\0');
        length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    }
    Require(length > 0, "failed to resolve current test executable path");
    buffer.resize(length);
    return buffer;
}

void TestToolVersionBackfill() {
    const fs::path root = MakeTempRoot(L"YoutubeDownloaderTests_ToolVersionBackfill");
    const AppPaths paths(root);
    const fs::path fixture = CurrentTestExecutablePath();
    AppConfig config;

    fs::create_directories(paths.localFfmpegBinDir());
    fs::copy_file(fixture, paths.localFfmpegExePath(), fs::copy_options::overwrite_existing);
    const FfmpegStatus ffmpeg = FfmpegManager::Resolve(paths, config);
    Require(ffmpeg.version == L"7.0", "local FFmpeg version should be backfilled");
    Require(fs::is_regular_file(paths.localFfmpegVersionPath()), "local FFmpeg version file should be written");

    fs::create_directories(paths.localWhisperCpuExePath().parent_path());
    fs::copy_file(fixture, paths.localWhisperCpuExePath(), fs::copy_options::overwrite_existing);
    const ToolInstallStatus whisper = WhisperManager::Resolve(paths, config);
    Require(whisper.version == L"1.9.1", "local Whisper version should be backfilled");
    Require(fs::is_regular_file(paths.localWhisperCpuVersionPath()), "local Whisper version file should be written");

    fs::create_directories(paths.localVotExePath().parent_path());
    fs::copy_file(fixture, paths.localVotExePath(), fs::copy_options::overwrite_existing);
    const VotExeStatus vot = VotExeManager::Resolve(paths, config);
    Require(vot.version == L"0.1.0", "local VOT version should be backfilled");
    Require(fs::is_regular_file(paths.localVotVersionPath()), "local VOT version file should be written");
}

void TestTranscriptionFailsWhenOnlyOneSidecarCanBeCommitted() {
    const fs::path root = MakeTempRoot(L"YoutubeDownloaderTests_TranscriptionPartialSidecar");
    const fs::path media = root / L"Downloads" / L"Video One.mp4";
    const fs::path tempDir = root / L"tmp";
    fs::create_directories(media.parent_path());
    {
        std::ofstream out(media, std::ios::binary | std::ios::trunc);
        out << "media";
    }

    const TranscriptionPaths expectedPaths = BuildTranscriptionPaths(media, tempDir, 0, TranscriptionEngine::Vot, L"ru");
    {
        std::ofstream out(expectedPaths.finalTextPath, std::ios::binary | std::ios::trunc);
        out << "previous transcript";
    }

    HANDLE lockedText = CreateFileW(
        expectedPaths.finalTextPath.c_str(),
        GENERIC_READ,
        0,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr
    );
    Require(lockedText != INVALID_HANDLE_VALUE, "fixture should lock final transcript text file");

    TranscriptionRequest request;
    request.engine = TranscriptionEngine::Vot;
    request.mediaPath = media;
    request.tempDirectory = tempDir;
    request.votExePath = CurrentTestExecutablePath();
    request.youtubeUrl = L"https://example.invalid/video";
    request.language = L"auto";
    request.votTargetLanguage = L"ru";
    request.subtitleMode = SubtitleFfmpegMode::Off;

    const TranscriptionResult result = TranscriptionClient::Transcribe(request);
    CloseHandle(lockedText);

    Require(!result.success, "transcription should fail unless both TXT and SRT sidecars are committed");
    Require(result.textPath.empty(), "partial transcription failure should not report a TXT result");
    Require(result.srtPath.empty(), "partial transcription failure should not report an SRT result");
    {
        std::ifstream in(expectedPaths.finalTextPath, std::ios::binary);
        const std::string text{
            std::istreambuf_iterator<char>(in),
            std::istreambuf_iterator<char>()
        };
        Require(text == "previous transcript", "failed partial transcription should preserve existing TXT");
    }
}

void TestYtDlpExecutableVersionValidation() {
    Require(
        ValidateYtDlpExecutableVersion(CurrentTestExecutablePath(), L"2026.06.09"),
        "yt-dlp executable validation should accept expected version output"
    );
    Require(
        !ValidateYtDlpExecutableVersion(CurrentTestExecutablePath(), L"2026.06.10"),
        "yt-dlp executable validation should reject mismatched version output"
    );
}

void TestVotExecutableSelfTest() {
    Require(
        VotExeManager::SelfTestExecutable(CurrentTestExecutablePath()),
        "VOT self-test should accept an executable that supports --version"
    );
    Require(
        !VotExeManager::SelfTestExecutable({}),
        "VOT self-test should reject an empty executable path"
    );
}

void TestWhisperExecutableSelfTest() {
    Require(
        WhisperManager::SelfTestExecutable(CurrentTestExecutablePath()),
        "Whisper self-test should accept an executable that supports --version"
    );
    Require(
        !WhisperManager::SelfTestExecutable({}),
        "Whisper self-test should reject an empty executable path"
    );
}

std::wstring QuoteCommandArgument(const std::wstring& arg) {
    std::wstring quoted = L"\"";
    for (wchar_t ch : arg) {
        if (ch == L'"') {
            quoted += L"\\\"";
        } else {
            quoted.push_back(ch);
        }
    }
    quoted.push_back(L'"');
    return quoted;
}

int RunProcessTreeParentFixture() {
    STARTUPINFOW startup = {};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESHOWWINDOW;
    startup.wShowWindow = SW_HIDE;

    PROCESS_INFORMATION process = {};
    std::wstring commandLine =
        QuoteCommandArgument(CurrentTestExecutablePath().wstring()) + L" --process-tree-child-fixture";
    if (!CreateProcessW(
            nullptr,
            commandLine.data(),
            nullptr,
            nullptr,
            FALSE,
            CREATE_NO_WINDOW,
            nullptr,
            nullptr,
            &startup,
            &process
        )) {
        return 2;
    }

    std::cout << process.dwProcessId << "\n";
    std::cout.flush();
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    Sleep(60000);
    return 0;
}

int RunProcessTreeChildFixture() {
    Sleep(60000);
    return 0;
}

int RunVotSubtitlesFixture(int argc, char** argv) {
    fs::path outputPath;
    std::string sourceLanguage = "auto";
    for (int i = 1; i + 1 < argc; ++i) {
        if (std::string(argv[i]) == "--output") {
            outputPath = fs::path(argv[i + 1]);
        } else if (std::string(argv[i]) == "--source-lang") {
            sourceLanguage = argv[i + 1];
        }
    }
    if (sourceLanguage == "auto") {
        std::cout
            << "{\"schemaVersion\":1,\"ok\":false,\"operation\":\"subtitles\","
            << "\"error\":{\"code\":\"subtitles\",\"message\":\"Subtitle track selection is ambiguous.\","
            << "\"details\":{\"availableTracks\":["
            << "{\"language\":\"en\",\"translatedLanguage\":\"kk\"},"
            << "{\"language\":\"it\",\"translatedLanguage\":\"ru\"}]}}}\n";
        std::cerr << "Subtitle track selection is ambiguous.\n";
        return 6;
    }
    if (sourceLanguage != "it") {
        std::cerr << "unexpected source language: " << sourceLanguage << "\n";
        return 7;
    }
    if (outputPath.empty()) {
        return 2;
    }

    std::error_code ec;
    fs::create_directories(outputPath.parent_path(), ec);
    std::ofstream out(outputPath, std::ios::binary | std::ios::trunc);
    if (!out) {
        return 3;
    }
    out << "1\n00:00:00,000 --> 00:00:01,000\nTest subtitle\n";
    return 0;
}

void TestTranscriptionRetriesAmbiguousVotSubtitleTrack() {
    const fs::path root = MakeTempRoot(L"YoutubeDownloaderTests_TranscriptionVotAmbiguous");
    const fs::path media = root / L"Downloads" / L"Video One.mp4";
    const fs::path tempDir = root / L"tmp";
    fs::create_directories(media.parent_path());
    {
        std::ofstream out(media, std::ios::binary | std::ios::trunc);
        out << "media";
    }

    TranscriptionRequest request;
    request.engine = TranscriptionEngine::Vot;
    request.mediaPath = media;
    request.tempDirectory = tempDir;
    request.votExePath = CurrentTestExecutablePath();
    request.youtubeUrl = L"https://example.invalid/video";
    request.language = L"auto";
    request.votTargetLanguage = L"ru";
    request.subtitleMode = SubtitleFfmpegMode::Off;

    const TranscriptionResult result = TranscriptionClient::Transcribe(request);

    Require(result.success, "VOT transcription should retry ambiguous subtitle selection with a concrete source language");
    Require(fs::is_regular_file(result.srtPath), "VOT retry should create an SRT sidecar");
    Require(fs::is_regular_file(result.textPath), "VOT retry should create a TXT sidecar");
}

void TestProcessRunnerCancelKillsChildProcessTree() {
    HANDLE cancelEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    Require(cancelEvent != nullptr, "failed to create process cancel event");

    DWORD childPid = 0;
    ProcessRunOptions options;
    options.executable = CurrentTestExecutablePath();
    options.arguments = {L"--process-tree-parent-fixture"};
    options.timeoutMs = 10000;
    options.cancelEvent = cancelEvent;
    options.onStdoutLine = [&](const std::wstring& line) {
        if (childPid != 0 || line.empty()) {
            return;
        }
        try {
            childPid = static_cast<DWORD>(std::stoul(line));
            SetEvent(cancelEvent);
        } catch (...) {
        }
    };

    const ProcessRunResult result = ProcessRunner::Run(options);
    CloseHandle(cancelEvent);

    Require(result.canceled, "parent process should be canceled");
    Require(childPid != 0, "child process id was not captured");
    const bool childExited = WaitForProcessExit(childPid, std::chrono::milliseconds(5000));
    if (!childExited) {
        TerminateProcessIfStillRunning(childPid);
    }
    Require(childExited, "canceling a process run should kill child processes");
}

void TestYtDlpMetadataParsing() {
    const auto publicPreview = ParseYouTubeOEmbedJson(
        R"({"title":"Public video","author_name":"Author","thumbnail_url":"https://i.ytimg.com/vi/jMM9tIgz7Nw/hqdefault.jpg"})",
        L"https://youtu.be/jMM9tIgz7Nw?si=test");
    Require(publicPreview.id == L"jMM9tIgz7Nw" && publicPreview.title == L"Public video", "oEmbed must recover public metadata without video formats");
    Require(publicPreview.uploader == L"Author" && !publicPreview.thumbnailUrl.empty(), "oEmbed author and image missing");
    Require(ParseYouTubeOEmbedJson("{}", L"https://example.com/watch?v=jMM9tIgz7Nw").id.empty(), "Fallback must only accept YouTube URLs");
    Require(ParseYouTubeOEmbedJson("bad json", L"https://youtu.be/jMM9tIgz7Nw").id.empty(), "Malformed metadata must not count as success");
    Require(ContainsArg(BuildMetadataArguments(L"https://youtu.be/jMM9tIgz7Nw", L"off", L"", {}), L"--ignore-no-formats-error"), "Metadata must not require downloadable formats");
    const auto imageRoot = MakeTempRoot(L"YoutubeDownloaderTests_ThumbnailValidation");
    const auto imagePath = imageRoot / L"thumb.jpg";
    { std::ofstream bad(imagePath); bad << "<html>not an image</html>"; }
    Require(!IsUsableThumbnail(imagePath), "Broken cached thumbnails must not be reused");
    const unsigned char bmp[58] = {0x42,0x4d,58,0,0,0,0,0,0,0,54,0,0,0,40,0,0,0,1,0,0,0,1,0,0,0,1,0,24,0,0,0,0,0,4,0,0,0};
    { std::ofstream good(imagePath, std::ios::binary); good.write(reinterpret_cast<const char*>(bmp), sizeof(bmp)); }
    Require(IsUsableThumbnail(imagePath), "Readable image must pass cache validation");
    const std::string videoJson = R"json(
{
  "id": "abc123",
  "title": "Example Video",
  "uploader": "Example Channel",
  "duration": 125,
  "thumbnail": "https://example.invalid/thumb.jpg",
  "webpage_url": "https://www.youtube.com/watch?v=abc123"
}
)json";

    const VideoPreview video = ParseVideoPreviewJson(videoJson);
    Require(video.id == L"abc123", "video id mismatch");
    Require(video.title == L"Example Video", "video title mismatch");
    Require(video.uploader == L"Example Channel", "video uploader mismatch");
    Require(video.durationSeconds == 125, "video duration mismatch");
    Require(video.thumbnailUrl == L"https://example.invalid/thumb.jpg", "video thumbnail mismatch");
    Require(!video.isPlaylist, "single video should not be playlist");

    const std::string thumbnailFallbackJson = R"json(
{
  "id": "thumb1",
  "title": "Thumbnail Fallback",
  "thumbnail": "https://example.invalid/thumb.webp",
  "thumbnails": [
    {"url": "https://example.invalid/thumb-small.webp"},
    {"url": "https://example.invalid/thumb-large.jpg"}
  ]
}
)json";

    const VideoPreview thumbnailFallback = ParseVideoPreviewJson(thumbnailFallbackJson);
    Require(
        thumbnailFallback.thumbnailUrl == L"https://example.invalid/thumb-large.jpg",
        "metadata parser should prefer GDI-friendly thumbnails"
    );

    const std::string playlistJson = R"json(
{
  "id": "playlist1",
  "title": "Example Playlist",
  "_type": "playlist",
  "webpage_url": "https://www.youtube.com/playlist?list=playlist1",
  "entries": [
    {"id": "v1", "title": "Video One", "url": "https://www.youtube.com/watch?v=v1", "duration": 10, "thumbnail": "https://example.invalid/v1.jpg"},
    {"id": "v2", "title": "Video Two", "webpage_url": "https://www.youtube.com/watch?v=v2", "duration": 20, "thumbnail": "https://example.invalid/v2.jpg"}
  ]
}
)json";

    const VideoPreview playlist = ParseVideoPreviewJson(playlistJson);
    Require(playlist.isPlaylist, "playlist should be marked as playlist");
    Require(playlist.entries.size() == 2, "playlist entry count mismatch");
    Require(playlist.entries[0].id == L"v1", "playlist first entry id mismatch");
    Require(playlist.entries[0].webpageUrl == L"https://www.youtube.com/watch?v=v1", "playlist first entry url mismatch");
    Require(playlist.entries[0].thumbnailUrl == L"https://example.invalid/v1.jpg", "playlist first entry thumbnail mismatch");
    Require(playlist.entries[1].title == L"Video Two", "playlist second entry title mismatch");
    Require(playlist.entries[1].thumbnailUrl == L"https://example.invalid/v2.jpg", "playlist second entry thumbnail mismatch");
}

void TestDownloadQueueSchedulingAndRetry() {
    std::atomic<int> running = 0;
    std::atomic<int> maxRunning = 0;
    std::atomic<int> attempts = 0;

    DownloadQueue queue(2);
    queue.SetExecutor([&](
        const DownloadTaskSnapshot& task,
        std::stop_token,
        const DownloadTaskCallbacks& callbacks
    ) {
        UNREFERENCED_PARAMETER(task);
        const int now = ++running;
        int observed = maxRunning.load();
        while (now > observed && !maxRunning.compare_exchange_weak(observed, now)) {
        }
        UNREFERENCED_PARAMETER(callbacks);
        std::this_thread::sleep_for(std::chrono::milliseconds(80));
        --running;
        ++attempts;
        return DownloadTaskResult{true, L"", {}};
    });

    YtDlpDownloadRequest request;
    request.url = L"https://example.invalid/video";
    request.outputDirectory = fs::temp_directory_path();
    YtDlpDownloadRequest secondRequest = request;
    secondRequest.url = L"https://example.invalid/video-2";
    YtDlpDownloadRequest thirdRequest = request;
    thirdRequest.url = L"https://example.invalid/video-3";

    const int first = queue.Enqueue(request, L"First");
    const int second = queue.Enqueue(secondRequest, L"Second");
    const int third = queue.Enqueue(thirdRequest, L"Third");

    queue.WaitForIdle();
    Require(maxRunning.load() <= 2, "queue exceeded max parallel downloads");
    Require(queue.GetTask(first).state == DownloadTaskState::Completed, "first task should complete");
    Require(queue.GetTask(second).state == DownloadTaskState::Completed, "second task should complete");
    Require(queue.GetTask(third).state == DownloadTaskState::Completed, "third task should complete");
    Require(queue.ClearFinished() == 3, "clear finished should remove completed tasks");

    queue.SetExecutor([&](
        const DownloadTaskSnapshot& task,
        std::stop_token,
        const DownloadTaskCallbacks& callbacks
    ) {
        UNREFERENCED_PARAMETER(task);
        UNREFERENCED_PARAMETER(callbacks);
        ++attempts;
        return DownloadTaskResult{false, L"planned failure", {}};
    });
    const int failing = queue.Enqueue(request, L"Failing");
    queue.WaitForIdle();
    Require(queue.GetTask(failing).state == DownloadTaskState::Failed, "failing task should fail");

    queue.SetExecutor([&](
        const DownloadTaskSnapshot& task,
        std::stop_token,
        const DownloadTaskCallbacks& callbacks
    ) {
        UNREFERENCED_PARAMETER(task);
        UNREFERENCED_PARAMETER(callbacks);
        ++attempts;
        return DownloadTaskResult{true, L"", {}};
    });
    Require(queue.Retry(failing), "retry should be accepted for failed task");
    queue.WaitForIdle();
    Require(queue.GetTask(failing).state == DownloadTaskState::Completed, "retried task should complete");
    Require(attempts.load() >= 5, "executor attempt count mismatch");
}

void TestDownloadQueueLogsTaskLifecycle() {
    const fs::path root = MakeTempRoot(L"YoutubeDownloaderTests_QueueLogger");
    const AppPaths paths(root);
    Logger logger(paths);
    DownloadQueue queue(1, &logger);
    queue.SetExecutor([](
        const DownloadTaskSnapshot& task,
        std::stop_token,
        const DownloadTaskCallbacks& callbacks
    ) {
        UNREFERENCED_PARAMETER(task);
        UNREFERENCED_PARAMETER(callbacks);
        return DownloadTaskResult{true, L"", {}};
    });

    YtDlpDownloadRequest request;
    request.url = L"https://example.invalid/logged-task";
    queue.Enqueue(request, L"Logged task");
    queue.WaitForIdle();

    std::ifstream log(paths.logPath(), std::ios::binary);
    const std::string text{
        std::istreambuf_iterator<char>(log),
        std::istreambuf_iterator<char>()
    };
    Require(text.find("https://example.invalid/logged-task") != std::string::npos, "queue log should identify the task URL");
    Require(text.find("completed") != std::string::npos, "queue log should record task completion");
}

void TestDownloadQueueShutdownWaitsForActiveWorker() {
    std::atomic<bool> started = false;
    std::atomic<bool> finished = false;
    {
        DownloadQueue queue(1);
        queue.SetExecutor([&](
            const DownloadTaskSnapshot& task,
            std::stop_token stopToken,
            const DownloadTaskCallbacks& callbacks
        ) {
            UNREFERENCED_PARAMETER(task);
            UNREFERENCED_PARAMETER(stopToken);
            UNREFERENCED_PARAMETER(callbacks);
            started = true;
            std::this_thread::sleep_for(std::chrono::milliseconds(120));
            finished = true;
            return DownloadTaskResult{false, L"stopped", {}};
        });

        YtDlpDownloadRequest request;
        request.url = L"https://example.invalid/shutdown";
        queue.Enqueue(request, L"Shutdown");
        Require(WaitUntil([&]() { return started.load(); }), "shutdown fixture did not start");
    }
    Require(finished.load(), "queue destruction should join active workers");
}

void TestDownloadQueueUpdatesParallelismAtRuntime() {
    std::atomic<int> started = 0;
    std::atomic<int> running = 0;
    std::atomic<int> maxRunning = 0;
    std::atomic<bool> release = false;

    DownloadQueue queue(1);
    queue.SetExecutor([&](
        const DownloadTaskSnapshot& task,
        std::stop_token stopToken,
        const DownloadTaskCallbacks& callbacks
    ) {
        UNREFERENCED_PARAMETER(task);
        UNREFERENCED_PARAMETER(callbacks);
        ++started;
        const int now = ++running;
        int observed = maxRunning.load();
        while (now > observed && !maxRunning.compare_exchange_weak(observed, now)) {
        }
        while (!release.load() && !stopToken.stop_requested()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        --running;
        return DownloadTaskResult{true, L"", {}};
    });

    for (int index = 0; index < 3; ++index) {
        YtDlpDownloadRequest request;
        request.url = L"https://example.invalid/parallel-" + std::to_wstring(index);
        queue.Enqueue(request, L"Parallel");
    }

    Require(WaitUntil([&]() { return started.load() == 1; }), "initial parallel limit was not applied");
    queue.SetMaxParallelDownloads(2);
    Require(WaitUntil([&]() { return started.load() == 2; }), "increased parallel limit was not applied immediately");

    queue.SetMaxParallelDownloads(1);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    Require(started.load() == 2, "lowered parallel limit should not start another task");
    Require(maxRunning.load() == 2, "runtime parallel limit should permit exactly two active tasks");

    release = true;
    queue.WaitForIdle();
    Require(started.load() == 3, "queued work should resume after active tasks finish");
}

void TestDownloadQueueRejectsDuplicateVisibleUrl() {
    DownloadQueue queue(1);
    queue.SetExecutor([](
        const DownloadTaskSnapshot& task,
        std::stop_token,
        const DownloadTaskCallbacks& callbacks
    ) {
        UNREFERENCED_PARAMETER(task);
        UNREFERENCED_PARAMETER(callbacks);
        std::this_thread::sleep_for(std::chrono::milliseconds(80));
        return DownloadTaskResult{true, L"", {}};
    });

    YtDlpDownloadRequest request;
    request.url = L"https://example.invalid/duplicate";
    request.outputDirectory = fs::temp_directory_path();

    const int first = queue.Enqueue(request, L"First");
    const int duplicate = queue.Enqueue(request, L"Duplicate");

    Require(duplicate == first, "duplicate visible URL should return the existing task id");
    Require(queue.Snapshot().size() == 1, "duplicate visible URL should not create another task row");
    queue.WaitForIdle();
}

void TestDownloadQueueAllowsDuplicateUrlAfterCompletion() {
    DownloadQueue queue(1);
    queue.SetExecutor([](
        const DownloadTaskSnapshot& task,
        std::stop_token,
        const DownloadTaskCallbacks& callbacks
    ) {
        UNREFERENCED_PARAMETER(task);
        UNREFERENCED_PARAMETER(callbacks);
        return DownloadTaskResult{true, L"", {}};
    });

    YtDlpDownloadRequest request;
    request.url = L"https://example.invalid/repeat-completed";
    request.outputDirectory = fs::temp_directory_path();

    const int first = queue.Enqueue(request, L"First");
    queue.WaitForIdle();
    Require(queue.GetTask(first).state == DownloadTaskState::Completed, "first duplicate-url task should complete");

    const int second = queue.Enqueue(request, L"Second");
    Require(second != first, "completed duplicate URL should enqueue a new task");
    Require(queue.Snapshot().size() == 2, "completed duplicate URL should keep both visible task rows");
    queue.WaitForIdle();
}

void TestDownloadQueueEnrichesDuplicateVisibleUrl() {
    DownloadQueue queue(1);
    queue.SetExecutor([](
        const DownloadTaskSnapshot& task,
        std::stop_token,
        const DownloadTaskCallbacks& callbacks
    ) {
        UNREFERENCED_PARAMETER(task);
        UNREFERENCED_PARAMETER(callbacks);
        std::this_thread::sleep_for(std::chrono::milliseconds(80));
        return DownloadTaskResult{true, L"", {}};
    });

    YtDlpDownloadRequest request;
    request.url = L"https://example.invalid/enrich";
    request.outputDirectory = fs::temp_directory_path();

    const int first = queue.Enqueue(request, request.url);
    const fs::path thumbnail = fs::temp_directory_path() / L"thumb.jpg";
    const int duplicate = queue.Enqueue(request, L"Resolved Title", thumbnail);

    const DownloadTaskSnapshot task = queue.GetTask(first);
    Require(duplicate == first, "duplicate visible URL should return the existing enriched task id");
    Require(task.title == L"Resolved Title", "duplicate enqueue should enrich placeholder title");
    Require(task.thumbnailPath == thumbnail, "duplicate enqueue should enrich missing thumbnail");
    queue.WaitForIdle();
}

void TestDownloadQueueIgnoresOutputLinesWithoutPathsForRevision() {
    DownloadQueue queue(1);
    std::atomic<std::uint64_t> beforeLine = 0;
    std::atomic<std::uint64_t> afterLine = 0;
    queue.SetExecutor([&](
        const DownloadTaskSnapshot& task,
        std::stop_token,
        const DownloadTaskCallbacks& callbacks
    ) {
        UNREFERENCED_PARAMETER(task);
        beforeLine = queue.Revision();
        callbacks.onOutputLine(L"[download] plain status line without output path");
        afterLine = queue.Revision();
        return DownloadTaskResult{true, L"", {}};
    });

    YtDlpDownloadRequest request;
    request.url = L"https://example.invalid/revision-noise";
    request.outputDirectory = fs::temp_directory_path();

    queue.Enqueue(request, L"Revision Noise");
    queue.WaitForIdle();
    Require(beforeLine.load() == afterLine.load(), "non-path output lines should not change queue revision");
}

void TestDownloadQueueCapturesAlreadyDownloadedOutputPath() {
    const fs::path root = MakeTempRoot(L"YoutubeDownloaderTests_AlreadyDownloadedOutput");
    const fs::path output = root / L"video.mp4";
    {
        std::ofstream out(output, std::ios::binary);
        out << "already downloaded";
    }

    DownloadQueue queue(1);
    queue.SetExecutor([&](
        const DownloadTaskSnapshot& task,
        std::stop_token,
        const DownloadTaskCallbacks& callbacks
    ) {
        UNREFERENCED_PARAMETER(task);
        callbacks.onOutputLine(L"[download] " + output.wstring() + L" has already been downloaded");
        return DownloadTaskResult{true, L"", {}};
    });

    YtDlpDownloadRequest request;
    request.url = L"https://example.invalid/already-downloaded";
    request.outputDirectory = root;

    const int id = queue.Enqueue(request, L"Already Downloaded");
    queue.WaitForIdle();

    const DownloadTaskSnapshot task = queue.GetTask(id);
    Require(
        std::ranges::find(task.outputFiles, output) != task.outputFiles.end(),
        "already-downloaded output path should be captured on the completed task"
    );
}

void TestDownloadQueueEnrichesExistingTaskAfterPreviewCompletes() {
    DownloadQueue queue(1);
    queue.SetExecutor([](
        const DownloadTaskSnapshot& task,
        std::stop_token,
        const DownloadTaskCallbacks& callbacks
    ) {
        UNREFERENCED_PARAMETER(task);
        UNREFERENCED_PARAMETER(callbacks);
        std::this_thread::sleep_for(std::chrono::milliseconds(80));
        return DownloadTaskResult{true, L"", {}};
    });

    YtDlpDownloadRequest request;
    request.url = L"https://example.invalid/late-preview";
    request.outputDirectory = fs::temp_directory_path();

    const int id = queue.Enqueue(request, request.url);
    const fs::path thumbnail = fs::temp_directory_path() / L"late-thumb.jpg";
    Require(queue.EnrichMetadata(request.url, L"Late Preview Title", thumbnail), "preview completion should enrich existing task");
    const DownloadTaskSnapshot task = queue.GetTask(id);
    Require(task.title == L"Late Preview Title", "late preview should update placeholder title");
    Require(task.thumbnailPath == thumbnail, "late preview should update missing thumbnail");
    queue.WaitForIdle();
}

void TestDownloadQueueCancelAndDeleteTask() {
    DownloadQueue queue(1);
    queue.SetExecutor([](
        const DownloadTaskSnapshot& task,
        std::stop_token stopToken,
        const DownloadTaskCallbacks& callbacks
    ) {
        UNREFERENCED_PARAMETER(task);
        UNREFERENCED_PARAMETER(callbacks);
        for (int i = 0; i < 20; ++i) {
            if (stopToken.stop_requested()) {
                return DownloadTaskResult{false, L"canceled", {}};
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return DownloadTaskResult{true, L"", {}};
    });

    YtDlpDownloadRequest request;
    request.url = L"https://example.invalid/cancel";
    request.outputDirectory = fs::temp_directory_path();

    const int id = queue.Enqueue(request, L"Cancelable");
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    Require(queue.Cancel(id), "running task should accept cancel");
    queue.WaitForIdle();
    Require(queue.GetTask(id).state == DownloadTaskState::Canceled, "task should become canceled");
    Require(queue.DeleteFiles(id), "delete should remove canceled task from queue");
    Require(queue.Snapshot().empty(), "deleted canceled task should disappear from queue");
}

void TestDownloadQueueCloseCompletedTaskKeepsOutputFile() {
    const fs::path root = MakeTempRoot(L"YoutubeDownloaderTests_DeleteOutput");
    const fs::path output = root / L"video.mp4";
    {
        std::ofstream out(output);
        out << "fake video";
    }

    DownloadQueue queue(1);
    queue.SetExecutor([&](
        const DownloadTaskSnapshot& task,
        std::stop_token,
        const DownloadTaskCallbacks& callbacks
    ) {
        UNREFERENCED_PARAMETER(task);
        callbacks.onOutputLine(L"[download] Destination: " + output.wstring());
        return DownloadTaskResult{true, L"", {}};
    });

    YtDlpDownloadRequest request;
    request.url = L"https://example.invalid/delete-output";
    request.outputDirectory = root;

    const int id = queue.Enqueue(request, L"Delete Output");
    queue.WaitForIdle();
    Require(fs::is_regular_file(output), "fixture output file should exist before delete");
    Require(queue.DeleteFiles(id), "close should remove completed task");
    Require(fs::exists(output), "close should keep completed output file");
    Require(queue.Snapshot().empty(), "closed completed task should disappear from queue");
}

void TestDownloadQueueDeleteCanceledTaskRemovesPartialFile() {
    const fs::path root = MakeTempRoot(L"YoutubeDownloaderTests_DeletePartial");
    const fs::path output = root / L"video.mp4";
    const fs::path partial = fs::path(output.wstring() + L".part");

    DownloadQueue queue(1);
    queue.SetExecutor([&](
        const DownloadTaskSnapshot& task,
        std::stop_token stopToken,
        const DownloadTaskCallbacks& callbacks
    ) {
        UNREFERENCED_PARAMETER(task);
        callbacks.onOutputLine(L"[download] Destination: " + output.wstring());
        {
            std::ofstream out(partial);
            out << "partial video";
        }
        for (int i = 0; i < 50; ++i) {
            if (stopToken.stop_requested()) {
                return DownloadTaskResult{false, L"canceled", {}};
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        return DownloadTaskResult{true, L"", {}};
    });

    YtDlpDownloadRequest request;
    request.url = L"https://example.invalid/delete-partial";
    request.outputDirectory = root;

    const int id = queue.Enqueue(request, L"Delete Partial");
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    Require(queue.Cancel(id), "running task should accept cancel before partial delete");
    queue.WaitForIdle();
    Require(fs::is_regular_file(partial), "partial output file should exist before delete");
    Require(queue.DeleteFiles(id), "delete should remove canceled task");
    Require(!fs::exists(partial), "delete should remove partial output file");
    Require(queue.Snapshot().empty(), "deleted canceled task should disappear from queue");
}

void TestDownloadQueueDeleteCanceledTaskHandlesIndentedDestinationAndFragments() {
    const fs::path root = MakeTempRoot(L"YoutubeDownloaderTests_DeleteIndentedPartial");
    const fs::path output = root / L"video.f399.mp4";
    const fs::path partial = fs::path(output.wstring() + L".part");
    const fs::path fragment = fs::path(output.wstring() + L".part-Frag42.part");

    DownloadQueue queue(1);
    queue.SetExecutor([&](
        const DownloadTaskSnapshot& task,
        std::stop_token stopToken,
        const DownloadTaskCallbacks& callbacks
    ) {
        UNREFERENCED_PARAMETER(task);
        callbacks.onOutputLine(L"\r  [download] Destination: " + output.wstring());
        {
            std::ofstream out(partial);
            out << "partial video";
        }
        {
            std::ofstream out(fragment);
            out << "partial fragment";
        }
        for (int i = 0; i < 50; ++i) {
            if (stopToken.stop_requested()) {
                return DownloadTaskResult{false, L"canceled", {}};
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        return DownloadTaskResult{true, L"", {}};
    });

    YtDlpDownloadRequest request;
    request.url = L"https://example.invalid/delete-indented-partial";
    request.outputDirectory = root;

    const int id = queue.Enqueue(request, L"Delete Indented Partial");
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    Require(queue.Cancel(id), "running indented partial task should accept cancel");
    queue.WaitForIdle();
    Require(fs::is_regular_file(partial), "indented partial output file should exist before delete");
    Require(fs::is_regular_file(fragment), "fragment output file should exist before delete");
    Require(queue.DeleteFiles(id), "delete should remove canceled task with indented destination");
    Require(!fs::exists(partial), "delete should remove indented partial output file");
    Require(!fs::exists(fragment), "delete should remove fragment partial output file");
}

void TestDownloadQueueDeleteCanceledTaskFindsPartFileByVideoIdWhenDestinationWasNotCaptured() {
    const fs::path root = MakeTempRoot(L"YoutubeDownloaderTests_DeleteByVideoId");
    const fs::path orphanPart = root / L"Example Title [SegQA7FyGt0].f137.mp4.part";

    DownloadQueue queue(1);
    queue.SetExecutor([&](
        const DownloadTaskSnapshot& task,
        std::stop_token stopToken,
        const DownloadTaskCallbacks& callbacks
    ) {
        UNREFERENCED_PARAMETER(task);
        UNREFERENCED_PARAMETER(callbacks);
        {
            std::ofstream out(orphanPart);
            out << "partial video";
        }
        for (int i = 0; i < 50; ++i) {
            if (stopToken.stop_requested()) {
                return DownloadTaskResult{false, L"canceled", {}};
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        return DownloadTaskResult{true, L"", {}};
    });

    YtDlpDownloadRequest request;
    request.url = L"https://www.youtube.com/watch?v=SegQA7FyGt0&list=playlist";
    request.outputDirectory = root;

    const int id = queue.Enqueue(request, L"Example Title");
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    Require(queue.Cancel(id), "running by-id partial task should accept cancel");
    queue.WaitForIdle();
    Require(fs::is_regular_file(orphanPart), "orphan partial output file should exist before delete");
    Require(queue.DeleteFiles(id), "delete should remove canceled task with uncaptured destination");
    Require(!fs::exists(orphanPart), "delete should remove uncaptured partial output file by video id");
}

void TestDownloadQueueClearQueuedOnlyRemovesWaitingTasks() {
    std::atomic<bool> release = false;
    DownloadQueue queue(1);
    queue.SetExecutor([&](
        const DownloadTaskSnapshot& task,
        std::stop_token stopToken,
        const DownloadTaskCallbacks& callbacks
    ) {
        UNREFERENCED_PARAMETER(task);
        UNREFERENCED_PARAMETER(callbacks);
        while (!release.load()) {
            if (stopToken.stop_requested()) {
                return DownloadTaskResult{false, L"canceled", {}};
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        return DownloadTaskResult{true, L"", {}};
    });

    YtDlpDownloadRequest firstRequest;
    firstRequest.url = L"https://example.invalid/active";
    firstRequest.outputDirectory = fs::temp_directory_path();
    YtDlpDownloadRequest secondRequest = firstRequest;
    secondRequest.url = L"https://example.invalid/queued-1";
    YtDlpDownloadRequest thirdRequest = firstRequest;
    thirdRequest.url = L"https://example.invalid/queued-2";

    const int active = queue.Enqueue(firstRequest, L"Active");
    const int queuedOne = queue.Enqueue(secondRequest, L"Queued 1");
    const int queuedTwo = queue.Enqueue(thirdRequest, L"Queued 2");
    std::this_thread::sleep_for(std::chrono::milliseconds(30));

    Require(queue.ClearQueued() == 2, "clear queued should remove waiting tasks");
    Require(queue.GetTask(active).state != DownloadTaskState::Queued, "active task should not be cleared");
    Require(queue.GetTask(queuedOne).id == 0, "first queued task should be removed");
    Require(queue.GetTask(queuedTwo).id == 0, "second queued task should be removed");

    release = true;
    queue.WaitForIdle();
    Require(queue.GetTask(active).state == DownloadTaskState::Completed, "active task should continue after clearing queue");
}

void TestDownloadQueueClearFinishedKeepsQueuedTasks() {
    DownloadQueue queue(1);
    queue.SetExecutor([](
        const DownloadTaskSnapshot& task,
        std::stop_token,
        const DownloadTaskCallbacks& callbacks
    ) {
        UNREFERENCED_PARAMETER(task);
        UNREFERENCED_PARAMETER(callbacks);
        std::this_thread::sleep_for(std::chrono::milliseconds(80));
        return DownloadTaskResult{true, L"", {}};
    });

    YtDlpDownloadRequest request;
    request.url = L"https://example.invalid/finished";
    request.outputDirectory = fs::temp_directory_path();

    const int completed = queue.Enqueue(request, L"Completed");
    queue.WaitForIdle();

    YtDlpDownloadRequest queuedRequest = request;
    queuedRequest.url = L"https://example.invalid/still-queued";
    const int queued = queue.Enqueue(queuedRequest, L"Still queued");

    Require(queue.ClearFinished() == 1, "clear finished should remove only completed tasks");
    Require(queue.GetTask(completed).id == 0, "completed task should be removed by clear finished");
    Require(queue.GetTask(queued).id == queued, "queued task should not be removed by clear finished");
    queue.WaitForIdle();
}

void TestDownloadQueueDownloadedBytesDoNotMoveBackward() {
    const fs::path root = MakeTempRoot(L"YoutubeDownloaderTests_MonotonicBytes");
    const fs::path output = root / L"video.mp4";

    DownloadQueue queue(1);
    queue.SetExecutor([&](
        const DownloadTaskSnapshot& task,
        std::stop_token,
        const DownloadTaskCallbacks& callbacks
    ) {
        UNREFERENCED_PARAMETER(task);
        callbacks.onOutputLine(L"[download] Destination: " + output.wstring());

        {
            std::ofstream out(output, std::ios::binary);
            out << std::string(800, 'a');
        }
        YtDlpProgress first;
        first.recognized = true;
        first.stage = L"ytdlp.downloading_video";
        first.percent = 50.0;
        first.downloadedBytes = 800;
        first.totalBytes = 1600;
        first.mediaKind = L"video";
        callbacks.onProgressDetails(first);

        {
            std::ofstream out(output, std::ios::binary | std::ios::trunc);
            out << std::string(70, 'b');
        }
        YtDlpProgress second;
        second.recognized = true;
        second.stage = L"ytdlp.downloading_video";
        second.percent = 10.0;
        second.downloadedBytes = 70;
        second.totalBytes = 1600;
        second.mediaKind = L"video";
        callbacks.onProgressDetails(second);
        return DownloadTaskResult{true, L"", {}};
    });

    YtDlpDownloadRequest request;
    request.url = L"https://example.invalid/monotonic";
    request.outputDirectory = root;

    const int id = queue.Enqueue(request, L"Monotonic");
    queue.WaitForIdle();
    const DownloadTaskSnapshot task = queue.GetTask(id);
    Require(task.downloadedBytes == 800, "displayed downloaded bytes should not move backward");
    Require(task.totalBytes == 1600, "displayed total bytes should not move backward");
}

void TestCookieSourceLogging() {
    const AppPaths paths(MakeTempRoot(L"YoutubeDownloaderTests_CookieLogs"));
    const auto cookieFile = paths.root() / L"manual-cookies.txt";
    {
        std::ofstream file(cookieFile);
        file << "# Netscape HTTP Cookie File\n#HttpOnly_.youtube.com\tTRUE\t/\tTRUE\t2000000000\tSAPISID\tprivate-test-value\n";
    }
    Logger logger(paths);
    BuildMetadataArguments(L"https://youtu.be/jMM9tIgz7Nw", L"browser", L"edge", {}, {}, &logger, cookieFile);
    YtDlpDownloadRequest request;
    request.cookieSource = L"file";
    request.cookiesPath = cookieFile;
    BuildDownloadArguments(request, &logger);
    LogCookieFileLoaded(&logger, cookieFile, L"browser-login", L"edge");
    LogBrowserCookieExtraction(&logger, L"Extracted 12 cookies from firefox");
    const auto text = logger.ReadAll();
    Require(text.find(L"source=cache browser=edge count=1") != std::wstring::npos, "preview must log cookies from cache");
    Require(text.find(L"source=file count=1") != std::wstring::npos, "download must log cookies from selected file");
    Require(text.find(L"source=browser-login browser=edge count=1") != std::wstring::npos, "new login must log saved cookies");
    Require(text.find(L"source=browser browser=firefox count=12") != std::wstring::npos, "browser extraction must log completion");
    Require(text.find(L"private-test-value") == std::wstring::npos && text.find(L"SAPISID") == std::wstring::npos, "cookie contents must not reach logs");
    request.cookieSource = L"off";
    BuildDownloadArguments(request, &logger);
    Require(logger.ReadAll() == text, "disabled cookies must not log a successful load");
}

void TestManagedBrowserCookieArguments() {
    const AppPaths paths(MakeTempRoot(L"YoutubeDownloaderTests_BrowserCookies"));
    const auto cookieFile = ManagedBrowserCookiesPath(paths.ytDlpExePath(), L"edge");
    Require(cookieFile == paths.stuffDir() / L"cookies" / L"edge.cookies", "managed cookies belong in stuff/cookies");
    Require(ManagedBrowserCookiesPath(paths.ytDlpExePath(), L"../escape").empty(), "invalid browser must not become a path");
    fs::create_directories(cookieFile.parent_path());
    const std::string session = "# Netscape HTTP Cookie File\n.youtube.com\tTRUE\t/\tTRUE\t0\tSAPISID\tprivate-test-value\n";

    // A plaintext session from an older version is encrypted in place and the plaintext removed.
    const auto legacy = cookieFile.parent_path() / L"edge.txt";
    { std::ofstream out(legacy, std::ios::binary); out << session; }
    Require(HasManagedBrowserCookies(paths.ytDlpExePath(), L"edge"), "legacy session must stay usable");
    Require(!fs::exists(legacy), "legacy plaintext session must be removed");
    {
        std::ifstream in(cookieFile, std::ios::binary);
        const std::string stored((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        Require(stored.find("private-test-value") == std::string::npos, "session must be encrypted at rest");
    }
    Require(LoadManagedCookies(cookieFile) == session, "session must decrypt to the original text");

    YtDlpDownloadRequest request;
    request.ytDlpExePath = paths.ytDlpExePath();
    request.url = L"https://example.invalid/video";
    request.cookieSource = L"browser";
    request.cookiesBrowser = L"edge";
    fs::path runtimeCopy;
    {
        const ManagedCookieLease lease(request.cookieSource, request.cookiesBrowser, request.ytDlpExePath);
        runtimeCopy = lease.path();
        Require(!runtimeCopy.empty() && fs::exists(runtimeCopy), "a run must get a decrypted cookie file");
        const auto args = BuildDownloadArguments(request, nullptr, {}, lease.path());
        Require(std::ranges::find(args, L"--cookies-from-browser") == args.end(), "managed session must avoid browser database decryption");
        Require(std::ranges::find(args, runtimeCopy.wstring()) != args.end(), "download must use managed cookies");
        const auto preview = BuildMetadataArguments(request.url, L"browser", L"edge", {}, {}, nullptr, lease.path());
        Require(std::ranges::find(preview, runtimeCopy.wstring()) != preview.end(), "preview must also use managed cookies");
        // yt-dlp rewrites its cookie file on exit; the refresh must survive, encrypted.
        std::ofstream out(runtimeCopy, std::ios::binary | std::ios::trunc);
        out << session << ".youtube.com\tTRUE\t/\tTRUE\t0\tNEW\trefreshed\n";
    }
    Require(!fs::exists(runtimeCopy), "decrypted copy must be deleted after the run");
    Require(LoadManagedCookies(cookieFile).find("refreshed") != std::string::npos, "cookies refreshed by yt-dlp must be kept");
    const auto fallback = BuildDownloadArguments(request);
    Require(std::ranges::find(fallback, L"--cookies-from-browser") != fallback.end(), "without a session copy the browser is read directly");
    {
        const ManagedCookieLease off(L"off", L"edge", request.ytDlpExePath);
        Require(off.path().empty(), "cookies off must not decrypt the session");
    }
    request.cookieSource = L"off";
    const auto off = BuildDownloadArguments(request);
    Require(std::ranges::find(off, L"--cookies") == off.end(), "cookies off must ignore managed session");
    request.cookieSource = L"file";
    request.cookiesPath = paths.root() / L"manual.txt";
    const auto manual = BuildDownloadArguments(request);
    Require(std::ranges::find(manual, request.cookiesPath.wstring()) != manual.end(), "manual cookie file must remain usable");
}

void TestParseLogLine() {
    const LogLineParts info = ParseLogLine(L"[2026-11-29T21:53:55] [INFO] Application started", true);
    Require(info.time == L"21:53:55" && info.level == L"INFO", "log entry must split time and level");
    Require(info.message == L"Application started" && !info.error, "INFO entry must not be an error");

    const LogLineParts error = ParseLogLine(L"[2026-11-29T21:54:58] [ERROR] Preview failed", false);
    Require(error.error && error.message == L"Preview failed", "ERROR entry must be an error");

    const LogLineParts continuation = ParseLogLine(L"  yt-dlp: sign in to confirm", true);
    Require(continuation.time.empty() && continuation.level.empty(), "continuation line has no time or level");
    Require(continuation.error && continuation.message == L"  yt-dlp: sign in to confirm", "continuation keeps the entry's level");
    Require(!ParseLogLine(L"[not a log entry", false).error, "malformed line is a plain continuation");
    Require(ParseLogLine(L"[x]y [INFO] z", false).level.empty(), "brackets without a space are not an entry");
}

void TestLogMultiSelection() {
    const std::vector<std::wstring> lines = {L"zero", L"one", L"two", L"three", L"four"};
    LogSelection selected;
    SelectLogRow(selected, 1, 5, false, false);
    SelectLogRow(selected, 3, 5, true, false);
    Require(SelectedLogText(lines, selected) == L"one\r\nthree", "Ctrl click must add rows in log order");
    SelectLogRow(selected, 1, 5, true, false);
    Require(SelectedLogText(lines, selected) == L"three", "Ctrl click must toggle selected rows");
    SelectLogRow(selected, 4, 5, false, true);
    Require(SelectedLogText(lines, selected) == L"one\r\ntwo\r\nthree\r\nfour", "Shift click must select from the anchor");
    SelectLogRow(selected, 0, 5, false, true);
    Require(SelectedLogText(lines, selected) == L"zero\r\none", "Reverse Shift range must replace the previous range");
    SelectLogRow(selected, 1, 5, false, false, true);
    Require(selected.rows.size() == 2, "Context click must preserve selected rows");
    SelectLogRow(selected, 4, 5, false, false, true);
    Require(SelectedLogText(lines, selected) == L"four", "Context click outside selection must select clicked row");
    SelectLogRow(selected, 2, 5, true, true);
    Require(SelectedLogText(lines, selected) == L"two\r\nthree\r\nfour", "Ctrl Shift click must add a range");
    SelectLogRow(selected, 99, 5, false, false);
    Require(selected.rows.size() == 3, "Invalid clicks must not change selection");
}

void TestStableDownloadStatistics() {
    DownloadTaskSnapshot task;
    task.state = DownloadTaskState::Downloading;
    task.mediaKind = L"video";
    task.totalBytes = 1000000;
    task.totalBytesEstimated = true;
    task.speedBytesPerSecond = 10000;
    DownloadStatistics stats;
    UpdateDownloadStatistics(stats, task, 1000);
    Require(stats.totalBytes == 1000000 && stats.speedBytesPerSecond == 10000, "statistics must initialize");
    task.totalBytes = 2000000;
    task.speedBytesPerSecond = 100000;
    UpdateDownloadStatistics(stats, task, 1200);
    Require(stats.totalBytes == 1000000 && stats.speedBytesPerSecond == 10000, "statistics must not flicker between publication ticks");
    UpdateDownloadStatistics(stats, task, 2000);
    Require(stats.totalBytes > 1000000 && stats.totalBytes < 1300000, "estimated size must absorb sudden jumps gradually");
    Require(stats.speedBytesPerSecond > 10000 && stats.speedBytesPerSecond < 40000, "speed must smooth bursts");
    task.totalBytesEstimated = false;
    UpdateDownloadStatistics(stats, task, 2100);
    Require(stats.totalBytes == 2000000, "exact total must replace estimate immediately");
    task.mediaKind = L"audio";
    task.totalBytes = 20000;
    task.speedBytesPerSecond = 1000;
    UpdateDownloadStatistics(stats, task, 2200);
    Require(stats.totalBytes == 20000 && stats.speedBytesPerSecond == 1000, "audio must not inherit video estimates");
    task.state = DownloadTaskState::Completed;
    UpdateDownloadStatistics(stats, task, 2300);
    Require(stats.speedBytesPerSecond == 0 && stats.etaSeconds == 0, "completed tasks must clear speed and ETA");
}

void TestDownloadProgressAnimation() {
    DownloadProgressAnimation animation;
    DownloadTaskSnapshot task;
    task.state = DownloadTaskState::Downloading;
    task.mediaKind = L"video";
    task.percent = 40.0;
    Require(UpdateDownloadProgressAnimation(animation, task, 1000) == 0.0,
        "a new track should start at zero");
    const double firstFrame = UpdateDownloadProgressAnimation(animation, task, 1033);
    Require(firstFrame > 0.0 && firstFrame < 40.0, "progress must interpolate instead of jumping");
    const double secondFrame = UpdateDownloadProgressAnimation(animation, task, 1066);
    Require(secondFrame > firstFrame && secondFrame < 40.0,
        "animation must continue between backend updates");
    task.percent = 1.0;
    Require(UpdateDownloadProgressAnimation(animation, task, 1099) == secondFrame,
        "a revised estimate must not move the displayed bar backward");
    task.percent = 100.0;
    const double spike = UpdateDownloadProgressAnimation(animation, task, 1132);
    Require(spike > secondFrame && spike < 99.0, "an estimated 100 percent must not fill the bar");
    task.percent = 50.0;
    for (std::uint64_t tick = 1165; tick < 6000; tick += 33) {
        UpdateDownloadProgressAnimation(animation, task, tick);
    }
    Require(animation.percent > 49.0 && animation.percent <= 50.0,
        "animation must follow the revised target, not retain a transient 100 percent target");
    task.percent = 100.0;
    for (std::uint64_t tick = 6000; tick < 10000; tick += 33) {
        UpdateDownloadProgressAnimation(animation, task, tick);
    }
    Require(animation.percent <= 99.0, "a running download must not display completion");
    task.statusText = L"ytdlp.download_completed_part";
    Require(UpdateDownloadProgressAnimation(animation, task, 10000) == 100.0,
        "a finished track must immediately reach 100 percent before merging");
    task.statusText.clear();
    task.mediaKind = L"audio";
    task.percent = 20.0;
    Require(UpdateDownloadProgressAnimation(animation, task, 10000) == 0.0,
        "audio must start a separate animation");
    Require(UpdateDownloadProgressAnimation(animation, task, 10033) > 0.0,
        "audio progress should animate");
    task.state = DownloadTaskState::Canceled;
    UpdateDownloadProgressAnimation(animation, task, 10066);
    task.state = DownloadTaskState::Downloading;
    Require(UpdateDownloadProgressAnimation(animation, task, 10099) == 0.0,
        "a retry must reset animation even if the preparing state was not painted");
    task.state = DownloadTaskState::Completed;
    Require(UpdateDownloadProgressAnimation(animation, task, 10132) == 100.0,
        "completion must immediately display 100 percent");
}

void TestDownloadQueueProgressTracksCurrentSizeEstimateAndMedia() {
    const fs::path root = MakeTempRoot(L"YoutubeDownloaderTests_TrackProgress");
    const fs::path videoPath = root / L"video.mp4";
    DownloadQueue queue(1);
    std::vector<DownloadTaskSnapshot> updates;
    queue.SetExecutor([&](
        const DownloadTaskSnapshot& task,
        std::stop_token,
        const DownloadTaskCallbacks& callbacks
    ) {
        const auto report = [&](const std::wstring& payload) {
            callbacks.onProgressDetails(ParseYtDlpProgressLine(L"__YTDLP_PROGRESS__ " + payload));
            updates.push_back(queue.GetTask(task.id));
        };
        report(L"status=downloading downloaded=64 total=NA total_estimate=NA part=video");
        report(L"status=downloading downloaded=64 total=NA total_estimate=64 part=video");
        report(L"status=downloading downloaded=64 total=NA total_estimate=128 part=video");
        report(L"status=downloading downloaded=64 total=NA total_estimate=80 part=video");
        report(L"status=finished downloaded=80 total=80 part=video");
        {
            std::ofstream out(videoPath, std::ios::binary);
            out << std::string(80, 'v');
        }
        callbacks.onOutputLine(L"[download] Destination: " + videoPath.wstring());
        report(L"status=downloading downloaded=1 total=10 part=audio");
        report(L"status=downloading downloaded=2 total=10 part=audio");
        return DownloadTaskResult{true, L"", {}};
    });

    YtDlpDownloadRequest request;
    request.url = L"https://example.invalid/estimated-track-progress";
    request.outputDirectory = root;
    const int id = queue.Enqueue(request, L"Estimated track progress");
    queue.WaitForIdle();

    Require(updates.size() == 7, "all progress updates should be captured");
    Require(updates[0].percent == 0.0 && updates[0].totalBytes == 0,
        "unknown total must not manufacture 100 percent");
    Require(updates[2].percent == 50.0 && updates[2].totalBytes == 128,
        "a corrected larger estimate must release a premature 100 percent");
    Require(updates[3].percent == 80.0 && updates[3].totalBytes == 80,
        "a corrected smaller estimate must update the displayed total and percent");
    Require(updates[4].percent == 100.0, "finished video should reach 100 percent");
    Require(updates[5].percent == 10.0 && updates[5].downloadedBytes == 1,
        "audio progress must exclude the completed video file");
    Require(updates[6].percent == 20.0 && updates[6].totalBytes == 10,
        "later audio updates must still exclude the completed video file");
    Require(queue.GetTask(id).percent == 100.0, "completed task should reach 100 percent");
}

void TestDownloadQueueProgressPercentDoesNotMoveBackwardWithinTrack() {
    DownloadQueue queue(1);
    queue.SetExecutor([](
        const DownloadTaskSnapshot& task,
        std::stop_token,
        const DownloadTaskCallbacks& callbacks
    ) {
        UNREFERENCED_PARAMETER(task);
        YtDlpProgress first;
        first.recognized = true;
        first.stage = L"ytdlp.downloading_video";
        first.mediaKind = L"video";
        first.percent = 50.0;
        first.downloadedBytes = 500;
        first.totalBytes = 1000;
        callbacks.onProgressDetails(first);

        YtDlpProgress second = first;
        second.percent = 30.0;
        second.downloadedBytes = 300;
        callbacks.onProgressDetails(second);
        return DownloadTaskResult{true, L"", {}};
    });

    YtDlpDownloadRequest request;
    request.url = L"https://example.invalid/percent-monotonic";
    request.outputDirectory = fs::temp_directory_path();

    const int id = queue.Enqueue(request, L"Percent Monotonic");
    queue.WaitForIdle();
    const DownloadTaskSnapshot task = queue.GetTask(id);
    Require(task.percent == 100.0, "completed task should end at 100 percent");
    Require(task.downloadedBytes == 500, "downloaded bytes should stay monotonic within the same track");
}

void TestDownloadQueueIgnoresStaleVideoProgressAfterAudioStarts() {
    DownloadQueue queue(1);
    queue.SetExecutor([](
        const DownloadTaskSnapshot& task,
        std::stop_token,
        const DownloadTaskCallbacks& callbacks
    ) {
        UNREFERENCED_PARAMETER(task);
        YtDlpProgress video;
        video.recognized = true;
        video.stage = L"ytdlp.downloading_video";
        video.mediaKind = L"video";
        video.percent = 100.0;
        video.downloadedBytes = 1000;
        video.totalBytes = 1000;
        callbacks.onProgressDetails(video);

        YtDlpProgress audio;
        audio.recognized = true;
        audio.stage = L"ytdlp.downloading_audio";
        audio.mediaKind = L"audio";
        audio.percent = 25.0;
        audio.downloadedBytes = 250;
        audio.totalBytes = 1000;
        callbacks.onProgressDetails(audio);

        YtDlpProgress staleVideo = video;
        staleVideo.percent = 90.0;
        staleVideo.downloadedBytes = 900;
        callbacks.onProgressDetails(staleVideo);
        return DownloadTaskResult{false, L"planned stop", {}};
    });

    YtDlpDownloadRequest request;
    request.url = L"https://example.invalid/stale-video";
    request.outputDirectory = fs::temp_directory_path();

    const int id = queue.Enqueue(request, L"Stale Video");
    queue.WaitForIdle();
    const DownloadTaskSnapshot task = queue.GetTask(id);
    Require(task.state == DownloadTaskState::Failed, "fixture task should fail after progress assertions");
    Require(task.mediaKind == L"audio", "stale video progress should not replace active audio track");
    Require(task.statusText == L"app.error", "failed task should keep final failed status");
}

void TestDownloadQueueMergeProgress() {
    const auto merger = ParseYtDlpProgressLine(L"__YTDLP_POSTPROCESS__ status=started postprocessor=Merger duration=120");
    Require(merger.recognized && merger.merging && merger.percent == 0.0 && merger.durationSeconds == 120,
        "merge start must be recognized separately from downloading");
    Require(!ParseYtDlpProgressLine(L"__YTDLP_POSTPROCESS__ status=started postprocessor=MoveFiles duration=120").recognized,
        "moving a file is not merging");
    Require(ParseYtDlpProgressLine(L"__YTDLP_POSTPROCESS__ status=started postprocessor=Merger duration=NA").percent < 0,
        "unknown merge duration must use indeterminate progress");
    Require(ParseFfmpegMergeProgressLine(L"out_time_us=60000000", 120).percent == 50.0, "merge progress must use media time");
    Require(!ParseFfmpegMergeProgressLine(L"out_time_us=N/A", 120).recognized, "invalid ffmpeg timestamp must be ignored");
    Require(ParseFfmpegMergeProgressLine(L"out_time_us=121000000", 120).percent < 100, "container finalization must not report completion early");

    for (const auto& outcome : {L"success", L"failure", L"cancel"}) {
        const auto root = MakeTempRoot(L"YoutubeDownloaderTests_MergeProgress");
        DownloadQueue queue(1);
        YtDlpDownloadRequest request;
        request.ytDlpExePath = CurrentTestExecutablePath();
        request.outputDirectory = root;
        request.url = std::wstring(L"https://example.invalid/merge-") + outcome;
        request.ffmpegAvailable = true;
        const int id = queue.Enqueue(request, L"Merge fixture");
        Require(WaitUntil([&] { const auto t = queue.GetTask(id); return t.state == DownloadTaskState::Merging && t.percent == 50.0; }, std::chrono::milliseconds(5000)),
            "default executor must publish live ffmpeg progress after finished audio");
        auto task = queue.GetTask(id);
        Require(task.speedBytesPerSecond == 0 && task.etaSeconds == 0, "merging must clear download speed and ETA");
        DownloadProgressAnimation animation;
        auto audio = task;
        audio.state = DownloadTaskState::Downloading;
        audio.statusText = L"ytdlp.download_completed_part";
        audio.percent = 100;
        Require(UpdateDownloadProgressAnimation(animation, audio, 1000) == 100, "finished audio must fill the bar");
        Require(UpdateDownloadProgressAnimation(animation, task, 1033) == 0, "merging must reset the audio bar");
        Require(UpdateDownloadProgressAnimation(animation, task, 1066) > 0, "merging must animate its own progress");
        const AppPaths paths(root);
        DownloadQueueStore::Save(paths, {task});
        Require(DownloadQueueStore::Load(paths).front().state == DownloadTaskState::Merging, "merge state must persist");
        Require(queue.ExportSnapshotsForShutdown().front().state == DownloadTaskState::Canceled, "interrupted merging must be resumable");
        if (std::wstring_view(outcome) == L"cancel") { queue.Cancel(id); }
        queue.WaitForIdle();
        task = queue.GetTask(id);
        const auto expected = std::wstring_view(outcome) == L"success" ? DownloadTaskState::Completed :
            std::wstring_view(outcome) == L"cancel" ? DownloadTaskState::Canceled : DownloadTaskState::Failed;
        Require(task.state == expected, "merge outcome must preserve success, failure and cancellation");
        if (expected == DownloadTaskState::Completed) { Require(task.percent == 100, "successful merge must finish at 100 percent"); }
        std::ifstream recorded(root / L"progress-path.txt");
        std::string file;
        std::getline(recorded, file);
        Require(!file.empty() && !fs::exists(Utf8ToWide(file)), "merge progress file must be removed on every exit path");
    }
}

void TestDownloadQueueIgnoresUnclassifiedFinishedProgressAfterAudioStarts() {
    DownloadQueue queue(1);
    queue.SetExecutor([](
        const DownloadTaskSnapshot& task,
        std::stop_token,
        const DownloadTaskCallbacks& callbacks
    ) {
        UNREFERENCED_PARAMETER(task);
        YtDlpProgress video;
        video.recognized = true;
        video.stage = L"ytdlp.download_completed_part";
        video.mediaKind = L"video";
        video.percent = 100.0;
        video.downloadedBytes = 1000;
        video.totalBytes = 1000;
        callbacks.onProgressDetails(video);

        YtDlpProgress audio;
        audio.recognized = true;
        audio.stage = L"ytdlp.downloading_audio";
        audio.mediaKind = L"audio";
        audio.percent = 25.0;
        audio.downloadedBytes = 250;
        audio.totalBytes = 1000;
        callbacks.onProgressDetails(audio);

        YtDlpProgress staleFinished;
        staleFinished.recognized = true;
        staleFinished.rawStatus = L"finished";
        staleFinished.stage = L"ytdlp.download_completed_part";
        staleFinished.percent = 100.0;
        staleFinished.downloadedBytes = 1000;
        staleFinished.totalBytes = 1000;
        callbacks.onProgressDetails(staleFinished);
        return DownloadTaskResult{false, L"planned stop", {}};
    });

    YtDlpDownloadRequest request;
    request.url = L"https://example.invalid/stale-finished";
    request.outputDirectory = fs::temp_directory_path();

    const int id = queue.Enqueue(request, L"Stale Finished");
    queue.WaitForIdle();
    const DownloadTaskSnapshot task = queue.GetTask(id);
    Require(task.state == DownloadTaskState::Failed, "fixture task should fail after stale finished progress");
    Require(task.mediaKind == L"audio", "unclassified finished progress should not replace active audio track");
    Require(task.percent == 25.0, "unclassified finished progress should not restore video percent during audio");
}

void TestDownloadQueueClearFinishedDeletesInvalidPartFilesOnly() {
    const fs::path root = MakeTempRoot(L"YoutubeDownloaderTests_ClearFinishedInvalid");
    const fs::path completedOutput = root / L"completed.mp4";
    const fs::path canceledPart = root / L"Canceled Title [clearInvalid1].f137.mp4.part";
    {
        std::ofstream out(completedOutput);
        out << "complete video";
    }

    DownloadQueue queue(1);
    queue.SetExecutor([&](
        const DownloadTaskSnapshot& task,
        std::stop_token stopToken,
        const DownloadTaskCallbacks& callbacks
    ) {
        if (task.request.url.find(L"clearInvalid1") != std::wstring::npos) {
            {
                std::ofstream out(canceledPart);
                out << "partial video";
            }
            for (int i = 0; i < 50; ++i) {
                if (stopToken.stop_requested()) {
                    return DownloadTaskResult{false, L"canceled", {}};
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
            return DownloadTaskResult{true, L"", {}};
        }
        callbacks.onOutputLine(L"[download] Destination: " + completedOutput.wstring());
        return DownloadTaskResult{true, L"", {}};
    });

    YtDlpDownloadRequest completedRequest;
    completedRequest.url = L"https://example.invalid/completed";
    completedRequest.outputDirectory = root;
    const int completed = queue.Enqueue(completedRequest, L"Completed");
    queue.WaitForIdle();
    Require(queue.GetTask(completed).state == DownloadTaskState::Completed, "completed fixture task should complete");

    YtDlpDownloadRequest canceledRequest = completedRequest;
    canceledRequest.url = L"https://www.youtube.com/watch?v=clearInvalid1";
    const int canceled = queue.Enqueue(canceledRequest, L"Canceled Title");
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    Require(queue.Cancel(canceled), "clear-finished canceled task should accept cancel");
    queue.WaitForIdle();
    Require(fs::is_regular_file(completedOutput), "completed output should exist before clear finished");
    Require(fs::is_regular_file(canceledPart), "canceled partial should exist before clear finished");

    Require(queue.ClearFinished() == 2, "clear finished should remove completed and invalid tasks");
    Require(fs::is_regular_file(completedOutput), "clear finished should keep completed output");
    Require(!fs::exists(canceledPart), "clear finished should delete canceled partial output");
    Require(queue.Snapshot().empty(), "clear finished should remove task rows");
}

void TestDownloadQueueImportsRestoredTasksWithoutStartingThem() {
    std::atomic<bool> executorRan = false;
    DownloadQueue queue(1);
    queue.SetExecutor([&](
        const DownloadTaskSnapshot&,
        std::stop_token,
        const DownloadTaskCallbacks&
    ) {
        executorRan = true;
        return DownloadTaskResult{true, L"", {}};
    });

    DownloadTaskSnapshot restored;
    restored.id = 10;
    restored.request.url = L"https://example.invalid/restored";
    restored.title = L"Restored";
    restored.state = DownloadTaskState::Queued;
    restored.statusText = L"download_queue.queued";

    queue.ImportSnapshots({restored});
    std::this_thread::sleep_for(std::chrono::milliseconds(80));

    const std::vector<DownloadTaskSnapshot> tasks = queue.Snapshot();
    Require(tasks.size() == 1, "import should restore one task");
    Require(tasks.front().id == 10, "restored task id mismatch");
    Require(tasks.front().state == DownloadTaskState::Canceled, "restored queued task should be stopped");
    Require(tasks.front().statusText == L"download_queue.stopped", "restored queued task status mismatch");
    Require(!executorRan.load(), "restored tasks should not start automatically");
}

void TestDownloadQueueExportForShutdownStopsActiveTasks() {
    std::atomic<bool> started = false;
    DownloadQueue queue(1);
    queue.SetExecutor([&](
        const DownloadTaskSnapshot&,
        std::stop_token stopToken,
        const DownloadTaskCallbacks&
    ) {
        started = true;
        while (!stopToken.stop_requested()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        return DownloadTaskResult{false, L"stopped", {}};
    });

    YtDlpDownloadRequest request;
    request.url = L"https://example.invalid/active";
    const int id = queue.Enqueue(request, L"Active");
    while (!started.load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    const std::vector<DownloadTaskSnapshot> shutdown = queue.ExportSnapshotsForShutdown();

    Require(shutdown.size() == 1, "shutdown export should include active task");
    Require(shutdown.front().id == id, "shutdown export id mismatch");
    Require(shutdown.front().state == DownloadTaskState::Canceled, "active task should persist as canceled on shutdown");
    Require(shutdown.front().statusText == L"download_queue.stopped", "active task shutdown status mismatch");
}

void TestDownloadQueueExportSkipsCompletedTasks() {
    DownloadQueue queue(1);
    queue.SetExecutor([](
        const DownloadTaskSnapshot&,
        std::stop_token,
        const DownloadTaskCallbacks&
    ) {
        return DownloadTaskResult{true, L"", {}};
    });

    YtDlpDownloadRequest request;
    request.url = L"https://example.invalid/completed-export";
    const int id = queue.Enqueue(request, L"Completed Export");
    queue.WaitForIdle();

    Require(queue.GetTask(id).state == DownloadTaskState::Completed, "completed export fixture should complete");
    Require(queue.Snapshot().size() == 1, "completed task should remain visible in the current UI snapshot");
    Require(queue.ExportSnapshots().empty(), "completed task should not be persisted during normal export");
    Require(queue.ExportSnapshotsForShutdown().empty(), "completed task should not be persisted during shutdown export");
}

void TestDownloadQueueDeletedTaskIsNotExported() {
    DownloadQueue queue(1);
    queue.SetExecutor([](
        const DownloadTaskSnapshot&,
        std::stop_token,
        const DownloadTaskCallbacks&
    ) {
        return DownloadTaskResult{false, L"not started", {}};
    });

    YtDlpDownloadRequest request;
    request.url = L"https://example.invalid/delete-export";
    const int id = queue.Enqueue(request, L"Delete Export");
    Require(queue.Cancel(id), "queued task should cancel before delete");
    Require(queue.DeleteFiles(id), "canceled task should delete");

    Require(queue.ExportSnapshots().empty(), "deleted task should not be exported");
    Require(queue.ExportSnapshotsForShutdown().empty(), "deleted task should not be exported for shutdown");
}

void TestSettingsScrollBounds() {
    Require(ClampSettingsScrollOffset(-20, 700, 500) == 0, "settings scroll should clamp below zero");
    Require(ClampSettingsScrollOffset(250, 700, 500) == 200, "settings scroll should clamp to content end");
    Require(ClampSettingsScrollOffset(80, 400, 500) == 0, "fitting settings content should not scroll");
    Require(
        SettingsScrollOffsetAfterWheel(100, 700, 500, WHEEL_DELTA) == 56,
        "wheel up should move settings by one 44px step"
    );
    Require(
        SettingsScrollOffsetAfterWheel(180, 700, 500, -WHEEL_DELTA) == 200,
        "wheel down should stop at settings content end"
    );
}

void TestMainInputEditGeometry() {
    const RECT edit = CenteredMainInputEditRect({10, 20, 310, 56});
    Require(edit.left == 22, "main input edit should have a 12px left inset");
    Require(edit.top == 26, "main input edit should center 24px inside a 36px frame");
    Require(edit.right == 298, "main input edit should have a 12px right inset");
    Require(edit.bottom == 50, "main input edit should be 24px tall");
}

void TestOwnWindowVisibleStyleIgnoresHiddenParent() {
    HWND parent = CreateWindowExW(
        0,
        L"STATIC",
        L"",
        WS_OVERLAPPED,
        0,
        0,
        100,
        100,
        nullptr,
        nullptr,
        GetModuleHandleW(nullptr),
        nullptr
    );
    Require(parent != nullptr, "hidden parent window fixture should be created");

    HWND child = CreateWindowExW(
        0,
        L"STATIC",
        L"",
        WS_CHILD | WS_VISIBLE,
        0,
        0,
        20,
        20,
        parent,
        nullptr,
        GetModuleHandleW(nullptr),
        nullptr
    );
    Require(child != nullptr, "visible child window fixture should be created");
    Require(IsWindowVisible(child) == FALSE, "hidden parent should make effective child visibility false");
    Require(HasOwnWindowVisibleStyle(child), "child should retain its own WS_VISIBLE style under a hidden parent");

    DestroyWindow(parent);
}

void TestConfigYoutubeAudioModeRoundTripAndNormalization() {
    const fs::path root = MakeTempRoot(L"YoutubeDownloaderTests_YoutubeAudioConfig");
    const AppPaths paths(root);
    AppConfig config = ConfigStore::Load(paths);
    Require(config.youtubeAudioMode == YoutubeAudioMode::Original, "default youtube audio mode must be Original");

    for (YoutubeAudioMode mode : {YoutubeAudioMode::Original, YoutubeAudioMode::Dub, YoutubeAudioMode::Ask}) {
        config.youtubeAudioMode = mode;
        ConfigStore::Save(paths, config);
        const AppConfig loaded = ConfigStore::Load(paths);
        Require(loaded.youtubeAudioMode == mode, "youtube_audio_mode round-trip mismatch");
    }

    {
        std::ofstream out(paths.configPath(), std::ios::binary | std::ios::trunc);
        out << R"json({"youtube_audio_mode":"something_unknown"})json";
    }
    Require(
        ConfigStore::Load(paths).youtubeAudioMode == YoutubeAudioMode::Original,
        "unknown youtube_audio_mode should normalize to Original"
    );
}

void TestAudioTrackParsingFromPreviewFormats() {
    const std::string json = R"json({
        "id": "abc12345678",
        "title": "Multi-track Video",
        "formats": [
            {"format_id": "137", "vcodec": "avc1", "acodec": "none", "language": "en-US", "format_note": "1080p"},
            {"format_id": "233-0", "vcodec": "none", "acodec": "mp4a", "language": "ru", "format_note": "Русский - dubbed"},
            {"format_id": "140-0", "vcodec": "none", "acodec": "mp4a", "language": "ru", "language_preference": -1, "format_note": "Russian, medium"},
            {"format_id": "251-0", "vcodec": "none", "acodec": "opus", "language": "ru", "language_preference": -1, "format_note": "Russian, medium"},
            {"format_id": "233-1", "vcodec": "none", "acodec": "mp4a", "language": "es", "format_note": "Español - dubbed-auto"},
            {"format_id": "140-1", "vcodec": "none", "acodec": "mp4a", "language": "es", "language_preference": -1, "format_note": "Spanish, medium"},
            {"format_id": "233-2", "vcodec": "none", "acodec": "mp4a", "language": "en-desc", "language_preference": -10, "format_note": "English - descriptive"},
            {"format_id": "233-3", "vcodec": "none", "acodec": "mp4a", "language": "en-US", "language_preference": 10, "format_note": "American English - original (original)"},
            {"format_id": "140-drc", "vcodec": "none", "acodec": "mp4a", "language": "en-US", "language_preference": 10, "format_note": "English (US) original (default), medium, DRC"},
            {"format_id": "251-drc", "vcodec": "none", "acodec": "opus", "language": "en-US", "language_preference": 10, "format_note": "English (US) original (default), medium, DRC"},
            {"format_id": "140-3", "vcodec": "none", "acodec": "mp4a", "language": "en-US", "language_preference": 10, "format_note": "English (US) original (default), medium"}
        ]
    })json";

    const VideoPreview preview = ParseVideoPreviewJson(json);
    Require(preview.audioTracks.size() == 4, "expected 4 distinct collapsed audio tracks");
    auto hasTrack = [&](const std::wstring& lang, AudioTrackKind kind) {
        return std::ranges::find(preview.audioTracks, AudioTrackInfo{lang, kind}) != preview.audioTracks.end();
    };
    Require(hasTrack(L"en-US", AudioTrackKind::Original), "en-US original track missing");
    Require(hasTrack(L"ru", AudioTrackKind::Dubbed), "ru dubbed track missing or duplicated with DASH other");
    Require(hasTrack(L"es", AudioTrackKind::AutoDubbed), "es auto-dubbed track missing");
    Require(hasTrack(L"en-desc", AudioTrackKind::Descriptive), "en-desc descriptive track missing");

    // Fallback when no format_note mentions "original": highest language_preference becomes Original.
    const std::string fallbackJson = R"json({
        "id": "def12345678",
        "title": "Preference Fallback",
        "formats": [
            {"format_id": "140-0", "vcodec": "none", "acodec": "mp4a", "language": "fr", "language_preference": -1, "format_note": "French, medium"},
            {"format_id": "140-1", "vcodec": "none", "acodec": "mp4a", "language": "de", "language_preference": 10, "format_note": "German, medium"},
            {"format_id": "140-2", "vcodec": "none", "acodec": "mp4a", "language": "de-desc", "language_preference": -10, "format_note": "German descriptive"}
        ]
    })json";
    const VideoPreview fallback = ParseVideoPreviewJson(fallbackJson);
    Require(fallback.audioTracks.size() == 3, "fallback should parse 3 tracks");
    Require(
        std::ranges::find(fallback.audioTracks, AudioTrackInfo{L"de", AudioTrackKind::Original}) != fallback.audioTracks.end(),
        "highest language_preference track should become Original"
    );
}

void TestAudioTrackSelectionAndPlaylistAggregation() {
    VideoPreview video;
    video.audioTracks = {
        {L"es", AudioTrackKind::AutoDubbed},
        {L"ru", AudioTrackKind::AutoDubbed},
        {L"ru", AudioTrackKind::Dubbed},
        {L"en-desc", AudioTrackKind::Descriptive},
        {L"en-US", AudioTrackKind::Original}
    };

    // Automatic Dub mode: prefers Dubbed over AutoDubbed, ignores descriptive, matches en vs en-US.
    const auto ruDub = ResolveAutomaticDubAudioTracks(video, L"ru");
    Require(ruDub.size() == 1, "automatic dub should pick one Russian track");
    Require(ruDub[0].language == L"ru" && ruDub[0].kind == AudioTrackKind::Dubbed, "automatic dub should prefer Dubbed over AutoDubbed");
    Require(ruDub[0].disambiguateKind, "same-language Dubbed and AutoDubbed should set disambiguateKind");

    const auto enDub = ResolveAutomaticDubAudioTracks(video, L"en");
    Require(enDub.empty(), "when original is en-US and only descriptive is en-desc, dub mode must return empty (original)");

    const auto deDub = ResolveAutomaticDubAudioTracks(video, L"de");
    Require(deDub.empty(), "when target dub is absent, dub mode must return empty (original)");

    VideoPreview singleTrackVideo;
    singleTrackVideo.audioTracks = {{L"en", AudioTrackKind::Original}};
    Require(ResolveAutomaticDubAudioTracks(singleTrackVideo, L"ru").empty(), "single-track video must return empty in dub mode");

    // Sorting and pre-selection for single video picker.
    const auto sorted = SortAudioTracksForDisplay(video.audioTracks, L"ru");
    Require(sorted.size() == 5, "sorted track count mismatch");
    Require(sorted[0].kind == AudioTrackKind::Original, "original must be first");
    Require(sorted[1].language == L"ru" && sorted[1].kind == AudioTrackKind::Dubbed, "myLanguage Dubbed must follow original");

    const auto defaultSel = DefaultSingleVideoTrackSelection(sorted, L"ru", false);
    Require(defaultSel[0] && defaultSel[1] && !defaultSel[2] && !defaultSel[3] && !defaultSel[4],
        "default selection should pre-check original and preferred myLanguage dub only");

    const auto audioOnlySel = DefaultSingleVideoTrackSelection(sorted, L"ru", true);
    Require(audioOnlySel[0] && !audioOnlySel[1], "audio-only mode should pre-select only one track");

    // Selecting only Original yields empty list so yt-dlp command stays identical.
    std::vector<bool> onlyOriginal(sorted.size(), false);
    onlyOriginal[0] = true;
    Require(BuildSingleVideoAudioTrackChoices(sorted, onlyOriginal).empty(),
        "selecting only original must produce empty audioTracks");

    const auto twoChoices = BuildSingleVideoAudioTrackChoices(sorted, defaultSel);
    Require(twoChoices.size() == 2, "selecting original + Russian should produce 2 choices");
    Require(twoChoices[0].language == L"en-US" && twoChoices[1].language == L"ru", "choice order should keep original first");

    // Playlist aggregation.
    VideoPreview plEntry1;
    plEntry1.audioTracks = {{L"en-US", AudioTrackKind::Original}, {L"ru", AudioTrackKind::Dubbed}, {L"es", AudioTrackKind::AutoDubbed}};
    VideoPreview plEntry2;
    plEntry2.audioTracks = {{L"ja", AudioTrackKind::Original}, {L"ru", AudioTrackKind::Dubbed}};
    VideoPreview plEntry3;
    plEntry3.audioTracks = {{L"en", AudioTrackKind::Original}}; // single track

    const std::vector<VideoPreview> singleOnlyPlaylist = {plEntry3};
    Require(BuildPlaylistAudioTrackOptions(singleOnlyPlaylist, L"ru").empty(),
        "playlist with no multi-track videos must not show picker");

    const std::vector<VideoPreview> playlist = {plEntry1, plEntry2, plEntry3};
    const auto plOptions = BuildPlaylistAudioTrackOptions(playlist, L"ru");
    Require(plOptions.size() == 3, "playlist should aggregate Original + ru dubbed + es auto-dubbed");
    Require(plOptions[0].isOriginal, "first playlist option must be Original");
    Require(plOptions[1].primaryLanguage == L"ru" && plOptions[1].videoCount == 2 && plOptions[1].totalVideos == 3,
        "ru dub should appear in 2 of 3 videos");
    Require(plOptions[2].primaryLanguage == L"es" && plOptions[2].videoCount == 1 && plOptions[2].totalVideos == 3,
        "es auto-dub should appear in 1 of 3 videos");

    const auto plDefault = DefaultPlaylistTrackSelection(plOptions, L"ru");
    Require(plDefault[0] && plDefault[1] && !plDefault[2], "playlist default should check Original + myLanguage dub");

    // Resolve each entry: entry 1 & 2 get Original + ru, entry 3 gets empty.
    const auto res1 = ResolvePlaylistEntryAudioTracks(plEntry1, plOptions, plDefault);
    Require(res1.size() == 2 && res1[0].language == L"en-US" && res1[1].language == L"ru", "entry 1 tracks mismatch");
    const auto res2 = ResolvePlaylistEntryAudioTracks(plEntry2, plOptions, plDefault);
    Require(res2.size() == 2 && res2[0].language == L"ja" && res2[1].language == L"ru", "entry 2 tracks mismatch");
    const auto res3 = ResolvePlaylistEntryAudioTracks(plEntry3, plOptions, plDefault);
    Require(res3.empty(), "single-track playlist entry should fall back to empty (original)");

    // If user checks ONLY Spanish auto-dub, entry 2 has no Spanish so it must fall back to original (empty).
    const std::vector<bool> onlySpanish = {false, false, true};
    const auto res1Es = ResolvePlaylistEntryAudioTracks(plEntry1, plOptions, onlySpanish);
    Require(res1Es.size() == 1 && res1Es[0].language == L"es", "entry 1 should get only Spanish");
    const auto res2Es = ResolvePlaylistEntryAudioTracks(plEntry2, plOptions, onlySpanish);
    Require(res2Es.empty(), "entry 2 without Spanish must fall back to original (empty)");
}

void TestYtDlpDownloadArgumentsWithAudioTracks() {
    YtDlpDownloadRequest base;
    base.url = L"https://www.youtube.com/watch?v=test";
    base.outputDirectory = L"C:\\Downloads";
    base.ffmpegAvailable = true;
    base.quality = L"1080p";
    base.container = L"mp4";

    const auto unchanged = BuildDownloadArguments(base);
    Require(!ContainsArg(unchanged, L"--audio-multistreams"), "empty audioTracks must not add --audio-multistreams");
    Require(!ContainsArg(unchanged, L"--postprocessor-args"), "empty audioTracks without mergeProgressFile must not add --postprocessor-args");

    YtDlpDownloadRequest multi = base;
    multi.audioTracks = {
        {L"en-US", AudioTrackKind::Original, L"English (оригинал)", false},
        {L"ru", AudioTrackKind::Dubbed, L"Русский (дубляж)", false}
    };
    const fs::path progressFile = L"C:/Temp/merge.progress";
    const auto multiArgs = BuildDownloadArguments(multi, nullptr, progressFile);
    Require(ContainsArg(multiArgs, L"--audio-multistreams"), "2 audio tracks must add --audio-multistreams");
    const std::wstring format = multiArgs.at(ArgIndex(multiArgs, L"--format") + 1);
    Require(
        format == L"bestvideo[height<=1080][ext=mp4]+(bestaudio[language=en-US][ext=m4a]/bestaudio[language=en-US])+(bestaudio[language=ru][ext=m4a]/bestaudio[language=ru])/best",
        "multi-track mp4 format string mismatch"
    );
    Require(ContainsArg(multiArgs, L"--postprocessor-args"), "multi-track download must include --postprocessor-args");
    const std::wstring pp = multiArgs.at(ArgIndex(multiArgs, L"--postprocessor-args") + 1);
    Require(pp.starts_with(L"Merger+ffmpeg_o:-progress \"C:/Temp/merge.progress\" -stats_period 0.2 "),
        "Merger+ffmpeg_o must keep progress args before track metadata");
    Require(pp.find(L"-metadata:s:a:0 language=eng") != std::wstring::npos, "track 0 language metadata missing");
    Require(pp.find(L"-metadata:s:a:0 \"title=English (оригинал)\"") != std::wstring::npos, "track 0 title metadata missing");
    Require(pp.find(L"-disposition:a:0 default") != std::wstring::npos, "track 0 default disposition missing");
    Require(pp.find(L"-metadata:s:a:1 language=rus") != std::wstring::npos, "track 1 language metadata missing");
    Require(pp.find(L"-metadata:s:a:1 \"title=Русский (дубляж)\"") != std::wstring::npos, "track 1 title metadata missing");
    Require(pp.find(L"-disposition:a:1 0") != std::wstring::npos, "track 1 non-default disposition missing");

    // Without mergeProgressFile, metadata is still emitted in a single Merger+ffmpeg_o string.
    const auto multiNoProgress = BuildDownloadArguments(multi);
    Require(ContainsArg(multiNoProgress, L"--postprocessor-args"), "metadata must be emitted even without mergeProgressFile");
    const std::wstring ppNoProg = multiNoProgress.at(ArgIndex(multiNoProgress, L"--postprocessor-args") + 1);
    Require(ppNoProg.starts_with(L"Merger+ffmpeg_o:-metadata:s:a:0 language=eng"), "Merger+ffmpeg_o without progress mismatch");

    // Audio-only mode: single selector, no --audio-multistreams, no merger metadata.
    YtDlpDownloadRequest audioOnly = base;
    audioOnly.quality = L"audio";
    audioOnly.audioTracks = {{L"ru", AudioTrackKind::Dubbed, L"Русский (дубляж)", false}};
    const auto audioArgs = BuildDownloadArguments(audioOnly);
    Require(!ContainsArg(audioArgs, L"--audio-multistreams"), "audio-only must not pass --audio-multistreams");
    Require(audioArgs.at(ArgIndex(audioArgs, L"--format") + 1) == L"bestaudio[language=ru]/bestaudio/best",
        "audio-only dub format string mismatch");

    // Without FFmpeg: falls back to unchanged format string and no multistreams.
    YtDlpDownloadRequest noFfmpeg = multi;
    noFfmpeg.ffmpegAvailable = false;
    const auto noFfmpegArgs = BuildDownloadArguments(noFfmpeg);
    Require(!ContainsArg(noFfmpegArgs, L"--audio-multistreams"), "no-FFmpeg download must not pass --audio-multistreams");
    Require(noFfmpegArgs.at(ArgIndex(noFfmpegArgs, L"--format") + 1) == L"best[height<=1080]/best",
        "no-FFmpeg format string must remain unchanged");

    // If FFmpeg was removed after a task was queued, RevalidateRequestFfmpeg disables multi-track merge.
    YtDlpDownloadRequest deletedFfmpeg = multi;
    deletedFfmpeg.ffmpegExePath = MakeTempRoot(L"YoutubeDownloaderTests_MissingFfmpeg") / L"ffmpeg.exe";
    const YtDlpDownloadRequest revalidated = RevalidateRequestFfmpeg(deletedFfmpeg);
    Require(!revalidated.ffmpegAvailable, "deleted ffmpeg.exe must mark ffmpegAvailable false");
    Require(revalidated.audioTracks.empty(), "deleted ffmpeg.exe must clear custom audioTracks");
    const auto revalidatedArgs = BuildDownloadArguments(revalidated);
    Require(!ContainsArg(revalidatedArgs, L"--audio-multistreams"), "revalidated missing-FFmpeg request must not pass --audio-multistreams");
    Require(revalidatedArgs.at(ArgIndex(revalidatedArgs, L"--format") + 1) == L"best[height<=1080]/best",
        "revalidated missing-FFmpeg request must fall back to single-stream format");
}

void TestDownloadQueueStoreAudioTracksRoundTripAndLegacy() {
    const fs::path root = MakeTempRoot(L"YoutubeDownloaderTests_QueueAudioTracks");
    const AppPaths paths(root);

    DownloadTaskSnapshot task;
    task.id = 7;
    task.request.url = L"https://www.youtube.com/watch?v=multi123456";
    task.request.outputDirectory = root / L"Downloads";
    task.request.ffmpegAvailable = true;
    task.request.audioTracks = {
        {L"en-US", AudioTrackKind::Original, L"English (оригинал)", false},
        {L"ru", AudioTrackKind::AutoDubbed, L"Русский (автодубляж)", true}
    };
    task.title = L"Multi-track task";
    task.state = DownloadTaskState::Canceled;

    DownloadQueueStore::Save(paths, {task});
    const auto loaded = DownloadQueueStore::Load(paths);
    Require(loaded.size() == 1, "expected 1 saved task");
    Require(loaded[0].request.audioTracks == task.request.audioTracks, "audio_tracks round-trip mismatch");

    // Legacy queue entry without audio_tracks key loads with empty vector.
    {
        std::ofstream out(paths.downloadQueuePath(), std::ios::binary | std::ios::trunc);
        out << R"json({"version":1,"tasks":[{"id":1,"url":"https://youtu.be/legacy12345","state":"Canceled"}]})json";
    }
    const auto legacy = DownloadQueueStore::Load(paths);
    Require(legacy.size() == 1 && legacy[0].request.audioTracks.empty(),
        "legacy queue entry without audio_tracks should load with empty audioTracks");
}

void TestVoiceOverAndSubtitleMultiTrackFfmpegArguments() {
    const std::wstring sampleFfmpegInfo =
        L"Input #0, mov,mp4,m4a,3gp,3g2,mj2, from 'video.mp4':\n"
        L"  Stream #0:0[0x1](und): Video: h264, 1920x1080\n"
        L"  Stream #0:1[0x2](eng): Audio: aac, 48000 Hz, stereo\n"
        L"    Metadata:\n"
        L"      handler_name    : English (оригинал)\n"
        L"  Stream #0:2[0x3](rus): Audio: aac, 48000 Hz, stereo\n"
        L"    Metadata:\n"
        L"      handler_name    : Русский (дубляж)\n"
        L"  Stream #0:3[0x4](rus): Audio: aac, 48000 Hz, stereo\n"
        L"    Metadata:\n"
        L"      handler_name    : Русский (VOT)\n"
        L"  Stream #0:4[0x5](eng): Subtitle: mov_text\n"
        L"Output #0, mp4, to 'out.mp4':\n"
        L"  Stream #0:1: Audio: aac\n";
    const auto parsedStreams = ParseAudioStreamsFromFfmpegOutput(sampleFfmpegInfo);
    Require(parsedStreams.size() == 3, "ffmpeg audio stream parser should find 3 Input #0 audio streams");
    Require(parsedStreams[0].audioIndex == 0 && parsedStreams[0].language == L"eng" && parsedStreams[0].handlerName == L"English (оригинал)",
        "stream 0 parsed metadata mismatch");
    Require(parsedStreams[1].audioIndex == 1 && parsedStreams[1].language == L"rus" && parsedStreams[1].handlerName == L"Русский (дубляж)",
        "stream 1 parsed metadata mismatch");
    Require(parsedStreams[2].audioIndex == 2 && parsedStreams[2].language == L"rus" && parsedStreams[2].handlerName == L"Русский (VOT)",
        "stream 2 parsed metadata mismatch");
    Require(CountAudioStreamsFromFfmpegOutput(sampleFfmpegInfo) == 3,
        "ffmpeg audio stream counter should count only Input #0 audio streams");

    const fs::path media = L"C:/Videos/multi.mp4";
    const fs::path votAudio = L"C:/Videos/multi.vot.ru.mp3";
    const fs::path output = L"C:/Temp/multi.out.mp4";
    const fs::path srt = L"C:/Temp/multi.srt";

    // Adding VOT to 1-track video targets s:a:1.
    const auto oneTrackArgs = BuildVoiceOverAudioTrackArguments(media, votAudio, output, L"ru");
    Require(ContainsArg(oneTrackArgs, L"-metadata:s:a:1"), "1-track VOT audio metadata must target stream 1");
    Require(ContainsArg(oneTrackArgs, L"handler_name=" + VotAudioTrackTitle(L"ru")),
        "VOT audio track must set MP4 handler_name");

    // Adding VOT to 3 YouTube tracks keeps all 3 and targets s:a:3.
    const std::vector<MediaAudioStreamInfo> threeYoutubeTracks = {
        {0, L"eng", L"", L"English (оригинал)"},
        {1, L"rus", L"", L"Русский (дубляж)"},
        {2, L"spa", L"", L"Español (автодубляж)"}
    };
    const auto threeTrackArgs = BuildVoiceOverAudioTrackArguments(media, votAudio, output, L"ru", threeYoutubeTracks);
    Require(ContainsArg(threeTrackArgs, L"0:a?"), "adding VOT without prior VOT track should keep all existing audio streams");
    Require(ContainsArg(threeTrackArgs, L"-metadata:s:a:3"), "3-track VOT audio metadata must target stream 3");
    Require(!ContainsArg(threeTrackArgs, L"-metadata:s:a:1"), "3-track VOT audio metadata must not overwrite stream 1");
    Require(ContainsArg(threeTrackArgs, L"-c:a:3"), "only the new VOT stream should be re-encoded in MP4/MKV");

    // Mix mode keeps ALL YouTube tracks (including original 0:a:0!) and adds mixed VOT as a new track at s:a:3.
    const auto mixThreeArgs = BuildVoiceOverMixArguments(media, votAudio, output, 25, L"ru", threeYoutubeTracks);
    Require(mixThreeArgs.at(ArgIndex(mixThreeArgs, L"-filter_complex") + 1).find(L"[0:a:0]volume=0.25") != std::wstring::npos,
        "VOT mix must mix original audio stream 0:a:0");
    Require(ContainsArg(mixThreeArgs, L"0:a?"), "VOT mix must keep original and all YouTube dub tracks intact");
    Require(ContainsArg(mixThreeArgs, L"-metadata:s:a:3"), "VOT mix must tag the new mixed track at stream 3");
    Require(ContainsArg(mixThreeArgs, L"handler_name=" + VotAudioTrackTitle(L"ru")),
        "VOT mix track must set MP4 handler_name");

    // Re-translating into Russian replaces the existing Russian VOT track (stream 2) while keeping YouTube original (0) and YouTube Russian dub (1).
    const auto replaceVotTrackArgs = BuildVoiceOverAudioTrackArguments(media, votAudio, output, L"ru", parsedStreams);
    Require(!ContainsArg(replaceVotTrackArgs, L"0:a?"), "replacing prior VOT track must map kept streams explicitly");
    Require(ContainsArg(replaceVotTrackArgs, L"0:a:0") && ContainsArg(replaceVotTrackArgs, L"0:a:1"),
        "replacing prior VOT track must preserve YouTube original and YouTube Russian dub");
    Require(!ContainsArg(replaceVotTrackArgs, L"0:a:2"), "prior Russian VOT stream 2 must be dropped when re-translating to Russian");
    Require(ContainsArg(replaceVotTrackArgs, L"-metadata:s:a:2"), "replacement VOT track must occupy stream 2");

    // Same deduplication in Mix mode, including legacy "VOT Russian" label.
    const std::vector<MediaAudioStreamInfo> withLegacyVot = {
        {0, L"eng", L"English (оригинал)", L""},
        {1, L"rus", L"Русский (дубляж)", L""},
        {2, L"rus", L"VOT Russian", L""}
    };
    const auto replaceMixArgs = BuildVoiceOverMixArguments(media, votAudio, output, 25, L"ru", withLegacyVot);
    Require(ContainsArg(replaceMixArgs, L"0:a:0") && ContainsArg(replaceMixArgs, L"0:a:1"),
        "Mix replacement must keep YouTube original and YouTube dub");
    Require(!ContainsArg(replaceMixArgs, L"0:a:2"), "Mix replacement must drop legacy Russian VOT track");
    Require(ContainsArg(replaceMixArgs, L"-metadata:s:a:2"), "Mix replacement must write metadata at stream 2");

    // Translating into English when Russian VOT already exists keeps all 3 streams and appends English VOT at stream 3.
    const auto englishVotArgs = BuildVoiceOverAudioTrackArguments(media, votAudio, output, L"en", parsedStreams);
    Require(ContainsArg(englishVotArgs, L"0:a?"), "English VOT must keep existing Russian VOT track");
    Require(ContainsArg(englishVotArgs, L"-metadata:s:a:3"), "English VOT must append at stream 3");

    const auto burnArgs = BuildSubtitleBurnInArguments(media, srt, output);
    Require(ContainsArg(burnArgs, L"0:v:0") && ContainsArg(burnArgs, L"0:a?"),
        "subtitle burn-in must map all original audio tracks");
}

} // namespace

int main(int argc, char** argv) {
    if (argc > 2 && std::string(argv[1]) == "--newline") {
        std::wstring progressPath;
        fs::path outputDirectory;
        for (int index = 2; index + 1 < argc; ++index) {
            const auto arg = Utf8ToWide(argv[index]);
            if (arg == L"--postprocessor-args") {
                const auto value = Utf8ToWide(argv[index + 1]);
                const auto begin = value.find(L'"');
                const auto end = value.find(L'"', begin + 1);
                if (begin != std::wstring::npos && end != std::wstring::npos) { progressPath = value.substr(begin + 1, end - begin - 1); }
            }
            if (arg == L"--output") { outputDirectory = fs::path(Utf8ToWide(argv[index + 1])).parent_path(); }
        }
        if (progressPath.empty()) { return 2; }
        { std::ofstream file(outputDirectory / L"progress-path.txt"); file << WideToUtf8(progressPath); }
        std::cout << "__YTDLP_PROGRESS__ status=finished downloaded=1000 total=1000 vcodec=none acodec=aac ext=m4a format=140\n" << std::flush;
        std::cout << "__YTDLP_POSTPROCESS__ status=started postprocessor=Merger duration=120\n" << std::flush;
        { std::ofstream file(fs::path(progressPath), std::ios::binary); file << "out_time_us=60000000\r\nprogress=continue\r\n"; }
        std::this_thread::sleep_for(std::chrono::milliseconds(900));
        const std::string outcome = argv[argc - 1];
        if (outcome.ends_with("failure")) { std::cerr << "planned ffmpeg failure\n"; return 1; }
        if (outcome.ends_with("cancel")) { std::this_thread::sleep_for(std::chrono::seconds(10)); return 1; }
        { std::ofstream file(outputDirectory / L"merged.mp4"); file << "fixture"; }
        std::cout << "__YTDLP_POSTPROCESS__ status=finished postprocessor=Merger duration=120\n" << std::flush;
        return 0;
    }
    if (argc == 3 && std::string(argv[1]) == "--preview-live") {
        try {
            YtDlpClientOptions options;
            options.ytDlpExePath = fs::path(argv[2]);
            options.thumbCacheDir = MakeTempRoot(L"YoutubeDownloaderTests_LivePreview");
            YtDlpClient client(options);
            for (const auto& url : {L"https://youtu.be/jMM9tIgz7Nw", L"https://youtu.be/lsnlLXOJoFA"}) {
                auto preview = client.FetchPreview(url);
                Require(!preview.id.empty() && !preview.title.empty(), "Live metadata missing");
                Require(IsUsableThumbnail(client.CacheThumbnail(preview)), "Live thumbnail unreadable");
                std::cout << "Metadata and thumbnail passed\n";
            }
            options.ytDlpExePath = options.thumbCacheDir / L"missing-yt-dlp.exe";
            YtDlpClient fallback(options);
            auto preview = fallback.FetchPreview(L"https://youtu.be/jMM9tIgz7Nw");
            Require(!preview.title.empty(), "Public metadata fallback failed");
            preview.thumbnailUrl = L"http://127.0.0.1:9/missing.jpg";
            { std::ofstream corrupt(options.thumbCacheDir / (preview.id + L".jpg")); corrupt << "invalid image"; }
            Require(IsUsableThumbnail(fallback.CacheThumbnail(preview)), "Thumbnail fallback or cache repair failed");
            std::cout << "Metadata fallback, image fallback and corrupt cache repair passed\n";
            return 0;
        } catch (const std::exception& ex) { std::cerr << ex.what() << "\n"; return 1; }
    }
    if (argc >= 2 && std::string(argv[1]) == "-version") {
        std::cout << "ffmpeg version 7.0-test\n";
        return 0;
    }
    if (argc >= 2 && std::string(argv[1]) == "--version") {
        const std::string exeName = fs::path(argv[0]).filename().string();
        if (exeName == "whisper-cli.exe") {
            std::cout << "whisper.cpp version: 1.9.1\n";
        } else if (exeName == "vot-helper.exe") {
            std::cout << "vot-helper 0.1.0\n";
        } else {
            std::cout << "2026.06.09\n";
        }
        return 0;
    }
    if (argc >= 2 && std::string(argv[1]) == "subtitles") {
        return RunVotSubtitlesFixture(argc, argv);
    }
    if (argc >= 2 && std::string(argv[1]) == "--process-tree-parent-fixture") {
        return RunProcessTreeParentFixture();
    }
    if (argc >= 2 && std::string(argv[1]) == "--process-tree-child-fixture") {
        return RunProcessTreeChildFixture();
    }
    TestAppPaths();
    TestDownloadQueueStoreRoundTripSnapshots();
    TestDownloadQueueStoreRecoversFromSharingViolation();
    TestDownloadQueueStoreNormalizesSponsorBlockMode();
    TestDownloadQueueStoreMigratesDenoPath();
    TestDownloadQueueStoreSkipsInvalidEntries();
    TestConfigDefaultsAndRoundTrip();
    TestConfigNormalizesCookieSettings();
    TestConfigNormalizesSponsorBlockMode();
    TestConfigNormalizesPostProcessingLanguageOptions();
    TestLocalizationLoadsExternalLanguageWithRussianFallback();
    TestDownloadAttemptResolution();
    TestPreviewFetchInputValidation();
    TestPingPongProgressPhase();
    TestQueueTaskActionsForPostProcessing();
    TestCompletedQueueTaskActionsDoNotDependOnOutputProbe();
    TestWhisperInstallBackendSelection();
    TestWhisperCudaReadiness();
    TestToolReadinessDialogContent();
    TestPostProcessingModeDisplayText();
    TestPostProcessingQueueStatusText();
    TestAffectedFilesPrompts();
    TestAffectedFileOverwriteLists();
    TestPostProcessingAffectedFileApprovalRevalidation();
    TestPostProcessingOriginalMediaReplacement();
    TestPostProcessingOriginalMediaReplacementAcrossDrives();
    TestPostProcessingSidecarCommitPreservesExistingDestinationOnFailure();
    TestEditContextMenuModel();
    TestPasteReplacesExistingEditText();
    TestPasteReplacingEditTextIgnoresInvalidHandles();
    TestModalOwnerRestorationPreservesEnabledState();
    TestRestoreModalOwnerIgnoresInvalidHandles();
    TestConfigParallelDownloadBounds();
    TestConfigUtf8RoundTrip();
    TestHumanReadableErrors();
    TestLoggerTruncatesAtStartupAndAppendsWithinRun();
    TestLoggerReadsCurrentLogText();
    TestCommitDownloadedFilePreservesTargetUntilValidated();
    TestWaitForDelayCompletesOrStopsPromptly();
    TestProgressPresentation();
    TestVersionCompare();
    TestExtractZipProcessOptions();
    TestProcessFailureMessageIncludesExitCodeAndOutput();
    TestYtDlpDownloadArguments();
    TestYtDlpOutputPathParsing();
    TestYtDlpOutputFileFallbackFindsNewMedia();
    TestYtDlpExistingMediaFallbackFindsFileByVideoId();
    TestDownloadQueueDefaultExecutorRecordsMergedOutputFallback();
    TestYtDlpProcessLineParsing();
    TestYtDlpProgressParsing();
    TestGitHubReleaseParsing();
    TestYtDlpUpdateDecision();
    TestYtDlpExecutableVersionValidation();
    TestAppUpdateDecision();
    TestAppUpdateLocalSha256SumsCreation();
    TestFfmpegResolutionPrecedence();
    TestFfmpegUserPathAndExtractedTreeResolution();
    TestWhisperModelCatalogAndPaths();
    TestWhisperReleaseParsing();
    TestWhisperBackendResolution();
    TestWhisperSelectedBackendFallsBackToInstalledAlternative();
    TestWhisperExecutableDiscovery();
    TestVotExeResolutionAndChecksumParsing();
    TestVotExeReleaseParsing();
    TestToolVersionBackfill();
    TestVotExecutableSelfTest();
    TestWhisperExecutableSelfTest();
    TestTranscriptionRetriesAmbiguousVotSubtitleTrack();
    TestTranscriptionFailsWhenOnlyOneSidecarCanBeCommitted();
    TestTranscriptionPathsAndArguments();
    TestSubtitleFfmpegArguments();
    TestWhisperProgressAndErrorParsing();
    TestVoiceOverPathsAndVotHelperArguments();
    TestVoiceOverFfmpegArguments();
    TestPostProcessingFfmpegModesAreDisabledForAudioOnlyMedia();
    TestProcessRunnerCapturesOutputAndExitCode();
    TestProcessRunnerPassesExtraEnvironment();
    TestYandexAuthHelpers();
    TestProcessRunnerEmitsEachOutputLineOnce();
    TestProcessRunnerCancelKillsChildProcessTree();
    TestYtDlpMetadataParsing();
    TestDownloadQueueSchedulingAndRetry();
    TestDownloadQueueLogsTaskLifecycle();
    TestDownloadQueueShutdownWaitsForActiveWorker();
    TestDownloadQueueUpdatesParallelismAtRuntime();
    TestDownloadQueueRejectsDuplicateVisibleUrl();
    TestDownloadQueueAllowsDuplicateUrlAfterCompletion();
    TestDownloadQueueEnrichesDuplicateVisibleUrl();
    TestDownloadQueueIgnoresOutputLinesWithoutPathsForRevision();
    TestDownloadQueueCapturesAlreadyDownloadedOutputPath();
    TestDownloadQueueEnrichesExistingTaskAfterPreviewCompletes();
    TestDownloadQueueCancelAndDeleteTask();
    TestDownloadQueueCloseCompletedTaskKeepsOutputFile();
    TestDownloadQueueDeleteCanceledTaskRemovesPartialFile();
    TestDownloadQueueDeleteCanceledTaskHandlesIndentedDestinationAndFragments();
    TestDownloadQueueDeleteCanceledTaskFindsPartFileByVideoIdWhenDestinationWasNotCaptured();
    TestDownloadQueueClearQueuedOnlyRemovesWaitingTasks();
    TestDownloadQueueClearFinishedKeepsQueuedTasks();
    TestDownloadQueueDownloadedBytesDoNotMoveBackward();
    TestParseLogLine();
    TestLogMultiSelection();
    TestStableDownloadStatistics();
    TestDownloadProgressAnimation();
    TestManagedBrowserCookieArguments();
    TestCookieSourceLogging();
    TestDownloadQueueProgressTracksCurrentSizeEstimateAndMedia();
    TestDownloadQueueProgressPercentDoesNotMoveBackwardWithinTrack();
    TestDownloadQueueIgnoresStaleVideoProgressAfterAudioStarts();
    TestDownloadQueueIgnoresUnclassifiedFinishedProgressAfterAudioStarts();
    TestDownloadQueueMergeProgress();
    TestDownloadQueueClearFinishedDeletesInvalidPartFilesOnly();
    TestDownloadQueueImportsRestoredTasksWithoutStartingThem();
    TestDownloadQueueExportForShutdownStopsActiveTasks();
    TestDownloadQueueExportSkipsCompletedTasks();
    TestDownloadQueueDeletedTaskIsNotExported();
    TestSettingsScrollBounds();
    TestMainInputEditGeometry();
    TestOwnWindowVisibleStyleIgnoresHiddenParent();
    TestConfigYoutubeAudioModeRoundTripAndNormalization();
    TestAudioTrackParsingFromPreviewFormats();
    TestAudioTrackSelectionAndPlaylistAggregation();
    TestYtDlpDownloadArgumentsWithAudioTracks();
    TestDownloadQueueStoreAudioTracksRoundTripAndLegacy();
    TestVoiceOverAndSubtitleMultiTrackFfmpegArguments();
    return 0;
}
