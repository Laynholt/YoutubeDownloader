#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
class Logger;

enum class AudioTrackKind {
    Original,
    Dubbed,
    AutoDubbed,
    Descriptive,
    Other
};

struct AudioTrackInfo {
    std::wstring language;   // exact yt-dlp language code: "en-US", "ru", "en-desc"
    AudioTrackKind kind = AudioTrackKind::Other;

    bool operator==(const AudioTrackInfo&) const = default;
};

struct AudioTrackChoice {
    std::wstring language;   // exact yt-dlp language code
    AudioTrackKind kind = AudioTrackKind::Other;
    std::wstring title;      // metadata title, e.g. "Русский (дубляж)"
    // True only when another track on the same video shares the exact same `language` code.
    bool disambiguateKind = false;

    bool operator==(const AudioTrackChoice&) const = default;
};

struct PlaylistAudioTrackOption {
    bool isOriginal = false;
    std::wstring primaryLanguage;   // lowercased primary subtag; empty when isOriginal
    AudioTrackKind kind = AudioTrackKind::Other;
    std::wstring sampleLanguage;    // representative yt-dlp language code for display
    size_t videoCount = 0;
    size_t totalVideos = 0;

    bool operator==(const PlaylistAudioTrackOption&) const = default;
};

struct YtDlpDownloadRequest {
    std::filesystem::path ytDlpExePath;
    std::wstring url;
    std::filesystem::path outputDirectory;
    std::wstring cookieSource = L"off";
    std::wstring cookiesBrowser;
    std::filesystem::path cookiesPath;
    std::filesystem::path ffmpegExePath;
    std::filesystem::path denoExePath;
    std::wstring quality = L"max";
    std::wstring container = L"auto";
    std::wstring sponsorBlockMode = L"off";
    bool ffmpegAvailable = false;
    std::vector<AudioTrackChoice> audioTracks;
};

struct YtDlpProgress {
    bool recognized = false;
    std::wstring rawStatus;
    std::wstring stage;
    double percent = 0.0;
    std::uint64_t downloadedBytes = 0;
    std::uint64_t totalBytes = 0;
    bool totalBytesEstimated = false;
    std::uint64_t speedBytesPerSecond = 0;
    std::uint64_t etaSeconds = 0;
    std::wstring mediaKind;
    std::wstring formatId;
    std::wstring extension;
    std::wstring resolution;
    bool merging = false;
    std::uint64_t durationSeconds = 0;
};

struct YtDlpProcessLine {
    std::filesystem::path outputPath;
    YtDlpProgress progress;
};

struct OutputDirectoryFile {
    std::filesystem::path path;
    std::filesystem::file_time_type lastWriteTime = {};
    std::uintmax_t size = 0;
};

struct VideoPreview {
    std::wstring id;
    std::wstring title;
    std::wstring uploader;
    std::uint64_t durationSeconds = 0;
    std::wstring thumbnailUrl;
    std::vector<std::wstring> thumbnailUrls;
    std::wstring webpageUrl;
    bool isPlaylist = false;
    std::vector<VideoPreview> entries;
    std::vector<AudioTrackInfo> audioTracks;
    std::filesystem::path cachedThumbnailPath;
};

struct YtDlpClientOptions {
    std::filesystem::path ytDlpExePath;
    std::filesystem::path denoExePath;
    std::filesystem::path thumbCacheDir;
    std::wstring cookieSource = L"off";
    std::wstring cookiesBrowser;
    std::filesystem::path cookiesPath;
    Logger* logger = nullptr;
};

YtDlpDownloadRequest RevalidateRequestFfmpeg(YtDlpDownloadRequest request, Logger* logger = nullptr);
std::vector<std::wstring> BuildDownloadArguments(const YtDlpDownloadRequest& request, Logger* logger = nullptr,
    const std::filesystem::path& mergeProgressFile = {}, const std::filesystem::path& managedCookies = {});
std::vector<std::wstring> BuildMetadataArguments(
    const std::wstring& url,
    const std::wstring& cookieSource,
    const std::wstring& cookiesBrowser,
    const std::filesystem::path& cookiesPath,
    const std::filesystem::path& denoExe = {},
    Logger* logger = nullptr,
    // Plaintext copy from ManagedCookieLease; empty falls back to reading the browser directly.
    const std::filesystem::path& managedCookies = {}
);
std::filesystem::path ExtractYtDlpOutputPath(const std::wstring& line);
std::vector<OutputDirectoryFile> SnapshotOutputDirectory(const std::filesystem::path& directory);
std::filesystem::path FindDownloadedMediaFile(
    const std::vector<std::filesystem::path>& reportedOutputFiles,
    const std::filesystem::path& outputDirectory,
    const std::vector<OutputDirectoryFile>& beforeDownload
);
std::filesystem::path FindExistingMediaFileForTask(
    const std::vector<std::filesystem::path>& reportedOutputFiles,
    const std::filesystem::path& outputDirectory,
    const std::wstring& sourceUrl
);
YtDlpProgress ParseYtDlpProgressLine(const std::wstring& line);
YtDlpProgress ParseFfmpegMergeProgressLine(const std::wstring& line, std::uint64_t durationSeconds);
YtDlpProcessLine ParseYtDlpProcessLine(const std::wstring& line);
VideoPreview ParseVideoPreviewJson(const std::string& jsonText);
VideoPreview ParseYouTubeOEmbedJson(const std::string& jsonText, const std::wstring& url);
bool IsUsableThumbnail(const std::filesystem::path& path);

std::wstring AudioTrackKindToConfigValue(AudioTrackKind kind);
AudioTrackKind AudioTrackKindFromConfigValue(const std::wstring& value);
std::wstring PrimaryLanguageSubtag(const std::wstring& language);
std::wstring Iso639_2LanguageCode(const std::wstring& language);
std::wstring NativeLanguageDisplayName(const std::wstring& language);
std::wstring AudioTrackKindDisplayKey(AudioTrackKind kind);
std::wstring FormatAudioTrackMetadataTitle(const AudioTrackInfo& track);
std::vector<AudioTrackInfo> SortAudioTracksForDisplay(
    const std::vector<AudioTrackInfo>& tracks,
    const std::wstring& myLanguage
);
std::vector<AudioTrackChoice> ResolveAutomaticDubAudioTracks(
    const VideoPreview& preview,
    const std::wstring& myLanguage
);
std::vector<bool> DefaultSingleVideoTrackSelection(
    const std::vector<AudioTrackInfo>& sortedTracks,
    const std::wstring& myLanguage,
    bool audioOnly
);
std::vector<AudioTrackChoice> BuildSingleVideoAudioTrackChoices(
    const std::vector<AudioTrackInfo>& sortedTracks,
    const std::vector<bool>& selected
);
std::vector<PlaylistAudioTrackOption> BuildPlaylistAudioTrackOptions(
    const std::vector<VideoPreview>& entries,
    const std::wstring& myLanguage
);
std::vector<bool> DefaultPlaylistTrackSelection(
    const std::vector<PlaylistAudioTrackOption>& options,
    const std::wstring& myLanguage
);
std::vector<AudioTrackChoice> ResolvePlaylistEntryAudioTracks(
    const VideoPreview& entry,
    const std::vector<PlaylistAudioTrackOption>& options,
    const std::vector<bool>& selected
);

class YtDlpClient {
public:
    explicit YtDlpClient(YtDlpClientOptions options);

    VideoPreview FetchPreview(const std::wstring& url, HANDLE cancelEvent = nullptr) const;
    std::filesystem::path CacheThumbnail(const VideoPreview& preview, HANDLE cancelEvent = nullptr) const;

private:
    YtDlpClientOptions m_options;
};
