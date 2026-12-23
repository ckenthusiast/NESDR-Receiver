#pragma once

#include <filesystem>
#include <string>

namespace nesdr {

std::filesystem::path configDir();
std::filesystem::path dataDir();
std::filesystem::path recordingsDir();
std::filesystem::path downloadsDir();
std::filesystem::path bookmarksPath();
std::filesystem::path defaultWavDownloadPath(const std::filesystem::path& source);
bool copyWavDownload(const std::filesystem::path& source, const std::filesystem::path& dest, std::string& error);
std::string timestampFilename(const std::string& prefix, const std::string& ext);
void ensureDir(const std::filesystem::path& p);

}  // namespace nesdr
