#include "DownloadQueueStore.h"

#include "AppPaths.h"
#include "BackendText.h"
#include "Config.h"

#include <nlohmann/json.hpp>

#include <fstream>
#include <atomic>
#include <optional>
#include <stdexcept>
#include <system_error>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace {

std::string PathToJsonString(const std::filesystem::path& path) {
    return PathToUtf8(path);
}

std::filesystem::path PathFromJsonString(const nlohmann::json& json, const char* key) {
    const auto it = json.find(key);
    if (it == json.end() || !it->is_string()) {
        return {};
    }
    return PathFromUtf8(it->get<std::string>());
}

std::wstring WStringFromJson(const nlohmann::json& json, const char* key, const std::wstring& fallback = L"") {
    const auto it = json.find(key);
    if (it == json.end() || !it->is_string()) {
        return fallback;
    }
    return Utf8ToWide(it->get<std::string>());
}

std::wstring NormalizeSponsorBlockMode(const std::wstring& value) {
    if (value == L"sponsor" || value == L"sponsor_selfpromo") {
        return value;
    }
    return L"off";
}

std::uint64_t UInt64FromJson(const nlohmann::json& json, const char* key) {
    const auto it = json.find(key);
    if (it == json.end() || !it->is_number_unsigned()) {
        return 0;
    }
    return it->get<std::uint64_t>();
}

double DoubleFromJson(const nlohmann::json& json, const char* key) {
    const auto it = json.find(key);
    if (it == json.end() || !it->is_number()) {
        return 0.0;
    }
    return it->get<double>();
}

bool BoolFromJson(const nlohmann::json& json, const char* key) {
    const auto it = json.find(key);
    return it != json.end() && it->is_boolean() && it->get<bool>();
}

std::string StateToString(DownloadTaskState state) {
    switch (state) {
    case DownloadTaskState::Queued:
        return "Queued";
    case DownloadTaskState::Preparing:
        return "Preparing";
    case DownloadTaskState::Downloading:
        return "Downloading";
    case DownloadTaskState::Merging:
        return "Merging";
    case DownloadTaskState::Completed:
        return "Completed";
    case DownloadTaskState::Failed:
        return "Failed";
    case DownloadTaskState::Canceled:
        return "Canceled";
    }
    return "Canceled";
}

DownloadTaskState StateFromString(const std::string& state) {
    if (state == "Queued") {
        return DownloadTaskState::Queued;
    }
    if (state == "Preparing") {
        return DownloadTaskState::Preparing;
    }
    if (state == "Downloading") {
        return DownloadTaskState::Downloading;
    }
    if (state == "Merging") {
        return DownloadTaskState::Merging;
    }
    if (state == "Completed") {
        return DownloadTaskState::Completed;
    }
    if (state == "Failed") {
        return DownloadTaskState::Failed;
    }
    return DownloadTaskState::Canceled;
}

nlohmann::json PathArrayToJson(const std::vector<std::filesystem::path>& paths) {
    nlohmann::json array = nlohmann::json::array();
    for (const std::filesystem::path& path : paths) {
        array.push_back(PathToJsonString(path));
    }
    return array;
}

std::vector<std::filesystem::path> PathArrayFromJson(const nlohmann::json& json, const char* key) {
    std::vector<std::filesystem::path> paths;
    const auto it = json.find(key);
    if (it == json.end() || !it->is_array()) {
        return paths;
    }
    for (const nlohmann::json& item : *it) {
        if (item.is_string()) {
            paths.push_back(PathFromUtf8(item.get<std::string>()));
        }
    }
    return paths;
}

nlohmann::json AudioTracksToJson(const std::vector<AudioTrackChoice>& tracks) {
    nlohmann::json array = nlohmann::json::array();
    for (const AudioTrackChoice& track : tracks) {
        nlohmann::json item;
        item["language"] = WideToUtf8(track.language);
        item["kind"] = WideToUtf8(AudioTrackKindToConfigValue(track.kind));
        item["title"] = WideToUtf8(track.title);
        if (track.disambiguateKind) {
            item["disambiguate_kind"] = true;
        }
        array.push_back(std::move(item));
    }
    return array;
}

std::vector<AudioTrackChoice> AudioTracksFromJson(const nlohmann::json& json, const char* key) {
    std::vector<AudioTrackChoice> tracks;
    const auto it = json.find(key);
    if (it == json.end() || !it->is_array()) {
        return tracks;
    }
    for (const nlohmann::json& item : *it) {
        if (!item.is_object()) {
            continue;
        }
        AudioTrackChoice track;
        track.language = WStringFromJson(item, "language");
        if (track.language.empty()) {
            continue;
        }
        track.kind = AudioTrackKindFromConfigValue(WStringFromJson(item, "kind"));
        track.title = WStringFromJson(item, "title");
        track.disambiguateKind = BoolFromJson(item, "disambiguate_kind");
        tracks.push_back(std::move(track));
    }
    return tracks;
}

nlohmann::json TaskToJson(const DownloadTaskSnapshot& task) {
    nlohmann::json json;
    json["id"] = task.id;
    json["yt_dlp_exe_path"] = PathToJsonString(task.request.ytDlpExePath);
    json["url"] = WideToUtf8(task.request.url);
    json["output_directory"] = PathToJsonString(task.request.outputDirectory);
    json["cookie_source"] = WideToUtf8(NormalizeCookieSource(task.request.cookieSource));
    json["cookies_browser"] = WideToUtf8(NormalizeCookieBrowser(task.request.cookiesBrowser));
    json["cookies_path"] = PathToJsonString(task.request.cookiesPath);
    json["ffmpeg_exe_path"] = PathToJsonString(task.request.ffmpegExePath);
    json["deno_exe_path"] = PathToJsonString(task.request.denoExePath);
    json["quality"] = WideToUtf8(task.request.quality);
    json["container"] = WideToUtf8(task.request.container);
    json["sponsorblock_mode"] = WideToUtf8(task.request.sponsorBlockMode);
    json["ffmpeg_available"] = task.request.ffmpegAvailable;
    if (!task.request.audioTracks.empty()) {
        json["audio_tracks"] = AudioTracksToJson(task.request.audioTracks);
    }
    json["title"] = WideToUtf8(task.title);
    json["thumbnail_path"] = PathToJsonString(task.thumbnailPath);
    json["state"] = StateToString(task.state);
    json["percent"] = task.percent;
    json["status_text"] = WideToUtf8(task.statusText);
    json["error_text"] = WideToUtf8(task.errorText);
    json["downloaded_bytes"] = task.downloadedBytes;
    json["total_bytes"] = task.totalBytes;
    json["total_bytes_estimated"] = task.totalBytesEstimated;
    json["speed_bytes_per_second"] = task.speedBytesPerSecond;
    json["eta_seconds"] = task.etaSeconds;
    json["duration_seconds"] = task.durationSeconds;
    json["media_kind"] = WideToUtf8(task.mediaKind);
    json["format_id"] = WideToUtf8(task.formatId);
    json["extension"] = WideToUtf8(task.extension);
    json["resolution"] = WideToUtf8(task.resolution);
    json["output_files"] = PathArrayToJson(task.outputFiles);
    return json;
}

std::optional<DownloadTaskSnapshot> TaskFromJson(const nlohmann::json& json) {
    if (!json.is_object()) {
        return std::nullopt;
    }
    const auto id = json.find("id");
    const auto url = json.find("url");
    if (id == json.end() || !id->is_number_integer() || id->get<int>() <= 0 ||
        url == json.end() || !url->is_string() || url->get<std::string>().empty()) {
        return std::nullopt;
    }

    DownloadTaskSnapshot task;
    task.id = id->get<int>();
    task.request.ytDlpExePath = PathFromJsonString(json, "yt_dlp_exe_path");
    task.request.url = Utf8ToWide(url->get<std::string>());
    task.request.outputDirectory = PathFromJsonString(json, "output_directory");
    task.request.cookieSource = NormalizeCookieSource(
        WStringFromJson(json, "cookie_source", L"off")
    );
    task.request.cookiesBrowser = NormalizeCookieBrowser(
        WStringFromJson(json, "cookies_browser")
    );
    task.request.cookiesPath = PathFromJsonString(json, "cookies_path");
    task.request.ffmpegExePath = PathFromJsonString(json, "ffmpeg_exe_path");
    task.request.denoExePath = PathFromJsonString(json, "deno_exe_path");
    if (task.request.denoExePath.empty() && !task.request.ytDlpExePath.empty()) {
        // Tasks queued by 1.4.0 have no Deno path; it then lived next to yt-dlp in tools/.
        task.request.denoExePath =
            AppPaths(task.request.ytDlpExePath.parent_path().parent_path().parent_path()).localDenoExePath();
    }
    task.request.quality = WStringFromJson(json, "quality", L"max");
    task.request.container = WStringFromJson(json, "container", L"auto");
    task.request.sponsorBlockMode = NormalizeSponsorBlockMode(
        WStringFromJson(json, "sponsorblock_mode", L"off")
    );
    task.request.ffmpegAvailable = BoolFromJson(json, "ffmpeg_available");
    task.request.audioTracks = AudioTracksFromJson(json, "audio_tracks");
    task.title = WStringFromJson(json, "title");
    task.thumbnailPath = PathFromJsonString(json, "thumbnail_path");
    task.state = StateFromString(json.value("state", "Canceled"));
    task.percent = DoubleFromJson(json, "percent");
    task.statusText = WStringFromJson(json, "status_text");
    task.errorText = WStringFromJson(json, "error_text");
    task.downloadedBytes = UInt64FromJson(json, "downloaded_bytes");
    task.totalBytes = UInt64FromJson(json, "total_bytes");
    task.totalBytesEstimated = BoolFromJson(json, "total_bytes_estimated");
    task.speedBytesPerSecond = UInt64FromJson(json, "speed_bytes_per_second");
    task.etaSeconds = UInt64FromJson(json, "eta_seconds");
    task.durationSeconds = UInt64FromJson(json, "duration_seconds");
    task.mediaKind = WStringFromJson(json, "media_kind");
    task.formatId = WStringFromJson(json, "format_id");
    task.extension = WStringFromJson(json, "extension");
    task.resolution = WStringFromJson(json, "resolution");
    task.outputFiles = PathArrayFromJson(json, "output_files");
    return task;
}

void ReplaceQueueStoreFile(const std::filesystem::path& tmpPath, const std::filesystem::path& storePath) {
    DWORD error = ERROR_SUCCESS;
    for (DWORD attempt = 0; attempt < 5; ++attempt) {
        if (MoveFileExW(tmpPath.c_str(), storePath.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            return;
        }
        error = GetLastError();
        if (attempt == 4 || (error != ERROR_SHARING_VIOLATION && error != ERROR_LOCK_VIOLATION && error != ERROR_ACCESS_DENIED)) {
            break;
        }
        Sleep(20U << attempt);
    }
    wchar_t message[512] = {};
    FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, error, 0, message, 512, nullptr);
    throw std::runtime_error("failed to replace queue store file (Win32 error " + std::to_string(error) + "): " + WideToUtf8(message));
}

} // namespace

std::vector<DownloadTaskSnapshot> DownloadQueueStore::Load(const AppPaths& paths) {
    std::ifstream in(paths.downloadQueuePath(), std::ios::binary);
    if (!in) {
        return {};
    }

    const nlohmann::json root = nlohmann::json::parse(in, nullptr, true, true);
    if (!root.is_object() || root.value("version", 0) != 1) {
        return {};
    }

    const auto tasks = root.find("tasks");
    if (tasks == root.end() || !tasks->is_array()) {
        return {};
    }

    std::vector<DownloadTaskSnapshot> result;
    for (const nlohmann::json& item : *tasks) {
        try {
            std::optional<DownloadTaskSnapshot> task = TaskFromJson(item);
            if (task) {
                result.push_back(std::move(*task));
            }
        } catch (...) {
        }
    }
    return result;
}

void DownloadQueueStore::Save(const AppPaths& paths, const std::vector<DownloadTaskSnapshot>& tasks) {
    std::error_code ec;
    std::filesystem::create_directories(paths.stuffDir(), ec);
    if (ec) {
        throw std::runtime_error("failed to create queue store directory");
    }

    nlohmann::json root;
    root["version"] = 1;
    root["tasks"] = nlohmann::json::array();
    for (const DownloadTaskSnapshot& task : tasks) {
        root["tasks"].push_back(TaskToJson(task));
    }

    static std::atomic<std::uint64_t> sequence = 0;
    const std::filesystem::path tmpPath = paths.downloadQueuePath().wstring() + L".tmp." +
        std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(sequence.fetch_add(1));
    try {
        std::ofstream out(tmpPath, std::ios::binary | std::ios::trunc);
        if (!out) {
            throw std::runtime_error("failed to open temporary queue store file");
        }
        out << root.dump(2);
        out << "\n";
        out.close();
        if (!out) { throw std::runtime_error("failed to write temporary queue store file"); }
        ReplaceQueueStoreFile(tmpPath, paths.downloadQueuePath());
    } catch (...) {
        std::filesystem::remove(tmpPath, ec);
        throw;
    }
}
