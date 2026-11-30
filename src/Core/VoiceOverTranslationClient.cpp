#include "VoiceOverTranslationClient.h"

#include "PostProcessingFileOps.h"
#include "ProcessRunner.h"
#include "YtDlpClient.h"

#include <algorithm>
#include <cwctype>
#include <iomanip>
#include <sstream>
#include <system_error>
#include <utility>

namespace {

bool IsRegularFile(const std::filesystem::path& path) {
    std::error_code ec;
    return !path.empty() && std::filesystem::is_regular_file(path, ec);
}

std::wstring LowerCopy(std::wstring value) {
    std::transform(value.begin(), value.end(), value.begin(), [](wchar_t ch) {
        return static_cast<wchar_t>(std::towlower(ch));
    });
    return value;
}

std::wstring SafeLanguageForFile(std::wstring language) {
    std::wstring out;
    out.reserve(language.size());
    for (wchar_t ch : language) {
        if ((ch >= L'0' && ch <= L'9') ||
            (ch >= L'a' && ch <= L'z') ||
            (ch >= L'A' && ch <= L'Z') ||
            ch == L'-' ||
            ch == L'_') {
            out.push_back(static_cast<wchar_t>(std::towlower(ch)));
        }
    }
    return out.empty() ? L"ru" : out;
}

std::wstring LanguageMetadataCode(const std::wstring& language) {
    return Iso639_2LanguageCode(SafeLanguageForFile(language));
}

std::wstring LanguageTitle(const std::wstring& language) {
    const std::wstring lang = SafeLanguageForFile(language);
    if (lang == L"ru" || lang == L"rus") {
        return L"Russian";
    }
    if (lang == L"en" || lang == L"eng") {
        return L"English";
    }
    if (lang == L"de" || lang == L"ger" || lang == L"deu") {
        return L"German";
    }
    return lang;
}

std::wstring VolumeValue(int originalVolumePercent) {
    const double value = static_cast<double>(std::clamp(originalVolumePercent, 0, 100)) / 100.0;
    std::wostringstream stream;
    stream << std::fixed << std::setprecision(2) << value;
    std::wstring text = stream.str();
    while (text.size() > 1 && text.back() == L'0') {
        text.pop_back();
    }
    if (!text.empty() && text.back() == L'.') {
        text.pop_back();
    }
    return text.empty() ? L"0" : text;
}

std::filesystem::path PathWithSuffix(
    const std::filesystem::path& parent,
    const std::wstring& stem,
    const std::wstring& suffix,
    const std::wstring& extension
) {
    return parent / (stem + suffix + extension);
}

std::wstring TrimWhitespace(const std::wstring& text) {
    size_t begin = 0;
    while (begin < text.size() && std::iswspace(text[begin])) {
        ++begin;
    }

    size_t end = text.size();
    while (end > begin && std::iswspace(text[end - 1])) {
        --end;
    }
    return text.substr(begin, end - begin);
}

std::wstring LastNonEmptyLine(const std::wstring& text) {
    size_t end = text.size();
    while (end > 0) {
        const size_t newline = text.rfind(L'\n', end - 1);
        const size_t begin = newline == std::wstring::npos ? 0 : newline + 1;
        const std::wstring line = TrimWhitespace(text.substr(begin, end - begin));
        if (!line.empty()) {
            return line;
        }
        if (newline == std::wstring::npos) {
            break;
        }
        end = newline;
    }
    return {};
}

std::wstring ProcessErrorSummary(const ProcessRunResult& result, const std::wstring& fallback) {
    std::wstring summary = LastNonEmptyLine(result.stderrText);
    if (!summary.empty()) {
        return summary;
    }
    summary = LastNonEmptyLine(result.stdoutText);
    if (!summary.empty()) {
        return summary;
    }
    return fallback;
}

VoiceOverTranslationResult Failed(std::wstring errorText) {
    VoiceOverTranslationResult result;
    result.errorText = std::move(errorText);
    return result;
}

VoiceOverTranslationResult Canceled(std::vector<std::filesystem::path> cleanupPaths) {
    std::error_code ec;
    for (const std::filesystem::path& path : cleanupPaths) {
        std::filesystem::remove(path, ec);
        ec.clear();
    }

    VoiceOverTranslationResult result;
    result.canceled = true;
    result.errorText = L"app.canceled";
    return result;
}

void EmitVoiceOverProgress(
    const VoiceOverTranslationCallbacks& callbacks,
    double percent,
    const std::wstring& status
) {
    if (callbacks.onProgress) {
        callbacks.onProgress(std::clamp(percent, 0.0, 100.0), status);
    }
    if (callbacks.onStatus) {
        callbacks.onStatus(status);
    }
}

} // namespace

VoiceOverTranslationPaths BuildVoiceOverPaths(
    const std::filesystem::path& mediaPath,
    const std::filesystem::path& tempDirectory,
    const std::wstring& language
) {
    const std::wstring stem = mediaPath.stem().wstring();
    const std::wstring suffix = L".vot." + SafeLanguageForFile(language);
    const std::wstring extension = mediaPath.extension().wstring().empty()
        ? L".mp4"
        : mediaPath.extension().wstring();

    VoiceOverTranslationPaths paths;
    paths.tempAudioPath = PathWithSuffix(tempDirectory, stem, suffix, L".mp3");
    paths.finalAudioPath = PathWithSuffix(mediaPath.parent_path(), stem, suffix, L".mp3");
    paths.tempVideoPath = PathWithSuffix(tempDirectory, stem, suffix, extension);
    paths.finalVideoPath = mediaPath;
    paths.uploadAudioPath = PathWithSuffix(tempDirectory, stem, L".vot-upload", L".webm");
    return paths;
}

std::wstring VoiceOverAudioCodecForOutput(const std::filesystem::path& outputVideoPath) {
    std::wstring extension = outputVideoPath.extension().wstring();
    std::transform(extension.begin(), extension.end(), extension.begin(), [](wchar_t ch) {
        return static_cast<wchar_t>(std::towlower(ch));
    });
    return extension == L".webm" ? L"libopus" : L"aac";
}

std::vector<std::wstring> BuildVotHelperTranslateArguments(
    const VoiceOverTranslationRequest& request,
    const std::filesystem::path& outputAudioPath,
    const std::filesystem::path& uploadAudioPath
) {
    std::vector<std::wstring> args = {
        L"translate",
        L"--url",
        request.youtubeUrl,
        L"--source-lang",
        request.sourceLanguage.empty() ? L"auto" : request.sourceLanguage,
        L"--target-lang",
        SafeLanguageForFile(request.targetLanguage),
        L"--timeout",
        std::to_wstring(std::max(1, request.timeoutSeconds)),
        L"--output",
        outputAudioPath.wstring(),
        L"--force"
    };
    if (UsesLivelyVoice(request)) {
        args.push_back(L"--lively-voice");
    }
    if (!uploadAudioPath.empty()) {
        args.push_back(L"--audio-file");
        args.push_back(uploadAudioPath.wstring());
    }
    return args;
}

std::vector<std::wstring> BuildVotUploadAudioArguments(
    const std::filesystem::path& mediaPath,
    const std::filesystem::path& uploadAudioPath
) {
    // Mono 48k Opus: Yandex only needs speech, and a 20-minute video stays under 8 MB.
    return {
        L"-y",
        L"-i",
        mediaPath.wstring(),
        L"-vn",
        L"-map",
        L"0:a:0",
        L"-ac",
        L"1",
        L"-c:a",
        L"libopus",
        L"-b:a",
        L"48k",
        uploadAudioPath.wstring()
    };
}

bool UsesLivelyVoice(const VoiceOverTranslationRequest& request) {
    // VOT offers lively voices only for translation into Russian.
    return request.livelyVoice && !request.yandexToken.empty() && SafeLanguageForFile(request.targetLanguage) == L"ru";
}

std::wstring ParseStreamLanguageFromLine(const std::wstring& line, size_t audioTagPos) {
    const size_t closeParen = line.rfind(L')', audioTagPos);
    if (closeParen == std::wstring::npos) {
        return {};
    }
    const size_t openParen = line.rfind(L'(', closeParen);
    if (openParen == std::wstring::npos || openParen + 1 >= closeParen) {
        return {};
    }
    return TrimWhitespace(line.substr(openParen + 1, closeParen - openParen - 1));
}

bool IsExistingVotTrackForLanguage(const MediaAudioStreamInfo& stream, const std::wstring& targetLanguage) {
    const std::wstring targetIso = LanguageMetadataCode(targetLanguage);
    const std::wstring expectedTitle = LowerCopy(VotAudioTrackTitle(targetLanguage));
    const std::wstring legacyTitle = LowerCopy(L"VOT " + LanguageTitle(targetLanguage));

    auto matchesLabel = [&](const std::wstring& raw) {
        const std::wstring label = LowerCopy(TrimWhitespace(raw));
        if (label.empty()) {
            return false;
        }
        if (label == expectedTitle || label == legacyTitle) {
            return true;
        }
        const bool isVotLabel = label.find(L"(vot)") != std::wstring::npos || label.starts_with(L"vot ");
        if (!isVotLabel) {
            return false;
        }
        return stream.language.empty() || Iso639_2LanguageCode(stream.language) == targetIso;
    };

    return matchesLabel(stream.title) || matchesLabel(stream.handlerName);
}

size_t AppendPreservedAudioStreamMaps(
    std::vector<std::wstring>& args,
    const std::vector<MediaAudioStreamInfo>& existingAudioStreams,
    const std::wstring& targetLanguage
) {
    std::vector<size_t> keptIndices;
    keptIndices.reserve(existingAudioStreams.size());
    for (const MediaAudioStreamInfo& stream : existingAudioStreams) {
        if (!IsExistingVotTrackForLanguage(stream, targetLanguage)) {
            keptIndices.push_back(stream.audioIndex);
        }
    }

    if (keptIndices.size() == existingAudioStreams.size()) {
        args.push_back(L"-map");
        args.push_back(L"0:a?");
    } else {
        for (size_t index : keptIndices) {
            args.push_back(L"-map");
            args.push_back(L"0:a:" + std::to_wstring(index));
        }
    }
    return keptIndices.size();
}

void AppendVoiceOverAudioCodecAndMetadata(
    std::vector<std::wstring>& args,
    const std::filesystem::path& outputVideoPath,
    const std::wstring& language,
    size_t outputAudioIndex
) {
    const std::wstring codec = VoiceOverAudioCodecForOutput(outputVideoPath);
    if (codec == L"libopus") {
        args.push_back(L"-c:a");
        args.push_back(codec);
    } else {
        // Copy existing YouTube tracks losslessly and encode only the added/replaced VOT track.
        args.push_back(L"-c:a");
        args.push_back(L"copy");
        args.push_back(L"-c:a:" + std::to_wstring(outputAudioIndex));
        args.push_back(codec);
    }

    const std::wstring indexText = std::to_wstring(outputAudioIndex);
    const std::wstring metaKey = L"-metadata:s:a:" + indexText;
    const std::wstring votTitle = VotAudioTrackTitle(language);
    args.push_back(metaKey);
    args.push_back(L"language=" + LanguageMetadataCode(language));
    args.push_back(metaKey);
    args.push_back(L"title=" + votTitle);
    // MP4 ignores stream `title` and displays `handler_name` in players.
    args.push_back(metaKey);
    args.push_back(L"handler_name=" + votTitle);
    args.push_back(L"-disposition:a:" + indexText);
    args.push_back(L"0");
}

std::vector<MediaAudioStreamInfo> ParseAudioStreamsFromFfmpegOutput(const std::wstring& ffmpegOutput) {
    std::vector<MediaAudioStreamInfo> streams;
    bool inAudioStream = false;
    size_t pos = 0;
    while (pos < ffmpegOutput.size()) {
        size_t end = ffmpegOutput.find(L'\n', pos);
        if (end == std::wstring::npos) {
            end = ffmpegOutput.size();
        }
        const std::wstring line = ffmpegOutput.substr(pos, end - pos);
        pos = end + 1;

        if (line.find(L"Output #") != std::wstring::npos) {
            break;
        }
        if (line.find(L"Stream #0:") != std::wstring::npos) {
            const size_t audioPos = line.find(L": Audio:");
            if (audioPos != std::wstring::npos) {
                MediaAudioStreamInfo info;
                info.audioIndex = streams.size();
                info.language = ParseStreamLanguageFromLine(line, audioPos);
                streams.push_back(std::move(info));
                inAudioStream = true;
            } else {
                inAudioStream = false;
            }
            continue;
        }
        if (line.find(L"Chapter #") != std::wstring::npos || line.find(L"Input #") != std::wstring::npos) {
            inAudioStream = false;
            continue;
        }
        if (!inAudioStream || streams.empty()) {
            continue;
        }

        const std::wstring trimmed = TrimWhitespace(line);
        const size_t colon = trimmed.find(L':');
        if (colon == std::wstring::npos) {
            continue;
        }
        const std::wstring key = LowerCopy(TrimWhitespace(trimmed.substr(0, colon)));
        const std::wstring value = TrimWhitespace(trimmed.substr(colon + 1));
        if (key == L"title") {
            streams.back().title = value;
        } else if (key == L"handler_name") {
            streams.back().handlerName = value;
        }
    }
    return streams;
}

size_t CountAudioStreamsFromFfmpegOutput(const std::wstring& ffmpegOutput) {
    return ParseAudioStreamsFromFfmpegOutput(ffmpegOutput).size();
}

std::wstring VotAudioTrackTitle(const std::wstring& language) {
    return NativeLanguageDisplayName(SafeLanguageForFile(language)) + L" (VOT)";
}

std::vector<MediaAudioStreamInfo> ProbeMediaAudioStreams(
    const std::filesystem::path& ffmpegExePath,
    const std::filesystem::path& mediaPath,
    HANDLE cancelEvent
) {
    ProcessRunOptions probe;
    probe.executable = ffmpegExePath;
    probe.arguments = {L"-hide_banner", L"-i", mediaPath.wstring()};
    probe.timeoutMs = 15000;
    probe.cancelEvent = cancelEvent;
    const ProcessRunResult result = ProcessRunner::Run(probe);
    const std::wstring combined = result.stderrText + L"\n" + result.stdoutText;
    if (combined.find(L"Input #0") == std::wstring::npos) {
        return {MediaAudioStreamInfo{0}};
    }
    return ParseAudioStreamsFromFfmpegOutput(combined);
}

std::vector<std::wstring> BuildVoiceOverAudioTrackArguments(
    const std::filesystem::path& mediaPath,
    const std::filesystem::path& translationAudioPath,
    const std::filesystem::path& outputVideoPath,
    const std::wstring& language,
    const std::vector<MediaAudioStreamInfo>& existingAudioStreams
) {
    std::vector<std::wstring> args = {
        L"-y",
        L"-i",
        mediaPath.wstring(),
        L"-i",
        translationAudioPath.wstring(),
        L"-map",
        L"0:v"
    };
    const size_t votOutputIndex = AppendPreservedAudioStreamMaps(args, existingAudioStreams, language);
    args.push_back(L"-map");
    args.push_back(L"1:a");
    args.push_back(L"-c:v");
    args.push_back(L"copy");
    AppendVoiceOverAudioCodecAndMetadata(args, outputVideoPath, language, votOutputIndex);
    args.push_back(outputVideoPath.wstring());
    return args;
}

std::vector<std::wstring> BuildVoiceOverMixArguments(
    const std::filesystem::path& mediaPath,
    const std::filesystem::path& translationAudioPath,
    const std::filesystem::path& outputVideoPath,
    int originalVolumePercent,
    const std::wstring& language,
    const std::vector<MediaAudioStreamInfo>& existingAudioStreams
) {
    std::vector<std::wstring> args = {
        L"-y",
        L"-i",
        mediaPath.wstring(),
        L"-i",
        translationAudioPath.wstring(),
        L"-filter_complex",
        L"[0:a:0]volume=" + VolumeValue(originalVolumePercent) + L"[orig];[orig][1:a]amix=inputs=2:duration=first[a]",
        L"-map",
        L"0:v"
    };
    const size_t votOutputIndex = AppendPreservedAudioStreamMaps(args, existingAudioStreams, language);
    args.push_back(L"-map");
    args.push_back(L"[a]");
    args.push_back(L"-c:v");
    args.push_back(L"copy");
    AppendVoiceOverAudioCodecAndMetadata(args, outputVideoPath, language, votOutputIndex);
    args.push_back(outputVideoPath.wstring());
    return args;
}

VoiceOverTranslationResult VoiceOverTranslationClient::Translate(
    const VoiceOverTranslationRequest& request,
    const VoiceOverTranslationCallbacks& callbacks,
    HANDLE cancelEvent
) {
    if (!IsRegularFile(request.mediaPath)) {
        return Failed(L"voiceover.file_for_translation_not_found");
    }
    if (!IsRegularFile(request.votExePath)) {
        return Failed(L"transcription.vot_helper_exe_not_found");
    }
    if (request.youtubeUrl.empty()) {
        return Failed(L"transcription.video_url_is_unavailable");
    }
    if (request.ffmpegMode != VoiceOverFfmpegMode::Off && !IsRegularFile(request.ffmpegExePath)) {
        return Failed(L"dialog.ffmpeg_not_found");
    }

    std::error_code ec;
    std::filesystem::create_directories(request.tempDirectory, ec);
    if (ec) {
        return Failed(L"voiceover.failed_to_create_the_temporary_voice_over_folder");
    }

    const VoiceOverTranslationPaths paths = BuildVoiceOverPaths(
        request.mediaPath,
        request.tempDirectory,
        request.targetLanguage
    );
    std::filesystem::remove(paths.tempAudioPath, ec);
    ec.clear();

    EmitVoiceOverProgress(callbacks, 5.0, L"voiceover.getting_translation");

    // Yandex can't fetch new YouTube videos itself and fails them unless the client uploads the audio.
    // Without ffmpeg or an audio stream the helper still works for videos Yandex already knows.
    std::filesystem::path uploadAudioPath;
    if (IsRegularFile(request.ffmpegExePath)) {
        ProcessRunOptions extract;
        extract.executable = request.ffmpegExePath;
        extract.arguments = BuildVotUploadAudioArguments(request.mediaPath, paths.uploadAudioPath);
        extract.timeoutMs = INFINITE;
        extract.cancelEvent = cancelEvent;
        const ProcessRunResult extracted = ProcessRunner::Run(extract);
        if (extracted.canceled) {
            return Canceled({paths.uploadAudioPath});
        }
        if (extracted.exitCode == 0 && IsRegularFile(paths.uploadAudioPath)) {
            uploadAudioPath = paths.uploadAudioPath;
        } else {
            std::filesystem::remove(paths.uploadAudioPath, ec);
            ec.clear();
        }
    }

    ProcessRunOptions vot;
    vot.executable = request.votExePath;
    vot.timeoutMs = INFINITE;
    vot.cancelEvent = cancelEvent;
    const auto handleVotLine = [&callbacks](const std::wstring&) {
        EmitVoiceOverProgress(callbacks, 20.0, L"voiceover.getting_translation");
    };
    vot.onStdoutLine = handleVotLine;
    vot.onStderrLine = handleVotLine;

    const auto runVot = [&](const VoiceOverTranslationRequest& attempt) {
        vot.arguments = BuildVotHelperTranslateArguments(attempt, paths.tempAudioPath, uploadAudioPath);
        vot.environment.clear();
        if (UsesLivelyVoice(attempt)) {
            vot.environment = {L"VOT_API_TOKEN=" + attempt.yandexToken};
        }
        std::filesystem::remove(paths.tempAudioPath, ec);
        ec.clear();
        ProcessRunResult result = ProcessRunner::Run(vot);
        const bool oldHelper = (result.stdoutText + result.stderrText).find(L"--audio-file") != std::wstring::npos;
        if (!result.canceled && result.exitCode != 0 && !uploadAudioPath.empty() && oldHelper) {
            // vot-helper before 2.4.20-r2 rejects --audio-file; run it the old way.
            vot.arguments = BuildVotHelperTranslateArguments(attempt, paths.tempAudioPath);
            result = ProcessRunner::Run(vot);
        }
        return result;
    };

    ProcessRunResult translated = runVot(request);
    if (!translated.canceled && translated.exitCode != 0 && UsesLivelyVoice(request)) {
        // Lively voices fail for unsupported videos or an expired sign-in; the regular voice still works.
        VoiceOverTranslationRequest regular = request;
        regular.livelyVoice = false;
        translated = runVot(regular);
    }
    if (!uploadAudioPath.empty()) {
        std::filesystem::remove(uploadAudioPath, ec);
        ec.clear();
    }
    if (translated.canceled) {
        return Canceled({paths.tempAudioPath});
    }
    if (translated.exitCode != 0) {
        std::filesystem::remove(paths.tempAudioPath, ec);
        return Failed(L"voiceover.vot_helper_exe_exited_with_an_error" + ProcessErrorSummary(translated, L"transcription.text"));
    }
    if (!CommitPostProcessingSidecarFile(paths.tempAudioPath, paths.finalAudioPath)) {
        std::filesystem::remove(paths.tempAudioPath, ec);
        return Failed(L"voiceover.vot_helper_exe_did_not_create_the_translated_mp3");
    }

    if (request.ffmpegMode == VoiceOverFfmpegMode::Off) {
        VoiceOverTranslationResult result;
        result.success = true;
        result.audioPath = paths.finalAudioPath;
        return result;
    }

    EmitVoiceOverProgress(callbacks, 70.0, L"voiceover.embedding_translation_into_video");

    std::filesystem::remove(paths.tempVideoPath, ec);
    ec.clear();

    const std::vector<MediaAudioStreamInfo> existingAudioStreams = ProbeMediaAudioStreams(
        request.ffmpegExePath,
        request.mediaPath,
        cancelEvent
    );

    ProcessRunOptions ffmpeg;
    ffmpeg.executable = request.ffmpegExePath;
    ffmpeg.arguments = request.ffmpegMode == VoiceOverFfmpegMode::Mix
        ? BuildVoiceOverMixArguments(
              request.mediaPath,
              paths.finalAudioPath,
              paths.tempVideoPath,
              request.originalVolumePercent,
              request.targetLanguage,
              existingAudioStreams
          )
        : BuildVoiceOverAudioTrackArguments(
              request.mediaPath,
              paths.finalAudioPath,
              paths.tempVideoPath,
              request.targetLanguage,
              existingAudioStreams
          );
    ffmpeg.timeoutMs = INFINITE;
    ffmpeg.cancelEvent = cancelEvent;

    const ProcessRunResult embedded = ProcessRunner::Run(ffmpeg);
    if (embedded.canceled) {
        return Canceled({paths.tempVideoPath});
    }
    if (embedded.exitCode != 0) {
        std::filesystem::remove(paths.tempVideoPath, ec);
        return Failed(L"voiceover.ffmpeg_did_not_embed_translation_into_video" + ProcessErrorSummary(embedded, L"transcription.text"));
    }
    if (!ReplaceOriginalMediaWithPostProcessedFile(paths.tempVideoPath, paths.finalVideoPath)) {
        std::filesystem::remove(paths.tempVideoPath, ec);
        return Failed(L"voiceover.failed_to_replace_the_source_video_with_the_translated_v");
    }

    EmitVoiceOverProgress(callbacks, 99.0, L"voiceover.saving_translation");

    VoiceOverTranslationResult result;
    result.success = true;
    result.audioPath = paths.finalAudioPath;
    result.videoPath = paths.finalVideoPath;
    return result;
}
