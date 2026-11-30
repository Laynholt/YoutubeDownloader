#include "YtDlpClient.h"

#include "BackendText.h"
#include "AppPaths.h"
#include "BrowserCookies.h"
#include "Config.h"
#include "Localization.h"
#include "Logger.h"
#include "ProcessRunner.h"
#include "WinHttpClient.h"
#include <gdiplus.h>
#include <winhttp.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cwchar>
#include <cwctype>
#include <limits>
#include <map>
#include <stdexcept>
#include <optional>
#include <set>
#include <sstream>
#include <string_view>
#include <system_error>
#include <tuple>

namespace {

constexpr const wchar_t* kOutputTemplate = L"%(title).200s [%(id)s].%(ext)s";
constexpr const wchar_t* kProgressPrefix = L"__YTDLP_PROGRESS__";
constexpr const wchar_t* kOutputPathPrefix = L"__YTDLP_OUTPUT__:";

std::optional<int> HeightFromQuality(const std::wstring& quality) {
    if (quality.size() < 2 || quality.back() != L'p') {
        return std::nullopt;
    }

    int value = 0;
    for (size_t i = 0; i + 1 < quality.size(); ++i) {
        if (quality[i] < L'0' || quality[i] > L'9') {
            return std::nullopt;
        }
        value = (value * 10) + static_cast<int>(quality[i] - L'0');
    }
    return value;
}

std::wstring HeightSelector(const std::optional<int>& height) {
    if (!height.has_value()) {
        return L"";
    }
    return L"[height<=" + std::to_wstring(*height) + L"]";
}

std::wstring BuildAudioTrackSelector(const AudioTrackChoice& track, const std::wstring& container, bool includeContainerExt) {
    std::wstring base = L"bestaudio[language=" + track.language + L"]";
    if (track.disambiguateKind) {
        switch (track.kind) {
        case AudioTrackKind::AutoDubbed:
            base += L"[format_note*=dubbed-auto]";
            break;
        case AudioTrackKind::Dubbed:
            base += L"[format_note!*=dubbed-auto][format_note!*=original][format_note!*=descriptive]";
            break;
        case AudioTrackKind::Descriptive:
            base += L"[format_note*=descriptive]";
            break;
        case AudioTrackKind::Original:
            base += L"[format_note*=original]";
            break;
        case AudioTrackKind::Other:
        default:
            break;
        }
    }
    if (includeContainerExt) {
        if (container == L"mp4") {
            return L"(" + base + L"[ext=m4a]/" + base + L")";
        }
        if (container == L"webm") {
            return L"(" + base + L"[ext=webm]/" + base + L")";
        }
    }
    return base;
}

std::wstring QuoteShlexDouble(const std::wstring& value) {
    std::wstring out = L"\"";
    out.reserve(value.size() + 2);
    for (wchar_t ch : value) {
        if (ch == L'\\' || ch == L'"') {
            out.push_back(L'\\');
        }
        out.push_back(ch);
    }
    out.push_back(L'"');
    return out;
}

std::wstring BuildFormatString(
    const std::wstring& quality,
    bool ffmpegAvailable,
    const std::wstring& container,
    const std::vector<AudioTrackChoice>& audioTracks
) {
    if (audioTracks.empty() || !ffmpegAvailable) {
        if (quality == L"audio") {
            return L"bestaudio/best";
        }

        const std::optional<int> height = HeightFromQuality(quality);
        if (ffmpegAvailable) {
            const std::wstring heightSelector = HeightSelector(height);
            if (container == L"webm") {
                return L"bestvideo" + heightSelector + L"[ext=webm]+bestaudio[ext=webm]/best" + heightSelector + L"[ext=webm]";
            }
            if (container == L"mp4") {
                return L"bestvideo" + heightSelector + L"[ext=mp4]+bestaudio[ext=m4a]/best" + heightSelector + L"[ext=mp4]";
            }
            if (!height.has_value()) {
                return L"bestvideo+bestaudio/best";
            }
            const std::wstring heightText = std::to_wstring(*height);
            return L"bestvideo[height<=" + heightText + L"]+bestaudio/best[height<=" + heightText + L"]/best[height<=" + heightText + L"]";
        }

        if (!height.has_value()) {
            return L"best";
        }
        const std::wstring heightText = std::to_wstring(*height);
        return L"best[height<=" + heightText + L"]/best";
    }

    if (quality == L"audio") {
        return BuildAudioTrackSelector(audioTracks.front(), container, false) + L"/bestaudio/best";
    }

    const std::optional<int> height = HeightFromQuality(quality);
    const std::wstring heightSelector = HeightSelector(height);
    std::wstring videoSelector = L"bestvideo" + heightSelector;
    if (container == L"webm") {
        videoSelector += L"[ext=webm]";
    } else if (container == L"mp4") {
        videoSelector += L"[ext=mp4]";
    }

    std::wstring format = videoSelector;
    for (const AudioTrackChoice& track : audioTracks) {
        format += L"+";
        format += BuildAudioTrackSelector(track, container, true);
    }
    format += L"/best";
    return format;
}

bool IsForcedContainer(const std::wstring& container) {
    return container == L"mp4" || container == L"mkv" || container == L"webm";
}

std::uint64_t ParseUnsigned(const std::wstring& value) {
    if (value.empty() || value == L"NA" || value == L"None") {
        return 0;
    }

    wchar_t* end = nullptr;
    const unsigned long long parsed = std::wcstoull(value.c_str(), &end, 10);
    if (end == value.c_str()) {
        return 0;
    }
    return static_cast<std::uint64_t>(parsed);
}

std::map<std::wstring, std::wstring> ParseKeyValues(const std::wstring& payload) {
    std::map<std::wstring, std::wstring> values;
    std::wistringstream stream(payload);
    std::wstring token;
    while (stream >> token) {
        const size_t equals = token.find(L'=');
        if (equals == std::wstring::npos || equals == 0) {
            continue;
        }
        values[token.substr(0, equals)] = token.substr(equals + 1);
    }
    return values;
}

std::filesystem::path ExtractQuotedPath(const std::wstring& line) {
    const size_t firstQuote = line.find(L'"');
    if (firstQuote == std::wstring::npos) {
        return {};
    }
    const size_t lastQuote = line.find_last_of(L'"');
    if (lastQuote == firstQuote || lastQuote == std::wstring::npos) {
        return {};
    }
    return std::filesystem::path(line.substr(firstQuote + 1, lastQuote - firstQuote - 1));
}

std::wstring MediaKindFor(const std::wstring& part, const std::wstring& vcodec, const std::wstring& acodec) {
    if (part == L"video" || part == L"audio") {
        return part;
    }
    if (!vcodec.empty() && vcodec != L"none" && (acodec.empty() || acodec == L"none")) {
        return L"video";
    }
    if (!acodec.empty() && acodec != L"none" && (vcodec.empty() || vcodec == L"none")) {
        return L"audio";
    }
    return {};
}

std::wstring StageFor(const std::wstring& status, const std::wstring& mediaKind) {
    if (status == L"finished") {
        return L"ytdlp.download_completed_part";
    }
    if (mediaKind == L"video") {
        return L"ytdlp.downloading_video";
    }
    if (mediaKind == L"audio") {
        return L"ytdlp.downloading_audio";
    }
    return L"ytdlp.downloading";
}

std::wstring JsonWide(const nlohmann::json& json, const char* key) {
    const auto it = json.find(key);
    if (it == json.end() || !it->is_string()) {
        return {};
    }
    try {
        return Utf8ToWide(it->get<std::string>());
    } catch (...) {
        return {};
    }
}

std::uint64_t JsonUInt64(const nlohmann::json& json, const char* key) {
    const auto it = json.find(key);
    if (it == json.end()) {
        return 0;
    }
    if (it->is_number_unsigned()) {
        return it->get<std::uint64_t>();
    }
    if (it->is_number_integer()) {
        const auto value = it->get<std::int64_t>();
        return value < 0 ? 0 : static_cast<std::uint64_t>(value);
    }
    return 0;
}

std::wstring ResolutionForHeight(const std::wstring& height) {
    if (height.empty() || height == L"NA" || height == L"none") {
        return {};
    }
    return height + L"p";
}

std::wstring LowerCopy(std::wstring value) {
    std::transform(value.begin(), value.end(), value.begin(), [](wchar_t ch) {
        return static_cast<wchar_t>(std::towlower(ch));
    });
    return value;
}

bool IsLikelyMediaFile(const std::filesystem::path& path) {
    const std::wstring extension = LowerCopy(path.extension().wstring());
    static constexpr std::array<std::wstring_view, 18> kMediaExtensions = {
        L".mp4",
        L".mkv",
        L".webm",
        L".mov",
        L".avi",
        L".m4v",
        L".mpg",
        L".mpeg",
        L".ts",
        L".mp3",
        L".m4a",
        L".opus",
        L".ogg",
        L".wav",
        L".flac",
        L".aac",
        L".wma",
        L".weba"
    };
    return std::find(kMediaExtensions.begin(), kMediaExtensions.end(), extension) != kMediaExtensions.end();
}

std::wstring PathKey(const std::filesystem::path& path) {
    std::error_code ec;
    std::filesystem::path absolutePath = std::filesystem::absolute(path, ec);
    if (ec) {
        absolutePath = path;
    }
    return LowerCopy(absolutePath.lexically_normal().wstring());
}

const OutputDirectoryFile* FindSnapshotEntry(
    const std::vector<OutputDirectoryFile>& snapshot,
    const std::filesystem::path& path
) {
    const std::wstring key = PathKey(path);
    const auto it = std::find_if(snapshot.begin(), snapshot.end(), [&key](const OutputDirectoryFile& file) {
        return PathKey(file.path) == key;
    });
    return it == snapshot.end() ? nullptr : &(*it);
}

std::wstring ExtractQueryValue(const std::wstring& url, std::wstring_view key) {
    const std::wstring needle = std::wstring(key) + L"=";
    size_t pos = url.find(needle);
    if (pos == std::wstring::npos) {
        return {};
    }
    pos += needle.size();
    const size_t end = url.find_first_of(L"&#?", pos);
    return url.substr(pos, end == std::wstring::npos ? std::wstring::npos : end - pos);
}

std::wstring ExtractVideoIdFromUrl(const std::wstring& url) {
    std::wstring id = ExtractQueryValue(url, L"v");
    if (!id.empty()) {
        return id;
    }

    const std::array<std::wstring_view, 4> markers = {
        L"youtu.be/",
        L"/shorts/",
        L"/live/",
        L"/embed/"
    };
    for (std::wstring_view marker : markers) {
        const size_t markerPos = url.find(marker);
        if (markerPos == std::wstring::npos) {
            continue;
        }
        const size_t idStart = markerPos + marker.size();
        const size_t idEnd = url.find_first_of(L"/?&#", idStart);
        id = url.substr(idStart, idEnd == std::wstring::npos ? std::wstring::npos : idEnd - idStart);
        if (!id.empty()) {
            return id;
        }
    }
    return {};
}

std::filesystem::path FindMediaFileByVideoId(
    const std::filesystem::path& outputDirectory,
    const std::wstring& videoId
) {
    if (outputDirectory.empty() || videoId.empty()) {
        return {};
    }

    std::error_code ec;
    if (!std::filesystem::is_directory(outputDirectory, ec)) {
        return {};
    }

    std::filesystem::path bestPath;
    std::filesystem::file_time_type bestWriteTime = {};
    const std::wstring bracketedId = L"[" + videoId + L"]";
    for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(outputDirectory, ec)) {
        if (ec) {
            break;
        }
        if (!entry.is_regular_file(ec) || !IsLikelyMediaFile(entry.path())) {
            ec.clear();
            continue;
        }
        const std::wstring fileName = entry.path().filename().wstring();
        if (fileName.find(bracketedId) == std::wstring::npos && fileName.find(videoId) == std::wstring::npos) {
            continue;
        }
        const std::filesystem::file_time_type lastWriteTime = entry.last_write_time(ec);
        if (ec) {
            ec.clear();
            continue;
        }
        if (bestPath.empty() || lastWriteTime > bestWriteTime) {
            bestPath = entry.path();
            bestWriteTime = lastWriteTime;
        }
    }
    return bestPath;
}

bool LooksGdiFriendlyImageUrl(const std::wstring& url) {
    const std::wstring lower = LowerCopy(url);
    return lower.find(L".jpg") != std::wstring::npos ||
           lower.find(L".jpeg") != std::wstring::npos ||
           lower.find(L".png") != std::wstring::npos;
}

std::wstring ChooseThumbnailUrl(const nlohmann::json& object) {
    const std::wstring direct = JsonWide(object, "thumbnail");
    if (LooksGdiFriendlyImageUrl(direct)) {
        return direct;
    }

    const auto thumbnails = object.find("thumbnails");
    if (thumbnails != object.end() && thumbnails->is_array()) {
        std::wstring fallback;
        for (auto it = thumbnails->rbegin(); it != thumbnails->rend(); ++it) {
            const std::wstring url = JsonWide(*it, "url");
            if (url.empty()) {
                continue;
            }
            if (fallback.empty()) {
                fallback = url;
            }
            if (LooksGdiFriendlyImageUrl(url)) {
                return url;
            }
        }
        if (!fallback.empty()) {
            return fallback;
        }
    }

    return direct;
}

std::wstring YouTubeVideoId(const std::wstring& url) {
    URL_COMPONENTSW parts = {};
    parts.dwStructSize = sizeof(parts);
    parts.dwHostNameLength = static_cast<DWORD>(-1);
    if (!WinHttpCrackUrl(url.c_str(), static_cast<DWORD>(url.size()), 0, &parts)) { return {}; }
    const auto host = LowerCopy(std::wstring(parts.lpszHostName, parts.dwHostNameLength));
    if (host != L"youtu.be" && host != L"youtube.com" && !host.ends_with(L".youtube.com")) { return {}; }
    const auto id = ExtractVideoIdFromUrl(url);
    if (id.size() != 11 || id.find_first_not_of(L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") != std::wstring::npos) { return {}; }
    return id;
}

void CheckPreviewCanceled(HANDLE cancelEvent) {
    if (cancelEvent && WaitForSingleObject(cancelEvent, 0) == WAIT_OBJECT_0) {
        throw std::runtime_error("operation canceled");
    }
}

std::optional<int> JsonOptionalInt(const nlohmann::json& json, const char* key) {
    const auto it = json.find(key);
    if (it == json.end() || !it->is_number_integer()) {
        return std::nullopt;
    }
    return it->get<int>();
}

AudioTrackKind ClassifyFormatAudioTrackKind(const std::wstring& language, const std::wstring& formatNote) {
    const std::wstring lowerLang = LowerCopy(language);
    const std::wstring lowerNote = LowerCopy(formatNote);
    if (lowerLang.ends_with(L"-desc") || lowerNote.find(L"descriptive") != std::wstring::npos) {
        return AudioTrackKind::Descriptive;
    }
    if (lowerNote.find(L"original") != std::wstring::npos) {
        return AudioTrackKind::Original;
    }
    if (lowerNote.find(L"dubbed-auto") != std::wstring::npos ||
        lowerNote.find(L"auto-dubbed") != std::wstring::npos ||
        lowerNote.find(L"auto dubbed") != std::wstring::npos) {
        return AudioTrackKind::AutoDubbed;
    }
    if (lowerNote.find(L"dubbed") != std::wstring::npos) {
        return AudioTrackKind::Dubbed;
    }
    return AudioTrackKind::Other;
}

std::vector<AudioTrackInfo> ParseAudioTracksFromFormats(const nlohmann::json& object) {
    const auto formatsIt = object.find("formats");
    if (formatsIt == object.end() || !formatsIt->is_array()) {
        return {};
    }

    struct LanguageTrackBucket {
        std::wstring language;
        std::vector<std::pair<AudioTrackKind, int>> explicitKinds;
        int otherMaxPref = std::numeric_limits<int>::min();
        bool hasOther = false;
    };

    std::vector<LanguageTrackBucket> buckets;
    auto findOrCreateBucket = [&](const std::wstring& language) -> LanguageTrackBucket& {
        for (LanguageTrackBucket& bucket : buckets) {
            if (bucket.language == language) {
                return bucket;
            }
        }
        buckets.push_back(LanguageTrackBucket{language});
        return buckets.back();
    };

    for (const nlohmann::json& fmt : *formatsIt) {
        if (!fmt.is_object()) {
            continue;
        }
        const std::wstring vcodec = LowerCopy(JsonWide(fmt, "vcodec"));
        const std::wstring acodec = LowerCopy(JsonWide(fmt, "acodec"));
        if (vcodec != L"none" || acodec.empty() || acodec == L"none") {
            continue;
        }
        const std::wstring language = JsonWide(fmt, "language");
        if (language.empty()) {
            continue;
        }
        const std::wstring formatNote = JsonWide(fmt, "format_note");
        const int langPref = JsonOptionalInt(fmt, "language_preference").value_or(std::numeric_limits<int>::min());
        const AudioTrackKind kind = ClassifyFormatAudioTrackKind(language, formatNote);

        LanguageTrackBucket& bucket = findOrCreateBucket(language);
        if (kind == AudioTrackKind::Other) {
            bucket.hasOther = true;
            bucket.otherMaxPref = std::max(bucket.otherMaxPref, langPref);
        } else {
            auto existing = std::find_if(
                bucket.explicitKinds.begin(),
                bucket.explicitKinds.end(),
                [kind](const auto& entry) { return entry.first == kind; }
            );
            if (existing == bucket.explicitKinds.end()) {
                bucket.explicitKinds.emplace_back(kind, langPref);
            } else {
                existing->second = std::max(existing->second, langPref);
            }
        }
    }

    struct CandidateTrack {
        AudioTrackInfo info;
        int maxPref = std::numeric_limits<int>::min();
    };
    std::vector<CandidateTrack> candidates;
    for (const LanguageTrackBucket& bucket : buckets) {
        if (!bucket.explicitKinds.empty()) {
            // DASH formats (140-*, 251-*) omit "dubbed" from format_note while HLS siblings carry it;
            // keep the explicit kind(s) and carry over any higher language_preference from DASH.
            for (const auto& [kind, pref] : bucket.explicitKinds) {
                const int effectivePref = bucket.explicitKinds.size() == 1 && bucket.hasOther
                    ? std::max(pref, bucket.otherMaxPref)
                    : pref;
                candidates.push_back(CandidateTrack{{bucket.language, kind}, effectivePref});
            }
        } else if (bucket.hasOther) {
            candidates.push_back(CandidateTrack{{bucket.language, AudioTrackKind::Other}, bucket.otherMaxPref});
        }
    }

    const bool hasOriginal = std::any_of(
        candidates.begin(),
        candidates.end(),
        [](const CandidateTrack& c) { return c.info.kind == AudioTrackKind::Original; }
    );
    if (!hasOriginal && !candidates.empty()) {
        size_t bestIndex = candidates.size();
        for (size_t i = 0; i < candidates.size(); ++i) {
            if (candidates[i].info.kind == AudioTrackKind::Descriptive) {
                continue;
            }
            if (bestIndex == candidates.size() || candidates[i].maxPref > candidates[bestIndex].maxPref) {
                bestIndex = i;
            }
        }
        if (bestIndex == candidates.size()) {
            bestIndex = 0;
        }
        candidates[bestIndex].info.kind = AudioTrackKind::Original;
    }

    std::vector<AudioTrackInfo> tracks;
    tracks.reserve(candidates.size());
    for (CandidateTrack& candidate : candidates) {
        tracks.push_back(std::move(candidate.info));
    }
    return tracks;
}

VideoPreview ParsePreviewObject(const nlohmann::json& object) {
    VideoPreview preview;
    if (!object.is_object()) {
        return preview;
    }

    preview.id = JsonWide(object, "id");
    preview.title = JsonWide(object, "title");
    preview.uploader = JsonWide(object, "uploader");
    preview.durationSeconds = JsonUInt64(object, "duration");
    preview.thumbnailUrl = ChooseThumbnailUrl(object);
    if (const auto images = object.find("thumbnails"); images != object.end() && images->is_array()) {
        for (auto image = images->rbegin(); image != images->rend(); ++image) {
            const auto url = JsonWide(*image, "url");
            if (LooksGdiFriendlyImageUrl(url) && preview.thumbnailUrls.size() < 3) {
                preview.thumbnailUrls.push_back(url);
            }
        }
    }
    preview.webpageUrl = JsonWide(object, "webpage_url");
    if (preview.webpageUrl.empty()) {
        preview.webpageUrl = JsonWide(object, "url");
    }
    preview.isPlaylist = JsonWide(object, "_type") == L"playlist";
    preview.audioTracks = ParseAudioTracksFromFormats(object);

    const auto entries = object.find("entries");
    if (entries != object.end() && entries->is_array()) {
        preview.isPlaylist = true;
        for (const nlohmann::json& entry : *entries) {
            VideoPreview item = ParsePreviewObject(entry);
            if (item.webpageUrl.empty() && !item.id.empty()) {
                item.webpageUrl = L"https://www.youtube.com/watch?v=" + item.id;
            }
            preview.entries.push_back(std::move(item));
        }
    }

    return preview;
}

// Signed-in YouTube playback needs a JS runtime to solve player challenges: prefer the
// app's own Deno, and also allow an installed Node.js. Missing runtimes are ignored.
void AppendJsRuntimeArguments(std::vector<std::wstring>& args, const std::filesystem::path& denoExe) {
    std::error_code error;
    if (!denoExe.empty() && std::filesystem::is_regular_file(denoExe, error)) {
        args.push_back(L"--js-runtimes");
        args.push_back(L"deno:" + denoExe.wstring());
    }
    args.push_back(L"--js-runtimes");
    args.push_back(L"node");
}

void AppendCookieArguments(
    std::vector<std::wstring>& args,
    const std::wstring& source,
    const std::wstring& browser,
    const std::filesystem::path& path,
    const std::filesystem::path& managed,
    Logger* logger
) {
    const std::wstring normalizedSource = NormalizeCookieSource(source);
    if (normalizedSource == L"browser") {
        const std::wstring normalizedBrowser = NormalizeCookieBrowser(browser);
        if (!managed.empty()) {
            args.push_back(L"--cookies");
            args.push_back(managed.wstring());
            LogCookieFileLoaded(logger, managed, L"cache", normalizedBrowser);
            return;
        }
        if (!normalizedBrowser.empty()) {
            args.push_back(L"--cookies-from-browser");
            args.push_back(normalizedBrowser);
        }
    } else if (normalizedSource == L"file" && !path.empty()) {
        args.push_back(L"--cookies");
        args.push_back(path.wstring());
        LogCookieFileLoaded(logger, path, L"file");
    }
}

std::filesystem::path ThumbnailPathFor(const std::filesystem::path& dir, const VideoPreview& preview) {
    if (preview.id.empty() ||
        preview.id.find_first_not_of(L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") != std::wstring::npos) {
        return {};
    }

    std::wstring extension = L".jpg";
    const size_t query = preview.thumbnailUrl.find(L'?');
    const std::wstring cleanUrl = preview.thumbnailUrl.substr(0, query);
    const size_t dot = cleanUrl.find_last_of(L'.');
    if (dot != std::wstring::npos && dot + 1 < cleanUrl.size()) {
        std::wstring candidate = cleanUrl.substr(dot);
        if (candidate.size() <= 6) {
            extension = candidate;
        }
    }
    return dir / (preview.id + extension);
}

} // namespace

std::vector<std::wstring> BuildMetadataArguments(
    const std::wstring& url,
    const std::wstring& cookieSource,
    const std::wstring& cookiesBrowser,
    const std::filesystem::path& cookiesPath,
    const std::filesystem::path& denoExe,
    Logger* logger,
    const std::filesystem::path& managedCookies
) {
    std::vector<std::wstring> args;
    args.push_back(L"--dump-single-json");
    args.push_back(L"--ignore-no-formats-error");
    args.push_back(L"--no-playlist");
    args.push_back(L"--no-warnings");
    AppendJsRuntimeArguments(args, denoExe);
    AppendCookieArguments(args, cookieSource, cookiesBrowser, cookiesPath, managedCookies, logger);
    args.push_back(url);
    return args;
}

YtDlpDownloadRequest RevalidateRequestFfmpeg(YtDlpDownloadRequest request, Logger* logger) {
    if (!request.ffmpegAvailable || request.ffmpegExePath.empty()) {
        return request;
    }
    std::error_code ec;
    if (!std::filesystem::is_regular_file(request.ffmpegExePath, ec)) {
        request.ffmpegAvailable = false;
        request.ffmpegExePath.clear();
        if (!request.audioTracks.empty()) {
            request.audioTracks.clear();
            if (logger) {
                logger->Info(L"FFmpeg is no longer available; downloading original audio track only.");
            }
        }
    }
    return request;
}

std::vector<std::wstring> BuildDownloadArguments(const YtDlpDownloadRequest& request, Logger* logger,
    const std::filesystem::path& mergeProgressFile, const std::filesystem::path& managedCookies) {
    std::vector<std::wstring> args;
    args.push_back(L"--newline");
    args.push_back(L"--progress");
    args.push_back(L"--retries");
    args.push_back(L"10");
    args.push_back(L"--fragment-retries");
    args.push_back(L"10");

    args.push_back(L"--format");
    args.push_back(BuildFormatString(request.quality, request.ffmpegAvailable, request.container, request.audioTracks));

    const bool hasCustomAudioTracks = request.ffmpegAvailable && !request.audioTracks.empty();
    const bool multiStreamVideo = hasCustomAudioTracks && request.quality != L"audio" && request.audioTracks.size() > 1;
    if (multiStreamVideo) {
        args.push_back(L"--audio-multistreams");
    }

    args.push_back(L"--output");
    args.push_back((request.outputDirectory / kOutputTemplate).wstring());

    args.push_back(L"--progress-template");
    args.push_back(L"__YTDLP_PROGRESS__ status=%(progress.status)s downloaded=%(progress.downloaded_bytes)s total=%(progress.total_bytes)s total_estimate=%(progress.total_bytes_estimate)s speed=%(progress.speed)s eta=%(progress.eta)s part=%(info.format_note)s vcodec=%(info.vcodec)s acodec=%(info.acodec)s ext=%(info.ext)s format=%(info.format_id)s height=%(info.height)s");

    args.push_back(L"--progress-template");
    args.push_back(L"postprocess:__YTDLP_POSTPROCESS__ status=%(progress.status)s postprocessor=%(progress.postprocessor)s duration=%(info.duration)s");
    const bool emitTrackMetadata = hasCustomAudioTracks && request.quality != L"audio";
    if (request.ffmpegAvailable && (!mergeProgressFile.empty() || emitTrackMetadata)) {
        std::wstring mergerArgs;
        if (!mergeProgressFile.empty()) {
            mergerArgs = L"-progress \"" + mergeProgressFile.generic_wstring() + L"\" -stats_period 0.2";
        }
        if (emitTrackMetadata) {
            for (size_t i = 0; i < request.audioTracks.size(); ++i) {
                const AudioTrackChoice& track = request.audioTracks[i];
                const std::wstring indexText = std::to_wstring(i);
                if (!mergerArgs.empty()) {
                    mergerArgs += L" ";
                }
                mergerArgs += L"-metadata:s:a:" + indexText + L" language=" + Iso639_2LanguageCode(track.language);
                if (!track.title.empty()) {
                    mergerArgs += L" -metadata:s:a:" + indexText + L" " + QuoteShlexDouble(L"title=" + track.title);
                    // MP4 ignores stream `title` and displays `handler_name` in players.
                    mergerArgs += L" -metadata:s:a:" + indexText + L" " + QuoteShlexDouble(L"handler_name=" + track.title);
                }
                mergerArgs += L" -disposition:a:" + indexText + (i == 0 ? L" default" : L" 0");
            }
        }
        args.push_back(L"--postprocessor-args");
        // yt-dlp parses this argument with shlex, independently of Windows command-line quoting.
        args.push_back(L"Merger+ffmpeg_o:" + mergerArgs);
    }

    AppendJsRuntimeArguments(args, request.denoExePath);
    AppendCookieArguments(args, request.cookieSource, request.cookiesBrowser, request.cookiesPath, managedCookies, logger);

    if (request.ffmpegAvailable && !request.ffmpegExePath.empty()) {
        args.push_back(L"--ffmpeg-location");
        args.push_back(request.ffmpegExePath.parent_path().wstring());
    }

    if (request.ffmpegAvailable && IsForcedContainer(request.container)) {
        args.push_back(L"--merge-output-format");
        args.push_back(request.container);
    }

    if (request.ffmpegAvailable) {
        // Carries the author's YouTube chapters into the file; yt-dlp skips the step when a video has none.
        args.push_back(L"--embed-chapters");
    }

    if (request.sponsorBlockMode == L"sponsor" ||
        request.sponsorBlockMode == L"sponsor_selfpromo") {
        args.push_back(L"--sponsorblock-remove");
        args.push_back(
            request.sponsorBlockMode == L"sponsor_selfpromo"
                ? L"sponsor,selfpromo"
                : L"sponsor"
        );
    }

    args.push_back(request.url);
    return args;
}

std::filesystem::path ExtractYtDlpOutputPath(const std::wstring& line) {
    constexpr const wchar_t* kDestination = L"[download] Destination:";
    constexpr const wchar_t* kMerging = L"[Merger] Merging formats into";
    constexpr const wchar_t* kDownloadPrefix = L"[download] ";
    constexpr const wchar_t* kAlreadyDownloaded = L" has already been downloaded";

    std::wstring normalized = line;
    while (!normalized.empty() && iswspace(normalized.front())) {
        normalized.erase(normalized.begin());
    }
    if (!normalized.empty() && normalized.front() == L'\r') {
        normalized.erase(normalized.begin());
    }
    while (!normalized.empty() && iswspace(normalized.front())) {
        normalized.erase(normalized.begin());
    }

    if (normalized.starts_with(kOutputPathPrefix)) {
        return std::filesystem::path(normalized.substr(std::wcslen(kOutputPathPrefix)));
    }
    if (normalized.starts_with(kDestination)) {
        std::wstring value = normalized.substr(std::wcslen(kDestination));
        while (!value.empty() && iswspace(value.front())) {
            value.erase(value.begin());
        }
        return std::filesystem::path(value);
    }
    if (normalized.starts_with(kMerging)) {
        return ExtractQuotedPath(normalized);
    }
    if (normalized.starts_with(kDownloadPrefix)) {
        const size_t alreadyDownloaded = normalized.find(kAlreadyDownloaded, std::wcslen(kDownloadPrefix));
        if (alreadyDownloaded != std::wstring::npos) {
            return std::filesystem::path(normalized.substr(
                std::wcslen(kDownloadPrefix),
                alreadyDownloaded - std::wcslen(kDownloadPrefix)
            ));
        }
    }
    return {};
}

std::vector<OutputDirectoryFile> SnapshotOutputDirectory(const std::filesystem::path& directory) {
    std::vector<OutputDirectoryFile> files;
    std::error_code ec;
    if (directory.empty() || !std::filesystem::is_directory(directory, ec)) {
        return files;
    }

    for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(directory, ec)) {
        if (ec) {
            break;
        }
        if (!entry.is_regular_file(ec)) {
            ec.clear();
            continue;
        }

        OutputDirectoryFile file;
        file.path = entry.path();
        file.lastWriteTime = entry.last_write_time(ec);
        if (ec) {
            ec.clear();
            file.lastWriteTime = {};
        }
        file.size = entry.file_size(ec);
        if (ec) {
            ec.clear();
            file.size = 0;
        }
        files.push_back(std::move(file));
    }
    return files;
}

std::filesystem::path FindDownloadedMediaFile(
    const std::vector<std::filesystem::path>& reportedOutputFiles,
    const std::filesystem::path& outputDirectory,
    const std::vector<OutputDirectoryFile>& beforeDownload
) {
    std::error_code ec;
    for (auto it = reportedOutputFiles.rbegin(); it != reportedOutputFiles.rend(); ++it) {
        if (IsLikelyMediaFile(*it) && std::filesystem::is_regular_file(*it, ec)) {
            return *it;
        }
        ec.clear();
    }

    if (outputDirectory.empty() || !std::filesystem::is_directory(outputDirectory, ec)) {
        return {};
    }

    std::filesystem::path bestPath;
    std::filesystem::file_time_type bestWriteTime = {};
    for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(outputDirectory, ec)) {
        if (ec) {
            break;
        }
        if (!entry.is_regular_file(ec) || !IsLikelyMediaFile(entry.path())) {
            ec.clear();
            continue;
        }

        const std::filesystem::file_time_type lastWriteTime = entry.last_write_time(ec);
        if (ec) {
            ec.clear();
            continue;
        }
        const std::uintmax_t size = entry.file_size(ec);
        if (ec) {
            ec.clear();
            continue;
        }

        const OutputDirectoryFile* before = FindSnapshotEntry(beforeDownload, entry.path());
        const bool isNewOrChanged =
            before == nullptr ||
            before->lastWriteTime != lastWriteTime ||
            before->size != size;
        if (!isNewOrChanged) {
            continue;
        }
        if (bestPath.empty() || lastWriteTime > bestWriteTime) {
            bestPath = entry.path();
            bestWriteTime = lastWriteTime;
        }
    }
    return bestPath;
}

std::filesystem::path FindExistingMediaFileForTask(
    const std::vector<std::filesystem::path>& reportedOutputFiles,
    const std::filesystem::path& outputDirectory,
    const std::wstring& sourceUrl
) {
    std::error_code ec;
    for (const std::filesystem::path& path : reportedOutputFiles) {
        if (IsLikelyMediaFile(path) && std::filesystem::is_regular_file(path, ec)) {
            return path;
        }
        ec.clear();
    }

    const std::wstring videoId = ExtractVideoIdFromUrl(sourceUrl);
    std::filesystem::path found = FindMediaFileByVideoId(outputDirectory, videoId);
    if (!found.empty()) {
        return found;
    }

    for (const std::filesystem::path& path : reportedOutputFiles) {
        found = FindMediaFileByVideoId(path.parent_path(), videoId);
        if (!found.empty()) {
            return found;
        }
    }
    return {};
}

YtDlpProgress ParseYtDlpProgressLine(const std::wstring& line) {
    YtDlpProgress progress;
    std::wstring normalized = line;
    while (!normalized.empty() && iswspace(normalized.front())) {
        normalized.erase(normalized.begin());
    }
    const bool postprocess = normalized.starts_with(L"__YTDLP_POSTPROCESS__");
    if (!postprocess && !normalized.starts_with(kProgressPrefix)) {
        return progress;
    }

    progress.recognized = true;
    std::wstring payload = normalized.substr(postprocess ? std::wcslen(L"__YTDLP_POSTPROCESS__") : std::wcslen(kProgressPrefix));
    if (!payload.empty() && payload.front() == L' ') {
        payload.erase(payload.begin());
    }

    const std::map<std::wstring, std::wstring> values = ParseKeyValues(payload);
    auto get = [&values](const std::wstring& key) -> std::wstring {
        const auto it = values.find(key);
        return it == values.end() ? L"" : it->second;
    };

    progress.rawStatus = get(L"status");
    if (postprocess) {
        progress.recognized = get(L"postprocessor") == L"Merger";
        progress.merging = progress.recognized;
        progress.stage = L"ytdlp.merging";
        progress.durationSeconds = ParseUnsigned(get(L"duration"));
        progress.percent = progress.rawStatus == L"finished" ? 100.0 : (progress.durationSeconds > 0 ? 0.0 : -1.0);
        return progress;
    }
    progress.downloadedBytes = ParseUnsigned(get(L"downloaded"));
    progress.totalBytes = ParseUnsigned(get(L"total"));
    if (progress.totalBytes == 0) {
        progress.totalBytes = ParseUnsigned(get(L"total_estimate"));
        progress.totalBytesEstimated = progress.totalBytes > 0;
    }
    progress.speedBytesPerSecond = ParseUnsigned(get(L"speed"));
    progress.etaSeconds = ParseUnsigned(get(L"eta"));

    if (progress.totalBytes > 0 && progress.downloadedBytes <= progress.totalBytes) {
        progress.percent = (static_cast<double>(progress.downloadedBytes) / static_cast<double>(progress.totalBytes)) * 100.0;
    }
    if (progress.rawStatus == L"finished") {
        progress.percent = 100.0;
        progress.totalBytes = progress.downloadedBytes;
        progress.totalBytesEstimated = false;
        progress.speedBytesPerSecond = 0;
        progress.etaSeconds = 0;
    }

    progress.mediaKind = MediaKindFor(get(L"part"), get(L"vcodec"), get(L"acodec"));
    progress.extension = get(L"ext");
    progress.formatId = get(L"format");
    progress.resolution = ResolutionForHeight(get(L"height"));
    progress.stage = StageFor(progress.rawStatus, progress.mediaKind);
    return progress;
}

YtDlpProgress ParseFfmpegMergeProgressLine(const std::wstring& line, std::uint64_t durationSeconds) {
    YtDlpProgress progress;
    constexpr std::wstring_view prefix = L"out_time_us=";
    if (!line.starts_with(prefix) || durationSeconds == 0) { return progress; }
    const auto value = line.substr(prefix.size());
    if (value.empty() || value.find_first_not_of(L"0123456789") != std::wstring::npos) { return progress; }
    progress.recognized = true;
    progress.merging = true;
    progress.rawStatus = L"processing";
    progress.stage = L"ytdlp.merging";
    progress.durationSeconds = durationSeconds;
    // The final container flush/faststart pass can continue after the last media timestamp.
    progress.percent = std::clamp(static_cast<double>(ParseUnsigned(value)) / (static_cast<double>(durationSeconds) * 10000.0), 0.0, 99.0);
    return progress;
}

YtDlpProcessLine ParseYtDlpProcessLine(const std::wstring& line) {
    YtDlpProcessLine parsed;
    parsed.outputPath = ExtractYtDlpOutputPath(line);
    parsed.progress = ParseYtDlpProgressLine(line);
    return parsed;
}

VideoPreview ParseVideoPreviewJson(const std::string& jsonText) {
    try {
        const nlohmann::json json = nlohmann::json::parse(jsonText);
        return ParsePreviewObject(json);
    } catch (...) {
        return {};
    }
}

VideoPreview ParseYouTubeOEmbedJson(const std::string& jsonText, const std::wstring& url) {
    const auto id = YouTubeVideoId(url);
    if (id.empty()) { return {}; }
    try {
        auto object = nlohmann::json::parse(jsonText);
        if (JsonWide(object, "title").empty()) { return {}; }
        object["id"] = WideToUtf8(id);
        object["webpage_url"] = WideToUtf8(L"https://www.youtube.com/watch?v=" + id);
        object["uploader"] = object.value("author_name", "");
        object["thumbnail"] = object.value("thumbnail_url", "");
        return ParsePreviewObject(object);
    } catch (...) { return {}; }
}

bool IsUsableThumbnail(const std::filesystem::path& path) {
    std::error_code error;
    if (!std::filesystem::is_regular_file(path, error)) { return false; }
    Gdiplus::GdiplusStartupInput input;
    ULONG_PTR token = 0;
    if (Gdiplus::GdiplusStartup(&token, &input, nullptr) != Gdiplus::Ok) { return false; }
    bool valid = false;
    {
        Gdiplus::Image image(path.c_str());
        valid = image.GetLastStatus() == Gdiplus::Ok && image.GetWidth() > 0 && image.GetHeight() > 0;
    }
    Gdiplus::GdiplusShutdown(token);
    return valid;
}

YtDlpClient::YtDlpClient(YtDlpClientOptions options)
    : m_options(std::move(options)) {
}

VideoPreview YtDlpClient::FetchPreview(const std::wstring& url, HANDLE cancelEvent) const {
    const ManagedCookieLease cookies(m_options.cookieSource, m_options.cookiesBrowser, m_options.ytDlpExePath, m_options.logger);
    ProcessRunOptions options;
    options.executable = m_options.ytDlpExePath;
    options.arguments = BuildMetadataArguments(
        url,
        m_options.cookieSource,
        m_options.cookiesBrowser,
        m_options.cookiesPath,
        m_options.denoExePath,
        m_options.logger,
        cookies.path()
    );
    options.timeoutMs = 30000;
    options.cancelEvent = cancelEvent;
    options.onStderrLine = [logger = m_options.logger](const std::wstring& line) { LogBrowserCookieExtraction(logger, line); };

    std::string error = "yt-dlp returned no preview metadata";
    try {
        const ProcessRunResult result = ProcessRunner::Run(options);
        CheckPreviewCanceled(cancelEvent);
        if (result.exitCode == 0) {
            auto preview = ParseVideoPreviewJson(WideToUtf8(result.stdoutText));
            if (!preview.title.empty() || !preview.id.empty() || preview.isPlaylist) {
                if (preview.webpageUrl.empty()) { preview.webpageUrl = url; }
                return preview;
            }
        }
        if (!result.stderrText.empty()) { error = WideToUtf8(result.stderrText).substr(0, 2000); }
        else if (result.timedOut) { error = "yt-dlp preview timed out"; }
    } catch (const std::exception& ex) { error = ex.what(); }
    CheckPreviewCanceled(cancelEvent);
    const auto id = YouTubeVideoId(url);
    if (!id.empty()) {
        try {
            auto preview = ParseYouTubeOEmbedJson(WinHttpClient::GetString(
                L"https://www.youtube.com/oembed?url=https%3A%2F%2Fwww.youtube.com%2Fwatch%3Fv%3D" + id + L"&format=json", cancelEvent, 5000), url);
            if (!preview.title.empty()) { return preview; }
        } catch (const std::exception& ex) { error += std::string("; oEmbed: ") + ex.what(); }
    }
    CheckPreviewCanceled(cancelEvent);
    throw std::runtime_error(error);
}

std::filesystem::path YtDlpClient::CacheThumbnail(const VideoPreview& preview, HANDLE cancelEvent) const {
    const std::filesystem::path target = ThumbnailPathFor(m_options.thumbCacheDir, preview);
    if (target.empty()) {
        return {};
    }

    std::error_code ec;
    CheckPreviewCanceled(cancelEvent);
    if (IsUsableThumbnail(target)) {
        return target;
    }
    std::vector<std::wstring> urls;
    if (!preview.thumbnailUrl.empty()) { urls.push_back(preview.thumbnailUrl); }
    const auto id = YouTubeVideoId(preview.webpageUrl);
    if (!id.empty()) { urls.push_back(L"https://i.ytimg.com/vi/" + id + L"/hqdefault.jpg"); }
    for (const auto& url : preview.thumbnailUrls) {
        if (urls.size() < 4 && std::ranges::find(urls, url) == urls.end()) { urls.push_back(url); }
    }
    std::string error = "thumbnail is not a supported image";
    for (const auto& url : urls) {
        for (int attempt = 0; attempt < 2; ++attempt) {
            CheckPreviewCanceled(cancelEvent);
            try {
                WinHttpClient::DownloadFile(url, target, {}, cancelEvent, 5000);
                if (IsUsableThumbnail(target)) { return target; }
                std::filesystem::remove(target, ec);
                break;
            } catch (const std::exception& ex) { error = ex.what(); }
        }
    }
    CheckPreviewCanceled(cancelEvent);
    throw std::runtime_error(error);
}

namespace {

int AudioTrackKindRank(AudioTrackKind kind) {
    switch (kind) {
    case AudioTrackKind::Original:
        return 0;
    case AudioTrackKind::Dubbed:
        return 1;
    case AudioTrackKind::AutoDubbed:
        return 2;
    case AudioTrackKind::Other:
        return 3;
    case AudioTrackKind::Descriptive:
        return 4;
    }
    return 5;
}

bool HasDuplicateLanguage(const std::vector<AudioTrackInfo>& tracks, const std::wstring& language) {
    size_t count = 0;
    for (const AudioTrackInfo& track : tracks) {
        if (track.language == language && ++count > 1) {
            return true;
        }
    }
    return false;
}

AudioTrackChoice MakeTrackChoice(const AudioTrackInfo& track, const std::vector<AudioTrackInfo>& videoTracks) {
    AudioTrackChoice choice;
    choice.language = track.language;
    choice.kind = track.kind;
    choice.title = FormatAudioTrackMetadataTitle(track);
    choice.disambiguateKind = HasDuplicateLanguage(videoTracks, track.language);
    return choice;
}

std::wstring StripDescSuffix(const std::wstring& language) {
    const std::wstring lower = LowerCopy(language);
    if (lower.size() > 5 && lower.ends_with(L"-desc")) {
        return language.substr(0, language.size() - 5);
    }
    return language;
}

bool IsSelectableDubForLanguage(const AudioTrackInfo& track, const std::wstring& mySubtag) {
    return !mySubtag.empty() &&
        track.kind != AudioTrackKind::Original &&
        track.kind != AudioTrackKind::Descriptive &&
        PrimaryLanguageSubtag(track.language) == mySubtag;
}

} // namespace

std::wstring AudioTrackKindToConfigValue(AudioTrackKind kind) {
    switch (kind) {
    case AudioTrackKind::Original:
        return L"original";
    case AudioTrackKind::Dubbed:
        return L"dubbed";
    case AudioTrackKind::AutoDubbed:
        return L"auto_dubbed";
    case AudioTrackKind::Descriptive:
        return L"descriptive";
    case AudioTrackKind::Other:
    default:
        return L"other";
    }
}

AudioTrackKind AudioTrackKindFromConfigValue(const std::wstring& value) {
    const std::wstring normalized = LowerCopy(value);
    if (normalized == L"original") {
        return AudioTrackKind::Original;
    }
    if (normalized == L"dubbed") {
        return AudioTrackKind::Dubbed;
    }
    if (normalized == L"auto_dubbed") {
        return AudioTrackKind::AutoDubbed;
    }
    if (normalized == L"descriptive") {
        return AudioTrackKind::Descriptive;
    }
    return AudioTrackKind::Other;
}

std::wstring PrimaryLanguageSubtag(const std::wstring& language) {
    const size_t sep = language.find_first_of(L"-_");
    return LowerCopy(sep == std::wstring::npos ? language : language.substr(0, sep));
}

std::wstring Iso639_2LanguageCode(const std::wstring& language) {
    const std::wstring subtag = PrimaryLanguageSubtag(language);
    if (subtag.empty()) {
        return L"und";
    }
    static constexpr std::array<std::pair<std::wstring_view, std::wstring_view>, 62> kTable = {{
        {L"ru", L"rus"}, {L"rus", L"rus"},
        {L"en", L"eng"}, {L"eng", L"eng"},
        {L"de", L"deu"}, {L"ger", L"deu"}, {L"deu", L"deu"},
        {L"es", L"spa"}, {L"fr", L"fra"}, {L"pt", L"por"}, {L"it", L"ita"},
        {L"ja", L"jpn"}, {L"ko", L"kor"}, {L"zh", L"zho"}, {L"ar", L"ara"},
        {L"hi", L"hin"}, {L"tr", L"tur"}, {L"pl", L"pol"}, {L"uk", L"ukr"},
        {L"nl", L"nld"}, {L"sv", L"swe"}, {L"cs", L"ces"}, {L"ro", L"ron"},
        {L"hu", L"hun"}, {L"el", L"ell"}, {L"he", L"heb"}, {L"iw", L"heb"},
        {L"id", L"ind"}, {L"vi", L"vie"}, {L"th", L"tha"}, {L"bn", L"ben"},
        {L"ta", L"tam"}, {L"te", L"tel"}, {L"ml", L"mal"}, {L"mr", L"mar"},
        {L"pa", L"pan"}, {L"ur", L"urd"}, {L"fa", L"fas"}, {L"uz", L"uzb"},
        {L"kk", L"kaz"}, {L"az", L"aze"}, {L"ka", L"kat"}, {L"hy", L"hye"},
        {L"fi", L"fin"}, {L"no", L"nor"}, {L"nb", L"nob"}, {L"da", L"dan"},
        {L"bg", L"bul"}, {L"sr", L"srp"}, {L"hr", L"hrv"}, {L"sk", L"slk"},
        {L"sl", L"slv"}, {L"lt", L"lit"}, {L"lv", L"lav"}, {L"et", L"est"},
        {L"ms", L"msa"}, {L"tl", L"tgl"}, {L"sw", L"swa"}, {L"af", L"afr"},
        {L"ca", L"cat"}, {L"eu", L"eus"}, {L"gl", L"glg"}
    }};
    for (const auto& [code, iso2] : kTable) {
        if (subtag == code) {
            return std::wstring(iso2);
        }
    }
    return subtag;
}

std::wstring NativeLanguageDisplayName(const std::wstring& language) {
    const std::wstring cleaned = StripDescSuffix(language);
    if (cleaned.empty()) {
        return language;
    }

    auto queryLocale = [](const std::wstring& localeName) -> std::wstring {
        wchar_t buffer[128] = {};
        const int length = GetLocaleInfoEx(
            localeName.c_str(),
            LOCALE_SNATIVELANGUAGENAME,
            buffer,
            static_cast<int>(std::size(buffer))
        );
        if (length <= 1) {
            return {};
        }
        std::wstring name(buffer, static_cast<size_t>(length - 1));
        if (!name.empty()) {
            CharUpperBuffW(name.data(), 1);
        }
        return name;
    };

    if (std::wstring name = queryLocale(cleaned); !name.empty()) {
        return name;
    }
    const std::wstring primary = PrimaryLanguageSubtag(cleaned);
    if (!primary.empty() && primary != LowerCopy(cleaned)) {
        if (std::wstring name = queryLocale(primary); !name.empty()) {
            return name;
        }
    }
    return cleaned;
}

std::wstring AudioTrackKindDisplayKey(AudioTrackKind kind) {
    switch (kind) {
    case AudioTrackKind::Original:
        return L"audio_track.original";
    case AudioTrackKind::Dubbed:
        return L"audio_track.dubbed";
    case AudioTrackKind::AutoDubbed:
        return L"audio_track.auto_dubbed";
    case AudioTrackKind::Descriptive:
        return L"audio_track.descriptive";
    case AudioTrackKind::Other:
    default:
        return {};
    }
}

std::wstring FormatAudioTrackMetadataTitle(const AudioTrackInfo& track) {
    const std::wstring languageName = NativeLanguageDisplayName(track.language);
    const std::wstring kindKey = AudioTrackKindDisplayKey(track.kind);
    if (kindKey.empty()) {
        return languageName;
    }
    return languageName + L" (" + Localization::UiText(kindKey) + L")";
}

std::vector<AudioTrackInfo> SortAudioTracksForDisplay(
    const std::vector<AudioTrackInfo>& tracks,
    const std::wstring& myLanguage
) {
    const std::wstring mySubtag = PrimaryLanguageSubtag(myLanguage);
    std::vector<AudioTrackInfo> sorted = tracks;
    std::stable_sort(sorted.begin(), sorted.end(), [&](const AudioTrackInfo& a, const AudioTrackInfo& b) {
        auto group = [&](const AudioTrackInfo& t) -> int {
            if (t.kind == AudioTrackKind::Original) {
                return 0;
            }
            if (IsSelectableDubForLanguage(t, mySubtag)) {
                return 1;
            }
            return 2;
        };
        const int ga = group(a);
        const int gb = group(b);
        if (ga != gb) {
            return ga < gb;
        }
        if (ga == 1) {
            const int ra = AudioTrackKindRank(a.kind);
            const int rb = AudioTrackKindRank(b.kind);
            if (ra != rb) {
                return ra < rb;
            }
        }
        const std::wstring na = LowerCopy(NativeLanguageDisplayName(a.language));
        const std::wstring nb = LowerCopy(NativeLanguageDisplayName(b.language));
        if (na != nb) {
            return na < nb;
        }
        const int ra = AudioTrackKindRank(a.kind);
        const int rb = AudioTrackKindRank(b.kind);
        if (ra != rb) {
            return ra < rb;
        }
        return LowerCopy(a.language) < LowerCopy(b.language);
    });
    return sorted;
}

std::vector<AudioTrackChoice> ResolveAutomaticDubAudioTracks(
    const VideoPreview& preview,
    const std::wstring& myLanguage
) {
    if (preview.audioTracks.size() < 2) {
        return {};
    }
    const std::wstring mySubtag = PrimaryLanguageSubtag(myLanguage);
    if (mySubtag.empty()) {
        return {};
    }

    const AudioTrackInfo* bestDub = nullptr;
    for (const AudioTrackInfo& track : preview.audioTracks) {
        if (!IsSelectableDubForLanguage(track, mySubtag)) {
            continue;
        }
        if (!bestDub || AudioTrackKindRank(track.kind) < AudioTrackKindRank(bestDub->kind)) {
            bestDub = &track;
        }
    }
    if (!bestDub) {
        return {};
    }
    return {MakeTrackChoice(*bestDub, preview.audioTracks)};
}

std::vector<bool> DefaultSingleVideoTrackSelection(
    const std::vector<AudioTrackInfo>& sortedTracks,
    const std::wstring& myLanguage,
    bool audioOnly
) {
    std::vector<bool> selected(sortedTracks.size(), false);
    if (sortedTracks.empty()) {
        return selected;
    }
    if (audioOnly) {
        selected[0] = true;
        return selected;
    }

    const std::wstring mySubtag = PrimaryLanguageSubtag(myLanguage);
    bool selectedOriginal = false;
    size_t bestDubIndex = sortedTracks.size();
    for (size_t i = 0; i < sortedTracks.size(); ++i) {
        if (sortedTracks[i].kind == AudioTrackKind::Original && !selectedOriginal) {
            selected[i] = true;
            selectedOriginal = true;
        } else if (IsSelectableDubForLanguage(sortedTracks[i], mySubtag)) {
            if (bestDubIndex == sortedTracks.size() ||
                AudioTrackKindRank(sortedTracks[i].kind) < AudioTrackKindRank(sortedTracks[bestDubIndex].kind)) {
                bestDubIndex = i;
            }
        }
    }
    if (bestDubIndex < sortedTracks.size()) {
        selected[bestDubIndex] = true;
    }
    if (!selectedOriginal && bestDubIndex == sortedTracks.size()) {
        selected[0] = true;
    }
    return selected;
}

std::vector<AudioTrackChoice> BuildSingleVideoAudioTrackChoices(
    const std::vector<AudioTrackInfo>& sortedTracks,
    const std::vector<bool>& selected
) {
    std::vector<AudioTrackChoice> choices;
    const size_t count = std::min(sortedTracks.size(), selected.size());
    for (size_t i = 0; i < count; ++i) {
        if (selected[i]) {
            choices.push_back(MakeTrackChoice(sortedTracks[i], sortedTracks));
        }
    }
    if (choices.size() == 1 && choices.front().kind == AudioTrackKind::Original) {
        return {};
    }
    return choices;
}

std::vector<PlaylistAudioTrackOption> BuildPlaylistAudioTrackOptions(
    const std::vector<VideoPreview>& entries,
    const std::wstring& myLanguage
) {
    const bool anyMultiTrack = std::any_of(
        entries.begin(),
        entries.end(),
        [](const VideoPreview& entry) { return entry.audioTracks.size() >= 2; }
    );
    if (!anyMultiTrack) {
        return {};
    }

    std::vector<PlaylistAudioTrackOption> options;
    options.push_back(PlaylistAudioTrackOption{
        true,
        L"",
        AudioTrackKind::Original,
        L"",
        entries.size(),
        entries.size()
    });

    using GroupKey = std::pair<std::wstring, AudioTrackKind>;
    std::map<GroupKey, PlaylistAudioTrackOption> grouped;
    for (const VideoPreview& entry : entries) {
        if (entry.audioTracks.size() < 2) {
            continue;
        }
        std::set<GroupKey> seenInEntry;
        for (const AudioTrackInfo& track : entry.audioTracks) {
            if (track.kind == AudioTrackKind::Original) {
                continue;
            }
            const std::wstring subtag = PrimaryLanguageSubtag(track.language);
            if (subtag.empty()) {
                continue;
            }
            const GroupKey key{subtag, track.kind};
            if (!seenInEntry.insert(key).second) {
                continue;
            }
            auto it = grouped.find(key);
            if (it == grouped.end()) {
                grouped.emplace(key, PlaylistAudioTrackOption{
                    false,
                    subtag,
                    track.kind,
                    track.language,
                    1,
                    entries.size()
                });
            } else {
                ++it->second.videoCount;
            }
        }
    }

    std::vector<PlaylistAudioTrackOption> dubOptions;
    dubOptions.reserve(grouped.size());
    for (auto& [key, option] : grouped) {
        dubOptions.push_back(std::move(option));
    }

    const std::wstring mySubtag = PrimaryLanguageSubtag(myLanguage);
    std::stable_sort(dubOptions.begin(), dubOptions.end(), [&](const PlaylistAudioTrackOption& a, const PlaylistAudioTrackOption& b) {
        const bool aMine = !mySubtag.empty() && a.primaryLanguage == mySubtag && a.kind != AudioTrackKind::Descriptive;
        const bool bMine = !mySubtag.empty() && b.primaryLanguage == mySubtag && b.kind != AudioTrackKind::Descriptive;
        if (aMine != bMine) {
            return aMine;
        }
        if (aMine && bMine) {
            const int ra = AudioTrackKindRank(a.kind);
            const int rb = AudioTrackKindRank(b.kind);
            if (ra != rb) {
                return ra < rb;
            }
        }
        const std::wstring na = LowerCopy(NativeLanguageDisplayName(a.sampleLanguage));
        const std::wstring nb = LowerCopy(NativeLanguageDisplayName(b.sampleLanguage));
        if (na != nb) {
            return na < nb;
        }
        const int ra = AudioTrackKindRank(a.kind);
        const int rb = AudioTrackKindRank(b.kind);
        if (ra != rb) {
            return ra < rb;
        }
        return a.primaryLanguage < b.primaryLanguage;
    });

    for (PlaylistAudioTrackOption& option : dubOptions) {
        options.push_back(std::move(option));
    }
    return options;
}

std::vector<bool> DefaultPlaylistTrackSelection(
    const std::vector<PlaylistAudioTrackOption>& options,
    const std::wstring& myLanguage
) {
    std::vector<bool> selected(options.size(), false);
    if (options.empty()) {
        return selected;
    }

    const std::wstring mySubtag = PrimaryLanguageSubtag(myLanguage);
    size_t bestDubIndex = options.size();
    for (size_t i = 0; i < options.size(); ++i) {
        if (options[i].isOriginal) {
            selected[i] = true;
        } else if (!mySubtag.empty() &&
                   options[i].primaryLanguage == mySubtag &&
                   options[i].kind != AudioTrackKind::Descriptive) {
            if (bestDubIndex == options.size() ||
                AudioTrackKindRank(options[i].kind) < AudioTrackKindRank(options[bestDubIndex].kind)) {
                bestDubIndex = i;
            }
        }
    }
    if (bestDubIndex < options.size()) {
        selected[bestDubIndex] = true;
    }
    return selected;
}

std::vector<AudioTrackChoice> ResolvePlaylistEntryAudioTracks(
    const VideoPreview& entry,
    const std::vector<PlaylistAudioTrackOption>& options,
    const std::vector<bool>& selected
) {
    if (entry.audioTracks.size() < 2) {
        return {};
    }

    std::vector<AudioTrackChoice> choices;
    const size_t count = std::min(options.size(), selected.size());
    for (size_t i = 0; i < count; ++i) {
        if (!selected[i]) {
            continue;
        }
        const PlaylistAudioTrackOption& option = options[i];
        if (option.isOriginal) {
            for (const AudioTrackInfo& track : entry.audioTracks) {
                if (track.kind == AudioTrackKind::Original) {
                    const AudioTrackChoice choice = MakeTrackChoice(track, entry.audioTracks);
                    if (std::ranges::find(choices, choice) == choices.end()) {
                        choices.push_back(choice);
                    }
                    break;
                }
            }
        } else {
            for (const AudioTrackInfo& track : entry.audioTracks) {
                if (track.kind != AudioTrackKind::Original &&
                    track.kind == option.kind &&
                    PrimaryLanguageSubtag(track.language) == option.primaryLanguage) {
                    const AudioTrackChoice choice = MakeTrackChoice(track, entry.audioTracks);
                    if (std::ranges::find(choices, choice) == choices.end()) {
                        choices.push_back(choice);
                    }
                    break;
                }
            }
        }
    }

    if (choices.empty() || (choices.size() == 1 && choices.front().kind == AudioTrackKind::Original)) {
        return {};
    }
    return choices;
}
