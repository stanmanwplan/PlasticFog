//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_AtomicOutputFile.h -- AN OUTPUT FILE REPLACED WHOLE OR NOT AT ALL. The bytes go to a temporary of this write's own,
// created beside the destination (mkstemp: never a file another writer named), written, flushed to disk and closed --
// each step checked -- and only then renamed over the destination (or linked to it where the destination must not be
// overwritten). A failure at any step leaves the destination as it stands and removes the temporary; a destination that is
// not a regular file is refused before anything is written, and an existing one keeps its permissions.

#ifndef PF_ATOMIC_OUTPUT_FILE_H
#define PF_ATOMIC_OUTPUT_FILE_H

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

// the temporary's descriptor and name, closed and removed when the write does not reach its end
class pf_AtomicOutputOwner
{
public:
    explicit pf_AtomicOutputOwner(const char* name) : m_Name(name) {}
    ~pf_AtomicOutputOwner()
    {
        if (m_Fd >= 0) ::close(m_Fd);
        if (m_Created) ::unlink(m_Name);
    }
    pf_AtomicOutputOwner(const pf_AtomicOutputOwner&) = delete;
    pf_AtomicOutputOwner& operator=(const pf_AtomicOutputOwner&) = delete;

    const char* m_Name;
    int m_Fd = -1;
    bool m_Created = false;
};

// true where `bytes` stand at `path` whole; false, with `error` saying why, where `path` is as it is
inline bool pf_WriteAtomicFile(const std::string& path, std::string_view bytes, bool overwrite, std::string& error)
{
    error.clear();
    if (path.empty() || path.find('\0') != std::string::npos)
    {
        error = "The output path is empty or contains a null byte.";
        return false;
    }
    struct stat existing{};
    const bool hasExisting = ::lstat(path.c_str(), &existing) == 0;
    if (hasExisting)
    {
        if (!S_ISREG(existing.st_mode))
        {
            error = "The output path exists and is not a regular file.";
            return false;
        }
        if (!overwrite)
        {
            error = "The output file already exists.";
            return false;
        }
        if (::access(path.c_str(), W_OK) != 0)
        {
            error = std::string("The output file is not writable: ") + std::strerror(errno);
            return false;
        }
    }
    else if (errno != ENOENT)
    {
        error = std::string("The output path could not be inspected: ") + std::strerror(errno);
        return false;
    }
    std::filesystem::path parent = std::filesystem::path(path).parent_path();
    if (parent.empty()) parent = ".";
    const std::string pattern = (parent / ".pf-output-XXXXXX").string();
    std::vector<char> name(pattern.begin(), pattern.end());
    name.push_back('\0');
    pf_AtomicOutputOwner owner(name.data());
    owner.m_Fd = ::mkstemp(name.data());
    if (owner.m_Fd < 0)
    {
        error = std::string("The output temporary could not be created: ") + std::strerror(errno);
        return false;
    }
    owner.m_Created = true;
    const int flags = ::fcntl(owner.m_Fd, F_GETFD);
    if (flags < 0 || ::fcntl(owner.m_Fd, F_SETFD, flags | FD_CLOEXEC) != 0)
    {
        error = "The output temporary could not be configured.";
        return false;
    }
    std::size_t offset = 0U;
    while (offset < bytes.size())
    {
        const std::size_t count = std::min<std::size_t>(bytes.size() - offset, 1048576U);
        const ssize_t written = ::write(owner.m_Fd, bytes.data() + offset, count);
        if (written < 0 && errno == EINTR) continue;
        if (written <= 0)
        {
            error = std::string("The output temporary could not be written: ") + std::strerror(errno);
            return false;
        }
        offset += static_cast<std::size_t>(written);
    }
    if (hasExisting && ::fchmod(owner.m_Fd, existing.st_mode & 0777) != 0)
    {
        error = "The output permissions could not be retained.";
        return false;
    }
    int synced;
    do { synced = ::fsync(owner.m_Fd); } while (synced != 0 && errno == EINTR);
    if (synced != 0)
    {
        error = std::string("The output temporary could not be flushed: ") + std::strerror(errno);
        return false;
    }
    const int fd = owner.m_Fd;
    owner.m_Fd = -1;
    if (::close(fd) != 0)
    {
        error = std::string("The output temporary could not be closed: ") + std::strerror(errno);
        return false;
    }
    const int published = overwrite ? ::rename(name.data(), path.c_str()) : ::link(name.data(), path.c_str());
    if (published != 0)
    {
        error = std::string("The output file could not be published: ") + std::strerror(errno);
        return false;
    }
    if (overwrite || ::unlink(name.data()) == 0) owner.m_Created = false;
    return true;
}

#endif
