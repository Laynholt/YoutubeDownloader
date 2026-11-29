#include "ToolManagers.h"

#include "AppVersion.h"
#include "BackendText.h"
#include "FileOperations.h"
#include "ProcessRunner.h"
#include "Version.h"
#include "WinHttpClient.h"

#include <nlohmann/json.hpp>

#include <bcrypt.h>

#include <array>
#include <cctype>
#include <cwctype>
#include <fstream>
#include <iomanip>
#include <initializer_list>
#include <iterator>
#include <sstream>
#include <system_error>
#include <utility>
#include <windows.h>

#pragma comment(lib, "bcrypt.lib")

namespace {

std::wstring AsciiToWide(const std::string& value) {
    try {
        return Utf8ToWide(value);
    } catch (...) {
        std::wstring out;
        out.reserve(value.size());
        for (unsigned char ch : value) {
            out.push_back(static_cast<wchar_t>(ch));
        }
        return out;
    }
}

std::wstring NormalizeVersion(std::wstring version) {
    if (version.size() >= 2 &&
        (version.front() == L'v' || version.front() == L'V') &&
        iswdigit(version[1])) {
        version.erase(version.begin());
    }
    const size_t start = version.find_first_of(L"0123456789");
    if (start == std::wstring::npos) {
        return {};
    }
    size_t end = start;
    while (end < version.size() && (iswdigit(version[end]) || version[end] == L'.')) {
        ++end;
    }
    while (end > start && version[end - 1] == L'.') {
        --end;
    }
    return version.substr(start, end - start);
}

bool IsExecutableFile(const std::filesystem::path& path) {
    std::error_code ec;
    return !path.empty() && std::filesystem::is_regular_file(path, ec);
}

std::wstring NormalizeSha256Hex(std::string hash) {
    if (hash.size() != 64) {
        return {};
    }
    for (char& ch : hash) {
        const unsigned char byte = static_cast<unsigned char>(ch);
        if (!std::isxdigit(byte)) {
            return {};
        }
        ch = static_cast<char>(std::tolower(byte));
    }
    return AsciiToWide(hash);
}

bool IsSameExistingFile(const std::filesystem::path& left, const std::filesystem::path& right) {
    if (left.empty() || right.empty()) {
        return false;
    }
    std::error_code ec;
    return std::filesystem::equivalent(left, right, ec) && !ec;
}

class CleanupPaths {
public:
    CleanupPaths(std::initializer_list<std::filesystem::path> paths)
        : m_paths(paths) {
    }

    ~CleanupPaths() {
        if (!m_enabled) {
            return;
        }
        std::error_code ec;
        for (const std::filesystem::path& path : m_paths) {
            std::filesystem::remove_all(path, ec);
            ec.clear();
        }
    }

    void dismiss() { m_enabled = false; }

private:
    std::vector<std::filesystem::path> m_paths;
    bool m_enabled = true;
};

FfmpegStatus MakeFfmpegStatus(FfmpegSource source, const std::filesystem::path& exe) {
    FfmpegStatus status;
    status.available = true;
    status.source = source;
    status.ffmpegExe = exe;
    status.message = L"tools.ffmpeg_found";
    return status;
}

FfmpegStatus MakeMissingFfmpegStatus(const std::wstring& message) {
    FfmpegStatus missing;
    missing.message = message;
    return missing;
}

std::filesystem::path SearchPathExe(const wchar_t* exeName) {
    DWORD required = SearchPathW(nullptr, exeName, nullptr, 0, nullptr, nullptr);
    if (required == 0) {
        return {};
    }

    std::wstring buffer(required, L'\0');
    DWORD written = SearchPathW(nullptr, exeName, nullptr, required, buffer.data(), nullptr);
    if (written == 0 || written >= required) {
        return {};
    }
    buffer.resize(written);
    return std::filesystem::path(buffer);
}

std::wstring ParseFfmpegVersionLine(const std::wstring& text) {
    std::wistringstream input(text);
    std::wstring firstLine;
    std::getline(input, firstLine);
    std::wistringstream parts(firstLine);
    std::wstring name;
    std::wstring label;
    std::wstring version;
    if (parts >> name >> label >> version && name == L"ffmpeg" && label == L"version") {
        return version;
    }
    return {};
}

std::wstring FirstTrimmedLine(std::wstring text) {
    const size_t newline = text.find_first_of(L"\r\n");
    if (newline != std::wstring::npos) {
        text.resize(newline);
    }
    while (!text.empty() && iswspace(text.back())) {
        text.pop_back();
    }
    while (!text.empty() && iswspace(text.front())) {
        text.erase(text.begin());
    }
    return text;
}

std::wstring ReadExecutableVersion(
    const std::filesystem::path& executable,
    std::vector<std::wstring> arguments,
    HANDLE cancelEvent = nullptr
) {
    ProcessRunOptions options;
    options.executable = executable;
    options.arguments = std::move(arguments);
    options.timeoutMs = 15000;
    options.cancelEvent = cancelEvent;

    try {
        const ProcessRunResult result = ProcessRunner::Run(options);
        if (result.canceled || result.timedOut || result.exitCode != 0) {
            return {};
        }
        return FirstTrimmedLine(result.stdoutText.empty() ? result.stderrText : result.stdoutText);
    } catch (...) {
        return {};
    }
}

std::wstring ReadTextFile(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return {};
    }
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) {
        text.pop_back();
    }
    try {
        return Utf8ToWide(text);
    } catch (...) {
        return {};
    }
}

void WriteTextFile(const std::filesystem::path& path, const std::wstring& text) {
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (out) {
        out << WideToUtf8(text);
    }
}

std::wstring CachedToolVersion(
    const std::filesystem::path& versionPath,
    const std::filesystem::path& executable,
    const std::function<std::wstring(const std::filesystem::path&)>& readVersion
) {
    std::wstring version = ReadTextFile(versionPath);
    if (!version.empty()) {
        const std::wstring normalized = NormalizeVersion(version);
        if (normalized != version) {
            WriteTextFile(versionPath, normalized);
        }
        return normalized;
    }
    version = NormalizeVersion(readVersion(executable));
    if (!version.empty()) {
        WriteTextFile(versionPath, version);
    }
    return version;
}

void WriteUtf16LeFile(const std::filesystem::path& path, const std::wstring& text) {
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        throw std::runtime_error("failed to write update script");
    }

    const unsigned char bom[] = {0xff, 0xfe};
    out.write(reinterpret_cast<const char*>(bom), sizeof(bom));
    out.write(reinterpret_cast<const char*>(text.data()), static_cast<std::streamsize>(text.size() * sizeof(wchar_t)));
}

void CopyIfExists(const std::filesystem::path& source, const std::filesystem::path& target) {
    std::error_code ec;
    if (std::filesystem::is_regular_file(source, ec)) {
        std::filesystem::copy_file(source, target, std::filesystem::copy_options::overwrite_existing, ec);
        if (ec) {
            throw std::runtime_error("failed to copy FFmpeg binary");
        }
    }
}

void CopyRegularFilesFromDir(const std::filesystem::path& sourceDir, const std::filesystem::path& targetDir) {
    std::error_code ec;
    std::filesystem::create_directories(targetDir, ec);
    if (ec) {
        throw std::runtime_error("failed to create tool directory");
    }

    for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(sourceDir, ec)) {
        if (ec) {
            break;
        }
        if (!entry.is_regular_file(ec)) {
            continue;
        }

        std::filesystem::copy_file(
            entry.path(),
            targetDir / entry.path().filename(),
            std::filesystem::copy_options::overwrite_existing,
            ec
        );
        if (ec) {
            throw std::runtime_error("failed to copy tool files");
        }
    }
}

bool IsLicenseNoticeFile(const std::filesystem::path& path) {
    std::wstring name = path.filename().wstring();
    std::transform(name.begin(), name.end(), name.begin(), [](wchar_t ch) {
        return static_cast<wchar_t>(std::towlower(ch));
    });
    return name.rfind(L"license", 0) == 0 ||
        name.rfind(L"copying", 0) == 0 ||
        name.rfind(L"notice", 0) == 0;
}

void CopyLicenseNoticeFilesFromDir(const std::filesystem::path& sourceDir, const std::filesystem::path& targetDir) {
    std::error_code ec;
    for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(sourceDir, ec)) {
        if (ec) {
            break;
        }
        if (!entry.is_regular_file(ec) || !IsLicenseNoticeFile(entry.path())) {
            continue;
        }
        std::filesystem::copy_file(
            entry.path(),
            targetDir / entry.path().filename(),
            std::filesystem::copy_options::overwrite_existing,
            ec
        );
        if (ec) {
            throw std::runtime_error("failed to copy tool license files");
        }
    }
}

std::wstring QuotePowerShellLiteral(const std::filesystem::path& path) {
    std::wstring value = path.wstring();
    std::wstring escaped;
    escaped.reserve(value.size() + 8);
    escaped.push_back(L'\'');
    for (wchar_t ch : value) {
        if (ch == L'\'') {
            escaped += L"''";
        } else {
            escaped.push_back(ch);
        }
    }
    escaped.push_back(L'\'');
    return escaped;
}

std::string TrimForError(std::wstring text) {
    while (!text.empty() && iswspace(text.back())) {
        text.pop_back();
    }
    while (!text.empty() && iswspace(text.front())) {
        text.erase(text.begin());
    }
    constexpr size_t maxChars = 700;
    if (text.size() > maxChars) {
        text.resize(maxChars);
        text += L"...";
    }
    return WideToUtf8(text);
}

void ExtractZip(
    const std::filesystem::path& archive,
    const std::filesystem::path& extractDir,
    HANDLE cancelEvent,
    const char* failureMessage
) {
    std::error_code ec;
    std::filesystem::create_directories(extractDir, ec);

    const ProcessRunResult extract = ProcessRunner::Run(BuildExtractZipOptions(archive, extractDir, cancelEvent));
    if (extract.canceled) {
        throw std::runtime_error("operation canceled");
    }
    if (extract.exitCode != 0) {
        throw std::runtime_error(BuildProcessFailureMessage(failureMessage, extract));
    }
}

std::wstring QuoteCommandLineArgument(const std::wstring& arg) {
    if (arg.empty()) {
        return L"\"\"";
    }

    const bool needsQuotes = arg.find_first_of(L" \t\n\v\"") != std::wstring::npos;
    if (!needsQuotes) {
        return arg;
    }

    std::wstring out = L"\"";
    size_t backslashes = 0;
    for (wchar_t ch : arg) {
        if (ch == L'\\') {
            ++backslashes;
            continue;
        }
        if (ch == L'"') {
            out.append(backslashes * 2 + 1, L'\\');
            out.push_back(ch);
            backslashes = 0;
            continue;
        }
        out.append(backslashes, L'\\');
        backslashes = 0;
        out.push_back(ch);
    }
    out.append(backslashes * 2, L'\\');
    out.push_back(L'"');
    return out;
}

std::filesystem::path CurrentExecutablePath() {
    std::wstring buffer(MAX_PATH, L'\0');
    DWORD size = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    while (size == buffer.size()) {
        buffer.resize(buffer.size() * 2, L'\0');
        size = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    }
    if (size == 0) {
        throw std::runtime_error("failed to resolve current executable path");
    }
    buffer.resize(size);
    return std::filesystem::path(buffer);
}

std::wstring FileSha256Hex(const std::filesystem::path& path) {
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;

    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0) {
        throw std::runtime_error("failed to open SHA-256 provider");
    }

    DWORD objectLength = 0;
    DWORD written = 0;
    if (BCryptGetProperty(
            algorithm,
            BCRYPT_OBJECT_LENGTH,
            reinterpret_cast<PUCHAR>(&objectLength),
            sizeof(objectLength),
            &written,
            0) != 0) {
        BCryptCloseAlgorithmProvider(algorithm, 0);
        throw std::runtime_error("failed to query SHA-256 object length");
    }

    std::vector<unsigned char> hashObject(objectLength);
    if (BCryptCreateHash(algorithm, &hash, hashObject.data(), objectLength, nullptr, 0, 0) != 0) {
        BCryptCloseAlgorithmProvider(algorithm, 0);
        throw std::runtime_error("failed to create SHA-256 hash");
    }

    std::ifstream in(path, std::ios::binary);
    if (!in) {
        BCryptDestroyHash(hash);
        BCryptCloseAlgorithmProvider(algorithm, 0);
        throw std::runtime_error("failed to open file for SHA-256");
    }

    std::array<char, 65536> buffer = {};
    while (in) {
        in.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        const std::streamsize read = in.gcount();
        if (read <= 0) {
            continue;
        }
        if (BCryptHashData(
                hash,
                reinterpret_cast<PUCHAR>(buffer.data()),
                static_cast<ULONG>(read),
                0) != 0) {
            BCryptDestroyHash(hash);
            BCryptCloseAlgorithmProvider(algorithm, 0);
            throw std::runtime_error("failed to update SHA-256 hash");
        }
    }

    std::array<unsigned char, 32> digest = {};
    if (BCryptFinishHash(hash, digest.data(), static_cast<ULONG>(digest.size()), 0) != 0) {
        BCryptDestroyHash(hash);
        BCryptCloseAlgorithmProvider(algorithm, 0);
        throw std::runtime_error("failed to finish SHA-256 hash");
    }

    BCryptDestroyHash(hash);
    BCryptCloseAlgorithmProvider(algorithm, 0);

    std::wostringstream out;
    out << std::hex << std::setfill(L'0');
    for (unsigned char byte : digest) {
        out << std::setw(2) << static_cast<unsigned int>(byte);
    }
    return out.str();
}

std::wstring BuildUpdateScript(const std::filesystem::path& sourceExe, const std::filesystem::path& targetExe) {
    const std::filesystem::path backupExe = targetExe.wstring() + L".old";
    std::wostringstream script;
    script
        << L"$ErrorActionPreference = 'Stop'\r\n"
        << L"$source = " << QuotePowerShellLiteral(sourceExe) << L"\r\n"
        << L"$target = " << QuotePowerShellLiteral(targetExe) << L"\r\n"
        << L"$backup = " << QuotePowerShellLiteral(backupExe) << L"\r\n"
        << L"for ($i = 0; $i -lt 90; $i++) {\r\n"
        << L"    try {\r\n"
        << L"        if (Test-Path -LiteralPath $backup) { Remove-Item -LiteralPath $backup -Force -ErrorAction SilentlyContinue }\r\n"
        << L"        Move-Item -LiteralPath $target -Destination $backup -Force\r\n"
        << L"        break\r\n"
        << L"    } catch {\r\n"
        << L"        Start-Sleep -Milliseconds 500\r\n"
        << L"    }\r\n"
        << L"}\r\n"
        << L"if (!(Test-Path -LiteralPath $backup)) { exit 1 }\r\n"
        << L"try {\r\n"
        << L"    Move-Item -LiteralPath $source -Destination $target -Force\r\n"
        << L"    Remove-Item -LiteralPath $backup -Force -ErrorAction SilentlyContinue\r\n"
        << L"    Start-Process -FilePath $target -WorkingDirectory (Split-Path -Parent $target)\r\n"
        << L"} catch {\r\n"
        << L"    if (Test-Path -LiteralPath $backup) { Move-Item -LiteralPath $backup -Destination $target -Force }\r\n"
        << L"    exit 1\r\n"
        << L"}\r\n"
        << L"Start-Sleep -Seconds 2\r\n"
        << L"Remove-Item -LiteralPath $MyInvocation.MyCommand.Path -Force -ErrorAction SilentlyContinue\r\n";
    return script.str();
}

void LaunchDetachedPowerShellScript(const std::filesystem::path& scriptPath) {
    std::filesystem::path powershell = L"C:\\Windows\\System32\\WindowsPowerShell\\v1.0\\powershell.exe";
    std::error_code ec;
    if (!std::filesystem::is_regular_file(powershell, ec)) {
        powershell = L"powershell.exe";
    }

    std::wstring commandLine =
        QuoteCommandLineArgument(powershell.wstring()) +
        L" -NoProfile -ExecutionPolicy Bypass -File " +
        QuoteCommandLineArgument(scriptPath.wstring());

    STARTUPINFOW startup = {};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESHOWWINDOW;
    startup.wShowWindow = SW_HIDE;

    PROCESS_INFORMATION process = {};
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
            &process)) {
        throw std::runtime_error("failed to start update helper");
    }

    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
}

} // namespace

ReleaseAssetInfo ParseGitHubReleaseAsset(const std::string& releaseJson, const std::string& assetName) {
    ReleaseAssetInfo info;

    try {
        const nlohmann::json json = nlohmann::json::parse(releaseJson);
        if (!json.is_object()) {
            return info;
        }

        info.version = NormalizeVersion(AsciiToWide(json.value("tag_name", json.value("name", ""))));

        const auto assets = json.find("assets");
        if (assets == json.end() || !assets->is_array()) {
            return info;
        }

        for (const nlohmann::json& asset : *assets) {
            if (!asset.is_object()) {
                continue;
            }
            if (asset.value("name", "") != assetName) {
                continue;
            }
            info.downloadUrl = AsciiToWide(asset.value("browser_download_url", ""));
            info.found = !info.downloadUrl.empty();
            return info;
        }
    } catch (...) {
        return ReleaseAssetInfo{};
    }

    return info;
}

ProcessRunOptions BuildExtractZipOptions(
    const std::filesystem::path& archive,
    const std::filesystem::path& extractDir,
    HANDLE cancelEvent
) {
    std::error_code ec;
    ProcessRunOptions options;
    options.executable = L"C:\\Windows\\System32\\WindowsPowerShell\\v1.0\\powershell.exe";
    if (!std::filesystem::is_regular_file(options.executable, ec)) {
        options.executable = L"powershell.exe";
    }
    options.arguments = {
        L"-NoProfile",
        L"-ExecutionPolicy",
        L"Bypass",
        L"-Command",
        L"Expand-Archive -LiteralPath " + QuotePowerShellLiteral(archive) +
            L" -DestinationPath " + QuotePowerShellLiteral(extractDir) + L" -Force"
    };
    options.timeoutMs = 120000;
    options.cancelEvent = cancelEvent;
    return options;
}

std::string BuildProcessFailureMessage(const char* context, const ProcessRunResult& result) {
    std::string message = context ? context : "process failed";
    message += " (exit code " + std::to_string(result.exitCode) + ")";

    const std::string stderrText = TrimForError(result.stderrText);
    if (!stderrText.empty()) {
        message += ": " + stderrText;
        return message;
    }

    const std::string stdoutText = TrimForError(result.stdoutText);
    if (!stdoutText.empty()) {
        message += ": " + stdoutText;
    }
    return message;
}

FfmpegStatus FfmpegManager::Resolve(const AppPaths& paths, const AppConfig& config) {
    const FfmpegStatus configured = ResolveUserPath(config.ffmpegPath);
    if (configured.available) {
        FfmpegStatus status = configured;
        status.source = FfmpegSource::ConfiguredPath;
        status.version = config.ffmpegVersion.empty()
            ? ExecutableVersion(status.ffmpegExe)
            : NormalizeVersion(config.ffmpegVersion);
        return status;
    }

    if (IsExecutableFile(paths.localFfmpegExePath())) {
        FfmpegStatus status = MakeFfmpegStatus(FfmpegSource::LocalTools, paths.localFfmpegExePath());
        status.version = CachedToolVersion(
            paths.localFfmpegVersionPath(),
            status.ffmpegExe,
            [](const std::filesystem::path& executable) { return FfmpegManager::ExecutableVersion(executable); }
        );
        return status;
    }

    const std::filesystem::path pathExe = SearchPathExe(L"ffmpeg.exe");
    if (IsExecutableFile(pathExe)) {
        FfmpegStatus status = MakeFfmpegStatus(FfmpegSource::Path, pathExe);
        status.version = config.ffmpegVersion.empty()
            ? ExecutableVersion(status.ffmpegExe)
            : NormalizeVersion(config.ffmpegVersion);
        return status;
    }

    return MakeMissingFfmpegStatus(L"dialog.ffmpeg_not_found");
}

FfmpegStatus FfmpegManager::ResolveUserPath(const std::filesystem::path& path) {
    if (path.empty()) {
        return MakeMissingFfmpegStatus(L"tools.ffmpeg_path_is_not_set");
    }

    std::error_code ec;
    if (std::filesystem::is_regular_file(path, ec) && path.filename() == L"ffmpeg.exe") {
        return MakeFfmpegStatus(FfmpegSource::ConfiguredPath, path);
    }

    if (std::filesystem::is_directory(path, ec)) {
        const std::filesystem::path direct = path / L"ffmpeg.exe";
        if (IsExecutableFile(direct)) {
            return MakeFfmpegStatus(FfmpegSource::ConfiguredPath, direct);
        }

        const std::filesystem::path bin = path / L"bin" / L"ffmpeg.exe";
        if (IsExecutableFile(bin)) {
            return MakeFfmpegStatus(FfmpegSource::ConfiguredPath, bin);
        }
    }

    return MakeMissingFfmpegStatus(L"tools.ffmpeg_exe_was_not_found_at_the_selected_path");
}

std::filesystem::path FfmpegManager::FindExtractedBinDir(const std::filesystem::path& extractedRoot) {
    std::error_code ec;
    if (!std::filesystem::is_directory(extractedRoot, ec)) {
        return {};
    }

    for (const auto& entry : std::filesystem::recursive_directory_iterator(extractedRoot, ec)) {
        if (ec) {
            break;
        }
        if (!entry.is_regular_file(ec)) {
            continue;
        }
        if (entry.path().filename() == L"ffmpeg.exe") {
            return entry.path().parent_path();
        }
    }
    return {};
}

std::wstring FfmpegManager::ExecutableVersion(const std::filesystem::path& executable, HANDLE cancelEvent) {
    return NormalizeVersion(ParseFfmpegVersionLine(ReadExecutableVersion(executable, {L"-version"}, cancelEvent)));
}

std::wstring FfmpegManager::EssentialsDownloadUrl() {
    return L"https://github.com/BtbN/FFmpeg-Builds/releases/download/latest/ffmpeg-master-latest-win64-gpl.zip";
}

FfmpegStatus FfmpegManager::InstallEssentials(
    const AppPaths& paths,
    const std::function<void(std::uint64_t downloaded, std::uint64_t total, const std::wstring& status)>& onProgress,
    HANDLE cancelEvent
) {
    const std::filesystem::path archive = paths.stuffDir() / L"ffmpeg-release-essentials.zip";
    const std::filesystem::path extractDir = paths.stuffDir() / L"ffmpeg_extract";
    CleanupPaths cleanup({archive, extractDir});

    std::error_code ec;
    std::filesystem::create_directories(paths.stuffDir(), ec);
    std::filesystem::remove(archive, ec);
    std::filesystem::remove_all(extractDir, ec);

    if (onProgress) {
        onProgress(0, 0, L"tools.downloading_ffmpeg");
    }

    WinHttpClient::DownloadFile(
        EssentialsDownloadUrl(),
        archive,
        [onProgress](std::uint64_t downloaded, std::uint64_t total) {
            if (onProgress) {
                onProgress(downloaded, total, L"tools.downloading_ffmpeg");
            }
        },
        cancelEvent
    );

    if (cancelEvent && WaitForSingleObject(cancelEvent, 0) == WAIT_OBJECT_0) {
        throw std::runtime_error("operation canceled");
    }

    if (onProgress) {
        onProgress(0, 0, L"tools.extracting_ffmpeg");
    }
    ExtractZip(archive, extractDir, cancelEvent, "failed to extract FFmpeg archive");

    const std::filesystem::path extractedBin = FindExtractedBinDir(extractDir);
    if (extractedBin.empty()) {
        throw std::runtime_error("ffmpeg.exe was not found in extracted archive");
    }

    if (onProgress) {
        onProgress(0, 0, L"tools.installing_ffmpeg");
    }

    std::filesystem::create_directories(paths.localFfmpegBinDir(), ec);
    CopyIfExists(extractedBin / L"ffmpeg.exe", paths.localFfmpegExePath());
    CopyIfExists(extractedBin / L"ffprobe.exe", paths.localFfprobeExePath());
    CopyIfExists(extractedBin / L"ffplay.exe", paths.localFfplayExePath());

    FfmpegStatus status = ResolveUserPath(paths.localFfmpegExePath());
    if (!status.available) {
        throw std::runtime_error("installed FFmpeg could not be resolved");
    }
    status.source = FfmpegSource::LocalTools;
    status.version = ExecutableVersion(status.ffmpegExe, cancelEvent);
    WriteTextFile(paths.localFfmpegVersionPath(), status.version);
    return status;
}

const char* WhisperManager::WindowsCpuAssetName() {
    return "whisper-bin-x64.zip";
}

const char* WhisperManager::WindowsCudaAssetName() {
    return "whisper-cublas-12.4.0-bin-x64.zip";
}

const char* WhisperManager::BackendAssetName(WhisperBackend backend) {
    return backend == WhisperBackend::Cuda ? WindowsCudaAssetName() : WindowsCpuAssetName();
}

std::vector<WhisperModelInfo> WhisperManager::ModelCatalog() {
    constexpr std::uint64_t mib = 1024ull * 1024ull;
    constexpr const wchar_t* baseUrl = L"https://huggingface.co/ggerganov/whisper.cpp/resolve/main/";

    auto model = [baseUrl](
        std::wstring id,
        std::wstring name,
        std::wstring fileName,
        std::uint64_t sizeBytes,
        std::wstring tags,
        std::wstring description,
        bool recommended = false,
        bool bestQuality = false
    ) {
        WhisperModelInfo info;
        info.id = std::move(id);
        info.name = std::move(name);
        info.fileName = fileName;
        info.downloadUrl = std::wstring(baseUrl) + fileName;
        info.tags = std::move(tags);
        info.description = std::move(description);
        info.sizeBytes = sizeBytes;
        info.recommended = recommended;
        info.bestQuality = bestQuality;
        return info;
    };

    std::vector<WhisperModelInfo> models = {
        model(L"tiny", L"Tiny", L"ggml-tiny.bin", 75ull * mib, L"tools.very_fast_low_quality_75_mib", L"tools.minimal_model_for_weak_pcs_and_quick_drafts"),
        model(L"base", L"Base", L"ggml-base.bin", 142ull * mib, L"tools.fast_basic_quality_142_mib", L"tools.small_model_when_speed_matters_most"),
        model(L"small", L"Small", L"ggml-small.bin", 466ull * mib, L"tools.balanced_better_than_base_466_mib", L"tools.good_compromise_for_short_videos"),
        model(L"medium", L"Medium", L"ggml-medium.bin", 1530ull * mib, L"tools.higher_quality_slower_1_5_gib", L"tools.noticeably_better_than_small_but_slower"),
        model(L"large-v3-turbo", L"Large v3 Turbo", L"ggml-large-v3-turbo.bin", 1530ull * mib, L"tools.recommended_fast_high_quality_1_5_gib", L"tools.practical_default_close_to_large_quality_and_faster", true, false),
        model(L"large-v3", L"Large v3", L"ggml-large-v3.bin", 2900ull * mib, L"tools.best_quality_slower_2_9_gib", L"tools.best_recognition_quality_but_the_heaviest_regular_model", false, true),
        model(L"small-q5_1", L"Small q5_1", L"ggml-small-q5_1.bin", 181ull * mib, L"tools.smaller_faster_lower_quality", L"tools.compressed_small_for_speed_and_space_saving"),
        model(L"medium-q5_0", L"Medium q5_0", L"ggml-medium-q5_0.bin", 514ull * mib, L"tools.smaller_fast_medium_lower_quality", L"tools.compressed_medium_when_small_quality_is_not_enough"),
        model(L"large-v3-turbo-q5_0", L"Large v3 Turbo q5_0", L"ggml-large-v3-turbo-q5_0.bin", 547ull * mib, L"tools.compact_fast_good_quality", L"tools.compressed_turbo_with_moderate_quality_loss"),
        model(L"large-v3-q5_0", L"Large v3 q5_0", L"ggml-large-v3-q5_0.bin", 1080ull * mib, L"tools.compact_large_high_quality_slower", L"tools.compressed_large_v3_without_the_full_2_9_gib_size"),
        model(L"large-v3-turbo-q8_0", L"Large v3 Turbo q8_0", L"ggml-large-v3-turbo-q8_0.bin", 835ull * mib, L"tools.balanced_compression_better_than_q5", L"tools.compressed_turbo_with_less_quality_loss_than_q5")
    };

    // Community Russian fine-tune of large-v3-turbo (coriollon, Apache-2.0). Only a third-party
    // ggml mirror exists, so the URL is pinned to a commit and the file is checked by hash.
    WhisperModelInfo russianTurbo = model(
        L"ru-turbo-q8_0",
        L"Russian Turbo q8_0",
        L"ggml-coriollon-ru-turbo-q8_0.bin",
        834ull * mib,
        L"tools.russian_only_more_accurate_than_turbo",
        L"tools.turbo_fine_tuned_on_russian_speech"
    );
    russianTurbo.downloadUrl =
        L"https://huggingface.co/linkstar612/polyvox-whisper-ggml/resolve/3c34e5b0bf3fd8da9efc0e00a4c72ca1fc91b82f/ggml-coriollon-ru-turbo-q8_0.bin";
    russianTurbo.sha256 = L"5f6b56343965bf019610f08abce4914c0d6012981d15bb6271adf049e1ca1be8";
    models.push_back(std::move(russianTurbo));
    return models;
}

std::filesystem::path WhisperManager::ModelPath(const AppPaths& paths, const WhisperModelInfo& model) {
    return paths.localWhisperModelsDir() / model.fileName;
}

std::filesystem::path WhisperManager::BackendInstallDir(const AppPaths& paths, WhisperBackend backend) {
    return backend == WhisperBackend::Cuda ? paths.localWhisperCudaDir() : paths.localWhisperCpuDir();
}

std::filesystem::path WhisperManager::BackendExecutablePath(const AppPaths& paths, WhisperBackend backend) {
    return backend == WhisperBackend::Cuda ? paths.localWhisperCudaExePath() : paths.localWhisperCpuExePath();
}

std::filesystem::path WhisperManager::FindExecutableDir(const std::filesystem::path& extractedRoot) {
    std::error_code ec;
    if (!std::filesystem::is_directory(extractedRoot, ec)) {
        return {};
    }

    for (const auto& entry : std::filesystem::recursive_directory_iterator(extractedRoot, ec)) {
        if (ec) {
            break;
        }
        if (!entry.is_regular_file(ec)) {
            continue;
        }
        if (entry.path().filename() == L"whisper-cli.exe") {
            return entry.path().parent_path();
        }
    }
    return {};
}

bool WhisperManager::SelfTestExecutable(const std::filesystem::path& executable, HANDLE cancelEvent) {
    if (!IsExecutableFile(executable)) {
        return false;
    }

    ProcessRunOptions options;
    options.executable = executable;
    options.arguments = {L"--version"};
    options.timeoutMs = 15000;
    options.cancelEvent = cancelEvent;

    const ProcessRunResult result = ProcessRunner::Run(options);
    return !result.canceled && !result.timedOut && result.exitCode == 0;
}

std::wstring WhisperManager::ExecutableVersion(const std::filesystem::path& executable, HANDLE cancelEvent) {
    return NormalizeVersion(ReadExecutableVersion(executable, {L"--version"}, cancelEvent));
}

ToolInstallStatus WhisperManager::ResolveBackend(const AppPaths& paths, WhisperBackend backend) {
    ToolInstallStatus status;
    status.whisperBackend = backend;
    status.executable = BackendExecutablePath(paths, backend);
    status.installed = IsExecutableFile(status.executable);
    if (status.installed) {
        status.version = CachedToolVersion(
            backend == WhisperBackend::Cuda ? paths.localWhisperCudaVersionPath() : paths.localWhisperCpuVersionPath(),
            status.executable,
            [](const std::filesystem::path& executable) { return WhisperManager::ExecutableVersion(executable); }
        );
    }
    return status;
}

ToolInstallStatus WhisperManager::Resolve(const AppPaths& paths, const AppConfig& config) {
    if (!config.whisperPath.empty() && IsExecutableFile(config.whisperPath)) {
        if (IsSameExistingFile(config.whisperPath, paths.localWhisperCpuExePath())) {
            return ResolveBackend(paths, WhisperBackend::Cpu);
        }
        if (IsSameExistingFile(config.whisperPath, paths.localWhisperCudaExePath())) {
            return ResolveBackend(paths, WhisperBackend::Cuda);
        }
        ToolInstallStatus status;
        status.installed = true;
        status.executable = config.whisperPath;
        status.version = config.whisperVersion.empty()
            ? ExecutableVersion(status.executable)
            : NormalizeVersion(config.whisperVersion);
        status.whisperBackend = WhisperBackend::Custom;
        return status;
    }

    if (config.whisperBackend == WhisperBackend::Cpu || config.whisperBackend == WhisperBackend::Cuda) {
        ToolInstallStatus status = ResolveBackend(paths, config.whisperBackend);
        if (status.installed) {
            return status;
        }
        const WhisperBackend fallbackBackend =
            config.whisperBackend == WhisperBackend::Cuda ? WhisperBackend::Cpu : WhisperBackend::Cuda;
        return ResolveBackend(paths, fallbackBackend);
    }

    ToolInstallStatus status = ResolveBackend(paths, WhisperBackend::Cpu);
    if (status.installed) {
        return status;
    }
    status = ResolveBackend(paths, WhisperBackend::Cuda);
    if (status.installed) {
        return status;
    }

    return {};
}

ReleaseAssetInfo WhisperManager::CheckLatestRelease(WhisperBackend backend, HANDLE cancelEvent) {
    const WhisperBackend releaseBackend = backend == WhisperBackend::Cuda ? WhisperBackend::Cuda : WhisperBackend::Cpu;
    const std::string json = WinHttpClient::GetString(
        L"https://api.github.com/repos/ggml-org/whisper.cpp/releases/latest",
        cancelEvent
    );
    return ParseGitHubReleaseAsset(json, BackendAssetName(releaseBackend));
}

ToolInstallStatus WhisperManager::Install(
    const AppPaths& paths,
    WhisperBackend backend,
    const std::function<void(std::uint64_t downloaded, std::uint64_t total, const std::wstring& status)>& onProgress,
    HANDLE cancelEvent
) {
    const WhisperBackend installBackend = backend == WhisperBackend::Cuda ? WhisperBackend::Cuda : WhisperBackend::Cpu;
    const ReleaseAssetInfo release = CheckLatestRelease(installBackend, cancelEvent);
    if (!release.found || release.downloadUrl.empty()) {
        throw std::runtime_error("whisper.cpp release asset was not found");
    }

    const std::wstring archiveName = AsciiToWide(BackendAssetName(installBackend));
    const std::wstring backendSuffix = installBackend == WhisperBackend::Cuda ? L"cuda" : L"cpu";
    const std::filesystem::path archiveTmp = paths.stuffDir() / (archiveName + L".tmp");
    const std::filesystem::path archive = paths.stuffDir() / archiveName;
    const std::filesystem::path extractDir = paths.stuffDir() / (L"whisper_" + backendSuffix + L"_extract");
    CleanupPaths cleanup({archiveTmp, archive, extractDir});

    std::error_code ec;
    std::filesystem::create_directories(paths.stuffDir(), ec);
    std::filesystem::remove(archiveTmp, ec);
    std::filesystem::remove(archive, ec);
    std::filesystem::remove_all(extractDir, ec);

    if (onProgress) {
        onProgress(0, 0, L"tools.downloading_whisper_cpp");
    }
    WinHttpClient::DownloadFile(
        release.downloadUrl,
        archiveTmp,
        [onProgress](std::uint64_t downloaded, std::uint64_t total) {
            if (onProgress) {
                onProgress(downloaded, total, L"tools.downloading_whisper_cpp");
            }
        },
        cancelEvent
    );

    if (cancelEvent && WaitForSingleObject(cancelEvent, 0) == WAIT_OBJECT_0) {
        throw std::runtime_error("operation canceled");
    }

    std::filesystem::rename(archiveTmp, archive, ec);
    if (ec) {
        throw std::runtime_error("failed to finalize whisper.cpp archive");
    }

    if (onProgress) {
        onProgress(0, 0, L"tools.extracting_whisper_cpp");
    }
    ExtractZip(archive, extractDir, cancelEvent, "failed to extract whisper.cpp archive");

    const std::filesystem::path executableDir = FindExecutableDir(extractDir);
    if (executableDir.empty()) {
        throw std::runtime_error("whisper-cli.exe was not found in extracted archive");
    }

    if (onProgress) {
        onProgress(0, 0, L"tools.installing_whisper_cpp");
    }

    const std::filesystem::path installDir = BackendInstallDir(paths, installBackend);
    std::filesystem::create_directories(installDir, ec);
    CopyRegularFilesFromDir(executableDir, installDir);

    std::filesystem::remove(archive, ec);
    ec.clear();
    std::filesystem::remove_all(extractDir, ec);

    ToolInstallStatus status = ResolveBackend(paths, installBackend);
    if (!status.installed) {
        throw std::runtime_error("installed whisper.cpp could not be resolved");
    }
    if (!SelfTestExecutable(status.executable, cancelEvent)) {
        throw std::runtime_error("installed whisper.cpp self-test failed");
    }
    WriteTextFile(
        installBackend == WhisperBackend::Cuda ? paths.localWhisperCudaVersionPath() : paths.localWhisperCpuVersionPath(),
        NormalizeVersion(release.version)
    );
    status.version = NormalizeVersion(release.version);
    return status;
}

ToolInstallStatus WhisperManager::Install(
    const AppPaths& paths,
    const std::function<void(std::uint64_t downloaded, std::uint64_t total, const std::wstring& status)>& onProgress,
    HANDLE cancelEvent
) {
    return Install(
        paths,
        SelectWhisperInstallBackend(WhisperBackend::Auto, IsWhisperCudaCandidateAvailable()),
        onProgress,
        cancelEvent
    );
}

WhisperBackend SelectWhisperInstallBackend(WhisperBackend configuredBackend, bool cudaAvailable) {
    (void)configuredBackend;
    return cudaAvailable ? WhisperBackend::Cuda : WhisperBackend::Cpu;
}

bool IsWhisperCudaCandidateAvailable() {
    std::wstring buffer(MAX_PATH, L'\0');
    const DWORD length = SearchPathW(
        nullptr,
        L"nvidia-smi.exe",
        nullptr,
        static_cast<DWORD>(buffer.size()),
        buffer.data(),
        nullptr
    );
    return length > 0 && length < buffer.size();
}

std::filesystem::path WhisperManager::DownloadModel(
    const AppPaths& paths,
    const WhisperModelInfo& model,
    const std::function<void(std::uint64_t downloaded, std::uint64_t total, const std::wstring& status)>& onProgress,
    HANDLE cancelEvent
) {
    if (model.downloadUrl.empty() || model.fileName.empty()) {
        throw std::runtime_error("whisper model metadata is incomplete");
    }

    const std::filesystem::path target = ModelPath(paths, model);
    const std::filesystem::path tmp = target.wstring() + L".tmp";
    CleanupPaths cleanup({tmp});
    std::error_code ec;
    std::filesystem::create_directories(paths.localWhisperModelsDir(), ec);
    std::filesystem::remove(tmp, ec);

    const std::wstring statusText = L"tools.downloading_model" + model.name + L"...";
    if (onProgress) {
        onProgress(0, model.sizeBytes, statusText);
    }
    WinHttpClient::DownloadFile(
        model.downloadUrl,
        tmp,
        [onProgress, statusText](std::uint64_t downloaded, std::uint64_t total) {
            if (onProgress) {
                onProgress(downloaded, total, statusText);
            }
        },
        cancelEvent
    );

    if (cancelEvent && WaitForSingleObject(cancelEvent, 0) == WAIT_OBJECT_0) {
        throw std::runtime_error("operation canceled");
    }
    if (!model.sha256.empty() && FileSha256Hex(tmp) != model.sha256) {
        throw std::runtime_error("whisper model checksum validation failed");
    }

    std::filesystem::rename(tmp, target, ec);
    if (ec) {
        std::filesystem::remove(target, ec);
        ec.clear();
        std::filesystem::rename(tmp, target, ec);
    }
    if (ec) {
        throw std::runtime_error("failed to finalize whisper model");
    }
    return target;
}

const char* VotExeManager::WindowsZipAssetName() {
    return "vot-helper-windows-x64.zip";
}

const char* VotExeManager::Sha256SumsAssetName() {
    return "SHA256SUMS.txt";
}

ReleaseAssetInfo VotExeManager::CheckLatestRelease(HANDLE cancelEvent) {
    const std::string json = WinHttpClient::GetString(
        L"https://api.github.com/repos/Laynholt/vot_exe/releases/latest",
        cancelEvent
    );
    return ParseGitHubReleaseAsset(json, WindowsZipAssetName());
}

ReleaseAssetInfo VotExeManager::CheckLatestSha256Sums(HANDLE cancelEvent) {
    const std::string json = WinHttpClient::GetString(
        L"https://api.github.com/repos/Laynholt/vot_exe/releases/latest",
        cancelEvent
    );
    return ParseGitHubReleaseAsset(json, Sha256SumsAssetName());
}

VotExeStatus VotExeManager::Resolve(const AppPaths& paths, const AppConfig& config) {
    VotExeStatus status = ResolveUserPath(config.votExePath);
    if (status.available) {
        if (IsSameExistingFile(status.executable, paths.localVotExePath())) {
            status.version = CachedToolVersion(
                paths.localVotVersionPath(),
                status.executable,
                [](const std::filesystem::path& executable) { return VotExeManager::ExecutableVersion(executable); }
            );
        } else {
            status.version = config.votExeVersion.empty()
                ? ExecutableVersion(status.executable)
                : NormalizeVersion(config.votExeVersion);
        }
        return status;
    }

    status = ResolveUserPath(paths.localVotExePath());
    if (status.available) {
        status.version = CachedToolVersion(
            paths.localVotVersionPath(),
            status.executable,
            [](const std::filesystem::path& executable) { return VotExeManager::ExecutableVersion(executable); }
        );
        return status;
    }

    status.message = L"dialog.vot_helper_not_found";
    return status;
}

VotExeStatus VotExeManager::ResolveUserPath(const std::filesystem::path& path) {
    VotExeStatus status;
    status.executable = FindExecutable(path);
    status.available = !status.executable.empty();
    status.message = status.available ? L"tools.vot_helper_found" : L"dialog.vot_helper_exe_was_not_found_at_the_selected_path";
    return status;
}

std::filesystem::path VotExeManager::FindExecutable(const std::filesystem::path& root) {
    const std::vector<std::filesystem::path> candidates = FindExecutables(root);
    return candidates.empty() ? std::filesystem::path{} : candidates.front();
}

std::vector<std::filesystem::path> VotExeManager::FindExecutables(const std::filesystem::path& root) {
    std::vector<std::filesystem::path> candidates;
    if (root.empty()) {
        return candidates;
    }

    std::error_code ec;
    if (std::filesystem::is_regular_file(root, ec) && root.filename() == L"vot-helper.exe") {
        candidates.push_back(root);
        return candidates;
    }

    if (!std::filesystem::is_directory(root, ec)) {
        return candidates;
    }

    const std::filesystem::path direct = root / L"vot-helper.exe";
    if (IsExecutableFile(direct)) {
        candidates.push_back(direct);
    }

    std::vector<std::filesystem::path> nested;
    for (const auto& entry : std::filesystem::directory_iterator(root, ec)) {
        if (ec) {
            break;
        }
        if (!entry.is_directory(ec)) {
            continue;
        }
        const std::filesystem::path candidate = entry.path() / L"vot-helper.exe";
        if (IsExecutableFile(candidate)) {
            nested.push_back(candidate);
        }
    }

    std::sort(nested.begin(), nested.end());
    candidates.insert(candidates.end(), nested.begin(), nested.end());
    return candidates;
}

std::wstring VotExeManager::Sha256ForFile(const std::string& sumsText, const std::string& fileName) {
    std::istringstream input(sumsText);
    std::string line;
    while (std::getline(input, line)) {
        std::istringstream row(line);
        std::string hash;
        std::string name;
        if (!(row >> hash >> name)) {
            continue;
        }
        if (!name.empty() && name.front() == '*') {
            name.erase(name.begin());
        }
        if (name == fileName) {
            return NormalizeSha256Hex(hash);
        }
    }
    return {};
}

bool VotExeManager::SelfTestExecutable(const std::filesystem::path& executable, HANDLE cancelEvent) {
    if (!IsExecutableFile(executable)) {
        return false;
    }

    ProcessRunOptions options;
    options.executable = executable;
    options.arguments = {L"--version"};
    options.timeoutMs = 15000;
    options.cancelEvent = cancelEvent;

    const ProcessRunResult result = ProcessRunner::Run(options);
    return !result.canceled && !result.timedOut && result.exitCode == 0;
}

std::wstring VotExeManager::ExecutableVersion(const std::filesystem::path& executable, HANDLE cancelEvent) {
    return NormalizeVersion(ReadExecutableVersion(executable, {L"--version"}, cancelEvent));
}

VotExeStatus VotExeManager::Install(
    const AppPaths& paths,
    const std::function<void(std::uint64_t downloaded, std::uint64_t total, const std::wstring& status)>& onProgress,
    HANDLE cancelEvent
) {
    const ReleaseAssetInfo release = CheckLatestRelease(cancelEvent);
    if (!release.found || release.downloadUrl.empty()) {
        throw std::runtime_error("VOT helper release asset was not found");
    }

    const ReleaseAssetInfo sumsAsset = CheckLatestSha256Sums(cancelEvent);
    if (!sumsAsset.found || sumsAsset.downloadUrl.empty()) {
        throw std::runtime_error("VOT helper checksum asset was not found");
    }

    const std::string sumsText = WinHttpClient::GetString(sumsAsset.downloadUrl, cancelEvent);
    const std::wstring expectedSha256 = Sha256ForFile(sumsText, WindowsZipAssetName());
    if (expectedSha256.empty()) {
        throw std::runtime_error("VOT helper checksum was not found");
    }

    const std::filesystem::path archiveTmp = paths.stuffDir() / L"vot-helper-windows-x64.zip.tmp";
    const std::filesystem::path archive = paths.stuffDir() / L"vot-helper-windows-x64.zip";
    const std::filesystem::path extractDir = paths.stuffDir() / L"vot_helper_extract";
    CleanupPaths cleanup({archiveTmp, archive, extractDir});

    std::error_code ec;
    std::filesystem::create_directories(paths.stuffDir(), ec);
    std::filesystem::remove(archiveTmp, ec);
    std::filesystem::remove(archive, ec);
    std::filesystem::remove_all(extractDir, ec);

    if (onProgress) {
        onProgress(0, 0, L"tools.downloading_vot_helper");
    }
    WinHttpClient::DownloadFile(
        release.downloadUrl,
        archiveTmp,
        [onProgress](std::uint64_t downloaded, std::uint64_t total) {
            if (onProgress) {
                onProgress(downloaded, total, L"tools.downloading_vot_helper");
            }
        },
        cancelEvent
    );

    if (cancelEvent && WaitForSingleObject(cancelEvent, 0) == WAIT_OBJECT_0) {
        throw std::runtime_error("operation canceled");
    }

    const std::wstring actualSha256 = FileSha256Hex(archiveTmp);
    if (actualSha256 != expectedSha256) {
        std::filesystem::remove(archiveTmp, ec);
        throw std::runtime_error("VOT helper checksum validation failed");
    }

    std::filesystem::rename(archiveTmp, archive, ec);
    if (ec) {
        throw std::runtime_error("failed to finalize VOT helper archive");
    }

    if (onProgress) {
        onProgress(0, 0, L"tools.extracting_vot_helper");
    }
    ExtractZip(archive, extractDir, cancelEvent, "failed to extract VOT helper archive");

    const std::filesystem::path executable = FindExecutable(extractDir);
    if (executable.empty()) {
        throw std::runtime_error("vot-helper.exe was not found in extracted archive");
    }

    if (onProgress) {
        onProgress(0, 0, L"tools.installing_vot_helper");
    }

    std::filesystem::create_directories(paths.localVotDir(), ec);
    std::filesystem::copy_file(
        executable,
        paths.localVotExePath(),
        std::filesystem::copy_options::overwrite_existing,
        ec
    );
    if (ec) {
        throw std::runtime_error("failed to copy VOT helper executable");
    }
    CopyLicenseNoticeFilesFromDir(executable.parent_path(), paths.localVotDir());

    std::filesystem::remove(archive, ec);
    ec.clear();
    std::filesystem::remove_all(extractDir, ec);

    VotExeStatus status = ResolveUserPath(paths.localVotExePath());
    if (!status.available) {
        throw std::runtime_error("installed VOT helper could not be resolved");
    }
    if (!SelfTestExecutable(status.executable, cancelEvent)) {
        throw std::runtime_error("installed VOT helper self-test failed");
    }
    WriteTextFile(paths.localVotVersionPath(), NormalizeVersion(release.version));
    status.version = NormalizeVersion(release.version);
    return status;
}

YtDlpManager::YtDlpManager(AppPaths paths)
    : m_paths(std::move(paths)) {
}

bool ShouldInstallYtDlpUpdate(const ToolInstallStatus& current, const ReleaseAssetInfo& latest) {
    if (!latest.found || latest.version.empty()) {
        return false;
    }
    if (!current.installed || current.version.empty()) {
        return true;
    }
    return CompareVersions(current.version, latest.version) < 0;
}

bool ValidateYtDlpExecutableVersion(const std::filesystem::path& executable, const std::wstring& expectedVersion) {
    if (!IsExecutableFile(executable)) {
        return false;
    }

    ProcessRunOptions options;
    options.executable = executable;
    options.arguments = {L"--version"};
    options.timeoutMs = 15000;

    const ProcessRunResult result = ProcessRunner::Run(options);
    if (result.canceled || result.timedOut || result.exitCode != 0) {
        return false;
    }

    std::wstring version = result.stdoutText.empty() ? result.stderrText : result.stdoutText;
    while (!version.empty() && iswspace(version.back())) {
        version.pop_back();
    }
    while (!version.empty() && iswspace(version.front())) {
        version.erase(version.begin());
    }
    if (version.empty()) {
        return false;
    }
    if (expectedVersion.empty()) {
        return true;
    }
    return NormalizeVersion(version) == NormalizeVersion(expectedVersion);
}

bool ShouldInstallAppUpdate(const ReleaseAssetInfo& latest) {
    return latest.found &&
           !latest.version.empty() &&
           CompareVersions(YTD_APP_VERSION_WIDE, latest.version) < 0;
}

std::wstring BuildAppUpdatePromptMessage(const ReleaseAssetInfo& release) {
    return
        L"tools.new_version_available" + release.version +
        L"tools.current_version" YTD_APP_VERSION_WIDE
        L"tools.download_and_install_the_update_now"
        L"tools.the_application_will_close_and_restart";
}

ToolInstallStatus YtDlpManager::Status() const {
    ToolInstallStatus status;
    status.executable = m_paths.ytDlpExePath();
    status.version = ReadTextFile(m_paths.ytDlpVersionPath());
    status.installed = IsExecutableFile(status.executable) && !status.version.empty();
    return status;
}

ReleaseAssetInfo YtDlpManager::CheckLatestRelease(HANDLE cancelEvent) const {
    const std::string json = WinHttpClient::GetString(
        L"https://api.github.com/repos/yt-dlp/yt-dlp/releases/latest",
        cancelEvent
    );
    return ParseGitHubReleaseAsset(json, "yt-dlp.exe");
}

ToolInstallStatus YtDlpManager::InstallOrUpdate(HANDLE cancelEvent) const {
    const ReleaseAssetInfo release = CheckLatestRelease(cancelEvent);
    return InstallOrUpdate(release, cancelEvent);
}

ToolInstallStatus YtDlpManager::InstallOrUpdate(const ReleaseAssetInfo& release, HANDLE cancelEvent) const {
    if (!release.found) {
        throw std::runtime_error("yt-dlp release asset was not found");
    }

    const std::filesystem::path tmpPath = m_paths.ytDlpExePath().wstring() + L".new";
    std::error_code ec;
    std::filesystem::remove(tmpPath, ec);

    WinHttpClient::DownloadFile(release.downloadUrl, tmpPath, {}, cancelEvent);

    const std::uint64_t downloadedSize = static_cast<std::uint64_t>(std::filesystem::file_size(tmpPath, ec));
    if (ec) {
        throw std::runtime_error("failed to inspect downloaded yt-dlp executable");
    }
    if (!ValidateYtDlpExecutableVersion(tmpPath, release.version)) {
        std::filesystem::remove(tmpPath, ec);
        throw std::runtime_error("downloaded yt-dlp executable failed version validation");
    }
    CommitDownloadedFile(tmpPath, m_paths.ytDlpExePath(), downloadedSize, downloadedSize);
    WriteTextFile(m_paths.ytDlpVersionPath(), release.version);
    return Status();
}

std::wstring ParseSha256Digest(const std::string& text) {
    // Deno publishes PowerShell Get-FileHash output; take the first 64-hex-digit token.
    std::string token;
    for (const char ch : text + " ") {
        if (std::isxdigit(static_cast<unsigned char>(ch))) {
            token += ch;
            continue;
        }
        if (token.size() == 64) {
            return NormalizeSha256Hex(token);
        }
        token.clear();
    }
    return {};
}

DenoManager::DenoManager(AppPaths paths)
    : m_paths(std::move(paths)) {
}

const char* DenoManager::ZipAssetName() {
    return "deno-x86_64-pc-windows-msvc.zip";
}

std::wstring DenoManager::ExecutableVersion(const std::filesystem::path& executable, HANDLE cancelEvent) {
    return NormalizeVersion(ReadExecutableVersion(executable, {L"--version"}, cancelEvent));
}

ToolInstallStatus DenoManager::Resolve(const AppConfig& config) const {
    if (IsExecutableFile(config.denoPath)) {
        ToolInstallStatus status;
        status.installed = true;
        status.executable = config.denoPath;
        status.version = NormalizeVersion(config.denoVersion);
        return status;
    }
    return Status();
}

ToolInstallStatus DenoManager::Status() const {
    ToolInstallStatus status;
    status.executable = m_paths.localDenoExePath();
    status.version = ReadTextFile(m_paths.localDenoVersionPath());
    status.installed = IsExecutableFile(status.executable) && !status.version.empty();
    return status;
}

ReleaseAssetInfo DenoManager::CheckLatestRelease(HANDLE cancelEvent) const {
    const std::string json = WinHttpClient::GetString(
        L"https://api.github.com/repos/denoland/deno/releases/latest",
        cancelEvent
    );
    return ParseGitHubReleaseAsset(json, ZipAssetName());
}

ToolInstallStatus DenoManager::Install(const ReleaseAssetInfo& release, HANDLE cancelEvent,
    const ProgressCallback& onProgress) const {
    if (!release.found || release.downloadUrl.empty()) {
        throw std::runtime_error("Deno release asset was not found");
    }
    const std::wstring expectedSha256 = ParseSha256Digest(
        WinHttpClient::GetString(release.downloadUrl + L".sha256sum", cancelEvent));
    if (expectedSha256.empty()) {
        throw std::runtime_error("Deno checksum was not found");
    }

    const std::filesystem::path archiveTmp = m_paths.stuffDir() / L"deno.zip.tmp";
    const std::filesystem::path archive = m_paths.stuffDir() / L"deno.zip";
    const std::filesystem::path extractDir = m_paths.stuffDir() / L"deno_extract";
    CleanupPaths cleanup({archiveTmp, archive, extractDir});

    std::error_code ec;
    std::filesystem::create_directories(m_paths.stuffDir(), ec);
    std::filesystem::remove(archiveTmp, ec);
    std::filesystem::remove(archive, ec);
    std::filesystem::remove_all(extractDir, ec);

    if (onProgress) {
        onProgress(0, 0, L"tools.downloading_deno");
    }
    WinHttpClient::DownloadFile(
        release.downloadUrl,
        archiveTmp,
        [onProgress](std::uint64_t downloaded, std::uint64_t total) {
            if (onProgress) {
                onProgress(downloaded, total, L"tools.downloading_deno");
            }
        },
        cancelEvent
    );
    if (cancelEvent && WaitForSingleObject(cancelEvent, 0) == WAIT_OBJECT_0) {
        throw std::runtime_error("operation canceled");
    }
    if (FileSha256Hex(archiveTmp) != expectedSha256) {
        throw std::runtime_error("Deno checksum validation failed");
    }
    std::filesystem::rename(archiveTmp, archive, ec);
    if (ec) {
        throw std::runtime_error("failed to finalize Deno archive");
    }
    if (onProgress) {
        onProgress(0, 0, L"tools.installing_deno");
    }
    ExtractZip(archive, extractDir, cancelEvent, "failed to extract Deno archive");

    const std::filesystem::path extracted = extractDir / L"deno.exe";
    const std::wstring version = ExecutableVersion(extracted, cancelEvent);
    if (version.empty() || version != NormalizeVersion(release.version)) {
        throw std::runtime_error("downloaded Deno executable failed version validation");
    }

    std::filesystem::create_directories(m_paths.localDenoDir(), ec);
    std::filesystem::copy_file(extracted, m_paths.localDenoExePath(),
        std::filesystem::copy_options::overwrite_existing, ec);
    if (ec) {
        throw std::runtime_error("failed to copy Deno executable");
    }
    WriteTextFile(m_paths.localDenoVersionPath(), version);
    return Status();
}

const char* AppUpdateService::ExeAssetName() {
    return "YoutubeDownloader.exe";
}

const char* AppUpdateService::Sha256SumsAssetName() {
    return "SHA256SUMS.txt";
}

ReleaseAssetInfo AppUpdateService::CheckLatestRelease(HANDLE cancelEvent) {
    const std::string json = WinHttpClient::GetString(
        L"https://api.github.com/repos/Laynholt/YoutubeDownloader/releases/latest",
        cancelEvent
    );
    return ParseGitHubReleaseAsset(json, ExeAssetName());
}

ReleaseAssetInfo AppUpdateService::CheckLatestSha256Sums(HANDLE cancelEvent) {
    const std::string json = WinHttpClient::GetString(
        L"https://api.github.com/repos/Laynholt/YoutubeDownloader/releases/latest",
        cancelEvent
    );
    return ParseGitHubReleaseAsset(json, Sha256SumsAssetName());
}

void AppUpdateService::EnsureLocalSha256Sums(const AppPaths& paths) {
    const std::filesystem::path target = paths.stuffDir() / AsciiToWide(Sha256SumsAssetName());
    const std::wstring sha256 = FileSha256Hex(CurrentExecutablePath());
    WriteTextFile(target, sha256 + L"  " + AsciiToWide(ExeAssetName()) + L"\n");
}

std::filesystem::path AppUpdateService::DownloadUpdateExe(
    const AppPaths& paths,
    const ReleaseAssetInfo& release,
    const std::function<void(std::uint64_t downloaded, std::uint64_t total)>& onProgress,
    HANDLE cancelEvent
) {
    if (!release.found || release.downloadUrl.empty()) {
        throw std::runtime_error("app update executable was not found");
    }

    const std::filesystem::path target = paths.stuffDir() / L"updates" / L"YoutubeDownloader.exe.new";
    CleanupPaths cleanup({target});
    std::error_code ec;
    std::filesystem::remove(target, ec);
    WinHttpClient::DownloadFile(release.downloadUrl, target, onProgress, cancelEvent);

    const ReleaseAssetInfo sumsAsset = CheckLatestSha256Sums(cancelEvent);
    if (!sumsAsset.found || sumsAsset.downloadUrl.empty()) {
        std::filesystem::remove(target, ec);
        throw std::runtime_error("app update checksum asset was not found");
    }

    const std::string sumsText = WinHttpClient::GetString(sumsAsset.downloadUrl, cancelEvent);
    const std::wstring expectedSha256 = VotExeManager::Sha256ForFile(sumsText, ExeAssetName());
    if (expectedSha256.empty()) {
        std::filesystem::remove(target, ec);
        throw std::runtime_error("app update checksum was not found");
    }

    const std::wstring actualSha256 = FileSha256Hex(target);
    if (actualSha256 != expectedSha256) {
        std::filesystem::remove(target, ec);
        throw std::runtime_error("app update checksum validation failed");
    }
    cleanup.dismiss();
    return target;
}

void AppUpdateService::StartDownloadedUpdate(
    const AppPaths& paths,
    const std::filesystem::path& downloadedExe
) {
    if (!IsExecutableFile(downloadedExe)) {
        throw std::runtime_error("downloaded app update executable is missing");
    }

    const std::filesystem::path scriptPath = paths.stuffDir() / L"updates" / L"apply-app-update.ps1";
    WriteUtf16LeFile(scriptPath, BuildUpdateScript(downloadedExe, CurrentExecutablePath()));
    LaunchDetachedPowerShellScript(scriptPath);
}
