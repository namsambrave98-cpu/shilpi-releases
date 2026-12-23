// A place for files the tests write: the temp folder of whatever system they run on.
#pragma once

#include <filesystem>
#include <string>

inline std::string tempFile(const std::string& name) { return (std::filesystem::temp_directory_path() / name).generic_string(); }
