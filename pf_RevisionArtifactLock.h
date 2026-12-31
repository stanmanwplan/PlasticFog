//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_RevisionArtifactLock.h -- ONE INTERPROCESS LOCK PER OUTPUT PATH for a topology snapshot and the definition written
// beside it: an exclusive flock on the persistent sibling <snapshot>.lock (never unlinked, so every writer locks the
// same file however often the snapshot itself is replaced), held for the life of the object. A writer compares the
// stored revision and replaces the files under it, so a delayed writer cannot restore an older revision. The lock is
// per open file: a holder never takes a second one on the same path (it writes through pf_Json::writeFile directly).
//
// THE WAIT IS BOUNDED. A writer holds the lock for one comparison and one replacement; another waits for it at most
// pf_RevisionArtifactLockWait (ten seconds) and then refuses, naming the lock's path and the process the kernel's lock
// table says holds it, so a writer stopped while it holds the lock stops no other writer for longer than that.

#ifndef PF_REVISION_ARTIFACT_LOCK_H
#define PF_REVISION_ARTIFACT_LOCK_H

#include "pf_Clock.h"

#include <cerrno>
#include <chrono>
#include <fcntl.h>
#include <fstream>
#include <sstream>
#include <string>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <system_error>
#include <thread>
#include <unistd.h>

/** How long a writer waits for another writer's lock on the same snapshot before it refuses. */
inline constexpr std::chrono::milliseconds pf_RevisionArtifactLockWait{10000};

class pf_RevisionArtifactLock
{
public:
    explicit pf_RevisionArtifactLock(const std::string& snapshotFile,
                                     std::chrono::milliseconds wait = pf_RevisionArtifactLockWait)
        : m_LockFile(snapshotFile + ".lock")
    {
        do
        {
            m_Descriptor = ::open(m_LockFile.c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600);
        }
        while (m_Descriptor < 0 && errno == EINTR);
        if (m_Descriptor < 0)
        {
            m_ErrorNumber = errno;
            return;
        }
        const pf_RawClock::time_point started = pf_RawClock::now();
        for (;;)
        {
            if (::flock(m_Descriptor, LOCK_EX | LOCK_NB) == 0) return;
            if (errno == EINTR) continue;
            if (errno != EWOULDBLOCK
                || pf_RawClock::now() - started >= wait)
            {
                m_ErrorNumber = errno;
                if (errno == EWOULDBLOCK)
                {
                    m_WaitedOut = true;
                    m_WaitedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                        pf_RawClock::now() - started).count();
                    m_Holder = holderOf(m_Descriptor);
                }
                ::close(m_Descriptor);
                m_Descriptor = -1;
                return;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    }

    ~pf_RevisionArtifactLock()
    {
        if (m_Descriptor >= 0) ::close(m_Descriptor);
    }

    pf_RevisionArtifactLock(const pf_RevisionArtifactLock&) = delete;
    pf_RevisionArtifactLock& operator=(const pf_RevisionArtifactLock&) = delete;

    bool ownsLock() const noexcept { return m_Descriptor >= 0; }
    /** The lock is held by another writer for the whole wait. */
    bool waitedOut() const noexcept { return m_WaitedOut; }

    std::string errorText() const
    {
        if (!m_WaitedOut) return std::system_category().message(m_ErrorNumber);
        std::ostringstream text;
        text << "the lock " << m_LockFile << " was held by " << (m_Holder.empty() ? "another writer" : m_Holder)
             << " for the whole " << m_WaitedMs << " ms a writer waits for it";
        return text.str();
    }

private:
    // The process holding a flock on the descriptor's file, from the kernel's lock table: "process <pid>", or empty.
    static std::string holderOf(int descriptor)
    {
        struct stat file;
        if (::fstat(descriptor, &file) != 0) return std::string();
        std::ostringstream key;
        key << std::hex << major(file.st_dev) << ":" << minor(file.st_dev) << ":" << std::dec << file.st_ino;
        std::ifstream locks("/proc/locks");
        std::string line;
        while (std::getline(locks, line))
        {
            std::istringstream fields(line);
            std::string number, kind, mode, access, pid, device;
            if (!(fields >> number >> kind >> mode >> access >> pid >> device)) continue;
            if (kind != "FLOCK" || access != "WRITE") continue;
            // the device is printed as two hex fields of two digits each, the inode in decimal
            std::istringstream parts(device);
            std::string majorText, minorText, inodeText;
            if (!std::getline(parts, majorText, ':') || !std::getline(parts, minorText, ':') || !std::getline(parts, inodeText)) continue;
            std::ostringstream normal;
            normal << std::hex << std::stoul(majorText, nullptr, 16) << ":" << std::stoul(minorText, nullptr, 16) << ":"
                   << std::dec << inodeText;
            if (normal.str() == key.str()) return "process " + pid;
        }
        return std::string();
    }

    std::string m_LockFile;
    int m_Descriptor = -1;
    int m_ErrorNumber = 0;
    bool m_WaitedOut = false;
    long long m_WaitedMs = 0;
    std::string m_Holder;
};

#endif
