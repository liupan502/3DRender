//
// Created by zhida.ji1 on 2022/8/23.
//
#include <memory>
#include <utils/file_helper.h>
#include <string>
#include <streambuf>
#include <sstream>
#include <vector>
#include <fstream>
#include <filesystem>
#include <cstring>
#include <cassert>
#include <algorithm>
#include <cerrno>
#if defined(_WIN32)
#include <windows.h>
#include <direct.h>
#elif !defined(PLATFORM_ANDROID)
#include <dirent.h>
#include <sys/stat.h>
#endif
using namespace zr::utils;


#ifdef PLATFORM_ANDROID
AAssetManager* FileHelper::asset_mgr = nullptr;
#endif
std::string FileHelper::assert_base_dir = "";

void FileHelper::set_assert_base_dir(const std::string& dir) {
    FileHelper::assert_base_dir = dir;
}

bool FileHelper::is_directory(const std::string& path) {
    std::string full_path = assert_base_dir + path;
#if defined(_WIN32)
    for (char& c : full_path) {
        if (c == '/') {
            c = '\\';
        }
    }
    DWORD attr = GetFileAttributesA(full_path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES &&
           (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;
#elif defined(PLATFORM_ANDROID)
    AAssetDir* dir = AAssetManager_openDir(asset_mgr, full_path.c_str());
    if (!dir) {
        return false;
    }
    AAssetDir_close(dir);
    return true;
#else
    struct stat st;
    return stat(full_path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
#endif
}

bool FileHelper::create_directory(const std::string& path) {
    std::string full_path = assert_base_dir + path;
#if defined(_WIN32)
    for (char& c : full_path) {
        if (c == '/') {
            c = '\\';
        }
    }
    if (_mkdir(full_path.c_str()) == 0) {
        return true;
    }
    return errno == EEXIST;
#elif defined(PLATFORM_ANDROID)
    (void)full_path;
    return false;
#else
    if (mkdir(full_path.c_str(), 0755) == 0) {
        return true;
    }
    return errno == EEXIST;
#endif
}

std::vector<std::string> FileHelper::list_files(const std::string& dir) {
    std::vector<std::string> files;
    std::string full_path = assert_base_dir + dir;
#if defined(_WIN32)
    for (char& c : full_path) {
        if (c == '/') {
            c = '\\';
        }
    }
    std::string pattern = full_path;
    if (!pattern.empty() && pattern.back() != '\\') {
        pattern += '\\';
    }
    pattern += '*';
    WIN32_FIND_DATAA find_data;
    HANDLE handle = FindFirstFileA(pattern.c_str(), &find_data);
    if (handle == INVALID_HANDLE_VALUE) {
        return files;
    }
    do {
        if ((find_data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            continue;
        }
        files.emplace_back(find_data.cFileName);
    } while (FindNextFileA(handle, &find_data));
    FindClose(handle);
#elif defined(PLATFORM_ANDROID)
    AAssetDir* asset_dir = AAssetManager_openDir(asset_mgr, full_path.c_str());
    if (!asset_dir) {
        return files;
    }
    const char* name = nullptr;
    while ((name = AAssetDir_getNextFileName(asset_dir)) != nullptr) {
        files.emplace_back(name);
    }
    AAssetDir_close(asset_dir);
#else
    DIR* native_dir = opendir(full_path.c_str());
    if (!native_dir) {
        return files;
    }
    struct dirent* entry = nullptr;
    while ((entry = readdir(native_dir)) != nullptr) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
            continue;
        }
        std::string file_path = full_path;
        if (!file_path.empty() && file_path.back() != '/') {
            file_path += '/';
        }
        file_path += entry->d_name;
        struct stat st;
        if (stat(file_path.c_str(), &st) == 0 && S_ISREG(st.st_mode)) {
            files.emplace_back(entry->d_name);
        }
    }
    closedir(native_dir);
#endif
    std::sort(files.begin(), files.end());
    return files;
}

bool FileHelper::try_load_content(const std::string& path, std::string& out) {
    out.clear();
    const std::string full_path = assert_base_dir + path;
#ifdef PLATFORM_ANDROID
    AAsset* asset = AAssetManager_open(asset_mgr,
                                       full_path.c_str(),
                                       AASSET_MODE_BUFFER);
    if (!asset) {
        return false;
    }
    const off_t buf_len = AAsset_getLength(asset);
    if (buf_len < 0) {
        AAsset_close(asset);
        return false;
    }
    out.resize(static_cast<size_t>(buf_len));
    if (buf_len > 0) {
        const int read = AAsset_read(asset, out.data(), buf_len);
        if (read < 0) {
            AAsset_close(asset);
            out.clear();
            return false;
        }
    }
    AAsset_close(asset);
    return true;
#else
    std::ifstream file;
#ifdef _WIN32
    const int wlen = MultiByteToWideChar(CP_UTF8, 0, full_path.c_str(), -1, nullptr, 0);
    if (wlen <= 0) {
        return false;
    }
    std::wstring wide_path(static_cast<size_t>(wlen), L'\0');
    if (MultiByteToWideChar(CP_UTF8, 0, full_path.c_str(), -1,
                            wide_path.data(), wlen) <= 0) {
        return false;
    }
    wide_path.resize(static_cast<size_t>(wlen - 1));
    file.open(std::filesystem::path(wide_path), std::ios::binary);
#else
    file.open(std::filesystem::path(full_path), std::ios::binary);
#endif
    if (!file.is_open()) {
        return false;
    }
    file.seekg(0, std::ios::end);
    const std::streamoff size = file.tellg();
    if (size < 0) {
        return false;
    }
    file.seekg(0, std::ios::beg);
    out.resize(static_cast<size_t>(size));
    if (size > 0) {
        file.read(out.data(), size);
        if (!file) {
            out.clear();
            return false;
        }
    }
    return true;
#endif
}

std::string FileHelper::load_content(const char *path) {
    std::string out;
    if (!path) {
        return out;
    }
    try_load_content(path, out);
    return out;
}

std::vector<std::string> FileHelper::get_lines_from_file(const char *file_path) {

    std::string content(load_content(file_path));
    std::stringbuf string_buf(content.c_str());

    std::istream is(&string_buf);
    std::vector<std::string> lines;
    while (is.peek() != -1) {
        std::string line;
        std::istream::sentry se(is, true);
        std::streambuf *sb = is.rdbuf();
        if (se) {
            bool termial = false;
            for (;;) {
                if (termial) {
                    break;
                }
                int c = sb->sbumpc();
                switch (c) {
                    case '\n':
                        termial = true;
                        break;
                    case '\r':
                        if (sb->sgetc() == '\n') sb->sbumpc();
                        termial = true;
                        break;
                    case EOF:
                        // Also handle the case when the last line has no line ending
                        if (line.empty()) is.setstate(std::ios::eofbit);
                        termial = true;
                        break;
                    default:
                        line += static_cast<char>(c);
                }
            }
        }
        if (!line.empty()) {
            lines.emplace_back(line);
        }
    }

    return lines;
}


std::string FileHelper::get_dir_name_from_path(const std::string &path) {
    size_t pos = path.find_last_of("/");
    pos = (pos == std::string::npos) ? path.find_last_of("\\") : pos;
    if (pos == std::string::npos) {
        return std::string();
    }
    return path.substr(0,pos + 1);
}
