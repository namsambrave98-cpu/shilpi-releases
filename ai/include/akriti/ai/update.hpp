// Updates over the web. A small manifest says which version is newest and where its
// setup.exe is; the file is only kept if it matches the manifest's SHA-256.
//
//   {"version":"0.2.0","url":"https://.../Design-Studio-Setup-0.2.0.exe",
//    "sha256":"<64 hex>","size":123,"notes":"What changed"}
#pragma once

#include <akriti/ai/http.hpp>

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <string>

namespace ak::ai {

struct UpdateInfo {
  std::string version, url, sha256, notes;
  std::uint64_t size = 0;
};

// "0.10.0" is newer than "0.9.1". Anything that is not digits and dots is never newer.
bool newerVersion(const std::string& candidate, const std::string& current);
// False, with why, unless every field is usable and safe.
bool readManifest(const std::string& json, UpdateInfo& out, std::string& why);
std::string sha256Hex(const std::string& bytes);
// GET that follows up to 5 redirects, never from https down to http.
HttpReply httpGetFollowing(const std::string& url, const std::atomic<bool>& stop, std::size_t most = 128u << 20);
// Empty on success. `info` is filled whether or not it is newer than `current`.
std::string checkForUpdate(const std::string& manifestUrl, const std::atomic<bool>& stop, UpdateInfo& info);
// Empty on success, with the checked file at `file` inside `folder`.
std::string downloadUpdate(const UpdateInfo& info, const std::filesystem::path& folder, const std::atomic<bool>& stop, std::filesystem::path& file);

}  // namespace ak::ai
