//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
//  pf_StagingDump -- the implementation.  See the header for the format and
//  for why there is exactly one of it.
//
//  THE request.txt CONSTRUCTION AND THE FILE LAYOUT BELOW ARE PINNED: the
//  four golden trees of the staging parity test are their acceptance test.
//  blocks.txt is a FILE of its own rather than a LINE of request.txt, so
//  request.txt does not move.
//
//  The directory creation is a second implementation of a filesystem
//  primitive, not of the dump format.  pf_ZimplSeam.cpp keeps its own
//  makeDirectoryPath() because pf_ZimplSeam::MaterializeDir calls it.
//

#include "pf_StagingDump.h"

#include "pf_Error.h"

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <sstream>

#include <set>

#include <dirent.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

namespace
{
    /// mkdir every component of path, tolerating components that exist.
    bool stagingMakeDirectoryPath(const std::string& path, std::string& error)
    {
        std::string partial;

        for (size_t i = 0; i <= path.size(); ++i)
        {
            if (i < path.size() && path[i] != '/')
            {
                partial += path[i];
                continue;
            }
            if (i < path.size())
            {
                partial += '/';
                if (partial == "/")
                    continue;
            }

            std::string component = partial;
            if (!component.empty() && component[component.size() - 1] == '/')
                component.erase(component.size() - 1);

            if (component.empty())
                continue;

            if (::mkdir(component.c_str(), 0700) != 0 && errno != EEXIST)
            {
                error = "mkdir(\"" + component + "\") failed: " +
                        std::strerror(errno);
                return false;
            }
        }
        return true;
    }

    /// Removes the regular files directly in \p directory (a unit's sources/ or
    /// data/, which hold nothing else). Returns false with error set.
    bool stagingClearFiles(const std::string& directory, std::string& error)
    {
        error.clear();
        DIR* const listing = ::opendir(directory.c_str());
        if (listing == NULL)
        {
            error = "opendir(\"" + directory + "\") failed: " + std::strerror(errno);
            return false;
        }
        bool cleared = true;
        for (struct dirent* entry = ::readdir(listing); entry != NULL; entry = ::readdir(listing))
        {
            const std::string path = directory + "/" + entry->d_name;
            struct stat info;
            if (::lstat(path.c_str(), &info) != 0 || !S_ISREG(info.st_mode)) continue;
            if (::unlink(path.c_str()) != 0)
            {
                error = "unlink(\"" + path + "\") failed: " + std::strerror(errno);
                cleared = false;
            }
        }
        ::closedir(listing);
        return cleared;
    }

    /// The file name \p logicalName is dumped under: its sanitized name, or --
    /// when an earlier input of the same directory took that name -- the name
    /// with ~2, ~3, ... appended, so no input's bytes replace another's.
    std::string stagingDumpName(const std::string& sanitized, std::set<std::string>& taken)
    {
        std::string name = sanitized;
        for (unsigned n = 2U; taken.count(name) != 0U; ++n)
        {
            name = sanitized + "~" + std::to_string(n);
        }
        taken.insert(name);
        return name;
    }

    /// One plain write.  Returns false with error set; the caller decides.
    bool stagingWriteFile(
        const std::string& path,
        const std::string& bytes,
        std::string&       error)
    {
        error.clear();

        FILE* const file = ::fopen(path.c_str(), "wb");
        if (file == NULL)
        {
            error = "fopen(\"" + path + "\") failed: " + std::strerror(errno);
            return false;
        }

        const size_t written =
            bytes.empty() ? 0U : ::fwrite(bytes.data(), 1, bytes.size(), file);

        const bool complete = (written == bytes.size());
        const bool closed   = (::fclose(file) == 0);

        if (!complete || !closed)
        {
            error = "write of \"" + path + "\" did not complete";
            return false;
        }
        return true;
    }
}

namespace pf_StagingDump
{
    std::string sanitizedName(const std::string& logicalName)
    {
        std::string safe = logicalName;

        for (size_t i = 0; i < safe.size(); ++i)
        {
            if (safe[i] == '/' || safe[i] == '\\')
                safe[i] = '_';
        }
        return safe;
    }

    bool writeUnit(
        const std::string&        unitDir,
        const std::string&        role,
        const std::string&        entryFileName,
        ConNameForm               conNameFormat,
        bool                      generateTbl,
        StorageMode               storageMode,
        const std::vector<File>&  sourceFiles,
        const std::vector<File>&  dataFiles,
        const std::vector<Block>& blocksByServiceId,
        const std::vector<std::string>& localBlockIds)
    {
        std::string error;

        if (!stagingMakeDirectoryPath(unitDir, error) ||
            !stagingMakeDirectoryPath(unitDir + "/sources", error) ||
            !stagingMakeDirectoryPath(unitDir + "/data", error))
        {
            // R5: one structured line on STDERR through the existing logger,
            // and the caller proceeds unchanged.
            PF_LOG_WARNING_NATIVE(
                pf_ErrorCategory::FileSystem,
                pf_ErrorCodes::FileCreateFailed,
                "path=" << unitDir << "; detail=" << error,
                "The Zimpl request dump directory could not be created; the "
                "compile is unaffected and no request was written.");
            return false;
        }

        bool complete = true;

        // A UNIT WRITTEN AGAIN HOLDS THIS REQUEST ONLY: what an earlier request
        // wrote here -- its listings, its sources, its data -- goes first, so a
        // master with no local child has no local.txt and a source this request
        // does not carry is not on disk beside it.
        {
            const char* const listings[] = {"/request.txt", "/blocks.txt", "/local.txt"};
            for (const char* listing : listings)
            {
                const std::string path = unitDir + listing;
                if (::unlink(path.c_str()) != 0 && errno != ENOENT)
                {
                    PF_LOG_WARNING_NATIVE(
                        pf_ErrorCategory::FileSystem,
                        pf_ErrorCodes::FileWriteFailed,
                        "path=" << path << "; detail=" << std::strerror(errno),
                        "An earlier Zimpl request dump file could not be removed; "
                        "the compile is unaffected.");
                    complete = false;
                }
            }
            if (!stagingClearFiles(unitDir + "/sources", error) ||
                !stagingClearFiles(unitDir + "/data", error))
            {
                PF_LOG_WARNING_NATIVE(
                    pf_ErrorCategory::FileSystem,
                    pf_ErrorCodes::FileWriteFailed,
                    "path=" << unitDir << "; detail=" << error,
                    "An earlier Zimpl request dump's files could not be removed; "
                    "the compile is unaffected.");
                complete = false;
            }
        }

        std::ostringstream manifest;

        manifest << "role=" << role << "\n"
                 << "entryFileName=" << entryFileName << "\n"
                 << "conNameFormat="
                 << ((conNameFormat == ConNameForm::Full) ? "Full" : "Default")
                 << "\n"
                 << "generateTbl=" << (generateTbl ? 1 : 0) << "\n"
                 << "storageMode="
                 << ((storageMode == StorageMode::Hybrid) ? "Hybrid"
                                                          : "MemoryOnly")
                 << "\n"
                 << "sourceFiles=" << sourceFiles.size() << "\n"
                 << "dataFiles=" << dataFiles.size() << "\n";

        // IN REQUEST ORDER, which is the order the manager built them in and
        // therefore the order the goldens have to preserve.
        std::set<std::string> sourceNames;
        for (size_t i = 0; i < sourceFiles.size(); ++i)
        {
            const std::string safe =
                stagingDumpName(sanitizedName(sourceFiles[i].logicalName), sourceNames);

            manifest << "source " << sourceFiles[i].logicalName
                     << " " << sourceFiles[i].bytes.size() << "\n";

            if (safe != sourceFiles[i].logicalName)
            {
                manifest << "sanitized source " << sourceFiles[i].logicalName
                         << " -> " << safe << "\n";
            }

            if (!stagingWriteFile(unitDir + "/sources/" + safe,
                                  sourceFiles[i].bytes, error))
            {
                PF_LOG_WARNING_NATIVE(
                    pf_ErrorCategory::FileSystem,
                    pf_ErrorCodes::FileWriteFailed,
                    "path=" << unitDir << "/sources/" << safe
                            << "; detail=" << error,
                    "A Zimpl request dump source file could not be written; "
                    "the compile is unaffected.");
                complete = false;
            }
        }

        std::set<std::string> dataNames;
        for (size_t i = 0; i < dataFiles.size(); ++i)
        {
            const std::string safe =
                stagingDumpName(sanitizedName(dataFiles[i].logicalName), dataNames);

            manifest << "data " << dataFiles[i].logicalName
                     << " " << dataFiles[i].bytes.size() << "\n";

            if (safe != dataFiles[i].logicalName)
            {
                manifest << "sanitized data " << dataFiles[i].logicalName
                         << " -> " << safe << "\n";
            }

            if (!stagingWriteFile(unitDir + "/data/" + safe,
                                  dataFiles[i].bytes, error))
            {
                PF_LOG_WARNING_NATIVE(
                    pf_ErrorCategory::FileSystem,
                    pf_ErrorCodes::FileWriteFailed,
                    "path=" << unitDir << "/data/" << safe
                            << "; detail=" << error,
                    "A Zimpl request dump data file could not be written; the "
                    "compile is unaffected.");
                complete = false;
            }
        }

        if (!stagingWriteFile(unitDir + "/request.txt", manifest.str(), error))
        {
            PF_LOG_WARNING_NATIVE(
                pf_ErrorCategory::FileSystem,
                pf_ErrorCodes::FileWriteFailed,
                "path=" << unitDir << "/request.txt; detail=" << error,
                "The Zimpl request dump manifest could not be written; the "
                "compile is unaffected.");
            complete = false;
        }

        // blocks.txt.  MASTER units only, and ALWAYS for a master:
        // "this master associated no child" is a fact worth capturing, and an
        // absent file and an empty one say different things.
        if (role == "rmp")
        {
            std::ostringstream blocks;

            for (size_t i = 0; i < blocksByServiceId.size(); ++i)
            {
                blocks << blocksByServiceId[i].serviceId << " "
                       << blocksByServiceId[i].block << "\n";
            }

            if (!stagingWriteFile(unitDir + "/blocks.txt", blocks.str(), error))
            {
                PF_LOG_WARNING_NATIVE(
                    pf_ErrorCategory::FileSystem,
                    pf_ErrorCodes::FileWriteFailed,
                    "path=" << unitDir << "/blocks.txt; detail=" << error,
                    "The Zimpl request dump block listing could not be "
                    "written; the compile is unaffected.");
                complete = false;
            }
        }

        // LR -- local.txt.  MASTER units only, and ONLY when there is one to
        // write: see the header for why this file is conditional where
        // blocks.txt is unconditional.  One block id per line, in block order,
        // exactly as the plan carries them.
        if (role == "rmp" && !localBlockIds.empty())
        {
            std::ostringstream locals;

            for (size_t i = 0; i < localBlockIds.size(); ++i)
            {
                locals << localBlockIds[i] << "\n";
            }

            if (!stagingWriteFile(unitDir + "/local.txt", locals.str(), error))
            {
                PF_LOG_WARNING_NATIVE(
                    pf_ErrorCategory::FileSystem,
                    pf_ErrorCodes::FileWriteFailed,
                    "path=" << unitDir << "/local.txt; detail=" << error,
                    "The Zimpl request dump local-block listing could not be "
                    "written; the compile is unaffected.");
                complete = false;
            }
        }

        return complete;
    }
}
