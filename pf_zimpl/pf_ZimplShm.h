//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_ZimplShm.h -- THE ACCOUNT'S OWN ROOT IN SHARED MEMORY.
//
// The model compiler's staging directories and the services' model files live under one directory per account:
// /dev/shm/pf_zimpl-<effective uid>. It is created at mode 0700 and used only where it is a directory that this
// account owns and no other account can write: another account's directory, a file or a link under that name, or a
// directory others can write is refused, and the caller falls back to its own second place (the compiler to
// $TMPDIR, the services to the working directory). One account never stages into, or is locked out by, another's.
#ifndef PF_ZIMPL_SHM_H
#define PF_ZIMPL_SHM_H

#include <cerrno>
#include <cstring>
#include <string>

#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

/// The account's own directory under a base (default /dev/shm): <base>/pf_zimpl-<effective uid>.
inline std::string pf_ZimplAccountRoot(const std::string& base = "/dev/shm")
{
    return base + "/pf_zimpl-" + std::to_string(static_cast<unsigned long>(::geteuid()));
}

/// Creates `path` at mode 0700 where it is absent, and answers whether it is a directory this account owns that no
/// other account can write; `why` names what refused it.
inline bool pf_ZimplPrivateDirectory(const std::string& path, std::string& why)
{
    if (::mkdir(path.c_str(), 0700) != 0 && errno != EEXIST)
    {
        why = "could not create " + path + ": " + std::strerror(errno);
        return false;
    }
    struct stat st;
    if (::lstat(path.c_str(), &st) != 0)
    {
        why = "could not read " + path + ": " + std::strerror(errno);
        return false;
    }
    if (!S_ISDIR(st.st_mode))
    {
        why = path + " is not a directory";
        return false;
    }
    if (st.st_uid != ::geteuid())
    {
        why = path + " belongs to another account";
        return false;
    }
    if ((st.st_mode & (S_IWGRP | S_IWOTH)) != 0)
    {
        why = path + " can be written by other accounts";
        return false;
    }
    return true;
}

#endif // PF_ZIMPL_SHM_H
